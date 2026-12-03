#include "WmtsProvider.h"
#include "WmtsResourceTemplate.h"
#include "../http/ConnectionAuth.h"
#include "../crs/CrsResolver.h"
#include "../crs/ProjectionOperation.h"
#include "../wms/CapabilitiesInterpreter.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <locale>
#include <map>
#include <set>
#include <sstream>

namespace mapweaver
{
namespace detail
{
namespace
{
const char wmts[] = "http://www.opengis.net/wmts/1.0";
const char ows[] = "http://www.opengis.net/ows/1.1";
const char xlink[] = "http://www.w3.org/1999/xlink";
using Tree = CapabilitiesXmlDocument;
bool Named(const XmlString& value, const char* name, const char* space)
{
    const auto split = value.find('\x1f');
    return split == XmlString::npos ? value == name : value.compare(0, split, space) == 0 && value.compare(split + 1, XmlString::npos, name) == 0;
}
std::string Trim(const XmlString& input)
{
    const auto first = input.find_first_not_of(" \t\r\n");
    return first == XmlString::npos ? std::string() : std::string(input.data() + first, input.find_last_not_of(" \t\r\n") - first + 1);
}
std::vector<std::size_t> Children(const Tree& tree, const XmlNode& parent, const char* name, const char* space = wmts)
{
    std::vector<std::size_t> children;
    for (const auto index : parent.children)
    {
        if (Named(tree.nodes[index].name, name, space))
        {
            children.push_back(index);
        }
    }
    return children;
}
std::string Text(const Tree& tree, const XmlNode& parent, const char* name, const char* space = wmts)
{
    const auto found = Children(tree, parent, name, space);
    return found.size() == 1 ? Trim(tree.nodes[found.front()].text) : std::string();
}
bool IsHistoricMercatorName(const std::string& crs)
{
    return crs == "urn:ogc:def:crs:EPSG:6.18:3:3857" || crs == "urn:ogc:def:crs:EPSG:6.18.3:3857";
}
bool HasHistoricGoogleMapsCrs(const Tree& tree, const XmlNode& set, const std::string& crs)
{
    // OGC 12-107 指出 WMTS 1.0 表 E.4 把 EPSG 6.18.3 误写成 6.18:3。
    // 只有该确切名称与对应的标准 WKSS 成对时才知道是 3857；不凭矩阵命名或相似尺度猜坐标系。
    if (!IsHistoricMercatorName(crs))
    {
        return false;
    }
    const auto scaleSet = Text(tree, set, "WellKnownScaleSet");
    return scaleSet == "urn:ogc:def:wkss:OGC:1.0:GoogleMapsCompatible" || scaleSet == "http://www.opengis.net/def/wkss/OGC/1.0/GoogleMapsCompatible" || scaleSet == "https://www.opengis.net/def/wkss/OGC/1.0/GoogleMapsCompatible";
}
std::string Attribute(const XmlNode& node, const char* name, const char* space = "")
{
    for (const auto& attribute : node.attributes)
    {
        if (Named(attribute.first, name, space))
        {
            return Trim(attribute.second);
        }
    }
    return {};
}
bool Count(const std::string& text, std::uint32_t& value)
{
    if (text.empty())
    {
        return false;
    }
    std::uint64_t number = 0;
    for (const auto digit : text)
    {
        if (digit < '0' || digit > '9' || (number = number * 10 + (digit - '0')) > std::numeric_limits<std::uint32_t>::max())
        {
            return false;
        }
    }
    value = static_cast<std::uint32_t>(number);
    return true;
}
bool Numbers(const std::string& text, double& first, double* second = nullptr)
{
    std::istringstream stream(text);
    stream.imbue(std::locale::classic());
    if (!(stream >> first) || !std::isfinite(first) || (second && (!(stream >> *second) || !std::isfinite(*second))))
    {
        return false;
    }
    stream >> std::ws;
    return stream.eof();
}
bool AllowsKvp(const Tree& tree, const XmlNode& parent)
{
    for (const auto index : Children(tree, parent, "Constraint", ows))
    {
        const auto& node = tree.nodes[index];
        if (Attribute(node, "name") != "GetEncoding")
        {
            continue;
        }
        if (!Children(tree, node, "AnyValue", ows).empty())
        {
            return true;
        }
        for (const auto allowed : Children(tree, node, "AllowedValues", ows))
        {
            for (const auto entry : Children(tree, tree.nodes[allowed], "Value", ows))
            {
                if (Trim(tree.nodes[entry].text) == "KVP")
                {
                    return true;
                }
            }
        }
        return false;
    }
    return true;
}
void Operations(const Tree& tree, WmtsCatalogRecord& record)
{
    const auto base = ValidateUrl(record.baseUrl, true);
    for (const auto meta : Children(tree, tree.nodes.front(), "OperationsMetadata", ows))
    {
        if (!AllowsKvp(tree, tree.nodes[meta]))
        {
            continue;
        }
        for (const auto index : Children(tree, tree.nodes[meta], "Operation", ows))
        {
            const auto& operation = tree.nodes[index];
            const auto name = Attribute(operation, "name");
            if ((name != "GetTile" && name != "GetFeatureInfo") || !AllowsKvp(tree, operation))
            {
                continue;
            }
            auto& address = name == "GetTile" ? record.tileKvp : record.infoKvp;
            for (const auto dcp : Children(tree, operation, "DCP", ows))
            {
                for (const auto http : Children(tree, tree.nodes[dcp], "HTTP", ows))
                {
                    for (const auto get : Children(tree, tree.nodes[http], "Get", ows))
                    {
                        if (address.empty() && AllowsKvp(tree, tree.nodes[get]))
                        {
                            const auto href = Attribute(tree.nodes[get], "href", xlink);
                            if (!href.empty() && !ConnectionAuthAccess::HasInlineKey(record.connection.authentication, href) && !HasImageCredentialKey(href) && base.IsSuccess() && ResolveRedirect(*base.GetValue(), href).IsSuccess())
                            {
                                address = href;
                            }
                        }
                    }
                }
            }
        }
    }
}
WmtsMatrixSetInfo ReadSet(const Tree& tree, const XmlNode& element)
{
    WmtsMatrixSetInfo result;
    result.identifier = Text(tree, element, "Identifier", ows);
    result.supportedCrs = Text(tree, element, "SupportedCRS", ows);
    std::set<std::string> identifiers;
    for (const auto index : Children(tree, element, "TileMatrix"))
    {
        const auto& matrix = tree.nodes[index];
        WmtsMatrixInfo level;
        level.identifier = Text(tree, matrix, "Identifier", ows);
        if (level.identifier.empty() || !identifiers.insert(level.identifier).second || !Numbers(Text(tree, matrix, "ScaleDenominator"), level.scaleDenominator) || level.scaleDenominator <= 0 || !Numbers(Text(tree, matrix, "TopLeftCorner"), level.topLeftCorner[0], &level.topLeftCorner[1]) || !Count(Text(tree, matrix, "TileWidth"), level.tileWidth) || !Count(Text(tree, matrix, "TileHeight"), level.tileHeight) || !Count(Text(tree, matrix, "MatrixWidth"), level.matrixWidth) || !Count(Text(tree, matrix, "MatrixHeight"), level.matrixHeight) || !level.tileWidth || !level.tileHeight || !level.matrixWidth || !level.matrixHeight)
        {
            result.status = WmtsProblem(StatusCode::InvalidCapabilities, "矩阵的标识、尺度、原点或尺寸无效");
            continue;
        }
        result.matrices.push_back(std::move(level));
    }
    if (result.identifier.empty() || result.supportedCrs.empty() || result.matrices.empty())
    {
        result.status = WmtsProblem(StatusCode::InvalidCapabilities, "矩阵集缺少标识、CRS 或矩阵定义");
    }
    return result;
}
WmtsMatrixLink ReadLink(const Tree& tree, const XmlNode& node)
{
    WmtsMatrixLink link;
    link.matrixSet = Text(tree, node, "TileMatrixSet");
    std::set<std::string> identifiers;
    for (const auto block : Children(tree, node, "TileMatrixSetLimits"))
    {
        link.hasLimits = true;
        for (const auto index : Children(tree, tree.nodes[block], "TileMatrixLimits"))
        {
            const auto& element = tree.nodes[index];
            WmtsMatrixLimit limit;
            limit.matrix = Text(tree, element, "TileMatrix");
            if (limit.matrix.empty() || !identifiers.insert(limit.matrix).second || !Count(Text(tree, element, "MinTileRow"), limit.minRow) || !Count(Text(tree, element, "MaxTileRow"), limit.maxRow) || !Count(Text(tree, element, "MinTileCol"), limit.minColumn) || !Count(Text(tree, element, "MaxTileCol"), limit.maxColumn) || limit.minRow > limit.maxRow || limit.minColumn > limit.maxColumn)
            {
                link.status = WmtsProblem(StatusCode::InvalidCapabilities, "图层的瓦片索引限制无效");
            }
            link.limits.push_back(std::move(limit));
        }
    }
    return link;
}
template <typename Entry>
Status MarkAmbiguousIdentifiers(std::vector<Entry>& entries, std::string Entry::*identifier, const char* diagnostic, const WorkContext& context)
{
    if (entries.size() < 2)
    {
        return Status::Ok();
    }
    // 绑定按标识而不是文档顺序；所有同名项都不可选，不能只标记后来的一项。
    std::map<std::string, Entry*> firstEntries;
    for (auto& entry : entries)
    {
        if (context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        const auto inserted = firstEntries.emplace(entry.*identifier, &entry);
        if (!inserted.second)
        {
            entry.status = WmtsProblem(StatusCode::InvalidCapabilities, diagnostic);
            inserted.first->second->status = entry.status;
        }
    }
    return Status::Ok();
}
void ReadLayer(const Tree& tree, const XmlNode& node, WmtsCatalogRecord& record)
{
    WmtsLayerInfo layer;
    std::vector<WmtsResource> resources;
    std::vector<WmtsDimensionRules> rules;
    layer.identifier = Text(tree, node, "Identifier", ows);
    layer.title = Text(tree, node, "Title", ows);
    for (const auto index : node.children)
    {
        const auto& child = tree.nodes[index];
        if (Named(child.name, "Style", wmts))
        {
            const auto value = Attribute(child, "isDefault");
            layer.styles.push_back({Text(tree, child, "Identifier", ows), Text(tree, child, "Title", ows), value == "true" || value == "1"});
        }
        else if (Named(child.name, "Format", wmts) || Named(child.name, "InfoFormat", wmts))
        {
            auto& formats = Named(child.name, "Format", wmts) ? layer.formats : layer.infoFormats;
            formats.push_back(Trim(child.text));
        }
        else if (Named(child.name, "Dimension", wmts))
        {
            WmtsDimensionInfo dimension;
            dimension.identifier = Text(tree, child, "Identifier", ows);
            dimension.defaultValue = Text(tree, child, "Default");
            dimension.hasDefault = !dimension.defaultValue.empty();
            auto identifier = dimension.identifier;
            std::transform(identifier.begin(), identifier.end(), identifier.begin(), [](const unsigned char character) { return character >= 'A' && character <= 'Z' ? static_cast<char>(character + ('a' - 'A')) : static_cast<char>(character); });
            const auto units = Text(tree, child, "UOM", ows);
            const auto current = Text(tree, child, "Current");
            WmtsDimensionRules rule;
            rule.kind = units == "ISO8601" || (units.empty() && identifier == "time") ? WmtsDomainKind::Time :
                        (identifier == "elevation" && !units.empty() ? WmtsDomainKind::Elevation : WmtsDomainKind::Literal);
            rule.current = current == "true" || current == "1";
            rules.push_back(rule);
            for (const auto value : Children(tree, child, "Value"))
            {
                dimension.values.push_back(Trim(tree.nodes[value].text));
            }
            layer.dimensions.push_back(std::move(dimension));
        }
        else if (Named(child.name, "TileMatrixSetLink", wmts))
        {
            layer.links.push_back(ReadLink(tree, child));
        }
        else if (Named(child.name, "BoundingBox", ows) || Named(child.name, "WGS84BoundingBox", ows))
        {
            WmtsDeclaredBounds extent;
            extent.crsIdentifier = Named(child.name, "WGS84BoundingBox", ows) ? "OGC:CRS84" : Attribute(child, "crs");
            auto& box = extent.bounds;
            if (!extent.crsIdentifier.empty() && Numbers(Text(tree, child, "LowerCorner", ows), box[0], &box[1]) && Numbers(Text(tree, child, "UpperCorner", ows), box[2], &box[3]) && box[0] < box[2] && box[1] < box[3])
            {
                layer.declaredBounds.push_back(std::move(extent));
            }
        }
        else if (Named(child.name, "ResourceURL", wmts))
        {
            const auto type = Attribute(child, "resourceType");
            const auto address = Attribute(child, "template");
            if ((type == "tile" || type == "FeatureInfo") && !ConnectionAuthAccess::HasInlineKey(record.connection.authentication, address) && !HasImageCredentialKey(address))
            {
                resources.push_back({type == "FeatureInfo", Attribute(child, "format"), address});
            }
        }
    }
    if (layer.identifier.empty() || layer.styles.empty() || layer.formats.empty() || layer.links.empty())
    {
        layer.status = WmtsProblem(StatusCode::InvalidCapabilities, "图层缺少可绑定的标识、样式、格式或矩阵集");
    }
    layer.hasTileKvp = !record.tileKvp.empty();
    layer.hasFeatureInfoKvp = !record.infoKvp.empty();
    for (std::size_t index = 0; index < resources.size(); index++)
    {
        WmtsResourceTemplateInfo entry;
        wmts_template::Describe(resources[index], layer, index + 1, entry);
        if (resources[index].eligible) { layer.resourceTemplates.push_back(std::move(entry)); }
    }
    record.layers.push_back(std::move(layer));
    record.dimensionRules.push_back(std::move(rules));
    record.resources.push_back(std::move(resources));
}
}
Result<std::shared_ptr<const WmtsSourceSnapshot>> WmtsProvider::Parse(const WmtsConnectionSpec& connection, const HttpResponse& response, const ResourceLocations& locations, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, std::shared_ptr<const void> identity, std::shared_ptr<const HttpTrustStore> trust, const std::uint64_t sourceId, const CoordinateOperationPolicy policy)
{
    using Output = Result<std::shared_ptr<const WmtsSourceSnapshot>>;
    if (!response.body || !response.body->GetNumBytes())
    {
        return Output::Failure(WmtsProblem(StatusCode::InvalidCapabilities, "WMTS 能力响应为空"));
    }
    const auto record = std::make_shared<WmtsCatalogRecord>(ledger);
    record->connection = connection;
    record->baseUrl = response.effectiveUrl;
    const auto size = response.body->GetNumBytes();
    std::vector<bool> useHistoricMercator;
    const auto read = ReadOgcXml(response.body->GetData(), size, ledger, context, limits, [&](const Tree& tree)
    {
        if (tree.nodes.empty() || !Named(tree.nodes.front().name, "Capabilities", wmts) || Attribute(tree.nodes.front(), "version") != "1.0.0")
        {
            const bool exception = !tree.nodes.empty() && Named(tree.nodes.front().name, "ExceptionReport", ows);
            return WmtsProblem(exception ? StatusCode::ServiceException : StatusCode::InvalidCapabilities, exception ? "WMTS 返回服务异常" : "返回的不是 WMTS 1.0.0 能力文档");
        }
        const auto reserved = ledger.TryReserve(4096 + static_cast<std::uint64_t>(size) * 4 + static_cast<std::uint64_t>(tree.nodes.size()) * 128);
        if (!reserved.IsSuccess())
        {
            return reserved.GetStatus();
        }
        record->lease = *reserved.GetValue();
        Operations(tree, *record);
        const auto contents = Children(tree, tree.nodes.front(), "Contents");
        if (contents.size() != 1)
        {
            return WmtsProblem(StatusCode::InvalidCapabilities, "WMTS 的 Contents 缺失或不唯一");
        }
        for (const auto index : tree.nodes[contents.front()].children)
        {
            if (context.IsStopRequested())
            {
                return context.GetStopStatus();
            }
            const auto& node = tree.nodes[index];
            if (Named(node.name, "TileMatrixSet", wmts))
            {
                record->sets.push_back(ReadSet(tree, node));
                useHistoricMercator.push_back(HasHistoricGoogleMapsCrs(tree, node, record->sets.back().supportedCrs));
            }
            else if (Named(node.name, "Layer", wmts))
            {
                ReadLayer(tree, node, *record);
            }
        }
        const auto uniqueLayers = MarkAmbiguousIdentifiers(record->layers, &WmtsLayerInfo::identifier, "存在多个同名 WMTS 图层，无法确定其资源", context);
        if (!uniqueLayers.IsSuccess())
        {
            return uniqueLayers;
        }
        for (auto& layer : record->layers)
        {
            const auto uniqueLinks = MarkAmbiguousIdentifiers(layer.links, &WmtsMatrixLink::matrixSet, "同一 WMTS 图层对同名矩阵集声明了多个链接，无法确定行列限制", context);
            if (!uniqueLinks.IsSuccess())
            {
                return uniqueLinks;
            }
        }
        return MarkAmbiguousIdentifiers(record->sets, &WmtsMatrixSetInfo::identifier, "存在多个同名 WMTS 矩阵集，无法确定瓦片网格", context);
    });
    if (!read.IsSuccess())
    {
        return Output::Failure(read);
    }
    record->limits = limits;
    record->ownerIdentity = identity;
    record->trust = std::move(trust);
    record->sourceId = sourceId;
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
    for (std::size_t index = 0; index < record->sets.size(); index++)
    {
        auto& set = record->sets[index];
        if (context.IsStopRequested())
        {
            return Output::Failure(context.GetStopStatus());
        }
        if (!set.status.IsSuccess())
        {
            continue;
        }
        const auto& declared = set.supportedCrs;
        const auto crs = CrsResolver::ResolveInBatch({CrsDialect::Authority, useHistoricMercator[index] ? "EPSG:3857" : (declared == "CRS:84" ? "OGC:CRS84" : declared)}, **batch.GetValue());
        if (!crs.IsSuccess())
        {
            set.status = crs.GetStatus();
            const auto code = set.status.GetCode();
            if (context.IsStopRequested() || code == StatusCode::ResourceExhausted || code == StatusCode::InternalError || code == StatusCode::MissingResource || code == StatusCode::ResourceIntegrityMismatch)
            {
                return Output::Failure(set.status);
            }
        }
        else
        {
            set.crs = *crs.GetValue();
        }
    }
    // 同一矩阵集常有许多图层共享 WGS84 包络。每个目标只保留当前所需的转换，不为每层常驻一个 PROJ 工作域。
    std::map<std::string, std::shared_ptr<const CrsSnapshot>> known;
    for (const auto& set : record->sets)
    {
        if (!set.crs)
        {
            continue;
        }
        if (!IsHistoricMercatorName(set.supportedCrs))
        {
            // 历史特例仅解释本矩阵集；其他图层的独立包络不能借用这一 WKSS 声明。
            known[set.supportedCrs] = set.crs;
        }
        std::string lastSource;
        std::shared_ptr<ProjectionOperation> operation;
        const auto mapping = set.crs->GetDefaultDisplayMapping();
        if (!mapping.IsSuccess())
        {
            continue;
        }
        for (auto& layer : record->layers)
        {
            if (context.IsStopRequested())
            {
                return Output::Failure(context.GetStopStatus());
            }
            if (!layer.status.IsSuccess() || layer.declaredBounds.empty())
            {
                continue;
            }
            auto link = std::find_if(layer.links.begin(), layer.links.end(), [&](const WmtsMatrixLink& entry) { return entry.matrixSet == set.identifier; });
            if (link == layer.links.end() || !link->status.IsSuccess())
            {
                continue;
            }
            for (const bool exact : {true, false})
            {
                for (const auto& declared : layer.declaredBounds)
                {
                    if (link->hasLayerBounds || (declared.crsIdentifier == set.supportedCrs) != exact)
                    {
                        continue;
                    }
                    auto bounds = declared.bounds;
                    if (!exact)
                    {
                        const auto found = known.find(declared.crsIdentifier);
                        if (found == known.end())
                        {
                            const auto resolved = CrsResolver::ResolveInBatch({CrsDialect::Authority, declared.crsIdentifier}, **batch.GetValue());
                            if (!resolved.IsSuccess() && (context.IsStopRequested() || resolved.GetStatus().GetCode() == StatusCode::ResourceExhausted))
                            {
                                return Output::Failure(resolved.GetStatus());
                            }
                            known[declared.crsIdentifier] = resolved.IsSuccess() ? *resolved.GetValue() : nullptr;
                        }
                        if (!known[declared.crsIdentifier])
                        {
                            continue;
                        }
                        if (lastSource != declared.crsIdentifier)
                        {
                            operation.reset();
                            lastSource = declared.crsIdentifier;
                            const auto created = ProjectionOperation::Create(*known[declared.crsIdentifier], *set.crs, *resources.GetValue(), ledger, context, policy);
                            if (!created.IsSuccess() && (context.IsStopRequested() || created.GetStatus().GetCode() == StatusCode::ResourceExhausted))
                            {
                                return Output::Failure(created.GetStatus());
                            }
                            operation = created.IsSuccess() ? *created.GetValue() : nullptr;
                        }
                        if (!operation)
                        {
                            continue;
                        }
                        const auto converted = operation->TransformBounds(bounds, context);
                        if (!converted.IsSuccess())
                        {
                            if (context.IsStopRequested() || converted.GetStatus().GetCode() == StatusCode::ResourceExhausted)
                            {
                                return Output::Failure(converted.GetStatus());
                            }
                            continue;
                        }
                        bounds = *converted.GetValue();
                    }
                    const auto& axes = *mapping.GetValue();
                    const std::array<double, 4> display{{axes.xSign > 0 ? bounds[axes.xAxisIndex] : -bounds[axes.xAxisIndex + 2], axes.ySign > 0 ? bounds[axes.yAxisIndex] : -bounds[axes.yAxisIndex + 2], axes.xSign > 0 ? bounds[axes.xAxisIndex + 2] : -bounds[axes.xAxisIndex], axes.ySign > 0 ? bounds[axes.yAxisIndex + 2] : -bounds[axes.yAxisIndex]}};
                    if (display[0] < display[2] && display[1] < display[3])
                    {
                        link->layerBounds = display;
                        link->hasLayerBounds = true;
                    }
                }
            }
        }
    }
    return Output::Success(std::shared_ptr<const WmtsSourceSnapshot>(new WmtsSourceSnapshot(record)));
}
}
}
