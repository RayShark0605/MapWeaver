#include "XyzTemplate.h"
#include "../http/UrlPolicy.h"
#include <algorithm>
#include <map>
#include <set>

namespace mapweaver
{
namespace detail
{
namespace
{
Status Invalid(const char* message)
{
    return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, message);
}
bool Letter(const char character)
{
    return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z');
}
bool Digit(const char character)
{
    return character >= '0' && character <= '9';
}
bool ValidSubdomain(const std::string& value)
{
    if (value.empty() || value.size() > 253 || value.front() == '.' || value.back() == '.')
    {
        return false;
    }
    for (std::size_t start = 0; start < value.size();)
    {
        const auto delimiter = value.find('.', start);
        const auto end = delimiter == std::string::npos ? value.size() : delimiter;
        if (end == start || end - start > 63 || value[start] == '-' || value[end - 1] == '-' || !std::all_of(value.begin() + start, value.begin() + end, [](const char character)
                                                                                                             {
                                                                                                                 return Letter(character) || Digit(character) || character == '-';
                                                                                                             }))
        {
            return false;
        }
        start = end + 1;
    }
    return true;
}
bool QueryValueAt(const std::string& input, const std::size_t offset, const std::size_t question)
{
    if (question == std::string::npos || offset < question)
    {
        return true;
    }
    const auto separator = input.find_last_of("&;", offset);
    const auto start = separator == std::string::npos || separator < question ? question + 1 : separator + 1;
    const auto equals = input.find('=', start);
    return equals != std::string::npos && equals < offset;
}
}
Result<std::shared_ptr<const XyzTemplatePlan>> CompileXyzTemplate(const XyzSourceSpec& spec)
{
    using Output = Result<std::shared_ptr<const XyzTemplatePlan>>;
    const auto& input = spec.urlTemplate;
    const auto scheme = input.find("://");
    const auto authorityEnd = scheme == std::string::npos ? std::string::npos : input.find_first_of("/?", scheme + 3);
    if (authorityEnd == std::string::npos || spec.subdomains.size() > 128 || spec.constants.size() > 128)
    {
        return Output::Failure(Invalid("XYZ 模板地址、子域或常量数量无效"));
    }
    std::size_t longestDomain = 0;
    std::set<std::string> domains;
    for (const auto& domain : spec.subdomains)
    {
        if (!ValidSubdomain(domain) || !domains.insert(domain).second)
        {
            return Output::Failure(Invalid("XYZ 子域必须是明确且不重复的主机标签，不能包含端口、路径或登录信息"));
        }
        longestDomain = std::max(longestDomain, domain.size());
    }
    std::map<std::string, std::string> constants;
    std::set<std::string> usedConstants;
    for (const auto& entry : spec.constants)
    {
        const auto& name = entry.first;
        if (name.empty() || name.size() > 64 || (!Letter(name.front()) && name.front() != '_') || !std::all_of(name.begin(), name.end(), [](const char character)
                                                                                                               {
                                                                                                                   return Letter(character) || Digit(character) || character == '-' || character == '_';
                                                                                                               }) ||
            name == "x" || name == "y" || name == "z" || name == "s" || constants.count(name) || entry.second.size() > 65536 || !IsUriComponentText(entry.second))
        {
            return Output::Failure(Invalid("XYZ 常量名称重复、被保留，或值不是可用的文字组件"));
        }
        auto& encoded = constants[name];
        AppendUriComponent(encoded, entry.second);
        if (encoded.size() > 65536)
        {
            return Output::Failure(Invalid("XYZ 编码后的常量过长"));
        }
    }
    const auto plan = std::make_shared<XyzTemplatePlan>();
    plan->parts.reserve(1 + 2 * static_cast<std::size_t>(std::count(input.begin(), input.end(), '{')));
    const auto add = [&](const XyzPartKind kind, const std::string& value, const std::size_t maxSize)
    {
        if (maxSize > 65536 - plan->maxUrlBytes)
        {
            return false;
        }
        plan->maxUrlBytes += maxSize;
        if (kind == XyzPartKind::Text && !plan->parts.empty() && plan->parts.back().kind == kind)
        {
            plan->parts.back().text += value;
        }
        else
        {
            plan->parts.push_back({kind, value});
        }
        return true;
    };
    bool zoom = false, column = false, row = false, domain = false;
    const auto question = input.find('?');
    for (std::size_t index = 0; index < input.size();)
    {
        const auto begin = input.find_first_of("{}", index);
        const auto stop = begin == std::string::npos ? input.size() : begin;
        if (stop != index && !add(XyzPartKind::Text, input.substr(index, stop - index), stop - index))
        {
            return Output::Failure(Invalid("XYZ 展开地址超过上限"));
        }
        if (begin == std::string::npos)
        {
            break;
        }
        const auto end = input.find('}', begin + 1);
        if (input[begin] != '{' || end == std::string::npos || end - begin > 65)
        {
            return Output::Failure(Invalid("XYZ 占位符括号不匹配"));
        }
        const auto token = input.substr(begin + 1, end - begin - 1);
        XyzPartKind kind = XyzPartKind::Text;
        std::string text;
        std::size_t maximum = 10;
        if (token == "s")
        {
            if (!longestDomain || begin < scheme + 3 || end >= authorityEnd || (begin != scheme + 3 && input[begin - 1] != '.') || (end + 1 != authorityEnd && input[end + 1] != '.' && input[end + 1] != ':'))
            {
                return Output::Failure(Invalid("XYZ 的 {s} 只可使用明确清单替换主机标签"));
            }
            domain = true;
            kind = XyzPartKind::Subdomain;
            maximum = longestDomain;
        }
        else
        {
            if (begin < authorityEnd || !QueryValueAt(input, begin, question))
            {
                return Output::Failure(Invalid("XYZ 坐标或常量只能出现在路径或查询值中"));
            }
            if (token == "z")
            {
                kind = XyzPartKind::Zoom;
                zoom = true;
            }
            else if (token == "x")
            {
                kind = XyzPartKind::Column;
                column = true;
            }
            else if (token == "y" || token == "-y")
            {
                kind = token == "y" ? XyzPartKind::Row : XyzPartKind::ReverseRow;
                row = true;
            }
            else
            {
                const auto found = constants.find(token);
                if (found == constants.end() || (begin < question && (found->second == "." || found->second == "..")))
                {
                    return Output::Failure(Invalid("XYZ 模板含未声明的常量或无效路径值"));
                }
                text = found->second;
                maximum = text.size();
                usedConstants.insert(token);
            }
        }
        if (!add(kind, text, maximum))
        {
            return Output::Failure(Invalid("XYZ 展开地址超过上限"));
        }
        index = end + 1;
    }
    if (!zoom || !column || !row || (domain != !spec.subdomains.empty()) || usedConstants.size() != constants.size())
    {
        return Output::Failure(Invalid("XYZ 缺少 z/x/y，或已配置的子域、常量没有在模板中使用"));
    }
    return Output::Success(plan);
}
Result<std::string> ExpandXyzTemplate(const XyzSourceSpec& spec, const XyzTemplatePlan& plan, const TileMatrix& level, const std::uint32_t column, const std::uint32_t row)
{
    using Output = Result<std::string>;
    if (column >= level.matrixWidth || row >= level.matrixHeight)
    {
        return Output::Failure(Invalid("XYZ 行列超出当前矩阵"));
    }
    std::string url;
    url.reserve(plan.maxUrlBytes);
    for (const auto& part : plan.parts)
    {
        switch (part.kind)
        {
        case XyzPartKind::Text:
            url += part.text;
            break;
        case XyzPartKind::Zoom:
            url += level.identifier;
            break;
        case XyzPartKind::Column:
            url += std::to_string(column);
            break;
        case XyzPartKind::Row:
            url += std::to_string(row);
            break;
        case XyzPartKind::ReverseRow:
            url += std::to_string(level.matrixHeight - 1 - row);
            break;
        case XyzPartKind::Subdomain:
            url += spec.subdomains[(static_cast<std::uint64_t>(column) + row) % spec.subdomains.size()];
            break;
        }
    }
    const auto checked = ValidateUrl(url, spec.allowHttp);
    return checked.IsSuccess() ? Output::Success(checked.GetValue()->value) : Output::Failure(checked.GetStatus());
}
}
}
