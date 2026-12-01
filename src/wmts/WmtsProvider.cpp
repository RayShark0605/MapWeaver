#include "WmtsProvider.h"
#include "WmtsDimension.h"
#include "WmtsResourceTemplate.h"
#include "../http/UrlPolicy.h"
#include "../http/HttpTransport.h"
#include "../image/RasterFormat.h"
#include "../runtime/RuntimeState.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

namespace mapweaver
{
WmtsSourceSnapshot::WmtsSourceSnapshot(std::shared_ptr<const detail::WmtsCatalogRecord> record) : record(std::move(record))
{
}
const std::vector<WmtsLayerInfo>& WmtsSourceSnapshot::GetLayers() const noexcept
{
    return record->layers;
}
const WmtsConnectionSpec& WmtsSourceSnapshot::GetConnectionSpec() const noexcept
{
    return record->connection;
}
const std::vector<WmtsMatrixSetInfo>& WmtsSourceSnapshot::GetMatrixSets() const noexcept
{
    return record->sets;
}
std::uint64_t WmtsSourceSnapshot::GetSourceId() const noexcept
{
    return record->sourceId;
}
namespace detail
{
Status WmtsProblem(const StatusCode code, const char* message)
{
    return Status::Error(code, OperationStage::Processing, message);
}
namespace
{
using Params = std::vector<std::pair<std::string, std::string>>;
std::string Lower(std::string value)
{
    for (auto& character : value)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character + 'a' - 'A');
        }
    }
    return value;
}
std::string Encode(const std::string& raw)
{
    const char* digits = "0123456789ABCDEF";
    std::string result;
    for (const unsigned char character : raw)
    {
        if ((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') || character == '-' || character == '_' || character == '.' || character == '~')
        {
            result.push_back(static_cast<char>(character));
        }
        else
        {
            result.push_back('%');
            result.push_back(digits[character >> 4]);
            result.push_back(digits[character & 15]);
        }
    }
    return result;
}
std::string Decode(const std::string& input)
{
    // 调用前整个 URL 已由 ValidateUrl 检查过百分号编码。
    const auto hex = [](const char digit) { return digit <= '9' ? digit - '0' : (digit | 32) - 'a' + 10; };
    std::string result;
    for (std::size_t index = 0; index < input.size(); index++)
    {
        if (input[index] == '%')
        {
            result.push_back(static_cast<char>(hex(input[index + 1]) * 16 + hex(input[index + 2])));
            index += 2;
        }
        else
        {
            result.push_back(input[index] == '+' ? ' ' : input[index]);
        }
    }
    return result;
}
Result<std::string> Kvp(const std::string& endpoint, const bool allowHttp, const Params& params)
{
    using Output = Result<std::string>;
    const auto url = ValidateUrl(endpoint, allowHttp);
    if (!url.IsSuccess())
    {
        return Output::Failure(url.GetStatus());
    }
    const auto& raw = url.GetValue()->value;
    const auto start = raw.find('?');
    std::string result = raw.substr(0, start);
    bool hasQuery = false;
    const auto append = [&](const std::string& part)
    {
        result += hasQuery ? '&' : '?';
        result += part;
        hasQuery = true;
    };
    std::set<std::string> seen;
    for (std::size_t offset = start == std::string::npos ? raw.size() : start + 1; offset < raw.size();)
    {
        const auto next = raw.find_first_of("&;", offset);
        const auto part = raw.substr(offset, next == std::string::npos ? next : next - offset);
        const auto split = part.find('=');
        const auto key = Lower(Decode(part.substr(0, split)));
        const auto expected = std::find_if(params.begin(), params.end(), [&](const Params::value_type& param) { return Lower(param.first) == key; });
        if (expected != params.end())
        {
            const auto value = split == std::string::npos ? std::string() : Decode(part.substr(split + 1));
            const bool matches = key == "service" || key == "request" ? Lower(value) == Lower(expected->second) : value == expected->second;
            if (!matches || !seen.insert(key).second)
            {
                return Output::Failure(WmtsProblem(StatusCode::InvalidArgument, "WMTS 地址与所选操作参数冲突"));
            }
        }
        else if (!part.empty())
        {
            append(part);
        }
        offset = next == std::string::npos ? raw.size() : next + 1;
    }
    for (const auto& param : params)
    {
        append(Encode(param.first) + "=" + Encode(param.second));
    }
    const auto finalUrl = ValidateUrl(result, allowHttp);
    return finalUrl.IsSuccess() ? Output::Success(finalUrl.GetValue()->value) : Output::Failure(finalUrl.GetStatus());
}
const WmtsResource* FindTemplate(const WmtsCatalogRecord& catalog, const std::size_t layer, const std::uint64_t id, const bool info, const std::string& format)
{
    const auto& candidates = catalog.resources[layer];
    const auto found = std::find_if(candidates.begin(), candidates.end(), [&](const WmtsResource& candidate) { return candidate.id == id && candidate.info == info && candidate.format == format; });
    return found == candidates.end() ? nullptr : &*found;
}

std::vector<std::uint64_t> EligibleTemplates(const WmtsCatalogRecord& catalog, const WmtsLayerSelection& selected, const WmtsResourceKind kind, const std::string& format)
{
    std::vector<std::uint64_t> result;
    if (kind != WmtsResourceKind::Tile && kind != WmtsResourceKind::FeatureInfo) { return result; }
    const bool info = kind == WmtsResourceKind::FeatureInfo;
    const auto layer = std::find_if(catalog.layers.begin(), catalog.layers.end(), [&](const WmtsLayerInfo& item) { return item.identifier == selected.layer; });
    const auto set = std::find_if(catalog.sets.begin(), catalog.sets.end(), [&](const WmtsMatrixSetInfo& item) { return item.identifier == selected.matrixSet; });
    if (layer == catalog.layers.end() || !layer->status.IsSuccess() || set == catalog.sets.end() || !set->status.IsSuccess() || !set->crs ||
        std::none_of(layer->styles.begin(), layer->styles.end(), [&](const WmtsStyleInfo& style) { return style.identifier == selected.style; }) ||
        std::none_of(layer->links.begin(), layer->links.end(), [&](const WmtsMatrixLink& link) { return link.matrixSet == selected.matrixSet && link.status.IsSuccess(); }) ||
        std::find(layer->formats.begin(), layer->formats.end(), selected.format) == layer->formats.end() || (!info && format != selected.format) ||
        (info && std::find(layer->infoFormats.begin(), layer->infoFormats.end(), format) == layer->infoFormats.end())) { return result; }
    const auto index = static_cast<std::size_t>(layer - catalog.layers.begin());
    const auto& rules = catalog.dimensionRules[index];
    if (selected.dimensions.size() > layer->dimensions.size() || rules.size() != layer->dimensions.size()) { return result; }
    std::size_t explicitCount = 0;
    for (std::size_t dimIndex = 0; dimIndex < layer->dimensions.size(); dimIndex++)
    {
        const auto& dimension = layer->dimensions[dimIndex];
        const auto entry = std::find_if(selected.dimensions.begin(), selected.dimensions.end(), [&](const Params::value_type& item) { return item.first == dimension.identifier; });
        if (entry == selected.dimensions.end() && !dimension.hasDefault) { return {}; }
        const auto& value = entry == selected.dimensions.end() ? dimension.defaultValue : entry->second;
        if (wmts_dimension::CheckExplicit(dimension, rules[dimIndex], value) != wmts_dimension::Membership::Match) { return {}; }
        if (entry != selected.dimensions.end()) { explicitCount++; }
    }
    if (explicitCount != selected.dimensions.size()) { return result; }
    for (const auto& item : catalog.resources[index])
    {
        if (item.info == info && item.format == format && wmts_template::Fits(item, *layer, *set, selected)) { result.push_back(item.id); }
    }
    return result;
}

std::uint64_t SelectedInfoId(const WmtsLayerSelection& selected, const std::string& format)
{
    const auto found = std::find_if(selected.featureInfoTemplateIds.begin(), selected.featureInfoTemplateIds.end(), [&](const std::pair<std::string, std::uint64_t>& entry) { return entry.first == format; });
    return found == selected.featureInfoTemplateIds.end() ? 0 : found->second;
}

Result<std::string> Expand(const std::string& input, const Params& params)
{
    using Output = Result<std::string>;
    const auto error = [] { return Output::Failure(WmtsProblem(StatusCode::InvalidCapabilities, "未知或不完整的 WMTS 资源模板")); };
    std::string result;
    for (std::size_t offset = 0; offset < input.size(); offset++)
    {
        if (input[offset] == '}')
        {
            return error();
        }
        if (input[offset] == '{')
        {
            const auto end = input.find('}', offset + 1);
            if (end == std::string::npos)
            {
                return error();
            }
            const auto key = Lower(input.substr(offset + 1, end - offset - 1));
            const auto found = std::find_if(params.begin(), params.end(), [&](const Params::value_type& param) { return Lower(param.first) == key; });
            if (found == params.end())
            {
                return error();
            }
            result += Encode(found->second);
            offset = end;
        }
        else
        {
            result.push_back(input[offset]);
        }
        if (result.size() > 65536)
        {
            return error();
        }
    }
    return Output::Success(std::move(result));
}
}
Result<std::string> WmtsCapabilitiesUrl(const WmtsConnectionSpec& connection)
{
    if (connection.binding == WmtsCapabilitiesBinding::Document)
    {
        const auto url = ValidateUrl(connection.url, connection.allowHttp);
        return url.IsSuccess() ? Result<std::string>::Success(url.GetValue()->value) : Result<std::string>::Failure(url.GetStatus());
    }
    if (connection.binding != WmtsCapabilitiesBinding::Kvp)
    {
        return Result<std::string>::Failure(WmtsProblem(StatusCode::InvalidArgument, "未知的 WMTS 能力读取方式"));
    }
    return Kvp(connection.url, connection.allowHttp, {{"SERVICE", "WMTS"}, {"REQUEST", "GetCapabilities"}, {"VERSION", "1.0.0"}});
}
Result<std::shared_ptr<const LayerSource>> WmtsProvider::Bind(const WmtsLayerSelection& selection, const std::shared_ptr<const void>& identity, const std::uint64_t instanceId, BudgetLedger ledger)
{
    using Output = Result<std::shared_ptr<const LayerSource>>;
    const auto failed = [](const char* reason) { return Output::Failure(WmtsProblem(StatusCode::InvalidArgument, reason)); };
    if (!selection.source || selection.source->record->ownerIdentity != identity || selection.layer.empty() || selection.style.empty() || selection.matrixSet.empty() || (selection.binding != WmtsTileBinding::Automatic && selection.binding != WmtsTileBinding::Kvp && selection.binding != WmtsTileBinding::Rest))
    {
        return failed("WMTS 选择不完整或来源不属于当前运行时");
    }
    const auto& catalog = *selection.source->record;
    if (catalog.connection.authentication && catalog.connection.authentication->IsRevoked())
    {
        return Output::Failure(Status::Error(StatusCode::CredentialRevoked, OperationStage::Admission, "此连接身份已撤销"));
    }
    const auto layer = std::find_if(catalog.layers.begin(), catalog.layers.end(), [&](const WmtsLayerInfo& item) { return item.identifier == selection.layer; });
    const auto set = std::find_if(catalog.sets.begin(), catalog.sets.end(), [&](const WmtsMatrixSetInfo& item) { return item.identifier == selection.matrixSet; });
    if (layer == catalog.layers.end() || set == catalog.sets.end() || !set->crs || !layer->status.IsSuccess() || !set->status.IsSuccess())
    {
        return failed("所选 WMTS 图层或矩阵集不可用");
    }
    const auto link = std::find_if(layer->links.begin(), layer->links.end(), [&](const WmtsMatrixLink& item) { return item.matrixSet == set->identifier; });
    const auto style = std::find_if(layer->styles.begin(), layer->styles.end(), [&](const WmtsStyleInfo& item) { return item.identifier == selection.style; });
    const auto layerIndex = static_cast<std::size_t>(layer - catalog.layers.begin());
    const bool kvp = !catalog.tileKvp.empty() && selection.binding != WmtsTileBinding::Rest && !selection.tileTemplateId;
    const bool rest = selection.binding != WmtsTileBinding::Kvp && !catalog.resources[layerIndex].empty();
    if (link == layer->links.end() || !link->status.IsSuccess() || style == layer->styles.end() || std::find(layer->formats.begin(), layer->formats.end(), selection.format) == layer->formats.end() || (!kvp && !rest) || !IsRenderedImageType(selection.format))
    {
        return Output::Failure(WmtsProblem(StatusCode::UnsupportedInput, "WMTS 的样式、格式、矩阵链接或请求绑定不可用"));
    }
    if (selection.dimensions.size() > layer->dimensions.size() || selection.featureInfoTemplateIds.size() > layer->infoFormats.size() ||
        (selection.binding == WmtsTileBinding::Kvp && (selection.tileTemplateId || !selection.featureInfoTemplateIds.empty())) || set->matrices.size() > catalog.limits.numPlanUnits)
    {
        return failed("WMTS 维度或矩阵数量无效");
    }
    std::uint64_t cost = 8192 + set->matrices.size() * 384 + layer->dimensions.size() * 256 + selection.layer.size() + selection.style.size() + selection.matrixSet.size() + selection.format.size();
    for (const auto& entry : selection.dimensions)
    {
        if (entry.first.size() > 65536 || entry.second.empty() || entry.second.size() > 65536)
        {
            return failed("WMTS 维度的单值无效");
        }
        cost += 4 * (entry.first.size() + entry.second.size());
    }
    for (const auto& dimension : layer->dimensions)
    {
        cost += 4 * (dimension.identifier.size() + dimension.defaultValue.size());
    }
    cost += catalog.resources[layerIndex].size() * sizeof(std::uint64_t);
    for (const auto& format : layer->infoFormats)
    {
        cost += 64 + format.size();
    }
    for (const auto& entry : selection.featureInfoTemplateIds)
    {
        if (entry.first.size() > 65536) { return failed("WMTS 点查格式超出输入上限"); }
        cost += 64 + entry.first.size();
    }
    for (const auto& matrix : set->matrices)
    {
        cost += matrix.identifier.size();
    }
    const auto reserved = ledger.TryReserve(cost);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto record = std::make_shared<LayerSourceRecord>();
    record->lease = *reserved.GetValue();
    record->crs = set->crs;
    record->ownerIdentity = identity;
    record->sourceId = catalog.sourceId;
    record->instanceId = instanceId;
    record->wmtsLayerIndex = layerIndex;
    const auto resolved = std::make_shared<WmtsLayerSelection>(selection);
    resolved->dimensions.clear();
    std::set<std::string> names{"service", "version", "request", "layer", "style", "format", "tilematrixset", "tilematrix", "tilerow", "tilecol", "infoformat", "i", "j"};
    std::size_t explicitCount = 0;
    if (layerIndex >= catalog.dimensionRules.size() || catalog.dimensionRules[layerIndex].size() != layer->dimensions.size())
    {
        return Output::Failure(WmtsProblem(StatusCode::InvalidCapabilities, "WMTS 维度声明与已解析域不一致"));
    }
    for (std::size_t dimensionIndex = 0; dimensionIndex < layer->dimensions.size(); dimensionIndex++)
    {
        const auto& dimension = layer->dimensions[dimensionIndex];
        const auto entry = std::find_if(selection.dimensions.begin(), selection.dimensions.end(), [&](const Params::value_type& item) { return item.first == dimension.identifier; });
        const bool supplied = entry != selection.dimensions.end();
        if (dimension.identifier.empty() || !names.insert(Lower(dimension.identifier)).second || (!supplied && !dimension.hasDefault))
        {
            return failed("WMTS 维度标识冲突或缺少必须显式给出的单值");
        }
        const auto& value = supplied ? entry->second : dimension.defaultValue;
        const auto& rules = catalog.dimensionRules[layerIndex][dimensionIndex];
        const auto membership = wmts_dimension::CheckExplicit(dimension, rules, value);
        if (membership == wmts_dimension::Membership::Unknown)
        {
            return Output::Failure(WmtsProblem(StatusCode::UnsupportedInput, "WMTS 尚不能从该维度域确认所选单值，未发送地图请求"));
        }
        if (membership != wmts_dimension::Membership::Match)
        {
            return failed("WMTS 单值不属于此图层声明的维度或是整段区间");
        }
        explicitCount += supplied ? 1 : 0;
        resolved->dimensions.emplace_back(dimension.identifier, value);
    }
    if (explicitCount != selection.dimensions.size())
    {
        return failed("WMTS 维度重复或未声明");
    }
    if (!kvp)
    {
        const auto candidates = EligibleTemplates(catalog, *resolved, WmtsResourceKind::Tile, selection.format);
        if (selection.tileTemplateId)
        {
            if (std::find(candidates.begin(), candidates.end(), selection.tileTemplateId) == candidates.end()) { return failed("所选 WMTS 瓦片模板不属于或不能表达此图层的选择"); }
        }
        else if (candidates.size() == 1) { resolved->tileTemplateId = candidates.front(); }
        else if (candidates.empty()) { return Output::Failure(WmtsProblem(StatusCode::UnsupportedInput, "没有可表达此 WMTS 选择的瓦片模板或 KVP 地址")); }
        else { return failed("WMTS 瓦片资源有多个可用模板，请明确选择其一"); }
    }
    std::set<std::string> namedFormats;
    for (const auto& entry : selection.featureInfoTemplateIds)
    {
        if (!entry.second || !namedFormats.insert(entry.first).second) { return failed("WMTS 点查模板标识无效或格式重复"); }
        const auto candidates = EligibleTemplates(catalog, *resolved, WmtsResourceKind::FeatureInfo, entry.first);
        if (std::find(candidates.begin(), candidates.end(), entry.second) == candidates.end()) { return failed("所选 WMTS 点查模板不属于此来源、图层、格式或不能表达当前选择"); }
    }
    for (const auto& format : layer->infoFormats)
    {
        if (selection.binding == WmtsTileBinding::Kvp || namedFormats.count(format) || (selection.binding == WmtsTileBinding::Automatic && !catalog.infoKvp.empty())) { continue; }
        const auto candidates = EligibleTemplates(catalog, *resolved, WmtsResourceKind::FeatureInfo, format);
        if (candidates.size() == 1)
        {
            resolved->featureInfoTemplateIds.emplace_back(format, candidates.front());
            namedFormats.insert(format);
        }
    }
    record->wmts = resolved;
    record->authentication = selection.source->GetConnectionSpec().authentication;
    const auto mapping = set->crs->GetDefaultDisplayMapping();
    if (!mapping.IsSuccess() || set->crs->GetAxes().size() < 2)
    {
        return failed("WMTS 矩阵 CRS 没有可解释的二维轴");
    }
    const auto& axes = *mapping.GetValue();
    const double factor = set->crs->GetAxes()[axes.xAxisIndex].unitToSi;
    const double metresPerUnit = factor * (set->crs->GetKind() == CrsKind::Geographic ? 6378137.0 : 1.0);
    if (!(metresPerUnit > 0) || !std::isfinite(metresPerUnit) || factor != set->crs->GetAxes()[axes.yAxisIndex].unitToSi)
    {
        return failed("矩阵轴单位不能换算为地面尺度");
    }
    for (const auto& matrix : set->matrices)
    {
        const auto allowed = std::find_if(link->limits.begin(), link->limits.end(), [&](const WmtsMatrixLimit& item) { return item.matrix == matrix.identifier; });
        if (link->hasLimits && allowed == link->limits.end())
        {
            continue;
        }
        TileMatrix grid{matrix.identifier, matrix.topLeftCorner[axes.xAxisIndex] * axes.xSign, matrix.topLeftCorner[axes.yAxisIndex] * axes.ySign, matrix.scaleDenominator * 0.00028 / metresPerUnit, matrix.tileWidth, matrix.tileHeight, matrix.matrixWidth, matrix.matrixHeight, 0, matrix.matrixWidth - 1, 0, matrix.matrixHeight - 1};
        if (allowed != link->limits.end())
        {
            if (allowed->maxRow >= grid.matrixHeight || allowed->maxColumn >= grid.matrixWidth)
            {
                return failed("WMTS 链接的行列上限超出实际矩阵");
            }
            grid.minColumn = allowed->minColumn;
            grid.maxColumn = allowed->maxColumn;
            grid.minRow = allowed->minRow;
            grid.maxRow = allowed->maxRow;
        }
        const double width = grid.tileWidth * grid.resolution;
        const double height = grid.tileHeight * grid.resolution;
        const std::array<double, 4> bounds{{grid.left + grid.minColumn * width, grid.top - (1.0 + grid.maxRow) * height, grid.left + (1.0 + grid.maxColumn) * width, grid.top - grid.minRow * height}};
        if (!std::all_of(bounds.begin(), bounds.end(), [](double value) { return std::isfinite(value); }) || !(bounds[0] < bounds[2] && bounds[1] < bounds[3]))
        {
            return failed("WMTS 矩阵的地理范围不可表示");
        }
        if (record->levels.empty())
        {
            record->tileBounds = bounds;
        }
        else
        {
            auto& extent = record->tileBounds;
            extent = {{std::min(extent[0], bounds[0]), std::min(extent[1], bounds[1]), std::max(extent[2], bounds[2]), std::max(extent[3], bounds[3])}};
        }
        record->levels.push_back(std::move(grid));
    }
    if (record->levels.empty())
    {
        return failed("所选图层没有允许访问的瓦片矩阵");
    }
    if (link->hasLayerBounds)
    {
        const auto& layerBounds = link->layerBounds;
        const auto& matrixBounds = record->tileBounds;
        const std::array<double, 4> overlap{{std::max(layerBounds[0], matrixBounds[0]), std::max(layerBounds[1], matrixBounds[1]), std::min(layerBounds[2], matrixBounds[2]), std::min(layerBounds[3], matrixBounds[3])}};
        if (overlap[0] < overlap[2] && overlap[1] < overlap[3])
        {
            record->tileBounds = overlap;
        }
    }
    return Output::Success(LayerSourceAccess::Create(record));
}
bool WmtsProvider::HasInfoBinding(const LayerSource& source)
{
    const auto& record = LayerSourceAccess::Read(source);
    const auto& selected = *record.wmts;
    const auto& catalog = *selected.source->record;
    const auto& formats = catalog.layers[record.wmtsLayerIndex].infoFormats;
    return std::any_of(formats.begin(), formats.end(), [&](const std::string& format)
    {
        return (selected.binding != WmtsTileBinding::Rest && !catalog.infoKvp.empty()) || SelectedInfoId(selected, format) != 0;
    });
}
std::vector<std::string> WmtsProvider::GetQueryableInfoFormats(const LayerSource& source)
{
    const auto& record = LayerSourceAccess::Read(source);
    const auto& selected = *record.wmts;
    const auto& catalog = *selected.source->record;
    std::vector<std::string> formats;
    for (const auto& format : catalog.layers[record.wmtsLayerIndex].infoFormats)
    {
        if ((selected.binding != WmtsTileBinding::Rest && !catalog.infoKvp.empty()) || SelectedInfoId(selected, format))
        {
            formats.push_back(format);
        }
    }
    return formats;
}

Result<HttpRequest> WmtsProvider::Request(const LayerSource& source, const RasterRequestTile& tile, const std::string* infoFormat, const std::uint32_t column, const std::uint32_t row)
{
    using Output = Result<HttpRequest>;
    const auto& record = LayerSourceAccess::Read(source);
    const auto& selected = *record.wmts;
    const auto& catalog = *selected.source->record;
    const auto& level = record.levels[tile.matrixIndex];
    const auto& endpoint = infoFormat ? catalog.infoKvp : catalog.tileKvp;
    const auto templateId = infoFormat ? SelectedInfoId(selected, *infoFormat) : selected.tileTemplateId;
    const bool useKvp = !templateId && selected.binding != WmtsTileBinding::Rest && !endpoint.empty();
    const auto* resource = templateId ? FindTemplate(catalog, record.wmtsLayerIndex, templateId, infoFormat != nullptr, infoFormat ? *infoFormat : selected.format) : nullptr;
    if ((!useKvp && (selected.binding == WmtsTileBinding::Kvp || !resource)) || (infoFormat && (column >= level.tileWidth || row >= level.tileHeight)))
    {
        return Output::Failure(WmtsProblem(StatusCode::UnsupportedInput, "WMTS 图像或点选请求没有适用的地址"));
    }
    std::uint64_t bytes = 8192 + catalog.baseUrl.size() + (useKvp ? endpoint.size() : resource->urlTemplate.size()) + selected.layer.size() + selected.style.size() + selected.matrixSet.size() + selected.format.size() + level.identifier.size();
    for (const auto& dimension : selected.dimensions)
    {
        bytes += 128 + dimension.first.size() + dimension.second.size();
    }
    auto ledger = catalog.ledger;
    const auto reserved = ledger.TryReserve(12 * bytes);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    Params params{{"SERVICE", "WMTS"}, {"VERSION", "1.0.0"}, {"REQUEST", infoFormat ? "GetFeatureInfo" : "GetTile"}, {"LAYER", selected.layer}, {"STYLE", selected.style}, {"FORMAT", selected.format}, {"TILEMATRIXSET", selected.matrixSet}, {"TILEMATRIX", level.identifier}, {"TILEROW", std::to_string(tile.row)}, {"TILECOL", std::to_string(tile.column)}};
    params.insert(params.end(), selected.dimensions.begin(), selected.dimensions.end());
    if (infoFormat)
    {
        params.emplace_back("INFOFORMAT", *infoFormat);
        params.emplace_back("I", std::to_string(column));
        params.emplace_back("J", std::to_string(row));
    }
    const auto expanded = useKvp ? Result<std::string>::Success(endpoint) : Expand(resource->urlTemplate, params);
    const auto base = ValidateUrl(catalog.baseUrl, true);
    if (!expanded.IsSuccess() || !base.IsSuccess())
    {
        return Output::Failure(!expanded.IsSuccess() ? expanded.GetStatus() : base.GetStatus());
    }
    const auto target = ResolveRedirect(*base.GetValue(), *expanded.GetValue());
    if (!target.IsSuccess())
    {
        return Output::Failure(target.GetStatus());
    }
    const auto url = useKvp ? Kvp(target.GetValue()->value, true, params) : Result<std::string>::Success(target.GetValue()->value);
    if (!url.IsSuccess())
    {
        return Output::Failure(url.GetStatus());
    }
    HttpRequest request;
    request.constructionLease = *reserved.GetValue();
    request.url = *url.GetValue();
    request.allowHttp = true;
    request.sourceId = catalog.sourceId;
    request.authentication = catalog.connection.authentication;
    request.role = infoFormat ? ServiceRequestRole::Identify : ServiceRequestRole::Tile;
    request.trustStore = catalog.trust;
    request.numBodyBytes = infoFormat ? catalog.limits.numMetadataBytes : catalog.limits.numImageBodyBytes;
    return Output::Success(std::move(request));
}
}
}


namespace mapweaver
{
std::vector<std::uint64_t> WmtsSourceSnapshot::GetEligibleResourceTemplates(const WmtsLayerSelection& selection, const WmtsResourceKind kind, const std::string& format) const
{
    return selection.source.get() == this ? detail::EligibleTemplates(*record, selection, kind, format) : std::vector<std::uint64_t>{};
}
}
