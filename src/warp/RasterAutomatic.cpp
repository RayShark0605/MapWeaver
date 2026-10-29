#include "RasterWarp.h"
#include "RasterAreaWeights.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace mapweaver
{
namespace detail
{
namespace
{
using ImageResult = Result<std::shared_ptr<LinearImage>>;

ImageResult Failure(const StatusCode code, const char* message)
{
    return ImageResult::Failure(Status::Error(code, OperationStage::Processing, message));
}

struct Corner
{
    std::array<double, 2> point{};
    bool valid = false;
};

double LargestScale(const std::array<double, 2>& horizontal, const std::array<double, 2>& vertical)
{
    // 二维矩阵最大奇异值的稳定形式；不用行列式替代局部缩小判断。
    return 0.5 * (std::hypot(horizontal[0] + vertical[1], horizontal[1] - vertical[0])
        + std::hypot(horizontal[0] - vertical[1], horizontal[1] + vertical[0]));
}

std::array<double, 2> Difference(const Corner& first, const Corner& second)
{
    return {{second.point[0] - first.point[0], second.point[1] - first.point[1]}};
}

Status FillCorners(std::vector<Corner>& corners, const std::uint32_t row, const RasterWarpPlan& plan, const WorkContext& context)
{
    for (std::size_t column = 0; column < corners.size(); column++)
    {
        const auto point = TransformRasterPoint(plan, true, {{static_cast<double>(column), static_cast<double>(row)}}, context);
        corners[column].valid = point.IsSuccess();
        if (point.IsSuccess())
        {
            corners[column].point = *point.GetValue();
        }
        else if (point.GetStatus().GetCode() != StatusCode::OutsideDomain)
        {
            return point.GetStatus();
        }
    }
    return Status::Ok();
}

KernelStatus NativeStatus(const StatusCode code) noexcept
{
    return code == StatusCode::Canceled ? KernelStatus::Canceled : code == StatusCode::DeadlineExceeded ? KernelStatus::DeadlineExceeded
        : code == StatusCode::ResourceExhausted ? KernelStatus::ResourceExhausted
        : code == StatusCode::AccuracyNotAchieved || code == StatusCode::UnprovenGeometry ? KernelStatus::PrecisionNotMet : KernelStatus::NativeFailure;
}

Result<std::shared_ptr<const RasterAreaWeights>> SeparableWeights(const RasterWarpPlan& plan, const std::uint32_t column, const std::uint32_t row,
    BudgetLedger ledger, const WorkContext& context, const RasterAreaLimits& limits)
{
    using Output = Result<std::shared_ptr<const RasterAreaWeights>>;
    const auto unavailable = []()
    {
        return Output::Failure(Status::Error(StatusCode::NotReady, OperationStage::Processing, {}));
    };
    const auto mapping = plan.target.crs->GetDefaultDisplayMapping();
    const auto& target = plan.target.grid.transform;
    if (!plan.operation->HasSeparableDisplayAxes() || !mapping.IsSuccess() || target[2] != 0 || target[4] != 0 || target[1] <= 0 || target[5] >= 0)
    {
        return unavailable();
    }
    const auto& axes = *mapping.GetValue();
    const auto& display = plan.target.displayMapping;
    if (axes.xAxisIndex != display.xAxisIndex || axes.yAxisIndex != display.yAxisIndex || axes.xSign != display.xSign || axes.ySign != display.ySign)
    {
        return unavailable();
    }
    const auto upper = TransformRasterPoint(plan, true, {{static_cast<double>(column), static_cast<double>(row)}}, context);
    const auto lower = TransformRasterPoint(plan, true, {{column + 1.0, row + 1.0}}, context);
    if (!upper.IsSuccess() || !lower.IsSuccess())
    {
        return context.IsStopRequested() ? Output::Failure(context.GetStopStatus()) : unavailable();
    }
    const auto& first = *upper.GetValue();
    const auto& last = *lower.GetValue();
    if (!(first[0] < last[0] && first[1] < last[1]))
    {
        return unavailable();
    }
    const double firstColumn = std::max(0.0, std::floor(first[0]));
    const double firstRow = std::max(0.0, std::floor(first[1]));
    const double lastColumn = std::min(static_cast<double>(plan.request.requestGrid.numColumns), std::ceil(last[0]));
    const double lastRow = std::min(static_cast<double>(plan.request.requestGrid.numRows), std::ceil(last[1]));
    const auto numColumns = static_cast<std::uint64_t>(std::max(0.0, lastColumn - firstColumn));
    const auto numRows = static_cast<std::uint64_t>(std::max(0.0, lastRow - firstRow));
    if (numColumns > limits.numMaxWeights || numRows > limits.numMaxWeights || numColumns * numRows > limits.numMaxWeights)
    {
        return Output::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, {}));
    }
    const auto reserved = ledger.TryReserve(4096 + numColumns * numRows * sizeof(RasterAreaWeight) + (numColumns + numRows + 2) * sizeof(double));
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto result = std::make_shared<RasterAreaWeights>();
    result->lease = *reserved.GetValue();
    result->numRectangles = 1;
    result->weights.reserve(static_cast<std::size_t>(numColumns * numRows));
    std::vector<double> horizontal(static_cast<std::size_t>(numColumns + 1));
    std::vector<double> vertical(static_cast<std::size_t>(numRows + 1));
    for (std::size_t index = 0; index < horizontal.size(); index++)
    {
        const auto boundary = TransformRasterPoint(plan, false, {{firstColumn + index, (first[1] + last[1]) * 0.5}}, context);
        if (!boundary.IsSuccess())
        {
            return context.IsStopRequested() ? Output::Failure(context.GetStopStatus()) : unavailable();
        }
        horizontal[index] = (*boundary.GetValue())[0] - column;
        if (!std::isfinite(horizontal[index]) || (index != 0 && horizontal[index] <= horizontal[index - 1]))
        {
            return unavailable();
        }
    }
    for (std::size_t index = 0; index < vertical.size(); index++)
    {
        const auto boundary = TransformRasterPoint(plan, false, {{(first[0] + last[0]) * 0.5, firstRow + index}}, context);
        if (!boundary.IsSuccess())
        {
            return context.IsStopRequested() ? Output::Failure(context.GetStopStatus()) : unavailable();
        }
        vertical[index] = (*boundary.GetValue())[1] - row;
        if (!std::isfinite(vertical[index]) || (index != 0 && vertical[index] <= vertical[index - 1]))
        {
            return unavailable();
        }
    }
    for (std::size_t sourceRow = 0; sourceRow < numRows; sourceRow++)
    {
        for (std::size_t sourceColumn = 0; sourceColumn < numColumns; sourceColumn++)
        {
            // 原源像元边界由同一PJ正向变到真实目标；可分离时逆像就是矩形，无弦线/面积近似。
            const double width = std::max(0.0, std::min(1.0, horizontal[sourceColumn + 1]) - std::max(0.0, horizontal[sourceColumn]));
            const double height = std::max(0.0, std::min(1.0, vertical[sourceRow + 1]) - std::max(0.0, vertical[sourceRow]));
            if (width > 0 && height > 0)
            {
                result->weights.push_back({static_cast<std::uint32_t>(firstColumn + sourceColumn), static_cast<std::uint32_t>(firstRow + sourceRow), width * height});
            }
        }
    }
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    return Output::Success(result);
}

class AreaState
{
public:
    AreaState(const RasterWarpPlan& plan, const std::vector<std::uint8_t>& mask, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
        : plan(plan), mask(mask), ledger(std::move(ledger)), context(context)
    {
        integration.numMaxRectangles = limits.numPlanUnits;
        integration.numMaxWeights = std::min<std::uint32_t>(limits.numPlanUnits, 65536);
        integration.numMaxDepth = std::min<std::uint32_t>(limits.numTraversalDepth, 20);
        integration.numMaxCellVisits = std::min<std::uint64_t>(static_cast<std::uint64_t>(limits.numPlanUnits) * 16, 1000000);
    }
    KernelAreaProvider Get() noexcept
    {
        return {this, Begin, Source, Add, Finish, Retire, plan.request.requestGrid.numColumns, plan.request.requestGrid.numRows};
    }
    Status failure = Status::Ok();
    std::uint64_t numRectangles = 0;
    std::uint64_t numCoveredPixels = 0;
    std::uint64_t numFullCoveragePixels = 0;

private:
    struct CachedPoint
    {
        std::array<double, 2> input{};
        std::array<double, 2> output{};
        std::uint64_t generation = 0;
    };
    static std::uint64_t Hash(const double value) noexcept
    {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        bits = (bits ^ (bits >> 30)) * 0xbf58476d1ce4e5b9ULL;
        bits = (bits ^ (bits >> 27)) * 0x94d049bb133111ebULL;
        return bits ^ (bits >> 31);
    }
    static Result<std::array<double, 2>> Map(void* argument, const std::array<double, 2>& point)
    {
        auto& self = *static_cast<AreaState*>(argument);
        if (self.context.IsStopRequested())
        {
            return Result<std::array<double, 2>>::Failure(self.context.GetStopStatus());
        }
        const auto index = static_cast<std::size_t>((Hash(point[0]) ^ Hash(point[1] + 0.5)) & (self.pointCache.size() - 1));
        for (std::size_t probe = 0; probe < self.pointCache.size(); probe++)
        {
            auto& cached = self.pointCache[(index + probe) & (self.pointCache.size() - 1)];
            if (cached.generation != self.generation)
            {
                const auto result = TransformRasterPoint(self.plan, true, point, self.context);
                if (result.IsSuccess())
                {
                    cached.input = point;
                    cached.output = *result.GetValue();
                    cached.generation = self.generation;
                }
                return result;
            }
            if (cached.input == point)
            {
                return Result<std::array<double, 2>>::Success(cached.output);
            }
        }
        return TransformRasterPoint(self.plan, true, point, self.context);
    }
    static KernelStatus Begin(void* argument, const std::uint32_t column, const std::uint32_t row, std::uint64_t* numWeights) noexcept
    {
        auto& self = *static_cast<AreaState*>(argument);
        self.generation++;
        self.weights.reset();
        self.sums = {};
        self.corrections = {};
        self.covered = false;
        self.coverage = 0;
        *numWeights = 0;
        if (self.mask[static_cast<std::size_t>(row) * self.plan.target.grid.numColumns + column] == 0)
        {
            return KernelStatus::Ok;
        }
        try
        {
            if (self.integration.numMaxRectangles < 5)
            {
                self.failure = Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, {});
                return KernelStatus::ResourceExhausted;
            }
            auto result = SeparableWeights(self.plan, column, row, self.ledger, self.context, self.integration);
            if (!result.IsSuccess() && result.GetStatus().GetCode() == StatusCode::NotReady)
            {
                result = BuildRasterAreaWeights({&self, Map}, column, row, self.plan.request.requestGrid.numColumns,
                    self.plan.request.requestGrid.numRows, self.ledger, self.context, self.integration);
            }
            if (!result.IsSuccess())
            {
                self.failure = result.GetStatus();
                return NativeStatus(self.failure.GetCode());
            }
            self.weights = *result.GetValue();
            self.numRectangles += self.weights->numRectangles;
            *numWeights = self.weights->weights.size();
            return KernelStatus::Ok;
        }
        catch (const std::bad_alloc&)
        {
            self.failure = Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, {});
            return KernelStatus::ResourceExhausted;
        }
        catch (...)
        {
            self.failure = Status::Error(StatusCode::InternalError, OperationStage::Processing, {});
            return KernelStatus::NativeFailure;
        }
    }
    static KernelStatus Source(void* argument, const std::uint64_t index, std::uint32_t* column, std::uint32_t* row) noexcept
    {
        const auto& self = *static_cast<AreaState*>(argument);
        if (!self.weights || index >= self.weights->weights.size())
        {
            return KernelStatus::InvalidArgument;
        }
        const auto& weight = self.weights->weights[static_cast<std::size_t>(index)];
        *column = weight.sourceColumn;
        *row = weight.sourceRow;
        return KernelStatus::Ok;
    }
    static KernelStatus Add(void* argument, const std::uint64_t index, const float* rgba) noexcept
    {
        auto& self = *static_cast<AreaState*>(argument);
        if (!self.weights || index >= self.weights->weights.size() || !std::isfinite(rgba[3]) || rgba[3] < 0 || rgba[3] > 1)
        {
            return KernelStatus::InvalidArgument;
        }
        const double weight = self.weights->weights[static_cast<std::size_t>(index)].weight;
        for (std::size_t channel = 0; channel < 4; channel++)
        {
            if (!std::isfinite(rgba[channel]))
            {
                return KernelStatus::InvalidArgument;
            }
            const double adjusted = weight * rgba[channel] - self.corrections[channel];
            const double sum = self.sums[channel] + adjusted;
            self.corrections[channel] = (sum - self.sums[channel]) - adjusted;
            self.sums[channel] = sum;
        }
        self.covered = true;
        self.coverage += weight;
        return KernelStatus::Ok;
    }
    static KernelStatus Finish(void* argument, float* rgba, int* covered) noexcept
    {
        auto& self = *static_cast<AreaState*>(argument);
        if (self.weights)
        {
            self.numCoveredPixels += self.coverage > 0 ? 1 : 0;
            self.numFullCoveragePixels += std::abs(self.coverage - 1) <= self.integration.maxWeightChange ? 1 : 0;
        }
        for (std::size_t channel = 0; channel < 4; channel++)
        {
            rgba[channel] = static_cast<float>(self.sums[channel]);
            if (!std::isfinite(rgba[channel]))
            {
                return KernelStatus::PrecisionNotMet;
            }
        }
        *covered = self.covered ? 1 : 0;
        return rgba[3] >= 0 && rgba[3] <= 1 ? KernelStatus::Ok : KernelStatus::PrecisionNotMet;
    }
    static void Retire(void* argument) noexcept
    {
        static_cast<AreaState*>(argument)->weights.reset();
    }
    const RasterWarpPlan& plan;
    const std::vector<std::uint8_t>& mask;
    BudgetLedger ledger;
    const WorkContext& context;
    RasterAreaLimits integration;
    std::shared_ptr<const RasterAreaWeights> weights;
    std::array<double, 4> sums{};
    std::array<double, 4> corrections{};
    bool covered = false;
    double coverage = 0;
    std::array<CachedPoint, 128> pointCache{};
    std::uint64_t generation = 0;
};
Status SummarizeCenters(const RgbaImage& source, const RasterWarpPlan& plan, const std::vector<std::uint8_t>* areaMask, const bool bilinear,
    RasterWarpSummary& summary, const WorkContext& context)
{
    for (std::uint32_t row = 0; row < plan.target.grid.numRows; row++)
    {
        for (std::uint32_t column = 0; column < plan.target.grid.numColumns; column++)
        {
            if (areaMask != nullptr && (*areaMask)[static_cast<std::size_t>(row) * plan.target.grid.numColumns + column] != 0)
            {
                continue;
            }
            const auto point = TransformRasterPoint(plan, true, {{column + 0.5, row + 0.5}}, context);
            if (!point.IsSuccess())
            {
                if (point.GetStatus().GetCode() == StatusCode::OutsideDomain)
                {
                    continue;
                }
                return point.GetStatus();
            }
            const double x = (*point.GetValue())[0];
            const double y = (*point.GetValue())[1];
            const auto validAt = [&](const double columnIndex, const double rowIndex)
            {
                return columnIndex >= 0 && rowIndex >= 0 && columnIndex < source.width && rowIndex < source.height
                    && (source.validity.empty() || source.validity[static_cast<std::size_t>(rowIndex) * source.width + static_cast<std::size_t>(columnIndex)] != 0);
            };
            const bool covered = validAt(std::floor(x), std::floor(y));
            bool full = covered;
            if (bilinear && covered)
            {
                const double firstColumn = std::floor(x - 0.5);
                const double firstRow = std::floor(y - 0.5);
                const double horizontal = x - 0.5 - firstColumn;
                const double vertical = y - 0.5 - firstRow;
                for (int rowOffset = 0; rowOffset < 2; rowOffset++)
                {
                    for (int columnOffset = 0; columnOffset < 2; columnOffset++)
                    {
                        const double weight = (columnOffset ? horizontal : 1 - horizontal) * (rowOffset ? vertical : 1 - vertical);
                        if (weight > 0 && !validAt(firstColumn + columnOffset, firstRow + rowOffset))
                        {
                            full = false;
                        }
                    }
                }
            }
            summary.numCoveredPixels += covered ? 1 : 0;
            summary.numFullCoveragePixels += full ? 1 : 0;
        }
    }
    return Status::Ok();
}

}

ImageResult WarpRasterImage(const RgbaImage& source, const RasterWarpPlan& plan, const SamplingPolicy policy,
    BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, RasterWarpSummary* summaryOut)
{
    if (!context.stop)
    {
        return Failure(StatusCode::InvalidArgument, "A current raster work context is required");
    }
    if (context.IsStopRequested())
    {
        return ImageResult::Failure(context.GetStopStatus());
    }
    if (policy == SamplingPolicy::NearestNeighbor)
    {
        const auto result = WarpRasterImage(source, plan, KernelSampling::Nearest, ledger, context, limits);
        if (result.IsSuccess() && summaryOut != nullptr)
        {
            RasterWarpSummary summary;
            summary.numNearestPixels = static_cast<std::uint64_t>(plan.target.grid.numColumns) * plan.target.grid.numRows;
            const auto status = SummarizeCenters(source, plan, nullptr, false, summary, context);
            if (!status.IsSuccess())
            {
                return ImageResult::Failure(status);
            }
            *summaryOut = summary;
        }
        return result;
    }
    if (policy != SamplingPolicy::Automatic || !plan.operation || !IsPixelGridValid(plan.target.grid) || !IsPixelGridValid(plan.request.requestGrid))
    {
        return Failure(StatusCode::InvalidArgument, "Raster automatic sampling input is invalid");
    }
    const auto columns = plan.target.grid.numColumns;
    const auto rows = plan.target.grid.numRows;
    const auto numPixels = static_cast<std::uint64_t>(columns) * rows;
    if (columns > limits.numImageSidePixels || rows > limits.numImageSidePixels || numPixels > limits.numImagePixels)
    {
        return Failure(StatusCode::ResourceExhausted, "Raster automatic sampling dimensions exceed limits");
    }
    const auto working = ledger.TryReserve(4096 + sizeof(AreaState) + numPixels + (static_cast<std::uint64_t>(columns) + 1) * sizeof(Corner) * 2);
    if (!working.IsSuccess())
    {
        return ImageResult::Failure(working.GetStatus());
    }
    try
    {
        std::vector<std::uint8_t> areaMask(static_cast<std::size_t>(numPixels), 0);
        std::vector<Corner> top(static_cast<std::size_t>(columns) + 1);
        std::vector<Corner> bottom(static_cast<std::size_t>(columns) + 1);
        RasterWarpSummary summary;
        auto status = FillCorners(top, 0, plan, context);
        if (!status.IsSuccess())
        {
            return ImageResult::Failure(status);
        }
        for (std::uint32_t row = 0; row < rows; row++)
        {
            status = FillCorners(bottom, row + 1, plan, context);
            if (!status.IsSuccess())
            {
                return ImageResult::Failure(status);
            }
            for (std::uint32_t column = 0; column < columns; column++)
            {
                bool area = !top[column].valid || !top[column + 1].valid || !bottom[column].valid || !bottom[column + 1].valid;
                if (!area)
                {
                    const auto upper = Difference(top[column], top[column + 1]);
                    const auto lower = Difference(bottom[column], bottom[column + 1]);
                    const auto left = Difference(top[column], bottom[column]);
                    const auto right = Difference(top[column + 1], bottom[column + 1]);
                    const double scale = std::max({LargestScale(upper, left), LargestScale(upper, right), LargestScale(lower, left), LargestScale(lower, right)});
                    area = !std::isfinite(scale) || scale > 1;
                }
                areaMask[static_cast<std::size_t>(row) * columns + column] = area ? 1 : 0;
                summary.numAreaPixels += area ? 1 : 0;
                summary.numBilinearPixels += area ? 0 : 1;
            }
            top.swap(bottom);
        }
        auto result = summary.numBilinearPixels != 0 ? WarpRasterImage(source, plan, KernelSampling::Bilinear, ledger, context, limits)
            : ImageResult::Failure(Status::Error(StatusCode::NotReady, OperationStage::Processing, {}));
        if (summary.numBilinearPixels != 0 && !result.IsSuccess())
        {
            return result;
        }
        if (summary.numAreaPixels != 0)
        {
            AreaState state(plan, areaMask, ledger, context, limits);
            const auto provider = state.Get();
            const auto area = WarpRasterImage(source, plan, KernelSampling::TargetArea, ledger, context, limits, &provider);
            if (!state.failure.IsSuccess())
            {
                return ImageResult::Failure(state.failure);
            }
            if (!area.IsSuccess())
            {
                return area;
            }
            summary.numAreaRectangles = state.numRectangles;
            summary.numCoveredPixels = state.numCoveredPixels;
            summary.numFullCoveragePixels = state.numFullCoveragePixels;
            if (summary.numBilinearPixels == 0)
            {
                result = area;
            }
            else
            {
                auto& output = (*result.GetValue())->pixels;
                const auto& areaPixels = (*area.GetValue())->pixels;
                for (std::size_t pixel = 0; pixel < areaMask.size(); pixel++)
                {
                    if ((pixel & 63) == 0 && context.IsStopRequested())
                    {
                        return ImageResult::Failure(context.GetStopStatus());
                    }
                    if (areaMask[pixel] != 0)
                    {
                        std::copy_n(areaPixels.data() + pixel * 4, 4, output.data() + pixel * 4);
                    }
                }
            }
        }
        if (context.IsStopRequested())
        {
            return ImageResult::Failure(context.GetStopStatus());
        }
        if (summaryOut != nullptr)
        {
            const auto coverageStatus = SummarizeCenters(source, plan, &areaMask, true, summary, context);
            if (!coverageStatus.IsSuccess())
            {
                return ImageResult::Failure(coverageStatus);
            }
            *summaryOut = summary;
        }
        return result;
    }
    catch (const std::bad_alloc&)
    {
        return Failure(StatusCode::ResourceExhausted, "Raster automatic working memory is exhausted");
    }
}
}
}
