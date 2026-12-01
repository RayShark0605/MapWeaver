#include "XyzSource.h"
#include "XyzTemplate.h"
#include "../http/ConnectionAuth.h"
#include "../image/RasterFormat.h"
#include "../runtime/LayerSourceRecord.h"
#include "../crs/CrsResolver.h"
#include "../http/UrlPolicy.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <limits>

namespace mapweaver
{
namespace detail
{
namespace
{
Status XyzError(const StatusCode code)
{
    return Status::Error(code, OperationStage::Validation, "XYZ 需要有效的模板及属于当前运行时的明确瓦片网格");
}
bool EncodedSide(const std::uint32_t logical, const double ratio, const BudgetLimits& limits, std::uint32_t& encoded)
{
    const double scaled = logical * ratio;
    const double rounded = std::round(scaled);
    // 反算候选像素数必须得到调用者原倍率。这样 110/100 与十进制 1.1 一致，却不会把邻近的另一个倍率偷偷取整。
    if (!logical || !std::isfinite(scaled) || rounded < 1.0 || rounded > limits.numImageSidePixels || rounded / logical != ratio)
    {
        return false;
    }
    encoded = static_cast<std::uint32_t>(rounded);
    return true;
}
bool ValidBounds(const std::array<double, 4>& bounds)
{
    return std::all_of(bounds.begin(), bounds.end(), [](const double value)
                       {
                           return std::isfinite(value);
                       }) &&
           bounds[0] < bounds[2] && bounds[1] < bounds[3];
}
Status BuildGrid(const XyzSourceSpec& spec, const CrsDefinition& definition, const BudgetLimits& limits, LayerSourceRecord& record)
{
    const auto& grid = spec.grid;
    std::uint32_t width = 0, height = 0;
    if (!std::isfinite(spec.servicePixelRatio) || spec.servicePixelRatio <= 0 || !EncodedSide(grid.tileWidth, spec.servicePixelRatio, limits, width) || !EncodedSide(grid.tileHeight, spec.servicePixelRatio, limits, height) || static_cast<std::uint64_t>(width) * height > limits.numImagePixels)
    {
        return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "XYZ 服务像素比和逻辑瓦片尺寸不能给出预算内的整数影像宽高");
    }
    std::set<std::uint32_t> identifiers;
    std::set<double> resolutions;
    const auto append = [&](const XyzGridLevel& input, const double left, const double top)
    {
        if (!input.matrixWidth || !input.matrixHeight || !std::isfinite(input.resolution) || input.resolution <= 0 || !identifiers.insert(input.zoom).second || !resolutions.insert(input.resolution).second)
        {
            return false;
        }
        const auto bounds = input.hasLimits ? input.limits : std::array<std::uint32_t, 4>{{0, 0, input.matrixWidth - 1, input.matrixHeight - 1}};
        if (bounds[0] > bounds[2] || bounds[1] > bounds[3] || bounds[2] >= input.matrixWidth || bounds[3] >= input.matrixHeight)
        {
            return false;
        }
        const double step = input.resolution / spec.servicePixelRatio;
        const double spanX = input.resolution * grid.tileWidth, spanY = input.resolution * grid.tileHeight;
        const std::array<double, 4> full{{left, top - input.matrixHeight * spanY, left + input.matrixWidth * spanX, top}};
        const std::array<double, 4> extent{{left + bounds[0] * spanX, top - (static_cast<double>(bounds[3]) + 1) * spanY, left + (static_cast<double>(bounds[2]) + 1) * spanX, top - bounds[1] * spanY}};
        if (!std::isfinite(step) || step <= 0 || !ValidBounds(full) || !ValidBounds(extent))
        {
            return false;
        }
        if (record.levels.empty())
        {
            record.tileBounds = extent;
        }
        else
        {
            record.tileBounds = {{std::min(record.tileBounds[0], extent[0]), std::min(record.tileBounds[1], extent[1]), std::max(record.tileBounds[2], extent[2]), std::max(record.tileBounds[3], extent[3])}};
        }
        record.levels.push_back({std::to_string(input.zoom), left, top, step, width, height, input.matrixWidth, input.matrixHeight, bounds[0], bounds[2], bounds[1], bounds[3], input.resolution, input.zoom, grid.tileWidth, grid.tileHeight});
        return true;
    };
    if (grid.kind == XyzGridKind::WebMercator)
    {
        if (definition.dialect != CrsDialect::Authority || definition.text != "EPSG:3857" || spec.minZoom > spec.maxZoom || spec.maxZoom > 30 || grid.tileWidth != grid.tileHeight || !grid.levels.empty() || grid.origin != std::array<double, 2>{})
        {
            return XyzError(StatusCode::InvalidArgument);
        }
        const double halfWorld = std::acos(-1.0) * 6378137.0;
        for (auto zoom = spec.minZoom; zoom <= spec.maxZoom; zoom++)
        {
            const auto count = std::uint32_t{1} << zoom;
            if (!append({zoom, 2 * halfWorld / (static_cast<double>(grid.tileWidth) * count), count, count}, -halfWorld, halfWorld))
            {
                return XyzError(StatusCode::InvalidArgument);
            }
        }
    }
    else if (grid.kind == XyzGridKind::Regional && !grid.levels.empty() && std::isfinite(grid.origin[0]) && std::isfinite(grid.origin[1]))
    {
        for (const auto& level : grid.levels)
        {
            if (!append(level, grid.origin[0], grid.origin[1]))
            {
                return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "XYZ 层级、分辨率、行列限制或区域网格范围无效");
            }
        }
    }
    else
    {
        return XyzError(StatusCode::InvalidArgument);
    }
    if (grid.hasDisplayBounds)
    {
        if (!ValidBounds(grid.displayBounds) || grid.displayBounds[2] <= record.tileBounds[0] || grid.displayBounds[0] >= record.tileBounds[2] || grid.displayBounds[3] <= record.tileBounds[1] || grid.displayBounds[1] >= record.tileBounds[3])
        {
            return XyzError(StatusCode::InvalidArgument);
        }
        record.tileBounds = grid.displayBounds;
    }
    return Status::Ok();
}
}
Status ValidateXyzConfiguration(const XyzSourceSpec& spec, const CrsDefinition& definition, const BudgetLimits& limits)
{
    if (definition.text.empty() || definition.text.size() > 65536 || spec.urlTemplate.size() > 65536 || spec.grid.levels.size() > std::min<std::size_t>(256, limits.numPlanUnits) || spec.constants.size() > 128 || spec.subdomains.size() > 128 || spec.attribution.size() > 65536 || spec.attributionUrl.size() > 65536 || !IsUriComponentText(spec.attribution) || (!spec.attributionUrl.empty() && (spec.attribution.empty() || !ValidateUrl(spec.attributionUrl, true).IsSuccess())) || (!spec.format.empty() && !IsRenderedImageType(spec.format)))
    {
        return XyzError(StatusCode::InvalidArgument);
    }
    const auto compiled = CompileXyzTemplate(spec);
    if (!compiled.IsSuccess())
    {
        return compiled.GetStatus();
    }
    LayerSourceRecord sample;
    const auto grid = BuildGrid(spec, definition, limits, sample);
    if (!grid.IsSuccess())
    {
        return grid;
    }
    const auto& level = sample.levels.back();
    return ExpandXyzTemplate(spec, **compiled.GetValue(), level, level.maxColumn, level.minRow).GetStatus();
}
Result<std::shared_ptr<const LayerSource>> RuntimeState::CreateLayerSource(const XyzSourceSpec& spec)
{
    using Output = Result<std::shared_ptr<const LayerSource>>;
    if (!ConnectionAuthAccess::BelongsTo(spec.authentication, ownerIdentity) || (spec.authentication && spec.authentication->IsRevoked()))
    {
        return Output::Failure(XyzError(spec.authentication && spec.authentication->IsRevoked() ? StatusCode::CredentialRevoked : StatusCode::InvalidArgument));
    }
    if (ConnectionAuthAccess::HasInlineKey(spec.authentication, spec.urlTemplate))
    {
        return Output::Failure(XyzError(StatusCode::CredentialTargetRejected));
    }
    if (spec.format.size() > 65536 || (!spec.format.empty() && !IsRenderedImageType(spec.format)))
    {
        return Output::Failure(XyzError(StatusCode::UnsupportedInput));
    }
    if (!spec.crs || !CrsResolver::ShareRecord(*spec.crs) || CrsResolver::ShareRecord(*spec.crs)->ownerIdentity != ownerIdentity || !spec.crs->GetDefaultDisplayMapping().IsSuccess() || spec.name.empty() || spec.name.size() > 65536 || spec.urlTemplate.size() > 65536 || spec.attribution.size() > 65536 || spec.attributionUrl.size() > 65536 || spec.grid.levels.size() > std::min<std::size_t>(256, options.budgetLimits.numPlanUnits) || spec.subdomains.size() > 128 || spec.constants.size() > 128)
    {
        return Output::Failure(XyzError(StatusCode::InvalidArgument));
    }
    if ((!spec.attributionUrl.empty() && (spec.attribution.empty() || !ValidateUrl(spec.attributionUrl, true).IsSuccess())) || !IsUriComponentText(spec.attribution))
    {
        return Output::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "XYZ 署名必须是纯文本，链接须为明确的 HTTP(S) 地址"));
    }
    std::uint64_t textBytes = spec.urlTemplate.size() + spec.name.size() + spec.format.size() + spec.attribution.size() + spec.attributionUrl.size();
    for (const auto& pair : spec.constants)
    {
        if (pair.first.size() > 64 || pair.second.size() > 65536)
        {
            return Output::Failure(XyzError(StatusCode::InvalidArgument));
        }
        textBytes += pair.first.size() + pair.second.size();
    }
    for (const auto& domain : spec.subdomains)
    {
        if (domain.size() > 253)
        {
            return Output::Failure(XyzError(StatusCode::InvalidArgument));
        }
        textBytes += domain.size();
    }
    if (textBytes > options.budgetLimits.numMetadataBytes)
    {
        return Output::Failure(XyzError(StatusCode::ResourceExhausted));
    }
    const auto parts = static_cast<std::uint64_t>(std::count(spec.urlTemplate.begin(), spec.urlTemplate.end(), '{'));
    const auto reserved = ledger.TryReserve(8192 + 12 * textBytes + parts * (4 * sizeof(XyzTemplatePart) + 32) + 512 * (31 + spec.grid.levels.size() + spec.subdomains.size() + spec.constants.size()));
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto compiled = CompileXyzTemplate(spec);
    if (!compiled.IsSuccess())
    {
        return Output::Failure(compiled.GetStatus());
    }
    const auto record = std::make_shared<LayerSourceRecord>();
    record->lease = *reserved.GetValue();
    record->ownerIdentity = ownerIdentity;
    record->crs = spec.crs;
    record->authentication = spec.authentication;
    record->xyzTemplate = *compiled.GetValue();
    const auto gridStatus = BuildGrid(spec, spec.crs->GetDefinition(), options.budgetLimits, *record);
    if (!gridStatus.IsSuccess())
    {
        return Output::Failure(gridStatus);
    }
    const auto& last = record->levels.back();
    const auto url = ExpandXyzTemplate(spec, *record->xyzTemplate, last, last.maxColumn, last.minRow);
    if (!url.IsSuccess())
    {
        return Output::Failure(url.GetStatus());
    }
    record->xyz = std::make_shared<const XyzSourceSpec>(spec);
    const std::lock_guard<std::mutex> lock(mutex);
    if (closing || lastInstanceId == std::numeric_limits<std::uint64_t>::max() || lastSourceId == std::numeric_limits<std::uint64_t>::max())
    {
        return Output::Failure(XyzError(closing ? StatusCode::Closed : StatusCode::IdentityExhausted));
    }
    lastInstanceId++;
    lastSourceId++;
    record->instanceId = lastInstanceId;
    record->sourceId = lastSourceId;
    return Output::Success(LayerSourceAccess::Create(record));
}
Result<HttpRequest> BuildXyzRequest(const LayerSource& source, const RasterRequestTile& tile, std::shared_ptr<const HttpTrustStore> trust, BudgetLedger ledger, const BudgetLimits& limits)
{
    const auto& record = LayerSourceAccess::Read(source);
    if (!record.xyz || !record.xyzTemplate || tile.matrixIndex >= record.levels.size())
    {
        return Result<HttpRequest>::Failure(XyzError(StatusCode::InvalidArgument));
    }
    const auto reserved = ledger.TryReserve(4096 + record.xyzTemplate->maxUrlBytes * 10);
    if (!reserved.IsSuccess())
    {
        return Result<HttpRequest>::Failure(reserved.GetStatus());
    }
    const auto url = ExpandXyzTemplate(*record.xyz, *record.xyzTemplate, record.levels[tile.matrixIndex], tile.column, tile.row);
    if (!url.IsSuccess())
    {
        return Result<HttpRequest>::Failure(url.GetStatus());
    }
    HttpRequest request;
    request.constructionLease = *reserved.GetValue();
    request.allowHttp = record.xyz->allowHttp;
    request.url = *url.GetValue();
    request.sourceId = record.sourceId;
    request.authentication = record.authentication;
    request.role = ServiceRequestRole::Tile;
    request.trustStore = std::move(trust);
    request.numBodyBytes = limits.numImageBodyBytes;
    return Result<HttpRequest>::Success(std::move(request));
}
}
}
