#include "CapabilitiesInterpreter.h"
#include "WmsCrsPool.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

namespace mapweaver
{
namespace detail
{
namespace
{
using ParsedDocument = Result<std::shared_ptr<const WmsDocument>>;
const std::string wmsNamespace = "http://www.opengis.net/wms\x1f";
const std::string xlinkHref = "http://www.w3.org/1999/xlink\x1fhref";
struct ParseFailure
{
    StatusCode code;
};
void Require(const bool condition, const StatusCode code = StatusCode::InvalidCapabilities)
{
    if (!condition)
    {
        throw ParseFailure{code};
    }
}
std::string Trim(const std::string& value)
{
    const auto first = value.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? std::string() : value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}
std::string DimensionKey(std::string value)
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
std::string Attribute(const XmlNode& node, const std::string& name)
{
    const auto found = std::find_if(node.attributes.begin(), node.attributes.end(), [&](const std::pair<XmlString, XmlString>& entry)
                                    {
                                        return entry.first == name.c_str();
                                    });
    return found == node.attributes.end() ? std::string() : std::string(found->second.data(), found->second.size());
}
bool HasAttribute(const XmlNode& node, const std::string& name)
{
    return std::any_of(node.attributes.begin(), node.attributes.end(), [&](const std::pair<XmlString, XmlString>& entry)
                       {
                           return entry.first == name.c_str();
                       });
}
std::uint32_t Integer(const std::string& input)
{
    const auto text = Trim(input);
    Require(!text.empty());
    std::uint64_t value = 0;
    const std::size_t firstDigit = text[0] == '+' ? 1 : 0;
    Require(firstDigit < text.size());
    for (std::size_t index = firstDigit; index < text.size(); index++)
    {
        const auto character = text[index];
        Require(character >= '0' && character <= '9');
        value = value * 10 + character - '0';
        Require(value <= std::numeric_limits<std::uint32_t>::max());
    }
    return static_cast<std::uint32_t>(value);
}
double Number(const std::string& text)
{
    std::istringstream stream(Trim(text));
    stream.imbue(std::locale::classic());
    double value = 0;
    stream >> value;
    Require(!stream.fail() && stream.eof() && std::isfinite(value));
    return value;
}
bool Boolean(const std::string& input, const bool allowWords)
{
    const auto text = Trim(input);
    Require(text == "0" || text == "1" || (allowWords && (text == "true" || text == "false")));
    return text == "1" || text == "true";
}
void CheckBounds(const std::array<double, 4>& bounds)
{
    Require(bounds[0] < bounds[2] && bounds[1] < bounds[3]);
}
Status UnusableMetadata()
{
    return Status::Error(StatusCode::InvalidCapabilities, OperationStage::Processing, "WMS metadata is not unambiguously usable");
}
struct DimensionDefinition
{
    std::string name;
    std::string units;
    std::string unitSymbol;
};
struct LayerState
{
    bool unknownCrs = false;
    bool unknownNoSubsets = false;
    bool unknownFixedWidth = false;
    bool unknownFixedHeight = false;
    bool unknownDimensionName = false;
    std::set<std::string> invalidDefinitions;
    std::set<std::string> invalidExtents;
    std::map<std::string, DimensionDefinition> confirmedDefinitions;

    bool HasUnknownConstraints() const
    {
        return unknownNoSubsets || unknownFixedWidth || unknownFixedHeight;
    }
    bool HasUnknownDimensions() const
    {
        return unknownDimensionName || !invalidDefinitions.empty() || !invalidExtents.empty();
    }
};

class DocumentBuilder
{
public:
    DocumentBuilder(const CapabilitiesXmlDocument& input, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
        : input(input), ledger(ledger), context(context), limits(limits), crsPool(std::move(ledger), context, limits)
    {
    }
    std::shared_ptr<const WmsDocument> Build()
    {
        CheckStop();
        Require(!input.nodes.empty());
        const auto& root = input.nodes[0];
        std::uint64_t textAllowance = 0;
        for (const auto& node : input.nodes)
        {
            CheckStop();
            textAllowance += node.text.size() * 4;
            for (const auto& attribute : node.attributes)
            {
                textAllowance += attribute.second.size() * 4;
            }
        }
        const auto reserved = ledger.TryReserve(65536 + static_cast<std::uint64_t>(input.nodes.size()) * 1024 + textAllowance);
        Require(reserved.IsSuccess(), StatusCode::ResourceExhausted);
        const auto version = Attribute(root, "version");
        if (root.name == "ServiceExceptionReport" || root.name == (wmsNamespace + "ServiceExceptionReport").c_str() || root.name == "http://www.opengis.net/ogc\x1fServiceExceptionReport")
        {
            throw ParseFailure{StatusCode::ServiceException};
        }
        if (root.name == "html" || root.name == "http://www.w3.org/1999/xhtml\x1fhtml")
        {
            throw ParseFailure{StatusCode::UnexpectedResponse};
        }
        Require((version == "1.3.0" && root.name == (wmsNamespace + "WMS_Capabilities").c_str()) || (version == "1.1.1" && root.name == "WMT_MS_Capabilities"));
        const bool modern = version == "1.3.0";
        prefix = modern ? wmsNamespace : "";
        Require(input.doctype.empty() || input.doctype == (modern ? "WMS_Capabilities" : "WMT_MS_Capabilities"));
        document = std::make_shared<WmsDocument>();
        document->vectorLease = *reserved.GetValue();
        document->version = modern ? WmsVersion::V130 : WmsVersion::V111;
        if (input.safeVendorDoctype)
        {
            Require(!modern, StatusCode::UnsupportedInput);
            AddDiagnostic(0, WmsDiagnosticCode::SafeVendorDoctype, WmsDiagnosticAction::PreservedWithWarning, WmsDiagnosticField::Doctype, WmsDiagnosticSeverity::Information);
        }
        document->layers.reserve(input.nodes.size());
        document->layerLeases.reserve(input.nodes.size());
        const auto* const service = One(root, "Service", true);
        if (!ReadLocal([&]
                       {
                           Require(Text(*One(*service, "Name", true)) == (modern ? "WMS" : "OGC:WMS"));
                       }))
        {
            AddDiagnostic(0, WmsDiagnosticCode::NonStandardServiceName, WmsDiagnosticAction::PreservedWithWarning, WmsDiagnosticField::ServiceName);
        }
        if (const auto* maximum = One(*service, "MaxWidth"))
        {
            document->maxWidth = Integer(Text(*maximum));
            Require(document->maxWidth != 0);
        }
        if (const auto* maximum = One(*service, "MaxHeight"))
        {
            document->maxHeight = Integer(Text(*maximum));
            Require(document->maxHeight != 0);
        }
        const auto* const capability = One(root, "Capability", true);
        const auto* const request = One(*capability, "Request", true);
        const auto* const map = One(*request, "GetMap", true);
        for (const auto childIndex : map->children)
        {
            CheckStop();
            const auto& child = input.nodes[childIndex];
            if (Is(child, "Format"))
            {
                AddUnique(document->formats, Text(child));
            }
            if (!Is(child, "DCPType"))
            {
                continue;
            }
            const auto* const http = One(child, "HTTP", true);
            const auto* const get = One(*http, "Get");
            if (!get)
            {
                continue;
            }
            const auto* const address = One(*get, "OnlineResource", true);
            const auto value = Attribute(*address, xlinkHref);
            Require(!value.empty());
            AddUnique(document->mapAddresses, value);
        }
        Require(!document->formats.empty() && !document->mapAddresses.empty());
        // 点选是独立可选操作；坏声明不能丢掉已证实可用的 GetMap。
        const bool infoValid = ReadLocal([&]
        {
            const auto* const info = One(*request, "GetFeatureInfo");
            if (!info)
            {
                return;
            }
            for (const auto index : info->children)
            {
                CheckStop();
                const auto& child = input.nodes[index];
                if (Is(child, "Format"))
                {
                    AddUnique(document->infoFormats, Text(child));
                }
                if (Is(child, "DCPType"))
                {
                    const auto* const http = One(child, "HTTP", true);
                    if (const auto* get = One(*http, "Get"))
                    {
                        const auto address = Attribute(*One(*get, "OnlineResource", true), xlinkHref);
                        Require(!address.empty());
                        AddUnique(document->infoAddresses, address);
                    }
                }
            }
        });
        if (!infoValid)
        {
            document->infoAddresses.clear();
        }
        if (const auto* exception = One(*capability, "Exception"))
        {
            for (const auto child : exception->children)
            {
                if (Is(input.nodes[child], "Format"))
                {
                    AddUnique(document->exceptionFormats, Text(input.nodes[child]));
                }
            }
        }
        // 不能将图层子树以外的同名扩展节点误认为正式图层。
        Layer(*One(*capability, "Layer", true), 0, {});
        document->crsLists = crsPool.GetLists();
        return document;
    }

private:
    void CheckStop() const
    {
        if (context.IsStopRequested())
        {
            throw ParseFailure{context.GetStopStatus().GetCode()};
        }
    }
    bool Is(const XmlNode& node, const std::string& name) const
    {
        return node.name == (prefix + name).c_str();
    }
    const XmlNode* One(const XmlNode& parent, const std::string& name, const bool required = false) const
    {
        const XmlNode* result = nullptr;
        for (const auto index : parent.children)
        {
            if (Is(input.nodes[index], name))
            {
                Require(!result);
                result = &input.nodes[index];
            }
        }
        Require(result || !required);
        return result;
    }
    std::string Text(const XmlNode& node, const bool trim = true) const
    {
        Require(node.children.empty());
        const std::string text(node.text.data(), node.text.size());
        return trim ? Trim(text) : text;
    }
    void AddUnique(std::vector<std::string>& values, const std::string& value)
    {
        Require(!value.empty());
        auto counted = crsPool.CountUnits(1);
        Require(counted.IsSuccess(), counted.GetCode());
        for (const auto& existing : values)
        {
            counted = crsPool.CountUnits(1);
            Require(counted.IsSuccess(), counted.GetCode());
            if (existing == value)
            {
                return;
            }
        }
        counted = crsPool.CountUnits(1);
        Require(counted.IsSuccess(), counted.GetCode());
        values.push_back(value);
    }
    std::uint64_t NodeAllowance(const XmlNode& node) const
    {
        CheckStop();
        std::uint64_t bytes = 1024 + node.name.size() * 4 + node.text.size() * 4;
        if (document->version == WmsVersion::V111 && Is(node, "SRS"))
        {
            // 紧密的单字符词可展开为大量std::string及向量增长重叠，不能仅按文本字节预留。
            bytes += node.text.size() * 64;
        }
        for (const auto& attribute : node.attributes)
        {
            bytes += 1024 + 4 * (attribute.first.size() + attribute.second.size());
        }
        for (const auto child : node.children)
        {
            if (!Is(input.nodes[child], "Layer"))
            {
                bytes += NodeAllowance(input.nodes[child]);
            }
        }
        return bytes;
    }
    static std::uint64_t LayerAllowance(const WmsLayerInfo& layer)
    {
        std::uint64_t bytes = 4096;
        for (const auto& style : layer.styles)
        {
            bytes += 1024 + 4 * (style.name.size() + style.title.size());
        }
        for (const auto& box : layer.boundingBoxes)
        {
            bytes += 512 + 4 * box.crsIdentifier.size();
        }
        for (const auto& dimension : layer.dimensions)
        {
            bytes += 2048 + 4 * (dimension.name.size() + dimension.units.size() + dimension.unitSymbol.size() + dimension.domain.size() + dimension.defaultValue.size());
        }
        return bytes;
    }
    template <class Function>
    static bool ReadLocal(Function function)
    {
        try
        {
            function();
            return true;
        }
        catch (const ParseFailure& failure)
        {
            // 局部元数据容错只处理可判定的能力错误，绝不吞取消、期限或预算失败。
            if (failure.code != StatusCode::InvalidCapabilities)
            {
                throw;
            }
            return false;
        }
    }
    void AddDiagnostic(const std::uint64_t layerId, const WmsDiagnosticCode code, const WmsDiagnosticAction action, const WmsDiagnosticField field, const WmsDiagnosticSeverity severity = WmsDiagnosticSeverity::Warning)
    {
        const auto counted = crsPool.CountUnits(1);
        Require(counted.IsSuccess(), counted.GetCode());
        const auto key = std::make_tuple(layerId, code, action, field, severity);
        const auto existing = diagnosticIndex.find(key);
        if (existing != diagnosticIndex.end())
        {
            auto& diagnostic = document->diagnostics[existing->second];
            Require(diagnostic.numOccurrences < std::numeric_limits<std::uint64_t>::max(), StatusCode::ResourceExhausted);
            diagnostic.numOccurrences++;
            return;
        }
        const auto reserved = ledger.TryReserve(1024);
        Require(reserved.IsSuccess(), StatusCode::ResourceExhausted);
        WmsDiagnostic diagnostic;
        diagnostic.layerId = layerId;
        diagnostic.code = code;
        diagnostic.action = action;
        diagnostic.field = field;
        diagnostic.severity = severity;
        document->diagnosticLeases.push_back(*reserved.GetValue());
        diagnosticIndex.emplace(key, document->diagnostics.size());
        document->diagnostics.push_back(diagnostic);
    }
    bool ReadName(const XmlNode& node, std::string& name, const bool required)
    {
        const bool valid = ReadLocal([&]
                                     {
                                         if (const auto* declaration = One(node, "Name", required))
                                         {
                                             name = Text(*declaration, false);
                                             Require(!Trim(name).empty());
                                         }
                                     });
        if (!valid)
        {
            name.clear();
        }
        return valid;
    }
    std::string ReadTitle(const XmlNode& node, const std::string& name, const std::uint64_t layerId)
    {
        std::string title;
        const bool valid = ReadLocal([&]
                                     {
                                         if (const auto* declaration = One(node, "Title"))
                                         {
                                             title = Text(*declaration);
                                         }
                                     });
        if (!valid || title.empty())
        {
            AddDiagnostic(layerId, valid ? WmsDiagnosticCode::MissingTitle : WmsDiagnosticCode::InvalidLayerMetadata, WmsDiagnosticAction::DisplayLabelFallback, WmsDiagnosticField::Title);
            return name;
        }
        return title;
    }
    static std::uint64_t StateAllowance(const LayerState& state)
    {
        std::uint64_t bytes = 2048;
        for (const auto& entry : state.confirmedDefinitions)
        {
            bytes += 1024 + 4 * (entry.first.size() + entry.second.name.size() + entry.second.units.size() + entry.second.unitSymbol.size());
        }
        for (const auto& name : state.invalidDefinitions)
        {
            bytes += 512 + 4 * name.size();
        }
        for (const auto& name : state.invalidExtents)
        {
            bytes += 512 + 4 * name.size();
        }
        return bytes;
    }
    void ReadConstraint(const XmlNode& node, const std::string& attribute, const std::uint64_t layerId, bool& unknown, std::uint32_t& value)
    {
        if (!HasAttribute(node, attribute))
        {
            return;
        }
        unknown = !ReadLocal([&]
                             {
                                 value = Integer(Attribute(node, attribute));
                             });
        if (unknown)
        {
            value = 0;
            AddDiagnostic(layerId, WmsDiagnosticCode::InvalidLayerMetadata, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::RequestConstraint);
        }
    }
    void ReadStyle(const XmlNode& node, WmsLayerInfo& layer, std::set<std::string>& localStyles)
    {
        WmsStyle style;
        if (!ReadName(node, style.name, true))
        {
            style.metadataStatus = UnusableMetadata();
            AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidLayerMetadata, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::Style);
        }
        style.title = ReadTitle(node, style.name, layer.layerId);
        if (style.name.empty())
        {
            layer.styles.push_back(std::move(style));
            return;
        }
        const auto found = std::find_if(layer.styles.begin(), layer.styles.end(), [&](const WmsStyle& existing)
                                        {
                                            return existing.name == style.name;
                                        });
        const bool firstLocal = localStyles.insert(style.name).second;
        if (found == layer.styles.end())
        {
            layer.styles.push_back(std::move(style));
        }
        else if (firstLocal)
        {
            *found = std::move(style);
            AddDiagnostic(layer.layerId, WmsDiagnosticCode::ChildStyleOverride, WmsDiagnosticAction::UsedChildDeclaration, WmsDiagnosticField::Style);
        }
        else if (found->title == style.title && found->metadataStatus.IsSuccess() && style.metadataStatus.IsSuccess())
        {
            AddDiagnostic(layer.layerId, WmsDiagnosticCode::DuplicateStyle, WmsDiagnosticAction::MergedEquivalent, WmsDiagnosticField::Style);
        }
        else
        {
            found->title = found->name;
            found->metadataStatus = UnusableMetadata();
            AddDiagnostic(layer.layerId, WmsDiagnosticCode::ConflictingStyle, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::Style);
        }
    }
    void ReadBox(const XmlNode& node, WmsLayerInfo& layer, std::set<std::string>& localBoxes)
    {
        const auto identifier = Attribute(node, document->version == WmsVersion::V130 ? "CRS" : "SRS");
        if (identifier.empty())
        {
            // 无法识别覆盖键时不能声称祖先范围仍可用于该节点的整层请求。
            layer.boundingBoxes.clear();
        }
        else
        {
            layer.boundingBoxes.erase(std::remove_if(layer.boundingBoxes.begin(), layer.boundingBoxes.end(), [&](const WmsBoundingBox& box)
                                                     {
                                                         return box.crsIdentifier == identifier;
                                                     }), layer.boundingBoxes.end());
        }
        WmsBoundingBox box;
        box.crsIdentifier = identifier;
        const bool valid = ReadLocal([&]
                                     {
                                         Require(!identifier.empty() && localBoxes.insert(identifier).second);
                                         box.bounds = {{Number(Attribute(node, "minx")), Number(Attribute(node, "miny")), Number(Attribute(node, "maxx")), Number(Attribute(node, "maxy"))}};
                                         CheckBounds(box.bounds);
                                     });
        if (valid)
        {
            layer.boundingBoxes.push_back(std::move(box));
        }
        else
        {
            AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidBounds, WmsDiagnosticAction::IgnoredField, WmsDiagnosticField::Bounds);
        }
    }
    static void EraseDimension(WmsLayerInfo& layer, const std::string& key)
    {
        layer.dimensions.erase(std::remove_if(layer.dimensions.begin(), layer.dimensions.end(), [&](const WmsDimension& dimension)
                                              {
                                                  return DimensionKey(dimension.name) == key;
                                              }), layer.dimensions.end());
    }
    static void PutDimension(WmsLayerInfo& layer, WmsDimension dimension)
    {
        const auto key = DimensionKey(dimension.name);
        const auto existing = std::find_if(layer.dimensions.begin(), layer.dimensions.end(), [&](const WmsDimension& value)
                                           {
                                               return DimensionKey(value.name) == key;
                                           });
        if (existing == layer.dimensions.end())
        {
            layer.dimensions.push_back(std::move(dimension));
        }
        else
        {
            *existing = std::move(dimension);
        }
    }
    void FillExtent(const XmlNode& node, WmsDimension& dimension)
    {
        dimension.domain = Text(node);
        dimension.hasDefault = HasAttribute(node, "default");
        dimension.defaultValue = Attribute(node, "default");
        const bool modern = document->version == WmsVersion::V130;
        dimension.current = HasAttribute(node, "current") && Boolean(Attribute(node, "current"), modern);
        dimension.nearestValue = HasAttribute(node, "nearestValue") && Boolean(Attribute(node, "nearestValue"), modern);
        dimension.multipleValues = HasAttribute(node, "multipleValues") && Boolean(Attribute(node, "multipleValues"), modern);
    }
    void ReadDimensions(const XmlNode& node, WmsLayerInfo& layer, LayerState& state)
    {
        std::map<std::string, std::vector<const XmlNode*>> definitions;
        std::map<std::string, std::vector<const XmlNode*>> extents;
        for (const auto childIndex : node.children)
        {
            CheckStop();
            const auto& child = input.nodes[childIndex];
            const bool definition = Is(child, "Dimension");
            if (!definition && !(document->version == WmsVersion::V111 && Is(child, "Extent")))
            {
                continue;
            }
            const auto name = Attribute(child, "name");
            if (Trim(name).empty())
            {
                state.unknownDimensionName = true;
                AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidLayerMetadata, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::Dimension);
                continue;
            }
            (definition ? definitions : extents)[DimensionKey(name)].push_back(&child);
        }
        for (const auto& declaration : definitions)
        {
            CheckStop();
            const auto& key = declaration.first;
            WmsDimension dimension;
            const bool modern = document->version == WmsVersion::V130;
            const bool valid = ReadLocal([&]
                                         {
                                             Require(declaration.second.size() == 1);
                                             const auto& child = *declaration.second.front();
                                             dimension.name = Attribute(child, "name");
                                             dimension.units = Attribute(child, "units");
                                             dimension.unitSymbol = Attribute(child, "unitSymbol");
                                             Require(!Trim(dimension.units).empty());
                                             const auto confirmed = state.confirmedDefinitions.find(key);
                                             Require(confirmed == state.confirmedDefinitions.end() || (confirmed->second.units == dimension.units && confirmed->second.unitSymbol == dimension.unitSymbol));
                                             if (modern)
                                             {
                                                 FillExtent(child, dimension);
                                             }
                                             else
                                             {
                                                 const auto inherited = std::find_if(layer.dimensions.begin(), layer.dimensions.end(), [&](const WmsDimension& value)
                                                                                     {
                                                                                         return DimensionKey(value.name) == key;
                                                                                     });
                                                 if (inherited != layer.dimensions.end())
                                                 {
                                                     dimension.domain = inherited->domain;
                                                     dimension.defaultValue = inherited->defaultValue;
                                                     dimension.hasDefault = inherited->hasDefault;
                                                     dimension.current = inherited->current;
                                                     dimension.nearestValue = inherited->nearestValue;
                                                     dimension.multipleValues = inherited->multipleValues;
                                                 }
                                             }
                                         });
            if (!valid)
            {
                state.invalidDefinitions.insert(key);
                state.invalidExtents.insert(key);
                EraseDimension(layer, key);
                AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidLayerMetadata, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::Dimension);
                continue;
            }
            state.confirmedDefinitions[key] = {dimension.name, dimension.units, dimension.unitSymbol};
            state.invalidDefinitions.erase(key);
            if (modern)
            {
                state.invalidExtents.erase(key);
            }
            PutDimension(layer, std::move(dimension));
        }
        for (const auto& declaration : extents)
        {
            CheckStop();
            const auto& key = declaration.first;
            WmsDimension dimension;
            const bool valid = ReadLocal([&]
                                         {
                                             Require(declaration.second.size() == 1);
                                             const auto confirmed = state.confirmedDefinitions.find(key);
                                             Require(confirmed != state.confirmedDefinitions.end() && state.invalidDefinitions.count(key) == 0);
                                             dimension.name = confirmed->second.name;
                                             dimension.units = confirmed->second.units;
                                             dimension.unitSymbol = confirmed->second.unitSymbol;
                                             FillExtent(*declaration.second.front(), dimension);
                                         });
            if (!valid)
            {
                state.invalidExtents.insert(key);
                EraseDimension(layer, key);
                AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidLayerMetadata, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::Dimension);
                continue;
            }
            state.invalidExtents.erase(key);
            PutDimension(layer, std::move(dimension));
        }
    }
    void ReadGeographicBounds(const XmlNode& node, WmsLayerInfo& layer)
    {
        const auto name = document->version == WmsVersion::V130 ? "EX_GeographicBoundingBox" : "LatLonBoundingBox";
        const bool valid = ReadLocal([&]
                                     {
                                         const auto* const box = One(node, name);
                                         if (!box)
                                         {
                                             return;
                                         }
                                         layer.hasGeographicBounds = false;
                                         if (document->version == WmsVersion::V130)
                                         {
                                             layer.geographicBounds = {{Number(Text(*One(*box, "westBoundLongitude", true))), Number(Text(*One(*box, "southBoundLatitude", true))), Number(Text(*One(*box, "eastBoundLongitude", true))), Number(Text(*One(*box, "northBoundLatitude", true)))}};
                                         }
                                         else
                                         {
                                             layer.geographicBounds = {{Number(Attribute(*box, "minx")), Number(Attribute(*box, "miny")), Number(Attribute(*box, "maxx")), Number(Attribute(*box, "maxy"))}};
                                         }
                                         CheckBounds(layer.geographicBounds);
                                         Require(layer.geographicBounds[0] >= -180 && layer.geographicBounds[2] <= 180 && layer.geographicBounds[1] >= -90 && layer.geographicBounds[3] <= 90);
                                         layer.hasGeographicBounds = true;
                                     });
        if (!valid)
        {
            layer.hasGeographicBounds = false;
            layer.geographicBounds = {};
            AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidBounds, WmsDiagnosticAction::IgnoredField, WmsDiagnosticField::Bounds);
        }
    }
    void Layer(const XmlNode& node, const std::uint64_t parentId, const LayerState& parentState)
    {
        CheckStop();
        const auto allowance = NodeAllowance(node) + StateAllowance(parentState) + (parentId ? LayerAllowance(document->layers[static_cast<std::size_t>(parentId - 1)]) : 4096);
        const auto reserved = ledger.TryReserve(allowance);
        Require(reserved.IsSuccess(), StatusCode::ResourceExhausted);
        WmsLayerInfo layer;
        LayerState state = parentState;
        if (parentId)
        {
            const auto& parent = document->layers[static_cast<std::size_t>(parentId - 1)];
            layer.styles = parent.styles;
            WmsLayerAccess::SetCrsList(layer, WmsLayerAccess::GetCrsList(parent));
            layer.boundingBoxes = parent.boundingBoxes;
            layer.dimensions = parent.dimensions;
            layer.geographicBounds = parent.geographicBounds;
            layer.hasGeographicBounds = parent.hasGeographicBounds;
            layer.queryable = parent.queryable;
            layer.noSubsets = parent.noSubsets;
            layer.fixedWidth = parent.fixedWidth;
            layer.fixedHeight = parent.fixedHeight;
        }
        layer.layerId = document->layers.size() + 1;
        layer.parentLayerId = parentId;
        if (!ReadName(node, layer.name, false))
        {
            layer.metadataStatus = UnusableMetadata();
            AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidLayerMetadata, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::Name);
        }
        layer.title = ReadTitle(node, layer.name, layer.layerId);
        if (HasAttribute(node, "queryable") && !ReadLocal([&]
                                                        {
                                                            layer.queryable = Boolean(Attribute(node, "queryable"), document->version == WmsVersion::V130);
                                                        }))
        {
            layer.queryable = false;
            AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidLayerMetadata, WmsDiagnosticAction::IgnoredField, WmsDiagnosticField::RequestConstraint);
        }
        if (HasAttribute(node, "noSubsets"))
        {
            state.unknownNoSubsets = !ReadLocal([&]
                                               {
                                                   layer.noSubsets = Boolean(Attribute(node, "noSubsets"), document->version == WmsVersion::V130);
                                               });
            if (state.unknownNoSubsets)
            {
                layer.noSubsets = false;
                AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidLayerMetadata, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::RequestConstraint);
            }
        }
        ReadConstraint(node, "fixedWidth", layer.layerId, state.unknownFixedWidth, layer.fixedWidth);
        ReadConstraint(node, "fixedHeight", layer.layerId, state.unknownFixedHeight, layer.fixedHeight);
        std::set<std::string> localBoxes;
        std::set<std::string> localStyles;
        std::vector<std::string> localCrs;
        bool hasCrsDeclaration = false;
        bool invalidCrs = false;
        for (const auto childIndex : node.children)
        {
            CheckStop();
            const auto& child = input.nodes[childIndex];
            if (Is(child, document->version == WmsVersion::V130 ? "CRS" : "SRS"))
            {
                hasCrsDeclaration = true;
                if (!ReadLocal([&]
                               {
                                   const auto text = Text(child);
                                   Require(!text.empty());
                                   if (document->version == WmsVersion::V130)
                                   {
                                       localCrs.push_back(text);
                                   }
                                   else
                                   {
                                       std::istringstream words(text);
                                       words.imbue(std::locale::classic());
                                       std::string value;
                                       while (words >> value)
                                       {
                                           localCrs.push_back(value);
                                       }
                                   }
                               }))
                {
                    invalidCrs = true;
                    AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidLayerMetadata, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::Crs);
                }
            }
            else if (Is(child, "Style"))
            {
                ReadStyle(child, layer, localStyles);
            }
            else if (Is(child, "BoundingBox"))
            {
                ReadBox(child, layer, localBoxes);
            }
        }
        if (hasCrsDeclaration)
        {
            state.unknownCrs = invalidCrs;
        }
        ReadDimensions(node, layer, state);
        ReadGeographicBounds(node, layer);
        if (state.unknownCrs && parentState.unknownCrs)
        {
            AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidInheritedMetadata, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::Crs);
        }
        if ((state.unknownNoSubsets && parentState.unknownNoSubsets) || (state.unknownFixedWidth && parentState.unknownFixedWidth) || (state.unknownFixedHeight && parentState.unknownFixedHeight))
        {
            AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidInheritedMetadata, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::RequestConstraint);
        }
        const bool inheritedDimension = std::any_of(parentState.invalidDefinitions.begin(), parentState.invalidDefinitions.end(), [&](const std::string& key)
                                                    {
                                                        return state.invalidDefinitions.count(key) != 0;
                                                    }) || std::any_of(parentState.invalidExtents.begin(), parentState.invalidExtents.end(), [&](const std::string& key)
                                                                     {
                                                                         return state.invalidExtents.count(key) != 0;
                                                                     });
        if (inheritedDimension || (state.unknownDimensionName && parentState.unknownDimensionName))
        {
            AddDiagnostic(layer.layerId, WmsDiagnosticCode::InvalidInheritedMetadata, WmsDiagnosticAction::DisabledCandidate, WmsDiagnosticField::Dimension);
        }
        if (state.unknownCrs || state.HasUnknownConstraints() || state.HasUnknownDimensions())
        {
            layer.metadataStatus = UnusableMetadata();
        }
        const auto interned = crsPool.Intern(WmsLayerAccess::GetCrsList(layer), localCrs);
        Require(interned.IsSuccess(), interned.GetStatus().GetCode());
        WmsLayerAccess::SetCrsList(layer, *interned.GetValue());
        const auto counted = crsPool.CountUnits(layer.styles.size() + layer.boundingBoxes.size() + layer.dimensions.size() + state.confirmedDefinitions.size() + state.invalidDefinitions.size() + state.invalidExtents.size());
        Require(counted.IsSuccess(), counted.GetCode());
        const auto layerId = layer.layerId;
        document->layerLeases.push_back(*reserved.GetValue());
        document->layers.push_back(std::move(layer));
        for (const auto child : node.children)
        {
            if (Is(input.nodes[child], "Layer"))
            {
                Layer(input.nodes[child], layerId, state);
            }
        }
    }
    const CapabilitiesXmlDocument& input;
    BudgetLedger ledger;
    const WorkContext& context;
    const BudgetLimits& limits;
    WmsCrsPool crsPool;
    std::string prefix;
    std::shared_ptr<WmsDocument> document;
    std::map<std::tuple<std::uint64_t, WmsDiagnosticCode, WmsDiagnosticAction, WmsDiagnosticField, WmsDiagnosticSeverity>, std::size_t> diagnosticIndex;
};
} // namespace

ParsedDocument InterpretCapabilities(const CapabilitiesXmlDocument& input, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    try
    {
        DocumentBuilder builder(input, std::move(ledger), context, limits);
        return ParsedDocument::Success(builder.Build());
    }
    catch (const ParseFailure& error)
    {
        return ParsedDocument::Failure(Status::Error(error.code, OperationStage::Processing, "WMS capabilities could not be interpreted"));
    }
    catch (const std::bad_alloc&)
    {
        return ParsedDocument::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "WMS capabilities allocation was refused"));
    }
}
} // namespace detail
} // namespace mapweaver
