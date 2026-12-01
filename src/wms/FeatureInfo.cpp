#include "FeatureInfo.h"
#include <algorithm>
#include <map>
#include <set>

namespace mapweaver
{
namespace detail
{
namespace
{
std::string Trim(const std::string& text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}
std::string Lower(std::string value)
{
    for (auto& character : value)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return value;
}
struct Media
{
    std::string type;
    std::string charset;
    std::map<std::string, std::string> parameters;
    bool valid = true;
};
Media ParseMedia(const std::string& input)
{
    Media media;
    auto next = input.find(';');
    media.type = Lower(Trim(input.substr(0, next)));
    while (next != std::string::npos)
    {
        const auto begin = next + 1;
        next = input.find(';', begin);
        const auto part = Trim(input.substr(begin, next == std::string::npos ? next : next - begin));
        const auto equal = part.find('=');
        if (equal == std::string::npos)
        {
            media.valid = false;
            break;
        }
        const auto key = Lower(Trim(part.substr(0, equal)));
        auto value = Trim(part.substr(equal + 1));
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
        {
            value = value.substr(1, value.size() - 2);
        }
        if (key.empty() || value.empty() || !media.parameters.emplace(key, value).second)
        {
            media.valid = false;
            break;
        }
        if (key == "charset")
        {
            media.charset = Lower(value);
        }
    }
    media.parameters.erase("charset");
    media.valid = media.valid && (media.charset.empty() || media.charset == "utf-8" || media.charset == "us-ascii");
    return media;
}
bool IsUtf8(const std::string& text, const bool ascii)
{
    for (std::size_t index = 0; index < text.size();)
    {
        const auto first = static_cast<unsigned char>(text[index++]);
        if (first == 0)
        {
            return false;
        }
        if (first < 128)
        {
            continue;
        }
        if (ascii || first < 0xC2 || first > 0xF4)
        {
            return false;
        }
        const std::size_t tail = first < 0xE0 ? 1 : first < 0xF0 ? 2
                                                                 : 3;
        if (tail > text.size() - index)
        {
            return false;
        }
        const auto second = static_cast<unsigned char>(text[index]);
        if ((first == 0xE0 && second < 0xA0) || (first == 0xED && second >= 0xA0) || (first == 0xF0 && second < 0x90) || (first == 0xF4 && second > 0x8F))
        {
            return false;
        }
        for (std::size_t part = 0; part < tail; part++)
        {
            if ((static_cast<unsigned char>(text[index++]) & 0xC0) != 0x80)
            {
                return false;
            }
        }
    }
    return true;
}
const std::vector<std::string> types{"application/geo+json", "application/json", "application/vnd.ogc.gml/3.1.1", "application/vnd.ogc.gml", "text/xml", "application/xml", "text/plain", "text/html"};
Status Bad(const char* message)
{
    return Status::Error(StatusCode::UnexpectedResponse, OperationStage::Processing, message);
}
std::string Name(const XmlString& name)
{
    return {name.data(), name.size()};
}
bool IsException(const std::string& name)
{
    return name == "ServiceExceptionReport" || name == "http://www.opengis.net/ogc\x1fServiceExceptionReport" || name == "http://www.opengis.net/wms\x1fServiceExceptionReport" || name == "http://www.opengis.net/ows\x1f"
                                                                                                                                                                                           "ExceptionReport" ||
           name == "http://www.opengis.net/ows/1.1\x1f"
                   "ExceptionReport";
}
}
std::string SelectInfoFormat(const std::vector<std::string>& offered, const std::string& explicitFormat)
{
    for (const auto& type : types)
    {
        for (const auto& declaration : offered)
        {
            const auto media = ParseMedia(declaration);
            if ((explicitFormat.empty() || explicitFormat == declaration) && media.valid && media.type == type)
            {
                return declaration;
            }
        }
    }
    return {};
}
Status InterpretInfoTree(const CapabilitiesXmlDocument& tree, IdentifyLayerResult& layer, const WorkContext& context, const BudgetLimits& limits)
{
    const std::string gml = "http://www.opengis.net/gml\x1f";
    const auto& root = tree.nodes.front();
    if (IsException(Name(root.name)))
    {
        return Status::Error(StatusCode::ServiceException, OperationStage::Processing, "WMS 服务返回点选异常");
    }
    if (root.name == "html" || root.name == "http://www.w3.org/1999/xhtml\x1fhtml")
    {
        return Bad("请求 XML 点选结果却收到 HTML 页面");
    }
    layer.content = IdentifyContent::Text;
    if (root.name != "http://www.opengis.net/wfs\x1f"
                     "FeatureCollection" &&
        Name(root.name) != gml + "FeatureCollection")
    {
        return Status::Ok();
    }
    if (!Trim(Name(root.text)).empty())
    {
        return Status::Ok();
    }
    std::uint64_t decodedBytes = 0;
    std::vector<IdentifyRecord> records;
    for (const auto wrapperIndex : root.children)
    {
        const auto& wrapper = tree.nodes[wrapperIndex];
        if (context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        if (!Trim(Name(wrapper.text)).empty())
        {
            return Status::Ok();
        }
        const auto wrapperName = Name(wrapper.name);
        if (wrapperName == gml + "boundedBy")
        {
            continue;
        }
        if ((wrapperName != gml + "featureMember" && wrapperName != gml + "featureMembers") || (wrapperName == gml + "featureMember" && wrapper.children.size() != 1))
        {
            return Status::Ok();
        }
        for (const auto index : wrapper.children)
        {
            const auto& feature = tree.nodes[index];
            if (context.IsStopRequested())
            {
                return context.GetStopStatus();
            }
            if (!Trim(Name(feature.text)).empty())
            {
                return Status::Ok();
            }
            const auto name = Name(feature.name);
            const auto separator = name.find('\x1f');
            if (separator == std::string::npos || name.compare(0, gml.size(), gml) == 0)
            {
                return Status::Ok();
            }
            const auto featureNamespace = name.substr(0, separator + 1);
            IdentifyRecord record;
            for (const auto& entry : feature.attributes)
            {
                if (entry.first == "fid" || Name(entry.first) == gml + "id")
                {
                    record.id = Name(entry.second);
                }
                else
                {
                    return Status::Ok();
                }
            }
            std::set<std::string> names;
            for (const auto childIndex : feature.children)
            {
                const auto& child = tree.nodes[childIndex];
                if (context.IsStopRequested())
                {
                    return context.GetStopStatus();
                }
                decodedBytes += child.name.size() + child.text.size();
                if (decodedBytes > limits.numMetadataBytes)
                {
                    return Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "完整属性超过元数据预算");
                }
                const auto qualified = Name(child.name);
                if (qualified == gml + "boundedBy")
                {
                    continue;
                }
                if (!child.children.empty() || qualified.compare(0, featureNamespace.size(), featureNamespace) != 0 || !names.insert(qualified).second)
                {
                    return Status::Ok();
                }
                IdentifyField field;
                field.name = "{" + featureNamespace.substr(0, featureNamespace.size() - 1) + "}" + qualified.substr(featureNamespace.size());
                field.value = Name(child.text);
                for (const auto& entry : child.attributes)
                {
                    if (entry.first != "http://www.w3.org/2001/XMLSchema-instance\x1fnil")
                    {
                        return Status::Ok();
                    }
                    if (entry.second == "1" || entry.second == "true")
                    {
                        if (!Trim(field.value).empty())
                        {
                            return Status::Ok();
                        }
                        field.kind = IdentifyValueKind::Null;
                        field.value.clear();
                    }
                    else if (entry.second != "0" && entry.second != "false")
                    {
                        return Status::Ok();
                    }
                }
                record.fields.push_back(std::move(field));
            }
            records.push_back(std::move(record));
        }
    }
    layer.records = std::move(records);
    layer.content = layer.records.empty() ? IdentifyContent::Empty : IdentifyContent::Features;
    return Status::Ok();
}
Status InterpretFeatureInfo(const HttpResponse& response, IdentifyLayerResult& layer, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    const auto requested = ParseMedia(layer.infoFormat);
    const auto actual = ParseMedia(response.contentType);
    const auto size = response.body ? response.body->GetNumBytes() : 0;
    if (!size)
    {
        return Bad("服务返回 0 字节点选正文，不是空要素集合");
    }
    if (size > limits.numMetadataBytes)
    {
        return Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "点选正文超出限额");
    }
    if (context.IsStopRequested())
    {
        return context.GetStopStatus();
    }
    const auto reserved = ledger.TryReserve(8192 + size * 12ULL + std::min<std::uint64_t>(size + 1, limits.numTraversalNodes) * 448);
    if (!reserved.IsSuccess())
    {
        return reserved.GetStatus();
    }
    std::string text(reinterpret_cast<const char*>(response.body->GetData()), size);
    if (!requested.valid || !actual.valid || (!actual.charset.empty() && !requested.charset.empty() && requested.charset != actual.charset) || !IsUtf8(text, actual.charset == "us-ascii" || requested.charset == "us-ascii"))
    {
        return Bad("点选正文编码不受支持、无效或与声明冲突");
    }
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0)
    {
        text.erase(0, 3);
    }
    if (text.empty())
    {
        return Bad("点选正文只有编码标记");
    }
    const bool xml = actual.type.find("xml") != std::string::npos || actual.type.find("gml") != std::string::npos;
    const bool same = actual.type == requested.type && requested.parameters == actual.parameters;
    Status status = Status::Ok();
    if (xml)
    {
        status = ReadInfoXml(text, ledger, context, limits, [&](const CapabilitiesXmlDocument& tree)
                             {
                                 if (IsException(Name(tree.nodes.front().name)))
                                 {
                                     return Status::Error(StatusCode::ServiceException, OperationStage::Processing, "WMS 服务返回点选异常");
                                 }
                                 return same ? InterpretInfoTree(tree, layer, context, limits) : Bad("服务返回类型与请求的点选格式不同");
                             });
    }
    else if (!same)
    {
        return Bad("服务返回类型与请求的点选格式不同");
    }
    else if (actual.type == "application/json" || actual.type == "application/geo+json")
    {
        status = InterpretInfoJson(text, layer, context, limits);
    }
    else
    {
        layer.content = IdentifyContent::Text;
    }
    if (status.IsSuccess() && layer.content == IdentifyContent::Text)
    {
        layer.text = std::move(text);
    }
    return context.IsStopRequested() ? context.GetStopStatus() : status;
}
}
}
