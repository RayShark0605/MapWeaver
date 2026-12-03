#include "UrlPolicy.h"

#include <algorithm>
#include <set>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

namespace mapweaver
{
namespace detail
{
namespace
{
Status UrlFailure()
{
    return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "Anonymous HTTP URL violates the explicit access policy");
}
std::string LowerAscii(std::string text)
{
    for (auto& character : text)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character + ('a' - 'A'));
        }
    }
    return text;
}
int HexDigit(const unsigned char character) noexcept
{
    if (character >= '0' && character <= '9')
    {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f')
    {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F')
    {
        return character - 'A' + 10;
    }
    return -1;
}
bool IsValidUtf8(const std::string& text) noexcept
{
    std::uint32_t codePoint = 0;
    std::uint32_t minimum = 0;
    unsigned remaining = 0;
    for (const unsigned char character : text)
    {
        if (remaining != 0)
        {
            if ((character & 0xc0) != 0x80)
            {
                return false;
            }
            codePoint = (codePoint << 6) | (character & 0x3f);
            remaining--;
            if (remaining == 0 && (codePoint < minimum || codePoint > 0x10ffff || (codePoint >= 0xd800 && codePoint <= 0xdfff)))
            {
                return false;
            }
        }
        else if (character >= 0x80)
        {
            remaining = character >= 0xc2 && character <= 0xdf ? 1 : character >= 0xe0 && character <= 0xef ? 2 : character >= 0xf0 && character <= 0xf4 ? 3 : 0;
            if (remaining == 0)
            {
                return false;
            }
            codePoint = character & (remaining == 1 ? 0x1f : remaining == 2 ? 0x0f : 0x07);
            minimum = remaining == 1 ? 0x80 : remaining == 2 ? 0x800 : 0x10000;
        }
    }
    return remaining == 0;
}
bool HasSafeCharacters(const std::string& text)
{
    if (!IsValidUtf8(text))
    {
        return false;
    }
    for (std::size_t index = 0; index < text.size(); index++)
    {
        const auto character = static_cast<unsigned char>(text[index]);
        if (character <= 0x20 || character == 0x7f || character == '\\' || character == '#')
        {
            return false;
        }
        if (character == '%')
        {
            if (index + 2 >= text.size() || HexDigit(text[index + 1]) < 0 || HexDigit(text[index + 2]) < 0)
            {
                return false;
            }
            const auto decoded = HexDigit(text[index + 1]) * 16 + HexDigit(text[index + 2]);
            if (decoded <= 0x1f || decoded == 0x7f)
            {
                return false;
            }
            index += 2;
        }
    }
    return true;
}
std::string DecodeKey(const std::string& key)
{
    std::string decoded;
    decoded.reserve(key.size());
    for (std::size_t index = 0; index < key.size(); index++)
    {
        if (key[index] == '%')
        {
            decoded.push_back(static_cast<char>(HexDigit(key[index + 1]) * 16 + HexDigit(key[index + 2])));
            index += 2;
        }
        else
        {
            decoded.push_back(key[index] == '+' ? ' ' : key[index]);
        }
    }
    return LowerAscii(std::move(decoded));
}
bool IsImageMarker(const std::string& key)
{
    return key == "sig" || key == "signature" || key == "token" || key == "accesstoken" || key == "xamzsignature" || key == "xgoogsignature";
}
bool IsImageCompanion(const std::string& key)
{
    return key == "xamzsecuritytoken" || key == "xamzcredential" || key == "xgoogcredential";
}
std::string CredentialKey(std::string key)
{
    key.erase(std::remove_if(key.begin(), key.end(), [](const char value)
    {
        return value == '_' || value == '-';
    }), key.end());
    return key;
}
bool HasSafeQuery(const std::string& query, const bool normalizeWmsParameters, const bool allowImageSignature = false)
{
    static const std::set<std::string> secretKeys{"token", "accesstoken", "refreshtoken", "idtoken", "apikey", "apiaccesskey", "key", "password", "passwd", "authorization", "auth", "credential", "credentials", "signature", "sig", "cookie", "sessionid", "clientsecret"};
    static const std::set<std::string> criticalKeys{"service", "request", "version", "wmtver", "layers", "styles", "format", "crs", "srs", "bbox", "width", "height", "transparent", "bgcolor", "exceptions", "time", "elevation"};
    std::set<std::string> present;
    std::size_t start = 0;
    while (start < query.size())
    {
        const auto delimiter = query.find_first_of("&;", start);
        const auto end = delimiter == std::string::npos ? query.size() : delimiter;
        const auto equal = std::find(query.begin() + start, query.begin() + end, '=');
        const auto key = DecodeKey(query.substr(start, static_cast<std::size_t>(equal - query.begin()) - start));
        if (key.empty() || key.find_first_of("%; ") != std::string::npos)
        {
            return false;
        }
        const auto secretKey = CredentialKey(key);
        const bool imageCredential = IsImageMarker(secretKey) || IsImageCompanion(secretKey);
        if ((imageCredential && !allowImageSignature) || (secretKeys.count(secretKey) != 0 && !IsImageMarker(secretKey)) || (!allowImageSignature && !normalizeWmsParameters && criticalKeys.count(key) != 0 && !present.insert(key).second))
        {
            return false;
        }
        start = end + 1;
    }
    return true;
}
bool ScanImageKeys(const std::string& address, const bool includeCompanions)
{
    const auto question = address.find('?');
    for (auto start = question == std::string::npos ? address.size() : question + 1; start < address.size();)
    {
        const auto delimiter = address.find_first_of("&;", start);
        const auto end = delimiter == std::string::npos ? address.size() : delimiter;
        const auto equals = std::find(address.begin() + start, address.begin() + end, '=');
        const auto encoded = address.substr(start, static_cast<std::size_t>(equals - address.begin()) - start);
        if (HasSafeCharacters(encoded))
        {
            const auto key = CredentialKey(DecodeKey(encoded));
            if (IsImageMarker(key) || (includeCompanions && IsImageCompanion(key)))
            {
                return true;
            }
        }
        start = end + 1;
    }
    return false;
}
bool HasValidAuthority(const std::string& authority)
{
    if (authority.empty() || authority.find('@') != std::string::npos)
    {
        return false;
    }
    std::string host;
    std::string port;
    if (authority[0] == '[')
    {
        const auto end = authority.find(']');
        if (end == std::string::npos || end <= 2)
        {
            return false;
        }
        host = authority.substr(1, end - 1);
        in6_addr address{};
#ifdef _WIN32
        const auto parsed = InetPtonA(AF_INET6, host.c_str(), &address);
#else
        const auto parsed = inet_pton(AF_INET6, host.c_str(), &address);
#endif
        if (parsed != 1)
        {
            return false;
        }
        if (end + 1 < authority.size())
        {
            if (authority[end + 1] != ':')
            {
                return false;
            }
            port = authority.substr(end + 2);
            if (port.empty())
            {
                return false;
            }
        }
    }
    else
    {
        const auto colon = authority.find(':');
        host = authority.substr(0, colon);
        if (host.empty() || host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._") != std::string::npos)
        {
            return false;
        }
        if (colon != std::string::npos)
        {
            port = authority.substr(colon + 1);
            if (port.empty())
            {
                return false;
            }
        }
    }
    if (!port.empty())
    {
        std::uint32_t number = 0;
        for (const unsigned char digit : port)
        {
            if (digit < '0' || digit > '9' || number > 6553)
            {
                return false;
            }
            number = number * 10 + digit - '0';
        }
        if (number == 0 || number > 65535)
        {
            return false;
        }
    }
    return true;
}
} // namespace

bool IsUriComponentText(const std::string& text) noexcept
{
    return IsValidUtf8(text) && std::none_of(text.begin(), text.end(), [](const unsigned char value) { return value < 32 || value == 127; });
}
bool HasImageCredentialKey(const std::string& address)
{
    return address.size() <= 65536 && ScanImageKeys(address, true);
}
Result<bool> ClassifySignedImageQuery(const std::string& reference)
{
    using Output = Result<bool>;
    const auto invalid = []
    {
        return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "ArcGIS 导出图像引用格式无效，或包含不能随图像请求发送的身份字段");
    };
    if (reference.empty() || reference.size() > 65536 || !HasSafeCharacters(reference))
    {
        return Output::Failure(invalid());
    }
    const bool marked = ScanImageKeys(reference, false);
    if (marked && !HasSafeQuery(reference.substr(reference.find('?') + 1), false, true))
    {
        return Output::Failure(invalid());
    }
    return Output::Success(marked);
}
std::string GetCanonicalHttpOrigin(const ValidatedUrl& url)
{
    const auto start = url.origin.find("://") + 3;
    const auto authority = url.origin.substr(start);
    const auto hostEnd = authority.front() == '[' ? authority.find(']') + 1 : authority.find(':');
    std::string host = authority.substr(0, hostEnd);
    if (host.front() == '[')
    {
        in6_addr address{};
        char canonical[INET6_ADDRSTRLEN]{};
        const auto literal = host.substr(1, host.size() - 2);
#ifdef _WIN32
        if (InetPtonA(AF_INET6, literal.c_str(), &address) == 1 && InetNtopA(AF_INET6, &address, canonical, sizeof(canonical)))
#else
        if (inet_pton(AF_INET6, literal.c_str(), &address) == 1 && inet_ntop(AF_INET6, &address, canonical, sizeof(canonical)))
#endif
        {
            host = "[" + LowerAscii(canonical) + "]";
        }
    }
    const auto defaultPort = url.isHttps ? 443U : 80U;
    unsigned port = defaultPort;
    if (hostEnd != std::string::npos && hostEnd < authority.size())
    {
        port = 0;
        for (auto index = hostEnd + 1; index < authority.size(); index++)
        {
            port = port * 10 + static_cast<unsigned>(authority[index] - '0');
        }
    }
    return (url.isHttps ? "https://" : "http://") + host + (port == defaultPort ? std::string() : ":" + std::to_string(port));
}
void AppendUriComponent(std::string& output, const std::string& value)
{
    const char* digits = "0123456789ABCDEF";
    for (const unsigned char character : value)
    {
        if ((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') || character == '-' || character == '_' || character == '.' || character == '~')
        {
            output.push_back(static_cast<char>(character));
        }
        else
        {
            output.push_back('%');
            output.push_back(digits[character >> 4]);
            output.push_back(digits[character & 15]);
        }
    }
}
bool DecodeUriComponent(const std::string& encoded, const bool plusAsSpace, std::string& decoded)
{
    decoded.clear();
    decoded.reserve(encoded.size());
    for (std::size_t index = 0; index < encoded.size(); index++)
    {
        const auto character = encoded[index];
        if (character != '%')
        {
            decoded.push_back(plusAsSpace && character == '+' ? ' ' : character);
            continue;
        }
        if (encoded.size() - index < 3)
        {
            return false;
        }
        const int high = HexDigit(encoded[index + 1]);
        const int low = HexDigit(encoded[index + 2]);
        if (high < 0 || low < 0)
        {
            return false;
        }
        decoded.push_back(static_cast<char>(16 * high + low));
        index += 2;
    }
    return true;
}
Result<ValidatedUrl> ValidateUrl(const std::string& url, const bool allowHttp, const bool normalizeWmsParameters)
{
    if (url.empty() || url.size() > 65536 || !HasSafeCharacters(url))
    {
        return Result<ValidatedUrl>::Failure(UrlFailure());
    }
    const auto schemeEnd = url.find("://");
    if (schemeEnd == std::string::npos)
    {
        return Result<ValidatedUrl>::Failure(UrlFailure());
    }
    const auto scheme = LowerAscii(url.substr(0, schemeEnd));
    if (scheme != "https" && (scheme != "http" || !allowHttp))
    {
        return Result<ValidatedUrl>::Failure(UrlFailure());
    }
    const auto authorityEnd = url.find_first_of("/?", schemeEnd + 3);
    const auto numAuthorityCharacters = authorityEnd == std::string::npos ? url.size() - schemeEnd - 3 : authorityEnd - schemeEnd - 3;
    const auto authority = url.substr(schemeEnd + 3, numAuthorityCharacters);
    if (!HasValidAuthority(authority))
    {
        return Result<ValidatedUrl>::Failure(UrlFailure());
    }
    const auto query = url.find('?', schemeEnd + 3);
    if (query != std::string::npos && !HasSafeQuery(url.substr(query + 1), normalizeWmsParameters))
    {
        return Result<ValidatedUrl>::Failure(UrlFailure());
    }
    ValidatedUrl result;
    result.origin = scheme + "://" + LowerAscii(authority);
    result.pathAndQuery = authorityEnd == std::string::npos ? "/" : (url[authorityEnd] == '?' ? "/" : "") + url.substr(authorityEnd);
    result.value = result.origin + result.pathAndQuery;
    result.isHttps = scheme == "https";
    return Result<ValidatedUrl>::Success(std::move(result));
}

bool HasReservedQueryKey(const ValidatedUrl& url, const std::initializer_list<const char*> lowerCaseNames)
{
    const auto& value = url.pathAndQuery;
    const auto question = value.find('?');
    for (auto start = question == std::string::npos ? value.size() : question + 1; start < value.size();)
    {
        const auto next = value.find_first_of(";&", start);
        const auto end = next == std::string::npos ? value.size() : next;
        const auto equal = std::min(value.find('=', start), end);
        const auto key = DecodeKey(value.substr(start, equal - start));
        if (std::find(lowerCaseNames.begin(), lowerCaseNames.end(), key) != lowerCaseNames.end())
        {
            return true;
        }
        start = end + 1;
    }
    return false;
}
Result<ValidatedUrl> ResolveRedirect(const ValidatedUrl& source, const std::string& location)
{
    if (location.empty() || location.size() > 65536 || !HasSafeCharacters(location))
    {
        return Result<ValidatedUrl>::Failure(UrlFailure());
    }
    std::string target;
    const auto colon = location.find(':');
    const auto firstDelimiter = location.find_first_of("/?");
    if (colon != std::string::npos && (firstDelimiter == std::string::npos || colon < firstDelimiter))
    {
        target = location;
    }
    else if (location.compare(0, 2, "//") == 0)
    {
        target = std::string(source.isHttps ? "https:" : "http:") + location;
    }
    else if (location[0] == '/')
    {
        target = source.origin + location;
    }
    else
    {
        const auto path = source.pathAndQuery.substr(0, source.pathAndQuery.find('?'));
        target = source.origin + (location[0] == '?' ? path : path.substr(0, path.find_last_of('/') + 1)) + location;
    }
    return ValidateUrl(target, true);
}
} // namespace detail
} // namespace mapweaver
