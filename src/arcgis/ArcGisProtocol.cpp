#include "ArcGisProvider.h"
#include "../crs/CrsResolver.h"
#include "../http/UrlPolicy.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <set>
#include <sstream>

namespace mapweaver
{
namespace detail
{
Status ArcGisError(const StatusCode code, const char* message)
{
    return Status::Error(code, OperationStage::Processing, message);
}
std::string ArcAsciiLower(std::string value)
{
    for (auto& ch : value)
    {
        if (ch >= 'A' && ch <= 'Z')
        {
            ch = static_cast<char>(ch + 'a' - 'A');
        }
    }
    return value;
}
std::string ArcMediaType(const std::string& format)
{
    const auto code = ArcAsciiLower(format);
    if (code == "png" || code == "png8" || code == "png24" || code == "png32")
    {
        return "image/png";
    }
    if (code == "gif")
    {
        return "image/gif";
    }
    if (code == "bmp")
    {
        return "image/bmp";
    }
    if (code == "tiff")
    {
        return "image/tiff";
    }
    return code == "jpeg" || code == "jpg" ? "image/jpeg" : std::string();
}
bool ArcSupportsFormat(const std::string& format)
{
    const auto value = ArcAsciiLower(format);
    return value == "mixed" || value == "jpgpng" || !ArcMediaType(value).empty();
}
bool ArcInterval(const ArcGisBox& bounds)
{
    return std::all_of(bounds.begin(), bounds.end(), [](double value) { return std::isfinite(value); }) && bounds[0] < bounds[2] && bounds[1] < bounds[3];
}
bool ArcReadBox(const servicejson::Tree& tree, const servicejson::Node& object, ArcGisBox& bounds)
{
    return tree.Number(object, "xmin", bounds[0]) && tree.Number(object, "ymin", bounds[1]) && tree.Number(object, "xmax", bounds[2]) && tree.Number(object, "ymax", bounds[3]) && ArcInterval(bounds);
}
std::string ArcNumber(const double value)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(std::numeric_limits<double>::max_digits10) << value;
    return stream.str();
}
std::string ArcBoundsText(const ArcGisBox& bounds)
{
    return ArcNumber(bounds[0]) + "," + ArcNumber(bounds[1]) + "," + ArcNumber(bounds[2]) + "," + ArcNumber(bounds[3]);
}
std::string ArcEncode(const std::string& text)
{
    const char* digits = "0123456789ABCDEF";
    std::string result;
    for (const unsigned char ch : text)
    {
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '.' || ch == '_' || ch == '~')
        {
            result.push_back(static_cast<char>(ch));
        }
        else
        {
            result.push_back('%');
            result.push_back(digits[ch >> 4]);
            result.push_back(digits[ch & 15]);
        }
    }
    return result;
}
namespace
{
std::string Decoded(const std::string& input)
{
    // 此函数只接收已通过 ValidateUrl 百分号语法检查的字符串。
    const auto hex = [](unsigned char ch) { return ch <= '9' ? ch - '0' : (ch | 32) - 'a' + 10; };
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
}
Result<std::string> ArcUrl(const std::string& base, const std::string& encodedSuffix, const ArcGisParams& parameters, const bool allowHttp)
{
    using Output = Result<std::string>;
    const auto original = ValidateUrl(base, allowHttp);
    if (!original.IsSuccess())
    {
        return Output::Failure(original.GetStatus());
    }
    const auto& url = original.GetValue()->value;
    const auto query = url.find('?');
    std::string result = url.substr(0, query);
    if (!encodedSuffix.empty())
    {
        if (result.back() != '/')
        {
            result += '/';
        }
        result += encodedSuffix;
    }
    bool first = true, formatSeen = false;
    const auto add = [&](const std::string& pair) { result += first ? '?' : '&'; result += pair; first = false; };
    for (std::size_t start = query == std::string::npos ? url.size() : query + 1; start < url.size();)
    {
        const auto next = url.find_first_of("&;", start);
        const auto pair = url.substr(start, next == std::string::npos ? next : next - start);
        const auto equal = pair.find('=');
        const auto key = ArcAsciiLower(Decoded(pair.substr(0, equal)));
        if (key == "f")
        {
            const auto val = equal == std::string::npos ? std::string() : ArcAsciiLower(Decoded(pair.substr(equal + 1)));
            if (formatSeen || (val != "json" && val != "pjson"))
            {
                return Output::Failure(ArcGisError(StatusCode::InvalidArgument, "ArcGIS 地址的响应格式不明确或与 JSON 冲突"));
            }
            formatSeen = true;
        }
        else if (key == "time")
        {
            return Output::Failure(ArcGisError(StatusCode::InvalidArgument, "不要在 ArcGIS 服务入口附加 time；请在支持时间的动态图层上选择时刻"));
        }
        else if (key == "compressionquality" || key == "compression" || key == "dpi")
        {
            return Output::Failure(ArcGisError(StatusCode::InvalidArgument, "请在对应的图层或连接选项中设置制图 DPI 或压缩质量，不要把它固定在目录、瓦片及点查共用的服务入口"));
        }
        else if (std::any_of(parameters.begin(), parameters.end(), [&](const ArcGisParams::value_type& item) { return key == ArcAsciiLower(item.first); }))
        {
            return Output::Failure(ArcGisError(StatusCode::InvalidArgument, "ArcGIS 地址包含与本次操作重复的参数"));
        }
        else if (!pair.empty())
        {
            add(pair);
        }
        start = next == std::string::npos ? url.size() : next + 1;
    }
    for (const auto& item : parameters)
    {
        add(ArcEncode(item.first) + "=" + ArcEncode(item.second));
    }
    const auto actual = ValidateUrl(result, allowHttp);
    return actual.IsSuccess() ? Output::Success(actual.GetValue()->value) : Output::Failure(actual.GetStatus());
}
Status ArcReadJson(const HttpResponse& response, servicejson::Tree& tree, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, bool* exceededInputLimit)
{
    if (exceededInputLimit)
    {
        *exceededInputLimit = false;
    }
    const auto mime = ArcAsciiLower(response.contentType.substr(0, response.contentType.find(';')));
    const auto first = mime.find_first_not_of(" \t");
    const auto type = first == std::string::npos ? std::string() : mime.substr(first, mime.find_last_not_of(" \t") - first + 1);
    if (!response.body || (type != "application/json" && type != "text/plain" && type != "text/json" && type != "text/javascript" && type != "application/javascript"))
    {
        return ArcGisError(StatusCode::UnexpectedResponse, "ArcGIS 未返回 JSON 元数据");
    }
    const auto status = tree.Parse(response.body->GetData(), response.body->GetNumBytes(), context, limits, &ledger, exceededInputLimit);
    if (!status.IsSuccess())
    {
        return status;
    }
    const auto& root = tree.nodes.front();
    if (root.kind != servicejson::Kind::Object)
    {
        return ArcGisError(StatusCode::UnexpectedResponse, "ArcGIS 根响应不是对象");
    }
    if (const auto* error = tree.Field(root, "error"))
    {
        std::int64_t code = 0;
        if (!tree.Integer(*error, "code", code))
        {
            return ArcGisError(StatusCode::UnexpectedResponse, "ArcGIS 错误响应缺少合法代码");
        }
        const auto statusCode = response.resourceIdentitySent && (code == 498 || code == 499) ? StatusCode::OriginAuthenticationFailed : StatusCode::ServiceException;
        return Status::Error(statusCode, OperationStage::Processing, "ArcGIS 服务异常（" + std::to_string(code) + "）");
    }
    return Status::Ok();
}
ArcGisCrsResult ArcResolveCrs(const servicejson::Tree& tree, const servicejson::Node& reference, CrsBatch& batch, std::string& parameter)
{
    using Output = ArcGisCrsResult;
    const auto invalid = [] { return Output::Failure(ArcGisError(StatusCode::InvalidCrs, "ArcGIS 空间参考未能唯一解释")); };
    if (tree.Field(reference, "vcsWkid") || tree.Field(reference, "latestVcsWkid"))
    {
        return Output::Failure(ArcGisError(StatusCode::UnsupportedInput, "当前二维地图不能忽略显式的垂直空间参考"));
    }
    std::int64_t latest = 0, older = 0;
    if ((tree.Field(reference, "latestWkid") && !tree.Integer(reference, "latestWkid", latest)) || (tree.Field(reference, "wkid") && !tree.Integer(reference, "wkid", older)) || latest < 0 || older < 0 || latest > INT32_MAX || older > INT32_MAX)
    {
        return invalid();
    }
    const auto byId = [&](std::int64_t id)
    {
        // Esri 明确的历史号迁移；固定库的 deprecation 表也指向同一个 EPSG 后继。
        const auto code = std::to_string(id == 102100 ? 3857 : id);
        const auto epsg = CrsResolver::ResolveInBatch({CrsDialect::Authority, "EPSG:" + code}, batch);
        return epsg.IsSuccess() || epsg.GetStatus().GetCode() != StatusCode::InvalidCrs ? epsg : CrsResolver::ResolveInBatch({CrsDialect::Authority, "ESRI:" + code}, batch);
    };
    const auto equivalent = [](const CrsSnapshot& first, const std::shared_ptr<const CrsSnapshot>& second)
    {
        if (first.GetCanonicalWkt() == second->GetCanonicalWkt())
        {
            return true;
        }
        const auto mapping = second->GetDefaultDisplayMapping();
        return mapping.IsSuccess() && PlanDirectGrid(first, {second, {1, 1, {{0, 1, 0, 1, 0, -1}}}, *mapping.GetValue()}).IsSuccess();
    };
    auto chosen = invalid();
    for (const auto code : {latest, older})
    {
        if (!code || (chosen.IsSuccess() && code == latest))
        {
            continue;
        }
        const auto crs = byId(code);
        if (!crs.IsSuccess())
        {
            if (crs.GetStatus().GetCode() != StatusCode::InvalidCrs)
            {
                return crs;
            }
            return invalid();
        }
        if (chosen.IsSuccess() && !equivalent(**chosen.GetValue(), *crs.GetValue()))
        {
            return invalid();
        }
        if (!chosen.IsSuccess())
        {
            chosen = crs;
            parameter = std::to_string(code);
        }
    }
    for (const auto field : {"wkt2", "wkt"})
    {
        const auto wkt = tree.String(reference, field);
        if (wkt.empty())
        {
            continue;
        }
        const auto crs = CrsResolver::ResolveInBatch({CrsDialect::Wkt, wkt}, batch);
        if (!crs.IsSuccess() || (chosen.IsSuccess() && !equivalent(**chosen.GetValue(), *crs.GetValue())))
        {
            return crs.IsSuccess() ? invalid() : crs;
        }
        if (!chosen.IsSuccess())
        {
            chosen = crs;
            parameter = std::string("{\"") + field + "\":" + servicejson::Tree::Quote(wkt) + "}";
        }
    }
    return chosen;
}
}
}
