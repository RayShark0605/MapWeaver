#include "AffineArea.h"
#include <cmath>
#include <limits>
#include <new>
#include <utility>

namespace mapweaver
{
namespace detail
{
namespace
{
struct ExactPoint
{
    ExactRational x = 0;
    ExactRational y = 0;
};

struct Polygon
{
    // 一个凸四边形裁四个半平面最多八个顶点；多留四项仍只占固定工作栈。
    std::array<ExactPoint, 12> points;
    std::size_t numPoints = 0;
    void Append(const ExactPoint& point)
    {
        if (numPoints == points.size())
        {
            throw ExactArithmeticFailure(ExactFailureCode::BackendFailure);
        }
        points[numPoints] = point;
        numPoints++;
    }
};

ExactRational Absolute(const ExactRational& value)
{
    return ExactCompare(value, ExactRational(0)) < 0 ? ExactSubtract(ExactRational(0), value) : value;
}

Polygon Clip(const Polygon& input, bool horizontal, const ExactRational& boundary, bool keepGreater)
{
    Polygon output;
    for (std::size_t index = 0; index < input.numPoints; index++)
    {
        const auto& first = input.points[index];
        const auto& second = input.points[(index + 1) % input.numPoints];
        const auto firstDistance = ExactSubtract(horizontal ? first.x : first.y, boundary);
        const auto secondDistance = ExactSubtract(horizontal ? second.x : second.y, boundary);
        const int firstSign = ExactCompare(firstDistance, ExactRational(0));
        const int secondSign = ExactCompare(secondDistance, ExactRational(0));
        const bool firstInside = keepGreater ? firstSign >= 0 : firstSign <= 0;
        const bool secondInside = keepGreater ? secondSign >= 0 : secondSign <= 0;
        if (firstInside)
        {
            output.Append(first);
        }
        if (firstInside != secondInside)
        {
            const auto fraction = ExactDivide(firstDistance, ExactSubtract(firstDistance, secondDistance));
            output.Append({ExactAdd(first.x, ExactMultiply(ExactSubtract(second.x, first.x), fraction)), ExactAdd(first.y, ExactMultiply(ExactSubtract(second.y, first.y), fraction))});
        }
    }
    return output;
}

ExactRational IntersectionArea(const Polygon& footprint, std::uint32_t column, std::uint32_t row)
{
    const auto left = ExactFromBinary64(column);
    const auto top = ExactFromBinary64(row);
    const auto right = ExactFromBinary64(static_cast<double>(column) + 1);
    const auto bottom = ExactFromBinary64(static_cast<double>(row) + 1);
    const auto polygon = Clip(Clip(Clip(Clip(footprint, true, left, true), true, right, false), false, top, true), false, bottom, false);
    ExactRational twiceArea = 0;
    for (std::size_t index = 0; index < polygon.numPoints; index++)
    {
        const auto& first = polygon.points[index];
        const auto& second = polygon.points[(index + 1) % polygon.numPoints];
        const auto firstX = ExactSubtract(first.x, left);
        const auto firstY = ExactSubtract(first.y, top);
        const auto secondX = ExactSubtract(second.x, left);
        const auto secondY = ExactSubtract(second.y, top);
        twiceArea = ExactAdd(twiceArea, ExactSubtract(ExactMultiply(firstX, secondY), ExactMultiply(secondX, firstY)));
    }
    return ExactDivide(Absolute(twiceArea), ExactRational(2));
}

std::uint32_t GridBoundary(const ExactRational& value, std::uint32_t maximum, bool ceiling)
{
    if (ExactCompare(value, ExactRational(0)) <= 0)
    {
        return 0;
    }
    if (ExactCompare(value, ExactRational(maximum)) >= 0)
    {
        return maximum;
    }
    auto index = ExactFloorToInt64(value);
    if (ceiling && ExactCompare(value, ExactRational(index)) > 0)
    {
        index++;
    }
    return static_cast<std::uint32_t>(index);
}

StatusCode MapFailure(ExactFailureCode code)
{
    switch (code)
    {
    case ExactFailureCode::InvalidArgument:
        return StatusCode::InvalidArgument;
    case ExactFailureCode::ResourceExhausted:
        return StatusCode::ResourceExhausted;
    case ExactFailureCode::Canceled:
        return StatusCode::Canceled;
    case ExactFailureCode::DeadlineExceeded:
        return StatusCode::DeadlineExceeded;
    case ExactFailureCode::PrecisionNotMet:
        return StatusCode::UnsupportedInput;
    default:
        return StatusCode::InternalError;
    }
}

Result<AreaWeights> Failed(StatusCode code)
{
    return Result<AreaWeights>::Failure(Status::Error(code, OperationStage::Processing, {}));
}
} // namespace

AreaWeights::AreaWeights(AreaWeights&& other) noexcept
    : weights(other.weights), numWeights(other.numWeights), fullSourceArea(std::move(other.fullSourceArea))
{
    other.weights = nullptr;
    other.numWeights = 0;
}

AreaWeights& AreaWeights::operator=(AreaWeights&& other) noexcept
{
    if (this != &other)
    {
        Reset();
        weights = other.weights;
        numWeights = other.numWeights;
        fullSourceArea = std::move(other.fullSourceArea);
        other.weights = nullptr;
        other.numWeights = 0;
    }
    return *this;
}

AreaWeights::~AreaWeights() noexcept
{
    Reset();
}

void AreaWeights::Reset() noexcept
{
    for (std::uint64_t index = 0; index < numWeights; index++)
    {
        weights[index].~AreaWeight();
    }
    FreeExactBytes(weights);
    weights = nullptr;
    numWeights = 0;
}

const AreaWeight* AreaWeights::GetWeights() const noexcept
{
    return weights;
}

std::uint64_t AreaWeights::GetNumWeights() const noexcept
{
    return numWeights;
}

const ExactRational& AreaWeights::GetFullSourceArea() const noexcept
{
    return fullSourceArea;
}

Result<AreaWeights> BuildAffineAreaWeights(const AffinePixelMap& mapping, const PixelRegion& targetPixel, const SourceGridShape& source, BudgetLedger ledger, const WorkContext& context, const AffineAreaLimits& limits, const ExactAllocatorCallbacks& callbacks)
{
    try
    {
        ExactArithmeticDomain domain(std::move(ledger), context, limits.arithmetic);
        ExactArithmeticScope scope(domain, callbacks);
        return BuildAffineAreaWeightsInScope(mapping, targetPixel, source, limits.numMaxSourceCandidates);
    }
    catch (const ExactArithmeticFailure& failure)
    {
        return Failed(MapFailure(failure.GetCode()));
    }
    catch (const std::bad_alloc&)
    {
        return Failed(StatusCode::ResourceExhausted);
    }
    catch (...)
    {
        return Failed(StatusCode::InternalError);
    }
}

Result<AreaWeights> BuildAffineAreaWeightsInScope(const AffinePixelMap& mapping, const PixelRegion& targetPixel, const SourceGridShape& source, std::uint64_t numMaxSourceCandidates)
{
    constexpr auto maxDimension = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max());
    if (source.width == 0 || source.height == 0 || source.width > maxDimension || source.height > maxDimension || !std::isfinite(targetPixel.left) || !std::isfinite(targetPixel.top) || !std::isfinite(targetPixel.right) || !std::isfinite(targetPixel.bottom) || targetPixel.right <= targetPixel.left || targetPixel.bottom <= targetPixel.top || numMaxSourceCandidates == 0 || numMaxSourceCandidates > 65536)
    {
        return Failed(StatusCode::InvalidArgument);
    }
    for (const auto coefficient : mapping.coefficients)
    {
        if (!std::isfinite(coefficient))
        {
            return Failed(StatusCode::InvalidArgument);
        }
    }
    try
    {
        auto& domain = ExactArithmeticScope::GetCurrent().GetDomain();
        domain.CheckStop();
        std::array<ExactRational, 6> coefficients;
        for (std::size_t index = 0; index < coefficients.size(); index++)
        {
            coefficients[index] = ExactFromBinary64(mapping.coefficients[index]);
        }
        const auto determinant = ExactSubtract(ExactMultiply(coefficients[1], coefficients[5]), ExactMultiply(coefficients[2], coefficients[4]));
        if (ExactCompare(determinant, ExactRational(0)) == 0)
        {
            return Failed(StatusCode::UnsupportedInput);
        }
        const auto left = ExactFromBinary64(targetPixel.left);
        const auto top = ExactFromBinary64(targetPixel.top);
        const auto width = ExactSubtract(ExactFromBinary64(targetPixel.right), left);
        const auto height = ExactSubtract(ExactFromBinary64(targetPixel.bottom), top);
        const ExactPoint origin{ExactAdd(coefficients[0], ExactAdd(ExactMultiply(coefficients[1], left), ExactMultiply(coefficients[2], top))), ExactAdd(coefficients[3], ExactAdd(ExactMultiply(coefficients[4], left), ExactMultiply(coefficients[5], top)))};
        const ExactPoint columns{ExactMultiply(coefficients[1], width), ExactMultiply(coefficients[4], width)};
        const ExactPoint rows{ExactMultiply(coefficients[2], height), ExactMultiply(coefficients[5], height)};
        Polygon footprint;
        footprint.Append(origin);
        footprint.Append({ExactAdd(origin.x, columns.x), ExactAdd(origin.y, columns.y)});
        footprint.Append({ExactAdd(ExactAdd(origin.x, columns.x), rows.x), ExactAdd(ExactAdd(origin.y, columns.y), rows.y)});
        footprint.Append({ExactAdd(origin.x, rows.x), ExactAdd(origin.y, rows.y)});
        ExactRational minX = origin.x;
        ExactRational maxX = origin.x;
        ExactRational minY = origin.y;
        ExactRational maxY = origin.y;
        for (std::size_t index = 0; index < footprint.numPoints; index++)
        {
            const auto& point = footprint.points[index];
            if (ExactCompare(point.x, minX) < 0)
            {
                minX = point.x;
            }
            if (ExactCompare(point.x, maxX) > 0)
            {
                maxX = point.x;
            }
            if (ExactCompare(point.y, minY) < 0)
            {
                minY = point.y;
            }
            if (ExactCompare(point.y, maxY) > 0)
            {
                maxY = point.y;
            }
        }
        const auto firstColumn = GridBoundary(minX, source.width, false);
        const auto pastColumn = GridBoundary(maxX, source.width, true);
        const auto firstRow = GridBoundary(minY, source.height, false);
        const auto pastRow = GridBoundary(maxY, source.height, true);
        const auto numCandidates = static_cast<std::uint64_t>(pastColumn - firstColumn) * (pastRow - firstRow);
        if (numCandidates > numMaxSourceCandidates || numCandidates > std::numeric_limits<std::size_t>::max() / sizeof(AreaWeight))
        {
            return Failed(StatusCode::ResourceExhausted);
        }
        AreaWeights output;
        output.fullSourceArea = ExactMultiply(Absolute(determinant), ExactMultiply(width, height));
        if (numCandidates != 0)
        {
            output.weights = static_cast<AreaWeight*>(AllocateExactBytes(static_cast<std::size_t>(numCandidates) * sizeof(AreaWeight), alignof(AreaWeight)));
        }
        for (std::uint32_t row = firstRow; row < pastRow; row++)
        {
            for (std::uint32_t column = firstColumn; column < pastColumn; column++)
            {
                const auto area = IntersectionArea(footprint, column, row);
                if (ExactCompare(area, ExactRational(0)) > 0)
                {
                    new (output.weights + output.numWeights) AreaWeight{column, row, ExactDivide(area, output.fullSourceArea)};
                    output.numWeights++;
                }
            }
        }
        domain.CheckStop();
        return Result<AreaWeights>::Success(std::move(output));
    }
    catch (const ExactArithmeticFailure& failure)
    {
        return Failed(MapFailure(failure.GetCode()));
    }
    catch (const std::bad_alloc&)
    {
        return Failed(StatusCode::ResourceExhausted);
    }
    catch (...)
    {
        return Failed(StatusCode::InternalError);
    }
}
} // namespace detail
} // namespace mapweaver
