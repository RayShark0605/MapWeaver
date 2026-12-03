#include "TileMatrix.h"
#include "../runtime/RuntimeState.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace mapweaver
{
namespace detail
{
namespace
{
DirectGridPlan MakeGrid(const double left, const double top, const double resolution, const std::uint32_t columns, const std::uint32_t rows)
{
    DirectGridPlan result;
    result.requestGrid = {columns, rows, {{left, resolution, 0.0, top, 0.0, -resolution}}};
    result.sourceBounds = {{left, top - rows * resolution, left + columns * resolution, top}};
    return result;
}
struct IndexRange
{
    std::uint32_t first, count;
};
IndexRange ClipTileAxis(const double origin, const double span, const std::uint32_t minIndex, const std::uint32_t maxIndex, const double viewMinimum, const double viewMaximum)
{
    // 与生成实际瓦片网格相同的正向片界比较。即便视口恰在片界，反除格距再 floor/ceil 也可能多取一片。
    // 允许的索引小于矩阵尺寸，故 maxIndex + 1 可表示。仅比较对数次，不枚举视口外的瓦片。
    const auto pastLast = maxIndex + 1;
    const auto findFirst = [pastLast](std::uint32_t first, const auto& matches)
    {
        auto end = pastLast;
        while (first < end)
        {
            const auto middle = first + (end - first) / 2;
            if (matches(middle))
            {
                end = middle;
            }
            else
            {
                first = middle + 1;
            }
        }
        return first;
    };
    const auto first = findFirst(minIndex, [&](const std::uint32_t index) { return origin + (index + 1) * span > viewMinimum; });
    const auto end = findFirst(first, [&](const std::uint32_t index) { return origin + index * span >= viewMaximum; });
    return {first, end - first};
}
}
Result<std::shared_ptr<const RasterRequestPlan>> PlanMatrixTiles(const std::vector<TileMatrix>& levels, const DirectGridPlan& desired, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, const double displayPixelRatio)
{
    using Output = Result<std::shared_ptr<const RasterRequestPlan>>;
    const auto failed = [](const StatusCode code) { return Output::Failure(Status::Error(code, OperationStage::Processing, "无法按当前视野和预算取得真实瓦片网格")); };
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    const double physicalStep = std::min(std::abs(desired.requestGrid.transform[1]), std::abs(desired.requestGrid.transform[5]));
    if (levels.empty() || !std::isfinite(physicalStep) || physicalStep <= 0 || !std::isfinite(displayPixelRatio) || displayPixelRatio <= 0 || !IsPixelGridValid(desired.requestGrid))
    {
        return failed(StatusCode::InvalidArgument);
    }
    std::size_t selected = 0;
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t index = 0; index < levels.size(); index++)
    {
        const auto& level = levels[index];
        if (!std::isfinite(level.resolution) || level.resolution <= 0 || !std::isfinite(level.left) || !std::isfinite(level.top) || level.tileWidth == 0 || level.tileHeight == 0 || level.minColumn > level.maxColumn || level.maxColumn >= level.matrixWidth || level.minRow > level.maxRow || level.maxRow >= level.matrixHeight)
        {
            return failed(StatusCode::InvalidArgument);
        }
        const double lodResolution = level.logicalResolution != 0 ? level.logicalResolution : level.resolution;
        const double selectedResolution = levels[selected].logicalResolution != 0 ? levels[selected].logicalResolution : levels[selected].resolution;
        // 仅明确声明逻辑分辨率的网格按逻辑视图选级；WMTS/ArcGIS 发布的物理 LOD 保留原选级规则。
        const double desiredStep = level.logicalResolution != 0 ? physicalStep * displayPixelRatio : physicalStep;
        if (!std::isfinite(lodResolution) || lodResolution <= 0 || !std::isfinite(desiredStep) || desiredStep <= 0)
        {
            return failed(StatusCode::InvalidArgument);
        }
        const double distance = std::abs(std::log(lodResolution) - std::log(desiredStep));
        if (distance < nearest || (distance == nearest && lodResolution < selectedResolution))
        {
            selected = index;
            nearest = distance;
        }
    }
    const auto& level = levels[selected];
    const double spanX = level.logicalTileWidth ? level.logicalResolution * level.logicalTileWidth : level.resolution * level.tileWidth;
    const double spanY = level.logicalTileHeight ? level.logicalResolution * level.logicalTileHeight : level.resolution * level.tileHeight;
    const auto& bounds = desired.sourceBounds;
    // 两轴都按索引递增方向比较；半开区间排除恰位于右边、下边的相邻片。
    const auto columnRange = ClipTileAxis(level.left, spanX, level.minColumn, level.maxColumn, bounds[0], bounds[2]);
    const auto rowRange = ClipTileAxis(-level.top, spanY, level.minRow, level.maxRow, -bounds[3], -bounds[1]);
    const bool outside = columnRange.count == 0 || rowRange.count == 0;
    const std::uint64_t columns = outside ? 0 : columnRange.count;
    const std::uint64_t rows = outside ? 0 : rowRange.count;
    const auto width = columns * level.tileWidth;
    const auto height = rows * level.tileHeight;
    const auto numTiles = rows * columns;
    if (numTiles > limits.numPlanUnits || width > limits.numImageSidePixels || height > limits.numImageSidePixels || width * height > limits.numImagePixels)
    {
        return failed(StatusCode::ResourceExhausted);
    }
    const auto reserved = ledger.TryReserve(2048 + numTiles * (sizeof(RasterRequestTile) + 32));
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto result = std::make_shared<RasterRequestPlan>();
    result->lease = *reserved.GetValue();
    if (!outside)
    {
        result->mosaic = MakeGrid(level.left + columnRange.first * spanX, level.top - rowRange.first * spanY, level.resolution, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
        result->tiles.reserve(static_cast<std::size_t>(numTiles));
        for (std::uint32_t row = 0; row < rows; row++)
        {
            if (context.IsStopRequested())
            {
                return Output::Failure(context.GetStopStatus());
            }
            for (std::uint32_t column = 0; column < columns; column++)
            {
                RasterRequestTile tile;
                tile.matrixIndex = static_cast<std::uint32_t>(selected);
                tile.column = columnRange.first + column;
                tile.row = rowRange.first + row;
                tile.columnOffset = column * level.tileWidth;
                tile.rowOffset = row * level.tileHeight;
                tile.grid = MakeGrid(level.left + tile.column * spanX, level.top - tile.row * spanY, level.resolution, level.tileWidth, level.tileHeight);
                result->tiles.push_back(tile);
            }
        }
    }
    return Output::Success(result);
}
}
}
