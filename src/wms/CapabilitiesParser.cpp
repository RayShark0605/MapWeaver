#include "CapabilitiesParser.h"
#include "CapabilitiesInterpreter.h"
#include "../http/NativeMemory.h"
#include <expat.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <new>

namespace mapweaver
{
namespace detail
{
namespace
{
using ParsedDocument = Result<std::shared_ptr<const WmsDocument>>;
constexpr std::size_t numFieldBytes = 65536;
const std::string xmlBase = "http://www.w3.org/XML/1998/namespace\x1f"
                            "base";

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
struct alignas(std::max_align_t) XmlAllocation
{
    std::size_t numBytes;
};
void* XMLCALL AllocateXml(const std::size_t numBytes) noexcept
{
    if (numBytes > std::numeric_limits<std::size_t>::max() - sizeof(XmlAllocation))
    {
        return nullptr;
    }
    auto* const allocation = static_cast<XmlAllocation*>(AllocateNativeBytes(numBytes + sizeof(XmlAllocation)));
    if (!allocation)
    {
        return nullptr;
    }
    new (allocation) XmlAllocation{numBytes};
    return allocation + 1;
}
void XMLCALL FreeXml(void* memory) noexcept
{
    if (memory)
    {
        FreeNativeBytes(static_cast<XmlAllocation*>(memory) - 1);
    }
}
void* XMLCALL ReallocateXml(void* memory, const std::size_t numBytes) noexcept
{
    if (!memory)
    {
        return AllocateXml(numBytes);
    }
    if (numBytes == 0)
    {
        FreeXml(memory);
        return nullptr;
    }
    void* const replacement = AllocateXml(numBytes);
    if (replacement)
    {
        const auto* const previous = static_cast<XmlAllocation*>(memory) - 1;
        std::memcpy(replacement, memory, std::min(numBytes, previous->numBytes));
        FreeXml(memory);
    }
    return replacement;
}

struct XmlInput : CapabilitiesXmlDocument
{
    XML_Parser parser = nullptr;
    XmlVector<std::size_t> stack;
    const BudgetLimits& limits;
    const WorkContext& context;
    bool identify = false;
    StatusCode failure = StatusCode::Ok;
    std::uint64_t numTraversed = 0;

    XmlInput(const BudgetLimits& limits, const WorkContext& context)
        : limits(limits), context(context)
    {
    }
    ~XmlInput()
    {
        if (parser)
        {
            XML_ParserFree(parser);
        }
    }
    void Stop(const StatusCode code) noexcept
    {
        if (failure == StatusCode::Ok)
        {
            failure = code;
        }
        XML_StopParser(parser, XML_FALSE);
    }
    void Count(const std::size_t count)
    {
        Require(count <= limits.numTraversalNodes && numTraversed <= limits.numTraversalNodes - count, StatusCode::ResourceExhausted);
        numTraversed += count;
    }
    template <class Function>
    void Invoke(Function function) noexcept
    {
        if (failure != StatusCode::Ok)
        {
            return;
        }
        try
        {
            if (context.IsStopRequested())
            {
                Stop(context.GetStopStatus().GetCode());
                return;
            }
            function();
        }
        catch (const ParseFailure& error)
        {
            Stop(error.code);
        }
        catch (const std::bad_alloc&)
        {
            Stop(StatusCode::ResourceExhausted);
        }
        catch (...)
        {
            Stop(StatusCode::InternalError);
        }
    }
};
void XMLCALL StartElement(void* user, const XML_Char* name, const XML_Char** attributes) noexcept
{
    auto& input = *static_cast<XmlInput*>(user);
    input.Invoke([&]
                 {
                     input.Count(1);
                     Require(input.stack.size() < input.limits.numTraversalDepth, StatusCode::ResourceExhausted);
                     // 有限后端安全深度不是放宽运行时预算的隐式许可。
                     Require(input.stack.size() < 256, StatusCode::UnsupportedInput);
                     Require(std::strlen(name) <= numFieldBytes, StatusCode::ResourceExhausted);
                     XmlNode node;
                     node.name = name;
                     for (std::size_t index = 0; attributes[index]; index += 2)
                     {
                         input.Count(1);
                         Require(std::strlen(attributes[index]) <= numFieldBytes && std::strlen(attributes[index + 1]) <= numFieldBytes, StatusCode::ResourceExhausted);
                         // 尚未实现XML Base的嵌套基址语义；不能忽略它后请求错误端点。
                         Require(attributes[index] != xmlBase, StatusCode::UnsupportedInput);
                         node.attributes.emplace_back(attributes[index], attributes[index + 1]);
                     }
                     const auto index = input.nodes.size();
                     if (!input.stack.empty())
                     {
                         input.nodes[input.stack.back()].children.push_back(index);
                     }
                     input.nodes.push_back(std::move(node));
                     input.stack.push_back(index);
                 });
}
void XMLCALL EndElement(void* user, const XML_Char*) noexcept
{
    auto& input = *static_cast<XmlInput*>(user);
    input.Invoke([&]
                 {
                     input.stack.pop_back();
                 });
}
void XMLCALL CharacterData(void* user, const XML_Char* text, const int numBytes) noexcept
{
    auto& input = *static_cast<XmlInput*>(user);
    input.Invoke([&]
                 {
                     if (input.stack.empty())
                     {
                         return;
                     }
                     auto& value = input.nodes[input.stack.back()].text;
                     Require(static_cast<std::size_t>(numBytes) <= numFieldBytes - value.size(), StatusCode::ResourceExhausted);
                     value.append(text, static_cast<std::size_t>(numBytes));
                 });
}
void XMLCALL Doctype(void* user, const XML_Char* name, const XML_Char*, const XML_Char*, int) noexcept
{
    auto& input = *static_cast<XmlInput*>(user);
    input.Invoke([&]
                 {
                     input.Count(1);
                     Require(!input.identify, StatusCode::UnsupportedInput);
                     Require(std::strlen(name) <= numFieldBytes, StatusCode::ResourceExhausted);
                     input.doctype = name;
                 });
}
void XMLCALL ElementDeclaration(void* user, const XML_Char* name, XML_Content* model) noexcept
{
    auto& input = *static_cast<XmlInput*>(user);
    input.Invoke([&]
                 {
                     input.Count(1);
                     Require(input.doctype == "WMT_MS_Capabilities" && !input.safeVendorDoctype && std::strcmp(name, "VendorSpecificCapabilities") == 0 && model && model->type == XML_CTYPE_EMPTY && model->quant == XML_CQUANT_NONE && model->numchildren == 0, StatusCode::UnsupportedInput);
                     input.safeVendorDoctype = true;
                 });
    // Invoke内部无异常越界，失败/取消时仍必须释放Expat交付的模型。
    XML_FreeContentModel(input.parser, model);
}
void XMLCALL AttributeDeclaration(void* user, const XML_Char*, const XML_Char*, const XML_Char*, const XML_Char*, int) noexcept
{
    static_cast<XmlInput*>(user)->Stop(StatusCode::UnsupportedInput);
}
void XMLCALL NotationDeclaration(void* user, const XML_Char*, const XML_Char*, const XML_Char*, const XML_Char*) noexcept
{
    static_cast<XmlInput*>(user)->Stop(StatusCode::UnsupportedInput);
}
void XMLCALL Entity(void* user, const XML_Char*, int, const XML_Char*, int, const XML_Char*, const XML_Char*, const XML_Char*, const XML_Char*) noexcept
{
    static_cast<XmlInput*>(user)->Stop(StatusCode::UnsupportedInput);
}
void XMLCALL SkippedEntity(void* user, const XML_Char*, int) noexcept
{
    static_cast<XmlInput*>(user)->Stop(StatusCode::UnsupportedInput);
}
int XMLCALL ExternalEntity(XML_Parser parser, const XML_Char*, const XML_Char*, const XML_Char*, const XML_Char*) noexcept
{
    static_cast<XmlInput*>(XML_GetUserData(parser))->Stop(StatusCode::UnsupportedInput);
    return XML_STATUS_ERROR;
}
void XMLCALL EncodingDeclaration(void* user, const XML_Char*, const XML_Char* encoding, int) noexcept
{
    auto& input = *static_cast<XmlInput*>(user);
    input.Invoke([&]
    {
        std::string name = encoding ? encoding : "UTF-8";
        std::transform(name.begin(), name.end(), name.begin(), [](const char value)
        {
            return value >= 'a' && value <= 'z' ? static_cast<char>(value - 'a' + 'A') : value;
        });
        Require(name == "UTF-8" || name == "US-ASCII", StatusCode::UnsupportedInput);
    });
}
template <class Output, class Consumer>
Output ParseWmsXml(const std::uint8_t* body, const std::size_t numBytes, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, bool identify, Consumer consume)
{
    const auto failed = [](const StatusCode code)
    {
        return Output::Failure(Status::Error(code, OperationStage::Processing, "WMS XML could not be interpreted within its input and resource contract"));
    };
    if (!body || numBytes == 0)
    {
        return failed(StatusCode::InvalidCapabilities);
    }
    if (numBytes > limits.numMetadataBytes)
    {
        return failed(StatusCode::ResourceExhausted);
    }
    try
    {
        // 小量控制对象预留；XML树及Expat块均由同一原生域按真实分配计量。
        const auto reserved = ledger.TryReserve(65536);
        if (!reserved.IsSuccess())
        {
            return Output::Failure(reserved.GetStatus());
        }
        const auto domain = std::make_shared<NativeMemoryDomain>(ledger);
        const NativeMemoryScope scope(domain);
        XmlInput input(limits, context);
        const XML_Memory_Handling_Suite memory{AllocateXml, ReallocateXml, FreeXml};
        const XML_Char separator = '\x1f';
        input.parser = XML_ParserCreate_MM(nullptr, &memory, &separator);
        if (!input.parser)
        {
            return failed(StatusCode::ResourceExhausted);
        }
        input.identify = identify;
        XML_SetUserData(input.parser, &input);
        if (identify)
        {
            XML_SetXmlDeclHandler(input.parser, EncodingDeclaration);
        }
        XML_SetElementHandler(input.parser, StartElement, EndElement);
        XML_SetCharacterDataHandler(input.parser, CharacterData);
        XML_SetStartDoctypeDeclHandler(input.parser, Doctype);
        XML_SetElementDeclHandler(input.parser, ElementDeclaration);
        XML_SetAttlistDeclHandler(input.parser, AttributeDeclaration);
        XML_SetNotationDeclHandler(input.parser, NotationDeclaration);
        XML_SetEntityDeclHandler(input.parser, Entity);
        XML_SetSkippedEntityHandler(input.parser, SkippedEntity);
        XML_SetExternalEntityRefHandler(input.parser, ExternalEntity);
        Require(XML_SetParamEntityParsing(input.parser, XML_PARAM_ENTITY_PARSING_NEVER) != 0, StatusCode::InternalError);
        Require(XML_SetReparseDeferralEnabled(input.parser, XML_TRUE) == XML_TRUE, StatusCode::InternalError);
        for (std::size_t offset = 0; offset < numBytes;)
        {
            if (context.IsStopRequested())
            {
                return Output::Failure(context.GetStopStatus());
            }
            const auto count = std::min<std::size_t>(4096, numBytes - offset);
            const auto status = XML_Parse(input.parser, reinterpret_cast<const char*>(body + offset), static_cast<int>(count), offset + count == numBytes);
            if (status == XML_STATUS_ERROR)
            {
                return failed(input.failure != StatusCode::Ok ? input.failure : domain->exhausted.load() || XML_GetErrorCode(input.parser) == XML_ERROR_NO_MEMORY ? StatusCode::ResourceExhausted
                                                                                                                                                                  : StatusCode::InvalidCapabilities);
            }
            offset += count;
        }
        return consume(input);
    }
    catch (const ParseFailure& error)
    {
        return failed(error.code);
    }
    catch (const std::bad_alloc&)
    {
        return failed(StatusCode::ResourceExhausted);
    }
    catch (...)
    {
        return failed(StatusCode::InternalError);
    }
}
} // namespace
ParsedDocument ParseCapabilities(const std::uint8_t* body, const std::size_t numBytes, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    return ParseWmsXml<ParsedDocument>(body, numBytes, ledger, context, limits, false, [&](const CapabilitiesXmlDocument& input)
    {
        return InterpretCapabilities(input, ledger, context, limits);
    });
}
Status ReadInfoXml(const std::string& text, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, const std::function<Status(const CapabilitiesXmlDocument&)>& consume)
{
    const auto result = ParseWmsXml<Result<bool>>(reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), ledger, context, limits, true, [&](const CapabilitiesXmlDocument& input)
    {
        const auto status = consume(input);
        return status.IsSuccess() ? Result<bool>::Success(true) : Result<bool>::Failure(status);
    });
    return result.GetStatus().GetCode() == StatusCode::InvalidCapabilities ? Status::Error(StatusCode::UnexpectedResponse, OperationStage::Processing, "点选 XML 正文不完整或有歧义") : result.GetStatus();
}
Status ReadOgcXml(const std::uint8_t* bytes, const std::size_t size, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, const std::function<Status(const CapabilitiesXmlDocument&)>& consume)
{
    const auto result = ParseWmsXml<Result<bool>>(bytes, size, ledger, context, limits, false, [&](const CapabilitiesXmlDocument& input)
    {
        const auto status = input.doctype.empty() ? consume(input) : Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, "该能力文档包含不支持的 DTD");
        return status.IsSuccess() ? Result<bool>::Success(true) : Result<bool>::Failure(status);
    });
    return result.GetStatus();
}
} // namespace detail
} // namespace mapweaver
