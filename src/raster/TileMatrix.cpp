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
    // 半开区间：右边、下边恰好落在片界时，不访问相邻瓦片。先做浮点裁剪再转整数。
    const double firstX = std::max<double>(level.minColumn, std::floor((bounds[0] - level.left) / spanX));
    const double lastX = std::min<double>(level.maxColumn, std::ceil((bounds[2] - level.left) / spanX) - 1.0);
    const double firstY = std::max<double>(level.minRow, std::floor((level.top - bounds[3]) / spanY));
    const double lastY = std::min<double>(level.maxRow, std::ceil((level.top - bounds[1]) / spanY) - 1.0);
    const bool outside = firstX > lastX || firstY > lastY;
    const auto columns = outside ? 0ULL : static_cast<std::uint64_t>(lastX - firstX + 1);
    const auto rows = outside ? 0ULL : static_cast<std::uint64_t>(lastY - firstY + 1);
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
        result->mosaic = MakeGrid(level.left + firstX * spanX, level.top - firstY * spanY, level.resolution, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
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
                tile.column = static_cast<std::uint32_t>(firstX) + column;
                tile.row = static_cast<std::uint32_t>(firstY) + row;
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
