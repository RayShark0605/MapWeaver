#pragma once

#include "WmtsProvider.h"
#include "../http/UrlPolicy.h"
#include <algorithm>
#include <atomic>

namespace mapweaver
{
namespace detail
{
namespace wmts_template
{
inline std::string Lower(std::string value)
{
    for (auto& character : value)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character + ('a' - 'A'));
        }
    }
    return value;
}

inline bool Has(const WmtsResource& resource, const std::string& key)
{
    return std::find(resource.variables.begin(), resource.variables.end(), key) != resource.variables.end();
}

// 不把索引或原始 URL 当作凭据。即使另一 Runtime 重用本地 sourceId，旧模板令牌也不能选到新资源。
inline std::uint64_t NextId()
{
    static std::atomic<std::uint64_t> sequence{0};
    auto last = sequence.load(std::memory_order_relaxed);
    while (last != UINT64_MAX)
    {
        if (sequence.compare_exchange_weak(last, last + 1, std::memory_order_relaxed))
        {
            return last + 1;
        }
    }
    return 0;
}

inline bool MergeConstant(std::string& destination, const std::string& value)
{
    if (!destination.empty() && destination != value)
    {
        return false;
    }
    destination = value;
    return true;
}

inline void Describe(WmtsResource& resource, const WmtsLayerInfo& layer, const std::size_t ordinal, WmtsResourceTemplateInfo& visible)
{
    visible.id = resource.id = NextId();
    visible.kind = resource.info ? WmtsResourceKind::FeatureInfo : WmtsResourceKind::Tile;
    visible.format = resource.format;
    visible.displayLabel = std::string(resource.info ? "FeatureInfo #" : "Tile #") + std::to_string(ordinal);
    const auto& address = resource.urlTemplate;
    if (!resource.id || address.empty() || address.size() > 65536 || address.find('#') != std::string::npos)
    {
        return;
    }
    const auto question = address.find('?');
    const auto pathEnd = question == std::string::npos ? address.size() : question;
    std::size_t pathStart = 0;
    const auto scheme = address.find("://");
    if ((scheme != std::string::npos && scheme < pathEnd) || address.compare(0, 2, "//") == 0)
    {
        const auto authority = scheme != std::string::npos && scheme < pathEnd ? scheme + 3 : 2;
        const auto slash = address.find('/', authority);
        pathStart = slash == std::string::npos ? pathEnd : std::min(slash, pathEnd);
        if (address.substr(authority, pathStart - authority).find_first_of("{}@") != std::string::npos)
        {
            return;
        }
    }
    std::string shape;
    bool fixed = false;
    const std::vector<std::string> common{"service", "version", "request", "layer", "style", "format", "tilematrixset", "tilematrix", "tilerow", "tilecol"};
    for (std::size_t index = pathStart; index < address.size(); index++)
    {
        const char character = address[index];
        if (character == '}')
        {
            return;
        }
        if (character == '{')
        {
            const auto end = address.find('}', index + 1);
            if (end == std::string::npos || end - index > 65536)
            {
                return;
            }
            const std::string variable = Lower(address.substr(index + 1, end - index - 1));
            const auto declared = std::find_if(layer.dimensions.begin(), layer.dimensions.end(), [&](const WmtsDimensionInfo& dimension) { return Lower(dimension.identifier) == variable; });
            const bool standard = std::find(common.begin(), common.end(), variable) != common.end() || (resource.info && (variable == "i" || variable == "j" || variable == "infoformat"));
            if (!standard && declared == layer.dimensions.end())
            {
                return;
            }
            if (!Has(resource, variable))
            {
                resource.variables.push_back(variable);
                if (!standard)
                {
                    visible.dimensionPlaceholders.push_back(declared->identifier);
                }
            }
            if (index < pathEnd && shape.size() < 140)
            {
                shape += standard ? "{" + variable + "}" : "{dim}";
            }
            index = end;
            fixed = false;
        }
        else if (index < pathEnd)
        {
            if (character == '/')
            {
                if (shape.size() < 140) { shape += '/'; }
                fixed = false;
            }
            else if (!fixed)
            {
                if (shape.size() < 140) { shape += "*"; }
                fixed = true;
            }
        }
    }
    if (!shape.empty())
    {
        visible.displayLabel += " · " + shape;
    }
    const auto knownStyle = [&](const std::string& text) { return std::any_of(layer.styles.begin(), layer.styles.end(), [&](const WmtsStyleInfo& style) { return style.identifier == text; }); };
    const auto knownMatrix = [&](const std::string& text) { return std::any_of(layer.links.begin(), layer.links.end(), [&](const WmtsMatrixLink& link) { return link.matrixSet == text; }); };
    // 固定参数须与实际选择一致。只检查有对应语义的查询键，不暴露其余查询内容。
    for (std::size_t offset = question == std::string::npos ? address.size() : question + 1; offset < address.size();)
    {
        const auto separator = address.find('&', offset);
        const auto pair = address.substr(offset, separator == std::string::npos ? std::string::npos : separator - offset);
        const auto equal = pair.find('=');
        std::string name, value;
        const auto encodedValue = equal == std::string::npos ? std::string{} : pair.substr(equal + 1);
        if (!DecodeUriComponent(pair.substr(0, equal), true, name) || !DecodeUriComponent(encodedValue, true, value))
        {
            return;
        }
        const auto key = Lower(std::move(name));
        const auto dim = std::find_if(layer.dimensions.begin(), layer.dimensions.end(), [&](const WmtsDimensionInfo& dimension) { return Lower(dimension.identifier) == key; });
        if (encodedValue.find('{') != std::string::npos)
        {
            if ((dim != layer.dimensions.end() || key == "style" || key == "tilematrixset" || key == "layer" || key == "tilematrix" || key == "tilecol" || key == "tilerow" || key == "i" || key == "j" || key == "format" || key == "infoformat") && Lower(value) != "{" + key + "}") { return; }
        }
        else if (key == "tilematrix" || key == "tilerow" || key == "tilecol" || key == "i" || key == "j")
        {
            // 固定的空间参数不能再同时接受另一组瓦片坐标；此版只认显式占位或唯一格网的省略。
            return;
        }
        else if (key == "style")
        {
            if (!knownStyle(value) || !MergeConstant(resource.fixedStyle, value)) { return; }
        }
        else if (key == "tilematrixset")
        {
            if (!knownMatrix(value) || !MergeConstant(resource.fixedMatrixSet, value)) { return; }
        }
        else if (key == "layer")
        {
            if (value != layer.identifier) { return; }
        }
        else if (dim != layer.dimensions.end())
        {
            if (std::any_of(resource.fixedDimensions.begin(), resource.fixedDimensions.end(), [&](const std::pair<std::string, std::string>& entry) { return entry.first == dim->identifier; })) { return; }
            resource.fixedDimensions.emplace_back(dim->identifier, value);
        }
        if (separator == std::string::npos) { break; }
        offset = separator + 1;
    }
    // 对有多个样式/矩阵集的省略式 REST 地址，只可由完整匹配某个实际声明的路径段确定固定选择。
    for (std::size_t offset = pathStart; offset < pathEnd;)
    {
        const auto slash = std::min(address.find('/', offset), pathEnd);
        const auto encodedSegment = address.substr(offset, slash - offset);
        std::string segment;
        if (!DecodeUriComponent(encodedSegment, false, segment))
        {
            return;
        }
        if (!segment.empty() && encodedSegment.find('{') == std::string::npos && segment != layer.identifier)
        {
            if (layer.styles.size() > 1 && !Has(resource, "style") && knownStyle(segment) && !MergeConstant(resource.fixedStyle, segment)) { return; }
            if (layer.links.size() > 1 && !Has(resource, "tilematrixset") && knownMatrix(segment) && !MergeConstant(resource.fixedMatrixSet, segment)) { return; }
        }
        offset = slash + 1;
    }
    resource.eligible = true;
}

inline bool Fits(const WmtsResource& resource, const WmtsLayerInfo& layer, const WmtsMatrixSetInfo& set, const WmtsLayerSelection& selection)
{
    if (!resource.eligible || (!resource.fixedStyle.empty() && resource.fixedStyle != selection.style) || (!resource.fixedMatrixSet.empty() && resource.fixedMatrixSet != selection.matrixSet) ||
        (!Has(resource, "style") && layer.styles.size() > 1 && resource.fixedStyle.empty()) ||
        (!Has(resource, "tilematrixset") && layer.links.size() > 1 && resource.fixedMatrixSet.empty()) || (!Has(resource, "tilematrix") && set.matrices.size() != 1))
    {
        return false;
    }
    for (const auto& matrix : set.matrices)
    {
        if ((!Has(resource, "tilecol") && matrix.matrixWidth > 1) || (!Has(resource, "tilerow") && matrix.matrixHeight > 1) ||
            (resource.info && ((!Has(resource, "i") && matrix.tileWidth > 1) || (!Has(resource, "j") && matrix.tileHeight > 1))))
        {
            return false;
        }
    }
    for (const auto& dimension : layer.dimensions)
    {
        const auto requested = std::find_if(selection.dimensions.begin(), selection.dimensions.end(), [&](const std::pair<std::string, std::string>& entry) { return entry.first == dimension.identifier; });
        const auto& value = requested == selection.dimensions.end() ? dimension.defaultValue : requested->second;
        const auto known = std::find_if(resource.fixedDimensions.begin(), resource.fixedDimensions.end(), [&](const std::pair<std::string, std::string>& item) { return item.first == dimension.identifier; });
        if (known != resource.fixedDimensions.end())
        {
            if (value != known->second && !(value == "default" && dimension.hasDefault && dimension.defaultValue == known->second)) { return false; }
        }
        else if (!Has(resource, Lower(dimension.identifier)) && (!dimension.hasDefault || (value != dimension.defaultValue && value != "default")))
        {
            return false;
        }
    }
    return true;
}
}
}
}
