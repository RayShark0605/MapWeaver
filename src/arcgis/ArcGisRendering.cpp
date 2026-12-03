#include "ArcGisProvider.h"
#include "../http/SignedImageReference.h"
#include "../http/ConnectionAuth.h"
#include "../crs/CrsResolver.h"
#include "../http/UrlPolicy.h"
#include <algorithm>
#include <limits>
#include <set>

namespace mapweaver
{
ArcGisSourceSnapshot::ArcGisSourceSnapshot(std::shared_ptr<const detail::ArcGisCatalogRecord> input) : record(std::move(input))
{
}
ArcGisResourceKind ArcGisSourceSnapshot::GetKind() const noexcept
{
    return record->kind;
}
const ArcGisConnectionSpec& ArcGisSourceSnapshot::GetConnectionSpec() const noexcept
{
    return record->connection;
}
const std::string& ArcGisSourceSnapshot::GetTitle() const noexcept
{
    return record->title;
}
const std::vector<ArcGisDirectoryEntry>& ArcGisSourceSnapshot::GetEntries() const noexcept
{
    return record->entries;
}
const std::vector<ArcGisMapLayerInfo>& ArcGisSourceSnapshot::GetLayers() const noexcept
{
    return record->layers;
}
const std::vector<std::string>& ArcGisSourceSnapshot::GetExportFormats() const noexcept
{
    return record->formats;
}
const ArcGisTileInfo& ArcGisSourceSnapshot::GetTileInfo() const noexcept
{
    return record->tiles;
}
const ArcGisTimeInfo& ArcGisSourceSnapshot::GetTimeInfo() const noexcept
{
    return record->time;
}
bool ArcGisSourceSnapshot::CanUseExportFormat(const std::string& format) const
{
    const auto lowered = detail::ArcAsciiLower(format);
    return record->canExport && lowered != "mixed" && detail::ArcSupportsFormat(format) && std::any_of(record->formats.begin(), record->formats.end(), [&](const std::string& offered) { return detail::ArcAsciiLower(offered) == lowered; });
}
const std::string& ArcGisSourceSnapshot::GetSpatialReferenceJson() const noexcept
{
    return record->spatialReferenceJson;
}
bool ArcGisSourceSnapshot::CanUseCompressionQuality(const std::string& format) const
{
    return CanUseCompressionQuality(format, ArcGisTiffCompression::ServiceDefault);
}
bool ArcGisSourceSnapshot::CanUseCompressionQuality(const std::string& format, const ArcGisTiffCompression tiffCompression) const
{
    const auto code = detail::ArcAsciiLower(format);
    const bool jpeg = tiffCompression == ArcGisTiffCompression::ServiceDefault && (code == "jpg" || code == "jpeg" || code == "jpgpng");
    return record->kind == ArcGisResourceKind::ImageServer && (jpeg || (code == "tiff" && tiffCompression == ArcGisTiffCompression::Jpeg)) && CanUseExportFormat(format);
}
bool ArcGisSourceSnapshot::CanExport() const noexcept
{
    return record->canExport;
}
bool ArcGisSourceSnapshot::CanIdentify() const noexcept
{
    return record->canIdentify;
}
std::uint64_t ArcGisSourceSnapshot::GetSourceId() const noexcept
{
    return record->sourceId;
}
namespace detail
{
namespace
{
std::string Ids(const std::vector<std::int32_t>& layers)
{
    std::string result;
    for (const auto id : layers)
    {
        if (!result.empty())
        {
            result += ',';
        }
        result += std::to_string(id);
    }
    return result;
}
Result<HttpRequest> Http(const ArcGisCatalogRecord& catalog, const Result<std::string>& address, const bool metadata, const bool safeRetry, const ServiceRequestRole role, std::shared_ptr<const SignedImageReference> signature = {})
{
    if (!address.IsSuccess())
    {
        return Result<HttpRequest>::Failure(address.GetStatus());
    }
    auto ledger = catalog.ledger;
    const auto reserved = ledger.TryReserve(4096 + 4 * address.GetValue()->size());
    if (!reserved.IsSuccess())
    {
        return Result<HttpRequest>::Failure(reserved.GetStatus());
    }
    HttpRequest result;
    result.constructionLease = *reserved.GetValue();
    result.url = *address.GetValue();
    result.trustStore = catalog.trust;
    result.sourceId = catalog.sourceId;
    result.authentication = signature ? nullptr : catalog.connection.authentication;
    result.signedImage = std::move(signature);
    result.sensitiveResponseBody = metadata && role == ServiceRequestRole::Map;
    result.role = role;
    result.allowHttp = true;
    result.allowTransportRetry = safeRetry && !result.signedImage;
    result.numBodyBytes = metadata ? catalog.limits.numMetadataBytes : catalog.limits.numImageBodyBytes;
    return Result<HttpRequest>::Success(std::move(result));
}
}
Result<std::shared_ptr<const LayerSource>> ArcGisProvider::Bind(const ArcGisLayerSelection& selection, const std::shared_ptr<const void>& identity, const std::uint64_t instanceId, BudgetLedger ledger)
{
    using Output = Result<std::shared_ptr<const LayerSource>>;
    if (selection.tiffCompression < ArcGisTiffCompression::ServiceDefault || selection.tiffCompression > ArcGisTiffCompression::Lz77)
    {
        return Output::Failure(ArcGisError(StatusCode::InvalidArgument, "未知的 ArcGIS TIFF 压缩选项"));
    }
    if (selection.compressionQuality < -1 || selection.compressionQuality > 100)
    {
        return Output::Failure(ArcGisError(StatusCode::InvalidArgument, "ImageServer 的压缩质量必须在 0 到 100 之间，或不指定"));
    }
    if (!selection.source || selection.source->record->ownerIdentity != identity || selection.mode < ArcGisRenderMode::Automatic || selection.mode > ArcGisRenderMode::DynamicExport)
    {
        return Output::Failure(ArcGisError(StatusCode::InvalidArgument, "ArcGIS 选择不完整或来源属于其他运行时"));
    }
    const auto& catalog = *selection.source->record;
    if (catalog.connection.authentication && catalog.connection.authentication->IsRevoked())
    {
        return Output::Failure(ArcGisError(StatusCode::CredentialRevoked, "此连接身份已撤销"));
    }
    if (!catalog.crs || selection.format.size() > 65536 || selection.layerIds.size() > catalog.layers.size() || selection.layerIds.size() > catalog.limits.numPlanUnits || (!selection.layerIds.empty() && catalog.kind != ArcGisResourceKind::MapServer))
    {
        return Output::Failure(ArcGisError(StatusCode::InvalidArgument, "目录、无空间参考的服务或无效子层不能作为地图来源"));
    }
    const auto reserved = ledger.TryReserve(8192 + selection.format.size() * 4 + selection.layerIds.size() * 128 + catalog.title.size() * 4 + catalog.levels.size() * 192);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto record = std::make_shared<LayerSourceRecord>();
    record->lease = *reserved.GetValue();
    record->ownerIdentity = identity;
    record->instanceId = instanceId;
    record->sourceId = catalog.sourceId;
    record->arcGisTitle = catalog.title;
    std::set<std::int32_t> ids;
    for (const auto id : selection.layerIds)
    {
        const auto layer = std::find_if(catalog.layers.begin(), catalog.layers.end(), [&](const ArcGisMapLayerInfo& item) { return item.id == id; });
        if (layer == catalog.layers.end() || !ids.insert(id).second)
        {
            return Output::Failure(ArcGisError(StatusCode::InvalidArgument, "选择了未声明或重复的 MapServer 子层"));
        }
        if (selection.layerIds.size() == 1)
        {
            record->arcGisTitle = layer->name;
        }
    }
    const auto bound = std::make_shared<ArcGisLayerSelection>(selection);
    bound->mapDpi = catalog.kind == ArcGisResourceKind::MapServer ? (selection.mapDpi ? selection.mapDpi : catalog.connection.defaultMapDpi) : 0;
    if (bound->mode == ArcGisRenderMode::Automatic)
    {
        bound->mode = catalog.tiles.rendered && ids.empty() ? ArcGisRenderMode::CachedTiles : ArcGisRenderMode::DynamicExport;
    }
    if (bound->hasTimeInstant && (bound->mode == ArcGisRenderMode::CachedTiles || !catalog.time.supportsTime))
    {
        return Output::Failure(ArcGisError(StatusCode::UnsupportedInput, "所选 ArcGIS 路径不支持指定时刻；需要有时间声明的动态出图，缓存瓦片不接受 time"));
    }
    if (bound->mode == ArcGisRenderMode::CachedTiles)
    {
        if (!catalog.tiles.rendered || !ids.empty() || (!bound->format.empty() && ArcAsciiLower(bound->format) != ArcAsciiLower(catalog.tiles.format)))
        {
            return Output::Failure(ArcGisError(StatusCode::UnsupportedInput, "融合缓存不能提供这个子层、编码或可显示的栅格"));
        }
        bound->format = catalog.tiles.format;
        record->crs = catalog.tiles.crs;
        record->tileBounds = catalog.cacheBounds;
        record->levels = catalog.levels;
    }
    else
    {
        auto format = catalog.formats.end();
        if (bound->format.empty())
        {
            for (const auto preferred : {"png32", "png", "png24", "jpgpng", "jpg", "jpeg", "png8", "gif", "bmp", "tiff"})
            {
                format = std::find_if(catalog.formats.begin(), catalog.formats.end(), [&](const std::string& item) { return ArcAsciiLower(item) == preferred; });
                if (format != catalog.formats.end())
                {
                    break;
                }
            }
        }
        else
        {
            format = std::find_if(catalog.formats.begin(), catalog.formats.end(), [&](const std::string& item) { return ArcAsciiLower(item) == ArcAsciiLower(bound->format); });
        }
        if (!catalog.canExport || format == catalog.formats.end() || !ArcSupportsFormat(*format) || ArcAsciiLower(*format) == "mixed")
        {
            return Output::Failure(ArcGisError(StatusCode::UnsupportedInput, "服务没有所选动态图像操作或可解释的编码"));
        }
        bound->format = ArcAsciiLower(*format);
        record->crs = catalog.crs;
        record->tileBounds = catalog.bounds;
    }
    if (bound->tiffCompression != ArcGisTiffCompression::ServiceDefault && (bound->mode != ArcGisRenderMode::DynamicExport || catalog.kind != ArcGisResourceKind::ImageServer || ArcAsciiLower(bound->format) != "tiff"))
    {
        return Output::Failure(ArcGisError(StatusCode::UnsupportedInput, "TIFF 压缩仅能用于支持 TIFF 的动态 ImageServer 导出"));
    }
    if (bound->compressionQuality >= 0 && (bound->mode != ArcGisRenderMode::DynamicExport || !selection.source->CanUseCompressionQuality(bound->format, bound->tiffCompression)))
    {
        return Output::Failure(ArcGisError(StatusCode::UnsupportedInput, "压缩质量要求动态 ImageServer 的 JPEG、JPGPNG 或明确的 TIFF/JPEG 组合"));
    }
    record->arcGis = bound;
    record->authentication = selection.source->GetConnectionSpec().authentication;
    record->arcGisMediaType = ArcMediaType(bound->format);
    return Output::Success(LayerSourceAccess::Create(record));
}
Result<HttpRequest> ArcGisProvider::TileRequest(const LayerSource& source, const RasterRequestTile& tile)
{
    const auto& record = LayerSourceAccess::Read(source);
    if (!record.arcGis || record.arcGis->mode != ArcGisRenderMode::CachedTiles || tile.matrixIndex >= record.levels.size())
    {
        return Result<HttpRequest>::Failure(ArcGisError(StatusCode::InvalidArgument, "ArcGIS 瓦片索引无效"));
    }
    const auto& catalog = *record.arcGis->source->record;
    const auto path = "tile/" + record.levels[tile.matrixIndex].identifier + "/" + std::to_string(tile.row) + "/" + std::to_string(tile.column);
    return Http(catalog, ArcUrl(catalog.serviceUrl, path, {}, true), false, true, ServiceRequestRole::Tile);
}
Result<HttpRequest> ArcGisProvider::ExportRequest(const LayerSource& source, const DirectGridPlan& intent)
{
    const auto& selected = *source.GetArcGisSelection();
    const auto& catalog = *selected.source->record;
    const auto width = intent.requestGrid.numColumns, height = intent.requestGrid.numRows;
    if (!ArcInterval(intent.sourceBounds) || !width || !height || (catalog.maxWidth && width > catalog.maxWidth) || (catalog.maxHeight && height > catalog.maxHeight))
    {
        return Result<HttpRequest>::Failure(ArcGisError(StatusCode::UnsupportedInput, "当前导出尺寸不满足服务声明的单图限制"));
    }
    ArcGisParams params{{"f", "json"}, {"bbox", ArcBoundsText(intent.sourceBounds)}, {"bboxSR", catalog.spatialParameter}, {"imageSR", catalog.spatialParameter}, {"size", std::to_string(width) + "," + std::to_string(height)}, {"format", selected.format}};
    if (selected.hasTimeInstant)
    {
        params.emplace_back("time", std::to_string(selected.timeUtcMilliseconds));
    }
    const bool map = catalog.kind == ArcGisResourceKind::MapServer;
    if (map)
    {
        params.emplace_back("dpi", std::to_string(selected.mapDpi));
        params.emplace_back("transparent", ArcMediaType(selected.format) == "image/jpeg" ? "false" : "true");
        if (!selected.layerIds.empty())
        {
            params.emplace_back("layers", "show:" + Ids(selected.layerIds));
        }
    }
    else
    {
        params.emplace_back("adjustAspectRatio", "true");
        if (selected.tiffCompression != ArcGisTiffCompression::ServiceDefault)
        {
            const auto value = selected.tiffCompression == ArcGisTiffCompression::None ? "None" : selected.tiffCompression == ArcGisTiffCompression::Jpeg ? "JPEG" : "LZ77";
            params.emplace_back("compression", value);
        }
        if (selected.compressionQuality >= 0)
        {
            params.emplace_back("compressionQuality", std::to_string(selected.compressionQuality));
        }
    }
    return Http(catalog, ArcUrl(catalog.serviceUrl, map ? "export" : "exportImage", params, true), true, false, ServiceRequestRole::Map);
}
Result<ArcGisExportAnswer> ArcGisProvider::ReadExport(const LayerSource& source, const HttpResponse& response, const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context, bool& exceedsResponseLimit)
{
    using Output = Result<ArcGisExportAnswer>;
    const auto& catalog = *source.GetArcGisSelection()->source->record;
    servicejson::Tree json;
    const auto read = ArcReadJson(response, json, ledger, context, catalog.limits, &exceedsResponseLimit);
    if (!read.IsSuccess())
    {
        return Output::Failure(read);
    }
    const auto& root = json.nodes.front();
    const auto* extent = json.Object(root, "extent");
    ArcGisBox bounds{};
    std::int64_t width = 0, height = 0;
    const auto field = root.members.find("href");
    if (field == root.members.end() || json.nodes[field->second].kind != servicejson::Kind::String)
    {
        return Output::Failure(ArcGisError(StatusCode::UnexpectedResponse, "ArcGIS 导出缺少当次图像地址"));
    }
    auto& href = json.nodes[field->second].value;
    struct ClearReference
    {
        std::string& value;
        ~ClearReference()
        {
            ClearSecret(value);
        }
    } clearReference{href};
    if (!extent || !ArcReadBox(json, *extent, bounds) || !json.Integer(root, "width", width) || !json.Integer(root, "height", height) || width <= 0 || height <= 0 || href.empty())
    {
        return Output::Failure(ArcGisError(StatusCode::UnexpectedResponse, "ArcGIS 导出缺少当次图像地址、有效实际范围或尺寸"));
    }
    if (width > catalog.limits.numImageSidePixels || height > catalog.limits.numImageSidePixels || static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) > catalog.limits.numImagePixels)
    {
        exceedsResponseLimit = true;
        return Output::Failure(ArcGisError(StatusCode::ResourceExhausted, "ArcGIS 实际图像尺寸超过预算"));
    }
    ArcGisExportAnswer result;
    result.actualCrs = catalog.crs;
    result.spatialParameter = catalog.spatialParameter;
    if (json.Field(*extent, "spatialReference"))
    {
        const auto* reference = json.Object(*extent, "spatialReference");
        if (!reference)
        {
            return Output::Failure(ArcGisError(StatusCode::InvalidCrs, "响应显式空间参考无效"));
        }
        const auto batch = CrsResolver::CreateBatch(resources, ledger, catalog.ownerIdentity, context, catalog.limits);
        if (!batch.IsSuccess())
        {
            return Output::Failure(batch.GetStatus());
        }
        const auto crs = ArcResolveCrs(json, *reference, **batch.GetValue(), result.spatialParameter);
        if (!crs.IsSuccess())
        {
            return Output::Failure(crs.GetStatus());
        }
        result.hasResponseCrs = true;
        result.actualCrs = *crs.GetValue();
    }
    const auto base = ValidateUrl(response.effectiveUrl, true);
    if (!base.IsSuccess())
    {
        return Output::Failure(base.GetStatus());
    }
    const auto& connectionOrigin = catalog.connection.signedImageConnectionOrigin.empty() ? catalog.connection.url : catalog.connection.signedImageConnectionOrigin;
    const auto address = SignedImageReference::Resolve(connectionOrigin, *base.GetValue(), href, catalog.connection.signedImageTargetRoots, ledger);
    if (!address.IsSuccess())
    {
        return Output::Failure(address.GetStatus());
    }
    const auto image = Http(catalog, Result<std::string>::Success(address.GetValue()->routingUrl), false, true, ServiceRequestRole::ImageReference, address.GetValue()->signature);
    if (!image.IsSuccess())
    {
        return Output::Failure(image.GetStatus());
    }
    const auto lease = ledger.TryReserve(4096 + result.spatialParameter.size());
    if (!lease.IsSuccess())
    {
        return Output::Failure(lease.GetStatus());
    }
    const auto plan = std::make_shared<RasterRequestPlan>();
    plan->lease = *lease.GetValue();
    plan->mosaic.sourceBounds = bounds;
    plan->mosaic.requestGrid = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), {{bounds[0], (bounds[2] - bounds[0]) / width, 0, bounds[3], 0, -(bounds[3] - bounds[1]) / height}}};
    if (!IsPixelGridValid(plan->mosaic.requestGrid))
    {
        return Output::Failure(ArcGisError(StatusCode::UnprovenGeometry, "导出范围与尺寸不能形成可解释的像元网格"));
    }
    plan->tiles.push_back({plan->mosaic});
    result.sourcePlan = plan;
    result.image = *image.GetValue();
    return Output::Success(std::move(result));
}
Result<HttpRequest> ArcGisProvider::IdentifyRequest(const LayerSource& source, const std::array<double, 2>& point, const DirectGridPlan& display, const std::string& sr, const std::uint32_t tolerance)
{
    const auto& selected = *source.GetArcGisSelection();
    const auto& catalog = *selected.source->record;
    const auto coordinates = ArcNumber(point[0]) + "," + ArcNumber(point[1]);
    ArcGisParams params{{"f", "json"}, {"geometryType", "esriGeometryPoint"}, {"returnGeometry", "false"}};
    if (selected.hasTimeInstant)
    {
        params.emplace_back("time", std::to_string(selected.timeUtcMilliseconds));
    }
    if (catalog.kind == ArcGisResourceKind::MapServer)
    {
        params.emplace_back("geometry", coordinates);
        params.emplace_back("sr", sr);
        params.emplace_back("mapExtent", ArcBoundsText(display.sourceBounds));
        params.emplace_back("imageDisplay", std::to_string(display.requestGrid.numColumns) + "," + std::to_string(display.requestGrid.numRows) + "," + std::to_string(selected.mapDpi));
        params.emplace_back("tolerance", std::to_string(tolerance));
        params.emplace_back("layers", selected.layerIds.empty() ? "visible" : "all:" + Ids(selected.layerIds));
    }
    else
    {
        const auto spatialJson = !sr.empty() && sr.front() == '{' ? sr : "{\"wkid\":" + sr + "}";
        params.emplace_back("geometry", "{\"x\":" + ArcNumber(point[0]) + ",\"y\":" + ArcNumber(point[1]) + ",\"spatialReference\":" + spatialJson + "}");
        params.emplace_back("pixelSize", "{\"x\":" + ArcNumber(display.requestGrid.transform[1]) + ",\"y\":" + ArcNumber(-display.requestGrid.transform[5]) + ",\"spatialReference\":" + spatialJson + "}");
        params.emplace_back("returnCatalogItems", "true");
    }
    return Http(catalog, ArcUrl(catalog.serviceUrl, "identify", params, true), true, true, ServiceRequestRole::Identify);
}
}
}
