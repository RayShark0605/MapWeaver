#include "ArcGisProvider.h"
#include "../http/SignedImageReference.h"
#include "../crs/CrsResolver.h"
#include "../crs/ProjectionOperation.h"
#include "../http/UrlPolicy.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace mapweaver
{
namespace detail
{
namespace
{
using servicejson::Kind;
using servicejson::Node;
using servicejson::Tree;
Status Invalid(const char* text)
{
    return ArcGisError(StatusCode::InvalidCapabilities, text);
}
std::vector<std::string> Tokens(const std::string& value)
{
    std::vector<std::string> result;
    for (std::size_t start = 0; start < value.size();)
    {
        const auto end = value.find(',', start);
        const auto part = value.substr(start, end == std::string::npos ? end : end - start);
        const auto first = part.find_first_not_of(" \t\r\n");
        if (first != std::string::npos)
        {
            result.push_back(part.substr(first, part.find_last_not_of(" \t\r\n") - first + 1));
        }
        start = end == std::string::npos ? value.size() : end + 1;
    }
    return result;
}
bool Capability(const std::vector<std::string>& tokens, const std::string& key)
{
    return std::any_of(tokens.begin(), tokens.end(), [&](const std::string& entry) { return ArcAsciiLower(entry) == key; });
}
bool True(const Tree& json, const Node& object, const std::string& name)
{
    const auto* value = json.Field(object, name);
    return value && value->kind == Kind::Boolean && value->value == "true";
}
bool Unsigned(const Tree& json, const Node& object, const std::string& key, std::uint32_t& result)
{
    std::int64_t number;
    if (!json.Integer(object, key, number) || number < 0 || number > UINT32_MAX)
    {
        return false;
    }
    result = static_cast<std::uint32_t>(number);
    return true;
}
ArcGisTimeInfo ReadTimeInfo(const Tree& json, const Node& root)
{
    ArcGisTimeInfo result;
    const auto* info = json.Object(root, "timeInfo");
    if (!info)
    {
        return result;
    }
    result.hasLiveData = True(json, *info, "hasLiveData");
    result.supportsTime = result.hasLiveData || !json.String(*info, "startTimeField").empty() || !json.String(*info, "endTimeField").empty();
    const auto* extent = json.Array(*info, "timeExtent");
    if (extent && extent->children.size() == 2)
    {
        const auto& lower = json.nodes[extent->children[0]];
        const auto& upper = json.nodes[extent->children[1]];
        std::int64_t start = 0, end = 0;
        const bool hasStart = Tree::Integer(lower, start), hasEnd = Tree::Integer(upper, end);
        if (hasStart && hasEnd && start <= end)
        {
            result.supportsTime = true;
            result.hasExtent = true;
            result.startUtcMilliseconds = start;
            result.endUtcMilliseconds = end;
        }
        else if ((hasStart && upper.kind == Kind::Null) || (lower.kind == Kind::Null && hasEnd))
        {
            result.supportsTime = true;
        }
    }
    return result;
}
std::string PathSegment(const std::string& name)
{
    return name.empty() || name == "." || name == ".." || name.find_first_of("/\\?#\r\n") != std::string::npos ? std::string() : ArcEncode(name);
}
ArcGisResourceKind ServiceKind(const std::string& type)
{
    const auto lower = ArcAsciiLower(type);
    return lower == "mapserver" ? ArcGisResourceKind::MapServer : lower == "imageserver" ? ArcGisResourceKind::ImageServer : ArcGisResourceKind::Other;
}
Status Directory(const Tree& json, const Node& root, ArcGisCatalogRecord& record, const WorkContext& context)
{
    const auto* folders = json.Array(root, "folders");
    const auto* services = json.Array(root, "services");
    if (!services || (json.Field(root, "folders") && !folders))
    {
        return Invalid("ArcGIS 目录未提供合法的服务列表");
    }
    const auto add = [&](const std::string& fullName, const std::string& type, const bool folder)
    {
        // Esri 文件夹目录的服务名可为 Folder/Name；只在当前已读目录下追加该资源，不访问其他站点。
        if (fullName.empty() || fullName.size() > 65536)
        {
            return Invalid("ArcGIS 目录项的名称无效");
        }
        const auto slash = fullName.rfind('/');
        const auto name = slash == std::string::npos ? fullName : fullName.substr(slash + 1);
        auto child = PathSegment(name);
        if (child.empty() || (!folder && PathSegment(type).empty()))
        {
            return Invalid("ArcGIS 目录项不能组成有效的资源路径");
        }
        if (slash != std::string::npos)
        {
            std::string prefix;
            std::size_t start = 0;
            while (start <= slash)
            {
                const auto end = fullName.find('/', start);
                const auto segment = PathSegment(fullName.substr(start, end - start));
                if (segment.empty())
                {
                    return Invalid("ArcGIS 目录项的文件夹路径无效");
                }
                prefix += "/" + segment;
                start = end + 1;
            }
            const auto query = record.serviceUrl.find('?');
            auto path = record.serviceUrl.substr(0, query);
            while (!path.empty() && path.back() == '/')
            {
                path.pop_back();
            }
            if (path.size() < prefix.size() || path.compare(path.size() - prefix.size(), prefix.size(), prefix) != 0)
            {
                child = prefix.substr(1) + "/" + child;
            }
        }
        const auto url = ArcUrl(record.serviceUrl, child + (folder ? "" : "/" + PathSegment(type)), {}, true);
        if (!url.IsSuccess())
        {
            return url.GetStatus();
        }
        record.entries.push_back({name, type, folder ? ArcGisResourceKind::Directory : ServiceKind(type), *url.GetValue()});
        return Status::Ok();
    };
    for (const bool folder : {true, false})
    {
        const auto* array = folder ? folders : services;
        if (!array)
        {
            continue;
        }
        for (const auto index : array->children)
        {
            if (context.IsStopRequested())
            {
                return context.GetStopStatus();
            }
            const auto& item = json.nodes[index];
            const auto status = add(folder && item.kind == Kind::String ? item.value : json.String(item, "name"), folder ? std::string() : json.String(item, "type"), folder);
            if (!status.IsSuccess())
            {
                return status;
            }
        }
    }
    record.kind = ArcGisResourceKind::Directory;
    return Status::Ok();
}
Result<ArcGisBox> ConvertExtent(const ArcGisBox& sourceBox, const std::shared_ptr<const CrsSnapshot>& from, const std::shared_ptr<const CrsSnapshot>& to, const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context, const CoordinateOperationPolicy policy)
{
    using Output = Result<ArcGisBox>;
    if (from->GetCanonicalWkt() == to->GetCanonicalWkt())
    {
        return Output::Success(sourceBox);
    }
    const auto fromMapping = from->GetDefaultDisplayMapping(), toMapping = to->GetDefaultDisplayMapping();
    if (!fromMapping.IsSuccess() || !toMapping.IsSuccess())
    {
        return Output::Failure(Invalid("ArcGIS 范围缺少二维坐标轴"));
    }
    const auto& a = *fromMapping.GetValue();
    const auto& b = *toMapping.GetValue();
    ArcGisBox native{};
    native[a.xAxisIndex] = a.xSign > 0 ? sourceBox[0] : -sourceBox[2];
    native[a.xAxisIndex + 2] = a.xSign > 0 ? sourceBox[2] : -sourceBox[0];
    native[a.yAxisIndex] = a.ySign > 0 ? sourceBox[1] : -sourceBox[3];
    native[a.yAxisIndex + 2] = a.ySign > 0 ? sourceBox[3] : -sourceBox[1];
    const auto operation = ProjectionOperation::Create(*from, *to, resources, ledger, context, policy);
    if (!operation.IsSuccess())
    {
        return Output::Failure(operation.GetStatus());
    }
    const auto transformed = (*operation.GetValue())->TransformBounds(native, context);
    if (!transformed.IsSuccess())
    {
        return Output::Failure(transformed.GetStatus());
    }
    const auto& box = *transformed.GetValue();
    const ArcGisBox display{{b.xSign > 0 ? box[b.xAxisIndex] : -box[b.xAxisIndex + 2], b.ySign > 0 ? box[b.yAxisIndex] : -box[b.yAxisIndex + 2], b.xSign > 0 ? box[b.xAxisIndex + 2] : -box[b.xAxisIndex], b.ySign > 0 ? box[b.yAxisIndex + 2] : -box[b.yAxisIndex]}};
    return ArcInterval(display) ? Output::Success(display) : Output::Failure(Invalid("ArcGIS 范围无法解释为连续二维覆盖"));
}
Status CacheGeometryFailure(const Status& status, const WorkContext& context)
{
    // 缓存几何不可用不否定独立的动态出图。资源、取消和内部错误仍属于整个发现任务。
    if (context.IsStopRequested())
    {
        return context.GetStopStatus();
    }
    switch (status.GetCode())
    {
    case StatusCode::InvalidCrs:
    case StatusCode::InvalidCapabilities:
    case StatusCode::UnsupportedInput:
    case StatusCode::MissingCoordinateComponent:
    case StatusCode::UnprovenCrsRelation:
    case StatusCode::NoCoordinateOperation:
    case StatusCode::OutsideDomain:
    case StatusCode::UnprovenGeometry:
        return Status::Ok();
    default:
        return status;
    }
}
Status ReadTiles(const Tree& json, const Node& root, ArcGisCatalogRecord& record, CrsBatch& batch, const std::shared_ptr<const ResourceBundle>& resources, const WorkContext& context, const CoordinateOperationPolicy policy)
{
    const auto* info = json.Object(root, "tileInfo");
    if (!info)
    {
        return Status::Ok();
    }
    auto& tiles = record.tiles;
    tiles.format = json.String(*info, "format");
    const auto category = ArcAsciiLower(json.String(root, "cacheType"));
    const auto cacheFlag = json.Field(root, "singleFusedMapCache");
    if (!ArcSupportsFormat(tiles.format) || (!category.empty() && category != "map") || (cacheFlag && !True(json, root, "singleFusedMapCache")))
    {
        return Status::Ok();
    }
    const auto* const origin = json.Object(*info, "origin");
    const auto* const lods = json.Array(*info, "lods");
    if (!origin || !lods || lods->children.empty() || !Unsigned(json, *info, "rows", tiles.rows) || !Unsigned(json, *info, "cols", tiles.columns) || !tiles.rows || !tiles.columns || !json.Number(*origin, "x", tiles.origin[0]) || !json.Number(*origin, "y", tiles.origin[1]))
    {
        return Status::Ok(); // 缺少可信瓦片格网只使缓存路径不可用，不撤销独立动态操作。
    }
    auto cacheCrs = record.crs;
    if (const auto* reference = json.Field(*info, "spatialReference"))
    {
        if (reference->kind != Kind::Object)
        {
            return Status::Ok(); // 显式但不可解释的缓存空间参考不能由服务 CRS 代替。
        }
        std::string parameter;
        const auto parsed = ArcResolveCrs(json, *reference, batch, parameter);
        if (!parsed.IsSuccess())
        {
            return CacheGeometryFailure(parsed.GetStatus(), context);
        }
        cacheCrs = *parsed.GetValue();
    }
    const auto extent = ConvertExtent(record.bounds, record.crs, cacheCrs, resources, record.ledger, context, policy);
    if (!extent.IsSuccess())
    {
        return CacheGeometryFailure(extent.GetStatus(), context);
    }
    const auto& bounds = *extent.GetValue();
    std::vector<TileMatrix> levels;
    std::set<std::uint32_t> seen;
    for (const auto index : lods->children)
    {
        const auto& item = json.nodes[index];
        ArcGisLod lod;
        if (!Unsigned(json, item, "level", lod.level) || !seen.insert(lod.level).second || !json.Number(item, "resolution", lod.resolution) || lod.resolution <= 0)
        {
            return Status::Ok();
        }
        const auto width = lod.resolution * tiles.columns, height = lod.resolution * tiles.rows;
        const auto left = std::max(0.0, std::floor((bounds[0] - tiles.origin[0]) / width));
        const auto bottom = std::ceil((tiles.origin[1] - bounds[1]) / height);
        const auto right = std::ceil((bounds[2] - tiles.origin[0]) / width);
        const auto top = std::max(0.0, std::floor((tiles.origin[1] - bounds[3]) / height));
        if (!(std::isfinite(width) && std::isfinite(height) && left < right && top < bottom && right <= UINT32_MAX && bottom <= UINT32_MAX))
        {
            return Status::Ok();
        }
        const auto columns = static_cast<std::uint32_t>(right), rows = static_cast<std::uint32_t>(bottom);
        levels.push_back({std::to_string(lod.level), tiles.origin[0], tiles.origin[1], lod.resolution, tiles.columns, tiles.rows, columns, rows, static_cast<std::uint32_t>(left), columns - 1, static_cast<std::uint32_t>(top), rows - 1});
        tiles.lods.push_back(lod);
    }
    tiles.crs = cacheCrs;
    tiles.rendered = true;
    record.levels = std::move(levels);
    record.cacheBounds = bounds;
    return Status::Ok();
}
}
Result<std::shared_ptr<const ArcGisSourceSnapshot>> ArcGisProvider::Parse(const ArcGisConnectionSpec& connection, const HttpResponse& response, const ResourceLocations& locations, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, std::shared_ptr<const void> identity, std::shared_ptr<const HttpTrustStore> trust, const std::uint64_t sourceId, const CoordinateOperationPolicy policy)
{
    using Output = Result<std::shared_ptr<const ArcGisSourceSnapshot>>;
    Tree json;
    const auto read = ArcReadJson(response, json, ledger, context, limits);
    if (!read.IsSuccess())
    {
        return Output::Failure(read);
    }
    const auto url = ArcUrl(response.effectiveUrl, {}, {}, true);
    if (!url.IsSuccess())
    {
        return Output::Failure(url.GetStatus());
    }
    const auto& root = json.nodes.front();
    const auto reserved = ledger.TryReserve(8192 + 4ULL * response.body->GetNumBytes() + 128ULL * json.nodes.size() + GetSignedImageTargetBytes(connection.signedImageTargetRoots) + connection.signedImageConnectionOrigin.size());
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto record = std::make_shared<ArcGisCatalogRecord>(ledger);
    record->lease = *reserved.GetValue();
    record->connection = connection;
    record->ownerIdentity = identity;
    record->limits = limits;
    record->trust = std::move(trust);
    record->sourceId = sourceId;
    record->serviceUrl = *url.GetValue();
    auto path = record->serviceUrl.substr(0, record->serviceUrl.find('?'));
    while (!path.empty() && path.back() == '/')
    {
        path.pop_back();
    }
    const auto position = path.rfind('/');
    record->kind = ServiceKind(path.substr(position + 1));
    if (record->kind == ArcGisResourceKind::Other)
    {
        const auto status = Directory(json, root, *record, context);
        return status.IsSuccess() ? Output::Success(std::shared_ptr<const ArcGisSourceSnapshot>(new ArcGisSourceSnapshot(record))) : Output::Failure(status);
    }
    const bool map = record->kind == ArcGisResourceKind::MapServer;
    record->title = json.String(root, map ? "mapName" : "name");
    if (record->title.empty())
    {
        const auto prefix = path.substr(0, position);
        record->title = prefix.substr(prefix.rfind('/') + 1);
    }
    const auto capabilities = Tokens(json.String(root, "capabilities"));
    record->canExport = Capability(capabilities, map ? "map" : "image");
    record->canIdentify = Capability(capabilities, map ? "query" : "image");
    record->time = ReadTimeInfo(json, root);
    record->formats = Tokens(json.String(root, "supportedImageFormatTypes"));
    if (record->formats.empty() && !map && record->canExport)
    {
        // ImageServer 不一定列出格式。采用 exportImage 文档定义的操作配置（缺省 jpgpng），与服务明列格式区分。
        record->formats = {"jpgpng", "png", "jpg", "gif", "bmp", "tiff"};
    }
    Unsigned(json, root, "maxImageWidth", record->maxWidth);
    Unsigned(json, root, "maxImageHeight", record->maxHeight);
    if (map && json.Array(root, "layers"))
    {
        std::set<std::int32_t> ids;
        for (const auto child : json.Array(root, "layers")->children)
        {
            const auto& entry = json.nodes[child];
            std::int64_t id = -1, parent = -1;
            if (!json.Integer(entry, "id", id) || id < 0 || id > INT32_MAX || !ids.insert(static_cast<std::int32_t>(id)).second || (json.Field(entry, "parentLayerId") && !json.Integer(entry, "parentLayerId", parent)) || parent < -1 || parent > INT32_MAX || id == parent)
            {
                return Output::Failure(Invalid("ArcGIS 图层 ID 或父层关系无效"));
            }
            record->layers.push_back({static_cast<std::int32_t>(id), static_cast<std::int32_t>(parent), json.String(entry, "name"), True(json, entry, "defaultVisibility")});
        }
    }
    const auto* box = json.Object(root, map ? "fullExtent" : "extent");
    if (!box && !map)
    {
        box = json.Object(root, "fullExtent");
    }
    if (!box || !ArcReadBox(json, *box, record->bounds))
    {
        return Output::Failure(Invalid("ArcGIS 服务缺少有限、非退化的影像覆盖范围"));
    }
    const auto* reference = json.Object(root, "spatialReference");
    const auto* extentReference = json.Object(*box, "spatialReference");
    if (!reference && !extentReference)
    {
        return Output::Failure(Invalid("ArcGIS 服务未给出可解释的空间参考"));
    }
    const auto resources = ResourceBundle::Open(locations, ledger, &context);
    if (!resources.IsSuccess())
    {
        return Output::Failure(resources.GetStatus());
    }
    const auto batch = CrsResolver::CreateBatch(*resources.GetValue(), ledger, identity, context, limits);
    if (!batch.IsSuccess())
    {
        return Output::Failure(batch.GetStatus());
    }
    const auto parsed = ArcResolveCrs(json, reference ? *reference : *extentReference, **batch.GetValue(), record->spatialParameter);
    json.AppendJson(reference ? *reference : *extentReference, record->spatialReferenceJson);
    if (!parsed.IsSuccess())
    {
        return Output::Failure(parsed.GetStatus());
    }
    record->crs = *parsed.GetValue();
    if (extentReference && reference)
    {
        std::string sr;
        const auto from = ArcResolveCrs(json, *extentReference, **batch.GetValue(), sr);
        if (!from.IsSuccess())
        {
            return Output::Failure(from.GetStatus());
        }
        const auto extent = ConvertExtent(record->bounds, *from.GetValue(), record->crs, *resources.GetValue(), ledger, context, policy);
        if (!extent.IsSuccess())
        {
            return Output::Failure(extent.GetStatus());
        }
        record->bounds = *extent.GetValue();
    }
    const auto status = ReadTiles(json, root, *record, **batch.GetValue(), *resources.GetValue(), context, policy);
    return status.IsSuccess() ? Output::Success(std::shared_ptr<const ArcGisSourceSnapshot>(new ArcGisSourceSnapshot(record))) : Output::Failure(status);
}
}
}
