#include "RasterAreaWeights.h"
#include "KernelMemory.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <new>
#include <queue>
#include <type_traits>

namespace mapweaver
{
namespace detail
{
namespace
{
struct AreaFailure
{
    StatusCode code;
};

template<class Value>
class AreaAllocator
{
public:
    using value_type = Value;
    using propagate_on_container_move_assignment = std::true_type;
    using propagate_on_container_swap = std::true_type;
    explicit AreaAllocator(const KernelMemoryDomain& memory) noexcept : memory(memory)
    {
    }
    AreaAllocator(const AreaAllocator&) noexcept = default;
    AreaAllocator& operator=(const AreaAllocator&) noexcept = default;
    // allocator移出后仍须可用；MSVC map为移出容器保留/新建哨兵时还会调用它。
    AreaAllocator(AreaAllocator&& other) noexcept : memory(other.memory)
    {
    }
    AreaAllocator& operator=(AreaAllocator&& other) noexcept
    {
        memory = other.memory;
        return *this;
    }
    template<class Other>
    AreaAllocator(const AreaAllocator<Other>& other) noexcept : memory(other.GetMemory())
    {
    }
    Value* allocate(const std::size_t count)
    {
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(Value))
        {
            throw std::bad_alloc();
        }
        void* const block = KernelMemoryDomain::Allocate(memory.GetUserData(), count * sizeof(Value), alignof(Value));
        if (block == nullptr)
        {
            throw std::bad_alloc();
        }
        return static_cast<Value*>(block);
    }
    void deallocate(Value* block, std::size_t) noexcept
    {
        KernelMemoryDomain::Free(memory.GetUserData(), block);
    }
    const KernelMemoryDomain& GetMemory() const noexcept
    {
        return memory;
    }
    template<class Other>
    bool operator==(const AreaAllocator<Other>& other) const noexcept
    {
        return memory.GetUserData() == other.GetMemory().GetUserData();
    }
    template<class Other>
    bool operator!=(const AreaAllocator<Other>& other) const noexcept
    {
        return !(*this == other);
    }
private:
    KernelMemoryDomain memory;
};

using Point = std::array<double, 2>;
struct WeightEntry
{
    std::uint64_t first;
    double second;
};

// 普通目标像元通常只涉及几个源像元。内联有序存储避免每个临时权重都申请树节点，
// 大足迹仍沿同一原预算域扩展；只是存储优化，不改变权重次序或收敛准则。
class Weights
{
public:
    explicit Weights(const KernelMemoryDomain& memory) : spill(AreaAllocator<WeightEntry>(memory))
    {
    }
    Weights(const Weights& other) : spill(other.spill.get_allocator()), spilled(other.spilled), numLocal(other.numLocal)
    {
        if (spilled)
        {
            spill.assign(other.Begin(), other.End());
        }
        else
        {
            std::copy_n(other.Begin(), numLocal, local.data());
        }
    }
    Weights(Weights&& other) noexcept : spill(std::move(other.spill)), spilled(other.spilled), numLocal(other.numLocal)
    {
        if (!spilled)
        {
            std::copy_n(other.Begin(), numLocal, local.data());
        }
        other.spilled = false;
        other.numLocal = 0;
    }
    Weights& operator=(const Weights& other)
    {
        if (this != &other)
        {
            Weights copy(other);
            *this = std::move(copy);
        }
        return *this;
    }
    Weights& operator=(Weights&& other) noexcept
    {
        if (this != &other)
        {
            spill = std::move(other.spill);
            spilled = other.spilled;
            numLocal = other.numLocal;
            if (!spilled)
            {
                std::copy_n(other.Begin(), numLocal, local.data());
            }
            other.spilled = false;
            other.numLocal = 0;
        }
        return *this;
    }
    std::size_t GetNumEntries() const noexcept
    {
        return spilled ? spill.size() : numLocal;
    }
    WeightEntry* Begin() noexcept
    {
        return spilled ? spill.data() : local.data();
    }
    const WeightEntry* Begin() const noexcept
    {
        return spilled ? spill.data() : local.data();
    }
    WeightEntry* End() noexcept
    {
        return Begin() + GetNumEntries();
    }
    const WeightEntry* End() const noexcept
    {
        return Begin() + GetNumEntries();
    }
    WeightEntry* Find(const std::uint64_t index)
    {
        auto* const found = std::lower_bound(Begin(), End(), index, [](const WeightEntry& entry, const std::uint64_t value)
        {
            return entry.first < value;
        });
        return found != End() && found->first == index ? found : End();
    }
    void Emplace(const std::uint64_t index, const double weight)
    {
        const auto position = static_cast<std::size_t>(std::lower_bound(Begin(), End(), index,
            [](const WeightEntry& entry, const std::uint64_t value)
        {
            return entry.first < value;
        }) - Begin());
        if (!spilled && numLocal < local.size())
        {
            std::move_backward(local.data() + position, local.data() + numLocal, local.data() + numLocal + 1);
            local[position] = {index, weight};
            numLocal++;
        }
        else
        {
            if (!spilled)
            {
                spill.reserve(local.size() * 2);
                spill.assign(local.data(), local.data() + numLocal);
                spilled = true;
                numLocal = 0;
            }
            spill.insert(spill.begin() + static_cast<std::ptrdiff_t>(position), {index, weight});
        }
    }
private:
    std::array<WeightEntry, 32> local;
    std::vector<WeightEntry, AreaAllocator<WeightEntry>> spill;
    bool spilled = false;
    std::size_t numLocal = 0;
};

Weights EmptyWeights(const KernelMemoryDomain& memory)
{
    return Weights(memory);
}

struct Polygon
{
    std::array<Point, 8> points{};
    std::size_t numPoints = 0;
};

Polygon Clip(const Polygon& input, const std::size_t axis, const double boundary, const bool keepGreater)
{
    Polygon output;
    if (input.numPoints == 0)
    {
        return output;
    }
    const auto inside = [&](const Point& point)
    {
        return keepGreater ? point[axis] >= boundary : point[axis] <= boundary;
    };
    Point previous = input.points[input.numPoints - 1];
    bool previousInside = inside(previous);
    const auto append = [&](const Point& point)
    {
        if (output.numPoints == output.points.size())
        {
            throw AreaFailure{StatusCode::UnprovenGeometry};
        }
        output.points[output.numPoints++] = point;
    };
    for (std::size_t index = 0; index < input.numPoints; index++)
    {
        const auto& point = input.points[index];
        const bool pointInside = inside(point);
        if (pointInside != previousInside)
        {
            const double denominator = point[axis] - previous[axis];
            if (denominator == 0)
            {
                throw AreaFailure{StatusCode::AccuracyNotAchieved};
            }
            const double fraction = (boundary - previous[axis]) / denominator;
            Point intersection{{previous[0] + fraction * (point[0] - previous[0]), previous[1] + fraction * (point[1] - previous[1])}};
            intersection[axis] = boundary;
            append(intersection);
        }
        if (pointInside)
        {
            append(point);
        }
        previous = point;
        previousInside = pointInside;
    }
    return output;
}

double PolygonArea(const Polygon& polygon)
{
    double twiceArea = 0;
    if (polygon.numPoints < 3)
    {
        return 0;
    }
    // 在像元局部坐标中用扇形叉积，避免大世界原点的shoelace相消。
    const auto& origin = polygon.points[0];
    for (std::size_t index = 1; index + 1 < polygon.numPoints; index++)
    {
        const auto& first = polygon.points[index];
        const auto& second = polygon.points[index + 1];
        twiceArea += (first[0] - origin[0]) * (second[1] - origin[1]) - (first[1] - origin[1]) * (second[0] - origin[0]);
    }
    return std::abs(twiceArea) * 0.5;
}

double Distance(const Weights& left, const Weights& right)
{
    double result = 0;
    auto first = left.Begin();
    auto second = right.Begin();
    while (first != left.End() || second != right.End())
    {
        if (second == right.End() || (first != left.End() && first->first < second->first))
        {
            result += std::abs(first->second);
            first++;
        }
        else if (first == left.End() || second->first < first->first)
        {
            result += std::abs(second->second);
            second++;
        }
        else
        {
            result += std::abs(first->second - second->second);
            first++;
            second++;
        }
    }
    return result;
}

struct Cell
{
    Cell(const double x, const double y, const double width, const double height, const bool splitX, const std::uint32_t depth,
        Weights coarse, Weights weights, const double error, const double probeError)
        : x(x), y(y), width(width), height(height), splitX(splitX), depth(depth), coarse(std::move(coarse)), weights(std::move(weights)), error(error), probeError(probeError)
    {
    }
    double x;
    double y;
    double width;
    double height;
    bool splitX;
    std::uint32_t depth;
    Weights coarse;
    Weights weights;
    double error;
    double probeError;
};

struct LargerError
{
    bool operator()(const Cell& left, const Cell& right) const noexcept
    {
        return left.error < right.error;
    }
};

class Builder
{
public:
    Builder(const RasterAreaMapping& mapping, const std::uint32_t width, const std::uint32_t height, BudgetLedger ledger,
        const WorkContext& context, const RasterAreaLimits& limits) : mapping(mapping), width(width), height(height), ledger(std::move(ledger)),
        context(context), limits(limits), memory(this->ledger)
    {
    }

    std::shared_ptr<const RasterAreaWeights> Build(const std::uint32_t column, const std::uint32_t row)
    {
        using Cells = std::vector<Cell, AreaAllocator<Cell>>;
        std::priority_queue<Cell, Cells, LargerError> leaves(LargerError{}, Cells{AreaAllocator<Cell>(memory)});
        auto root = MakeCell(column, row, 1, 1, 0);
        auto coarseTotal = EmptyWeights(memory);
        auto fineTotal = EmptyWeights(memory);
        MergeSigned(coarseTotal, root.coarse, 1);
        MergeSigned(fineTotal, root.weights, 1);
        double probeError = root.probeError;
        double error = Distance(coarseTotal, fineTotal) + probeError;
        if (error <= limits.maxWeightChange)
        {
            return Finish(root.weights, error);
        }
        leaves.push(std::move(root));
        while (error > limits.maxWeightChange)
        {
            Check();
            // priority_queue的const top不能move；这里复制的应用工作节点仍由同一allocator实际计量。
            const auto cell = leaves.top();
            leaves.pop();
            const double halfWidth = cell.splitX ? cell.width * 0.5 : cell.width;
            const double halfHeight = cell.splitX ? cell.height : cell.height * 0.5;
            if (cell.depth >= limits.numMaxDepth || halfWidth == 0 || halfHeight == 0 || cell.x + halfWidth == cell.x || cell.y + halfHeight == cell.y)
            {
                throw AreaFailure{StatusCode::AccuracyNotAchieved};
            }
            // 同一源像元的被积样本相同，先合并其有符号变化再取全像素L1；
            // 不把不同目标小块的相关误差逐块绝对值相加而放大工作量。
            MergeSigned(coarseTotal, cell.coarse, -1);
            MergeSigned(fineTotal, cell.weights, -1);
            probeError = std::max(0.0, probeError - cell.probeError);
            for (unsigned int half = 0; half < 2; half++)
            {
                auto child = MakeCell(cell.x + (cell.splitX ? half * halfWidth : 0), cell.y + (cell.splitX ? 0 : half * halfHeight),
                    halfWidth, halfHeight, cell.depth + 1);
                MergeSigned(coarseTotal, child.coarse, 1);
                MergeSigned(fineTotal, child.weights, 1);
                probeError += child.probeError;
                leaves.push(std::move(child));
            }
            error = Distance(coarseTotal, fineTotal) + probeError;
        }
        auto combined = EmptyWeights(memory);
        while (!leaves.empty())
        {
            Check();
            Merge(combined, leaves.top().weights);
            leaves.pop();
        }
        return Finish(combined, error);
    }

private:
    std::shared_ptr<const RasterAreaWeights> Finish(const Weights& combined, const double error)
    {
        const auto reservation = ledger.TryReserve(sizeof(RasterAreaWeights) + 1024 + combined.GetNumEntries() * sizeof(RasterAreaWeight));
        if (!reservation.IsSuccess())
        {
            throw AreaFailure{StatusCode::ResourceExhausted};
        }
        const auto result = std::make_shared<RasterAreaWeights>();
        result->lease = *reservation.GetValue();
        result->numRectangles = numRectangles;
        result->estimatedWeightChange = error;
        result->weights.reserve(combined.GetNumEntries());
        for (auto entry = combined.Begin(); entry != combined.End(); entry++)
        {
            if (entry->second > 0)
            {
                result->weights.push_back({static_cast<std::uint32_t>(entry->first % width), static_cast<std::uint32_t>(entry->first / width), entry->second});
            }
        }
        Check();
        return result;
    }

    void Check() const
    {
        if (context.IsStopRequested())
        {
            throw AreaFailure{context.GetStopStatus().GetCode()};
        }
    }

    Point Map(const double x, const double y) const
    {
        Check();
        const auto result = mapping.transform(mapping.userData, {{x, y}});
        if (!result.IsSuccess())
        {
            const auto code = result.GetStatus().GetCode();
            throw AreaFailure{code == StatusCode::OutsideDomain ? StatusCode::UnprovenGeometry : code};
        }
        const auto point = *result.GetValue();
        if (!std::isfinite(point[0]) || !std::isfinite(point[1]))
        {
            throw AreaFailure{StatusCode::UnprovenGeometry};
        }
        return point;
    }

    void Add(Weights& result, const std::uint64_t index, const double weight) const
    {
        if (weight <= 0)
        {
            return;
        }
        const auto found = result.Find(index);
        if (found == result.End())
        {
            if (result.GetNumEntries() >= limits.numMaxWeights)
            {
                throw AreaFailure{StatusCode::ResourceExhausted};
            }
            result.Emplace(index, weight);
        }
        else
        {
            found->second += weight;
        }
    }

    void Merge(Weights& output, const Weights& input) const
    {
        for (auto entry = input.Begin(); entry != input.End(); entry++)
        {
            Add(output, entry->first, entry->second);
        }
    }

    void MergeSigned(Weights& output, const Weights& input, const double sign) const
    {
        for (auto entry = input.Begin(); entry != input.End(); entry++)
        {
            const auto found = output.Find(entry->first);
            if (found == output.End())
            {
                if (output.GetNumEntries() >= limits.numMaxWeights)
                {
                    throw AreaFailure{StatusCode::ResourceExhausted};
                }
                output.Emplace(entry->first, sign * entry->second);
            }
            else
            {
                found->second += sign * entry->second;
            }
        }
    }

    bool CellIndex(const Point& point, std::uint64_t& index) const
    {
        if (point[0] < 0 || point[1] < 0 || point[0] >= width || point[1] >= height)
        {
            return false;
        }
        index = static_cast<std::uint64_t>(std::floor(point[1])) * width + static_cast<std::uint32_t>(std::floor(point[0]));
        return true;
    }

    void Triangle(Weights& output, const Point& first, const Point& second, const Point& third, const double targetArea)
    {
        std::uint64_t firstCell = 0;
        std::uint64_t secondCell = 0;
        std::uint64_t thirdCell = 0;
        if (CellIndex(first, firstCell) && CellIndex(second, secondCell) && CellIndex(third, thirdCell) && firstCell == secondCell && firstCell == thirdCell)
        {
            Add(output, firstCell, targetArea);
            return;
        }
        const double twiceSourceArea = (second[0] - first[0]) * (third[1] - first[1]) - (second[1] - first[1]) * (third[0] - first[0]);
        const double sourceArea = std::abs(twiceSourceArea) * 0.5;
        if (!std::isfinite(sourceArea) || sourceArea == 0)
        {
            throw AreaFailure{StatusCode::UnprovenGeometry};
        }
        const double minX = std::max(0.0, std::min({first[0], second[0], third[0]}));
        const double maxX = std::min(static_cast<double>(width), std::max({first[0], second[0], third[0]}));
        const double minY = std::max(0.0, std::min({first[1], second[1], third[1]}));
        const double maxY = std::min(static_cast<double>(height), std::max({first[1], second[1], third[1]}));
        if (minX >= maxX || minY >= maxY)
        {
            return;
        }
        const auto firstColumn = static_cast<std::uint32_t>(std::floor(minX));
        const auto lastColumn = static_cast<std::uint32_t>(std::ceil(maxX));
        const auto firstRow = static_cast<std::uint32_t>(std::floor(minY));
        const auto lastRow = static_cast<std::uint32_t>(std::ceil(maxY));
        for (std::uint32_t row = firstRow; row < lastRow; row++)
        {
            for (std::uint32_t column = firstColumn; column < lastColumn; column++)
            {
                if (numCellVisits++ >= limits.numMaxCellVisits)
                {
                    throw AreaFailure{StatusCode::ResourceExhausted};
                }
                if ((numCellVisits & 63) == 0)
                {
                    Check();
                }
                Polygon polygon;
                polygon.numPoints = 3;
                polygon.points[0] = {{first[0] - column, first[1] - row}};
                polygon.points[1] = {{second[0] - column, second[1] - row}};
                polygon.points[2] = {{third[0] - column, third[1] - row}};
                polygon = Clip(polygon, 0, 0, true);
                polygon = Clip(polygon, 0, 1, false);
                polygon = Clip(polygon, 1, 0, true);
                polygon = Clip(polygon, 1, 1, false);
                const double contribution = targetArea * (PolygonArea(polygon) / sourceArea);
                if (!std::isfinite(contribution))
                {
                    throw AreaFailure{StatusCode::AccuracyNotAchieved};
                }
                Add(output, static_cast<std::uint64_t>(row) * width + column, contribution);
            }
        }
    }

    Weights Approximate(const double x, const double y, const double cellWidth, const double cellHeight, std::array<Point, 4>* corners = nullptr)
    {
        Check();
        if (numRectangles++ >= limits.numMaxRectangles)
        {
            throw AreaFailure{StatusCode::ResourceExhausted};
        }
        const auto first = Map(x, y);
        const auto second = Map(x + cellWidth, y);
        const auto third = Map(x + cellWidth, y + cellHeight);
        const auto fourth = Map(x, y + cellHeight);
        if (corners != nullptr)
        {
            *corners = {{first, second, third, fourth}};
        }
        auto result = EmptyWeights(memory);
        Triangle(result, first, second, third, cellWidth * cellHeight * 0.5);
        Triangle(result, first, third, fourth, cellWidth * cellHeight * 0.5);
        return result;
    }

    Cell MakeCell(const double x, const double y, const double cellWidth, const double cellHeight, const std::uint32_t depth)
    {
        std::array<Point, 4> corners;
        auto coarse = Approximate(x, y, cellWidth, cellHeight, &corners);
        const auto departure = [](const Point& actual, const Point& first, const Point& last, const double fraction)
        {
            return std::hypot(actual[0] - (first[0] + fraction * (last[0] - first[0])), actual[1] - (first[1] + fraction * (last[1] - first[1])));
        };
        const double horizontalCurvature = std::max(departure(Map(x + cellWidth / 3, y), corners[0], corners[1], 1.0 / 3),
            departure(Map(x + cellWidth * (2.0 / 3), y + cellHeight), corners[3], corners[2], 2.0 / 3));
        const double verticalCurvature = std::max(departure(Map(x, y + cellHeight / 3), corners[0], corners[3], 1.0 / 3),
            departure(Map(x + cellWidth, y + cellHeight * (2.0 / 3)), corners[1], corners[2], 2.0 / 3));
        // 只细分实际曲率较大的方向，避免一维弯曲在另一维无谓复制整棵四叉树。
        const bool splitX = horizontalCurvature == verticalCurvature ? cellWidth >= cellHeight : horizontalCurvature > verticalCurvature;
        const double halfWidth = splitX ? cellWidth * 0.5 : cellWidth;
        const double halfHeight = splitX ? cellHeight : cellHeight * 0.5;
        auto fine = EmptyWeights(memory);
        for (unsigned int half = 0; half < 2; half++)
        {
            const auto child = Approximate(x + (splitX ? half * halfWidth : 0), y + (splitX ? 0 : half * halfHeight), halfWidth, halfHeight);
            Merge(fine, child);
        }
        double error = Distance(coarse, fine);
        double probeError = 0;
        const double area = cellWidth * cellHeight;
        // 非二进制分点防止九个重合样本误报整像元同源。阈值只决定额外探测，
        // 不吸附几何、不删除小权重，也不将有限探测声明为严格数学证书。
        const auto dominant = std::max_element(fine.Begin(), fine.End(), [](const WeightEntry& left, const WeightEntry& right)
        {
            return left.second < right.second;
        });
        if (dominant != fine.End() && dominant->second >= area * (1 - 1e-12))
        {
            for (const double horizontal : {1.0 / 3, 2.0 / 3})
            {
                for (const double vertical : {1.0 / 3, 2.0 / 3})
                {
                    const auto point = Map(x + cellWidth * horizontal, y + cellHeight * vertical);
                    std::uint64_t index = 0;
                    if (!CellIndex(point, index) || index != dominant->first)
                    {
                        probeError = std::max(probeError, area * 0.25);
                    }
                }
            }
        }
        return Cell(x, y, cellWidth, cellHeight, splitX, depth, std::move(coarse), std::move(fine), error + probeError, probeError);
    }

    const RasterAreaMapping mapping;
    const std::uint32_t width;
    const std::uint32_t height;
    BudgetLedger ledger;
    const WorkContext& context;
    const RasterAreaLimits limits;
    KernelMemoryDomain memory;
    std::uint32_t numRectangles = 0;
    std::uint64_t numCellVisits = 0;
};
}

Result<std::shared_ptr<const RasterAreaWeights>> BuildRasterAreaWeights(const RasterAreaMapping& mapping, const std::uint32_t targetColumn,
    const std::uint32_t targetRow, const std::uint32_t sourceWidth, const std::uint32_t sourceHeight, BudgetLedger ledger,
    const WorkContext& context, const RasterAreaLimits& limits)
{
    using Output = Result<std::shared_ptr<const RasterAreaWeights>>;
    if (!context.stop || mapping.transform == nullptr || sourceWidth == 0 || sourceHeight == 0 || limits.numMaxRectangles < 5
        || limits.numMaxDepth == 0 || limits.numMaxDepth > 24 || limits.numMaxWeights == 0 || limits.numMaxCellVisits == 0
        || !std::isfinite(limits.maxWeightChange) || limits.maxWeightChange <= 0)
    {
        return Output::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Processing, "Invalid raster area integration input"));
    }
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    try
    {
        Builder builder(mapping, sourceWidth, sourceHeight, std::move(ledger), context, limits);
        return Output::Success(builder.Build(targetColumn, targetRow));
    }
    catch (const AreaFailure& failure)
    {
        return Output::Failure(Status::Error(failure.code, OperationStage::Processing, "Raster target-area integration did not converge within its limits"));
    }
    catch (const std::bad_alloc&)
    {
        return Output::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "Raster target-area working memory is exhausted"));
    }
}
}
}
