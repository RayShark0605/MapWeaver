#include "GetMapRequest.h"
#include "WmsSource.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

namespace mapweaver
{
namespace detail
{
Result<HttpRequest> BuildGetMapRequest(const LayerSource& source, const DirectGridPlan& plan)
{
    const auto failed = [](const StatusCode code)
    {
        return Result<HttpRequest>::Failure(Status::Error(code, OperationStage::Validation, "WMS GetMap grid or parameters are not supported by the selected source"));
    };
    const auto& selection = source.GetSelection();
    if (!selection.source || selection.layerId == 0 || selection.layerId > selection.source->GetLayers().size())
    {
        return failed(StatusCode::InvalidArgument);
    }
    const auto& record = WmsSourceFactory::Read(*selection.source);
    const auto& layer = record.document->layers[static_cast<std::size_t>(selection.layerId - 1)];
    if (!layer.metadataStatus.IsSuccess())
    {
        return Result<HttpRequest>::Failure(layer.metadataStatus);
    }
    if (selection.styleKind == WmsStyleKind::Named)
    {
        const auto style = std::find_if(layer.styles.begin(), layer.styles.end(), [&](const WmsStyle& candidate)
                                        {
                                            return candidate.name == selection.styleName;
                                        });
        if (selection.styleName.empty() || style == layer.styles.end())
        {
            return failed(StatusCode::InvalidArgument);
        }
        if (!style->metadataStatus.IsSuccess())
        {
            return Result<HttpRequest>::Failure(style->metadataStatus);
        }
    }
    std::uint64_t numTextBytes = record.mapUrl.size() + layer.name.size() + selection.styleName.size() + selection.crsIdentifier.size() + 512;
    for (const auto& dimension : layer.dimensions)
    {
        numTextBytes += dimension.name.size() + dimension.defaultValue.size() + 8;
        if (numTextBytes > 65536)
        {
            return failed(StatusCode::ResourceExhausted);
        }
    }
    if (numTextBytes > 65536)
    {
        return failed(StatusCode::ResourceExhausted);
    }
    auto ledger = record.ledger;
    // 先按有界参数文字/记录数预留构造峰值，再复制/编码；不是生成巨型URL后才拒绝。
    const auto reserved = ledger.TryReserve(65536 + numTextBytes * 64 + static_cast<std::uint64_t>(layer.dimensions.size() + 12) * 512);
    if (!reserved.IsSuccess())
    {
        return Result<HttpRequest>::Failure(reserved.GetStatus());
    }
    const auto columns = plan.requestGrid.numColumns;
    const auto rows = plan.requestGrid.numRows;
    if (!ValidatePixelGrid(plan.requestGrid).IsSuccess() || columns > record.limits.numImageSidePixels || rows > record.limits.numImageSidePixels || static_cast<std::uint64_t>(columns) * rows > record.limits.numImagePixels)
    {
        return failed(StatusCode::InvalidArgument);
    }
    if ((layer.fixedWidth && columns != layer.fixedWidth) || (layer.fixedHeight && rows != layer.fixedHeight) || (record.document->maxWidth && columns > record.document->maxWidth) || (record.document->maxHeight && rows > record.document->maxHeight))
    {
        return failed(StatusCode::UnsupportedInput);
    }
    auto bounds = plan.sourceBounds;
    for (const auto coordinate : bounds)
    {
        if (!std::isfinite(coordinate))
        {
            return failed(StatusCode::InvalidArgument);
        }
    }
    if (!(bounds[0] < bounds[2] && bounds[1] < bounds[3]))
    {
        return failed(StatusCode::InvalidArgument);
    }
    const auto& transform = plan.requestGrid.transform;
    const std::array<double, 6> expected{{bounds[0], (bounds[2] - bounds[0]) / columns, 0, bounds[3], 0, -(bounds[3] - bounds[1]) / rows}};
    if (transform != expected)
    {
        return failed(StatusCode::RequiresClientWarp);
    }
    if (record.document->version == WmsVersion::V130)
    {
        const auto mapping = source.GetCrs()->GetDefaultDisplayMapping();
        if (!mapping.IsSuccess())
        {
            return Result<HttpRequest>::Failure(mapping.GetStatus());
        }
        const auto axes = *mapping.GetValue();
        std::array<double, 4> native{};
        native[axes.xAxisIndex] = axes.xSign > 0 ? bounds[0] : -bounds[2];
        native[axes.xAxisIndex + 2] = axes.xSign > 0 ? bounds[2] : -bounds[0];
        native[axes.yAxisIndex] = axes.ySign > 0 ? bounds[1] : -bounds[3];
        native[axes.yAxisIndex + 2] = axes.ySign > 0 ? bounds[3] : -bounds[1];
        bounds = native;
    }
    if (layer.noSubsets)
    {
        const auto box = std::find_if(layer.boundingBoxes.begin(), layer.boundingBoxes.end(), [&](const WmsBoundingBox& value)
                                      {
                                          return value.crsIdentifier == selection.crsIdentifier;
                                      });
        if (box == layer.boundingBoxes.end() || box->bounds != bounds)
        {
            return failed(StatusCode::UnsupportedInput);
        }
    }
    std::ostringstream bbox;
    bbox.imbue(std::locale::classic());
    bbox << std::setprecision(std::numeric_limits<double>::max_digits10);
    for (std::size_t index = 0; index < bounds.size(); index++)
    {
        bbox << (index ? "," : "") << bounds[index];
    }
    const bool modern = record.document->version == WmsVersion::V130;
    const std::string exception = modern ? "XML" : "application/vnd.ogc.se_xml";
    if (!record.document->exceptionFormats.empty() && std::find(record.document->exceptionFormats.begin(), record.document->exceptionFormats.end(), exception) == record.document->exceptionFormats.end())
    {
        return failed(StatusCode::UnsupportedInput);
    }
    std::vector<std::pair<std::string, std::string>> parameters{{"SERVICE", "WMS"}, {"REQUEST", "GetMap"}, {"VERSION", modern ? "1.3.0" : "1.1.1"}, {"LAYERS", layer.name}, {"STYLES", selection.styleName}, {"FORMAT", selection.format}, {modern ? "CRS" : "SRS", selection.crsIdentifier}, {"BBOX", bbox.str()}, {"WIDTH", std::to_string(columns)}, {"HEIGHT", std::to_string(rows)}, {"TRANSPARENT", "TRUE"}, {"EXCEPTIONS", exception}};
    parameters.reserve(12 + layer.dimensions.size());
    for (const auto& dimension : layer.dimensions)
    {
        if (!HasUsableDimensionDefault(dimension))
        {
            return failed(StatusCode::UnsupportedInput);
        }
        const auto name = GetDimensionParameterName(dimension.name);
        parameters.emplace_back(name, dimension.defaultValue);
    }
    const auto url = MergeWmsQuery(record.mapUrl, record.connection.allowHttp, parameters);
    if (!url.IsSuccess())
    {
        return Result<HttpRequest>::Failure(url.GetStatus());
    }
    HttpRequest request;
    request.constructionLease = *reserved.GetValue();
    request.url = *url.GetValue();
    request.allowHttp = record.connection.allowHttp;
    request.sourceId = record.sourceId;
    request.trustStore = record.trust;
    request.numBodyBytes = record.limits.numImageBodyBytes;
    return Result<HttpRequest>::Success(std::move(request));
}
} // namespace detail
} // namespace mapweaver
