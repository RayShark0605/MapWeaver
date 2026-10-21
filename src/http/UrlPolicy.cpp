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
bool HasSafeQuery(const std::string& query)
{
    const std::set<std::string> secretKeys{"token", "accesstoken", "refreshtoken", "idtoken", "apikey", "apiaccesskey", "key", "password", "passwd", "authorization", "auth", "credential", "credentials", "signature", "sig", "cookie", "sessionid", "clientsecret"};
    const std::set<std::string> criticalKeys{"service", "request", "version", "wmtver", "layers", "styles", "format", "crs", "srs", "bbox", "width", "height", "transparent", "bgcolor", "exceptions", "time", "elevation"};
    std::set<std::string> present;
    std::size_t start = 0;
    while (start < query.size())
    {
        const auto delimiter = query.find_first_of("&;", start);
        const auto end = delimiter == std::string::npos ? query.size() : delimiter;
        const auto equal = query.find('=', start);
        const auto key = DecodeKey(query.substr(start, equal != std::string::npos && equal < end ? equal - start : end - start));
        if (key.empty() || key.find_first_of("%; ") != std::string::npos)
        {
            return false;
        }
        auto secretKey = key;
        secretKey.erase(std::remove_if(secretKey.begin(), secretKey.end(), [](const char character)
                                      {
                                          return character == '_' || character == '-';
                                      }), secretKey.end());
        if (secretKeys.count(secretKey) != 0 || (criticalKeys.count(key) != 0 && !present.insert(key).second))
        {
            return false;
        }
        start = end + 1;
    }
    return true;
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

Result<ValidatedUrl> ValidateUrl(const std::string& url, const bool allowHttp)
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
    if (query != std::string::npos && !HasSafeQuery(url.substr(query + 1)))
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

Result<ValidatedUrl> ResolveRedirect(const ValidatedUrl& source, const std::string& location, const bool allowHttp)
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
    auto result = ValidateUrl(target, allowHttp);
    if (result.IsSuccess() && source.isHttps && !result.GetValue()->isHttps)
    {
        return Result<ValidatedUrl>::Failure(UrlFailure());
    }
    return result;
}
} // namespace detail
} // namespace mapweaver
