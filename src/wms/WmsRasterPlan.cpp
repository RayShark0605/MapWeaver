#include "WmsRasterPlan.h"
#include "WmsSource.h"
#include "../runtime/RuntimeState.h"
#include <algorithm>
#include <cmath>

namespace mapweaver
{
namespace detail
{
namespace
{
using Output = Result<std::shared_ptr<const WmsRasterPlan>>;
Output Failure(const StatusCode code)
{
    return Output::Failure(Status::Error(code, OperationStage::Processing, "The complete WMS source grid cannot satisfy the declared constraints"));
}
DirectGridPlan Grid(const std::array<double, 4>& bounds, const std::uint32_t columns, const std::uint32_t rows)
{
    DirectGridPlan result;
    result.sourceBounds = bounds;
    result.requestGrid.numColumns = columns;
    result.requestGrid.numRows = rows;
    result.requestGrid.transform = {{bounds[0], (bounds[2] - bounds[0]) / columns, 0, bounds[3], 0, -(bounds[3] - bounds[1]) / rows}};
    return result;
}
bool AlignAxis(const double minimum, const double maximum, const double suggestedStep, const std::uint32_t fixedSize,
    double& origin, double& end, std::uint32_t& size, const std::uint32_t sideLimit)
{
    int exponent = 0;
    const double mantissa = std::frexp(suggestedStep, &exponent);
    // 更细或相同的24位二进制格距；端点整数乘积可精确表达，使每片实际BBOX/尺寸重建同一格距。
    const double integer = std::floor(std::ldexp(mantissa, 24));
    const double step = std::ldexp(integer, exponent - 24);
    if (!std::isfinite(step) || step <= 0)
    {
        return false;
    }
    const double first = std::floor(minimum / step);
    double last = std::ceil(maximum / step);
    if (fixedSize != 0)
    {
        last = first + std::ceil((last - first) / fixedSize) * fixedSize;
    }
    const double count = last - first;
    if (!std::isfinite(count) || count < 1 || count > sideLimit || std::max(std::abs(first), std::abs(last)) * integer > 4503599627370496.0)
    {
        return false;
    }
    origin = first * step;
    end = last * step;
    size = static_cast<std::uint32_t>(count);
    return std::isfinite(origin) && std::isfinite(end) && (end - origin) / size == step;
}
}
Output PlanWmsRaster(const LayerSource& source, const DirectGridPlan& desired, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (!source.GetWmsSelection())
    {
        return Failure(StatusCode::UnsupportedInput);
    }
    const auto& selection = *source.GetWmsSelection();
    const auto& record = WmsSourceFactory::Read(*selection.source);
    const auto& layer = record.document->layers[static_cast<std::size_t>(selection.layerId - 1)];
    const auto maxColumns = record.document->maxWidth ? std::min(record.document->maxWidth, limits.numImageSidePixels) : limits.numImageSidePixels;
    const auto maxRows = record.document->maxHeight ? std::min(record.document->maxHeight, limits.numImageSidePixels) : limits.numImageSidePixels;
    if ((layer.fixedWidth && layer.fixedWidth > maxColumns) || (layer.fixedHeight && layer.fixedHeight > maxRows))
    {
        return Failure(StatusCode::UnsupportedInput);
    }
    auto mosaic = desired;
    if (layer.noSubsets)
    {
        const auto box = std::find_if(layer.boundingBoxes.begin(), layer.boundingBoxes.end(), [&](const WmsBoundingBox& candidate)
        {
            return candidate.crsIdentifier == selection.crsIdentifier;
        });
        if (box == layer.boundingBoxes.end())
        {
            return Failure(StatusCode::UnprovenGeometry);
        }
        auto bounds = box->bounds;
        if (record.document->version == WmsVersion::V130)
        {
            const auto mapping = source.GetCrs()->GetDefaultDisplayMapping();
            if (!mapping.IsSuccess())
            {
                return Output::Failure(mapping.GetStatus());
            }
            const auto axes = *mapping.GetValue();
            bounds = {{axes.xSign > 0 ? box->bounds[axes.xAxisIndex] : -box->bounds[axes.xAxisIndex + 2],
                axes.ySign > 0 ? box->bounds[axes.yAxisIndex] : -box->bounds[axes.yAxisIndex + 2],
                axes.xSign > 0 ? box->bounds[axes.xAxisIndex + 2] : -box->bounds[axes.xAxisIndex],
                axes.ySign > 0 ? box->bounds[axes.yAxisIndex + 2] : -box->bounds[axes.yAxisIndex]}};
        }
        const double columns = layer.fixedWidth ? layer.fixedWidth : std::ceil((bounds[2] - bounds[0]) / desired.requestGrid.transform[1]);
        const double rows = layer.fixedHeight ? layer.fixedHeight : std::ceil((bounds[3] - bounds[1]) / -desired.requestGrid.transform[5]);
        if (!std::isfinite(columns) || !std::isfinite(rows) || columns < 1 || rows < 1 || columns > maxColumns || rows > maxRows || columns * rows > limits.numImagePixels)
        {
            return Failure(StatusCode::ResourceExhausted);
        }
        // 固定编码尺寸是服务声明，不伪装成自选的原分辨率；实际网格进入处理记录和采样。
        mosaic = Grid(bounds, static_cast<std::uint32_t>(columns), static_cast<std::uint32_t>(rows));
    }
    const bool tiled = !layer.noSubsets && (layer.fixedWidth || layer.fixedHeight || mosaic.requestGrid.numColumns > maxColumns || mosaic.requestGrid.numRows > maxRows);
    if (tiled)
    {
        auto bounds = mosaic.sourceBounds;
        std::uint32_t columns = 0;
        std::uint32_t rows = 0;
        if (!AlignAxis(bounds[0], bounds[2], mosaic.requestGrid.transform[1], layer.fixedWidth, bounds[0], bounds[2], columns, limits.numImageSidePixels)
            || !AlignAxis(bounds[1], bounds[3], -mosaic.requestGrid.transform[5], layer.fixedHeight, bounds[1], bounds[3], rows, limits.numImageSidePixels)
            || static_cast<std::uint64_t>(columns) * rows > limits.numImagePixels)
        {
            return Failure(StatusCode::ResourceExhausted);
        }
        mosaic = Grid(bounds, columns, rows);
    }
    const auto tileColumns = layer.noSubsets ? mosaic.requestGrid.numColumns : layer.fixedWidth ? layer.fixedWidth : maxColumns;
    const auto tileRows = layer.noSubsets ? mosaic.requestGrid.numRows : layer.fixedHeight ? layer.fixedHeight : maxRows;
    const auto numTiles = ((static_cast<std::uint64_t>(mosaic.requestGrid.numColumns) + tileColumns - 1) / tileColumns)
        * ((static_cast<std::uint64_t>(mosaic.requestGrid.numRows) + tileRows - 1) / tileRows);
    if (numTiles == 0 || numTiles > limits.numPlanUnits || !IsPixelGridValid(mosaic.requestGrid))
    {
        return Failure(StatusCode::ResourceExhausted);
    }
    const auto reserved = ledger.TryReserve(4096 + numTiles * 1024);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto plan = std::make_shared<WmsRasterPlan>();
    plan->lease = *reserved.GetValue();
    plan->mosaic = mosaic;
    plan->tiles.reserve(static_cast<std::size_t>(numTiles));
    for (std::uint32_t row = 0; row < mosaic.requestGrid.numRows; row += tileRows)
    {
        for (std::uint32_t column = 0; column < mosaic.requestGrid.numColumns; column += tileColumns)
        {
            if (context.IsStopRequested())
            {
                return Output::Failure(context.GetStopStatus());
            }
            const auto columns = std::min(tileColumns, mosaic.requestGrid.numColumns - column);
            const auto rows = std::min(tileRows, mosaic.requestGrid.numRows - row);
            const auto& transform = mosaic.requestGrid.transform;
            const std::array<double, 4> bounds{{transform[0] + column * transform[1], transform[3] + (row + rows) * transform[5],
                transform[0] + (column + columns) * transform[1], transform[3] + row * transform[5]}};
            auto tile = numTiles == 1 ? mosaic : Grid(bounds, columns, rows);
            if (tile.requestGrid.transform[1] != transform[1] || tile.requestGrid.transform[5] != transform[5])
            {
                return Failure(StatusCode::UnprovenGeometry);
            }
            const auto request = BuildGetMapRequest(source, tile);
            if (!request.IsSuccess())
            {
                return Output::Failure(request.GetStatus());
            }
            plan->tiles.push_back({std::move(tile), column, row});
        }
    }
    return Output::Success(plan);
}
}
}
