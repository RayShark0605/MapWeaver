#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#else
#include <arpa/inet.h>
#endif
#include "SystemProxy.h"
#include "HttpDeadline.h"
#include "UrlPolicy.h"
#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <utility>

namespace mapweaver
{
namespace detail
{
namespace
{
constexpr std::size_t maxTextBytes = 65536;
constexpr std::size_t maxHostBytes = 4096;
constexpr std::size_t maxBypassHosts = 256;

Status ProxyFailure(const StatusCode code = StatusCode::TransportError)
{
    return Status::Error(code, code == StatusCode::InvalidArgument || code == StatusCode::UnsupportedInput ? OperationStage::Validation : OperationStage::Processing, "System proxy configuration or resolution did not complete successfully");
}
std::string LowerAscii(std::string text)
{
    for (auto& character : text)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character + 'a' - 'A');
        }
    }
    return text;
}
std::string Trim(const std::string& text)
{
    const auto first = text.find_first_not_of(" \t");
    return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}
bool IsValidText(const std::string& text)
{
    if (text.size() > maxTextBytes)
    {
        return false;
    }
    std::uint32_t codePoint = 0;
    std::uint32_t minimum = 0;
    unsigned remaining = 0;
    for (const unsigned char character : text)
    {
        if ((character < 0x20 && character != '\t') || character == 0x7f)
        {
            return false;
        }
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
bool IsValidConfig(const SystemProxyConfig& config)
{
    return IsValidText(config.proxy) && IsValidText(config.bypass) && IsValidText(config.autoConfigUrl) && config.proxy.size() + config.bypass.size() + config.autoConfigUrl.size() <= maxTextBytes;
}
std::vector<std::string> Split(const std::string& text, const char* delimiters)
{
    std::vector<std::string> values;
    auto position = text.find_first_not_of(delimiters);
    while (position != std::string::npos)
    {
        const auto end = text.find_first_of(delimiters, position);
        values.push_back(text.substr(position, end == std::string::npos ? end : end - position));
        if (values.size() > maxBypassHosts || end == std::string::npos)
        {
            break;
        }
        position = text.find_first_not_of(delimiters, end);
    }
    return values;
}
bool ParsePort(const std::string& text, std::uint16_t& port)
{
    if (text.empty() || text.size() > 5)
    {
        return false;
    }
    unsigned value = 0;
    for (const auto character : text)
    {
        if (character < '0' || character > '9')
        {
            return false;
        }
        value = value * 10 + static_cast<unsigned>(character - '0');
    }
    if (value == 0 || value > 65535)
    {
        return false;
    }
    port = static_cast<std::uint16_t>(value);
    return true;
}
int ParseAddress(const std::string& host, std::array<unsigned char, 16>& bytes)
{
#ifdef _WIN32
    if (InetPtonA(AF_INET, host.c_str(), bytes.data()) == 1)
#else
    if (inet_pton(AF_INET, host.c_str(), bytes.data()) == 1)
#endif
    {
        return 4;
    }
#ifdef _WIN32
    return InetPtonA(AF_INET6, host.c_str(), bytes.data()) == 1 ? 16 : 0;
#else
    return inet_pton(AF_INET6, host.c_str(), bytes.data()) == 1 ? 16 : 0;
#endif
}
bool ParseHostPort(const std::string& authority, std::string& host, std::uint16_t& port, const bool allowWildcard = false)
{
    if (authority.empty() || authority.size() > maxHostBytes + 8)
    {
        return false;
    }
    if (authority[0] == '[')
    {
        const auto close = authority.find(']');
        if (close == std::string::npos)
        {
            return false;
        }
        host = authority.substr(1, close - 1);
        std::array<unsigned char, 16> bytes{};
        if (ParseAddress(host, bytes) != 16 || (close + 1 < authority.size() && (authority[close + 1] != ':' || !ParsePort(authority.substr(close + 2), port))))
        {
            return false;
        }
    }
    else
    {
        const auto colon = authority.find(':');
        if (colon != std::string::npos && authority.find(':', colon + 1) != std::string::npos)
        {
            std::array<unsigned char, 16> bytes{};
            if (ParseAddress(authority, bytes) != 16)
            {
                return false;
            }
            host = authority;
        }
        else
        {
            host = authority.substr(0, colon);
            if (colon != std::string::npos && !ParsePort(authority.substr(colon + 1), port))
            {
                return false;
            }
            for (const unsigned char character : host)
            {
                if (character <= 0x20 || character == 0x7f || character == '/' || character == '\\' || character == '@' || character == '#' || character == '?' || character == '%' || character == '[' || character == ']' || character == ';' || character == ',' || character == '=' || (!allowWildcard && character == '*'))
                {
                    return false;
                }
            }
        }
    }
    host = LowerAscii(host);
    if (host.size() > 1 && host.back() == '.')
    {
        host.pop_back();
    }
    return !host.empty() && host.size() <= maxHostBytes && IsValidText(host);
}
struct TargetHost
{
    std::string host;
    std::uint16_t port = 0;
    bool isHttps = false;
};
Result<TargetHost> ParseTarget(const std::string& url)
{
    const auto validated = ValidateUrl(url, true);
    if (!validated.IsSuccess())
    {
        return Result<TargetHost>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    TargetHost target;
    target.isHttps = validated.GetValue()->isHttps;
    target.port = target.isHttps ? 443 : 80;
    if (!ParseHostPort(validated.GetValue()->origin.substr(target.isHttps ? 8 : 7), target.host, target.port))
    {
        return Result<TargetHost>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    return Result<TargetHost>::Success(std::move(target));
}
bool MatchWildcard(const std::string& host, const std::string& pattern)
{
    std::size_t hostPosition = 0;
    std::size_t patternPosition = 0;
    std::size_t starPosition = std::string::npos;
    std::size_t retryPosition = 0;
    while (hostPosition < host.size())
    {
        if (patternPosition < pattern.size() && pattern[patternPosition] == host[hostPosition])
        {
            hostPosition++;
            patternPosition++;
        }
        else if (patternPosition < pattern.size() && pattern[patternPosition] == '*')
        {
            starPosition = patternPosition++;
            retryPosition = hostPosition;
        }
        else if (starPosition != std::string::npos)
        {
            patternPosition = starPosition + 1;
            retryPosition++;
            hostPosition = retryPosition;
        }
        else
        {
            return false;
        }
    }
    while (patternPosition < pattern.size() && pattern[patternPosition] == '*')
    {
        patternPosition++;
    }
    return patternPosition == pattern.size();
}
bool MatchNetwork(const std::string& host, const std::string& pattern)
{
    const auto slash = pattern.find('/');
    auto networkHost = pattern.substr(0, slash);
    if (networkHost.size() > 2 && networkHost.front() == '[' && networkHost.back() == ']')
    {
        networkHost = networkHost.substr(1, networkHost.size() - 2);
    }
    std::array<unsigned char, 16> hostBytes{};
    std::array<unsigned char, 16> networkBytes{};
    const auto numBytes = ParseAddress(host, hostBytes);
    if (numBytes == 0 || ParseAddress(networkHost, networkBytes) != numBytes)
    {
        return false;
    }
    if (slash == std::string::npos)
    {
        return std::equal(hostBytes.begin(), hostBytes.begin() + numBytes, networkBytes.begin());
    }
    const auto prefix = pattern.substr(slash + 1);
    if (prefix.empty() || prefix.size() > 3)
    {
        return false;
    }
    unsigned numBits = 0;
    for (const auto character : prefix)
    {
        if (character < '0' || character > '9')
        {
            return false;
        }
        numBits = numBits * 10 + static_cast<unsigned>(character - '0');
    }
    if (numBits > static_cast<unsigned>(numBytes * 8))
    {
        return false;
    }
    for (int index = 0; index < numBytes; index++)
    {
        const auto mask = numBits >= 8 ? 255u : numBits == 0 ? 0u : (255u << (8 - numBits)) & 255u;
        if ((hostBytes[index] & mask) != (networkBytes[index] & mask))
        {
            return false;
        }
        numBits = numBits >= 8 ? numBits - 8 : 0;
    }
    return true;
}
bool MatchBypass(const TargetHost& target, const std::string& value)
{
    auto pattern = LowerAscii(Trim(value));
    if (pattern == "<local>")
    {
        return target.host.find_first_of(".:") == std::string::npos;
    }
    if (pattern.find('/') != std::string::npos)
    {
        return MatchNetwork(target.host, pattern);
    }
    std::string patternHost;
    auto patternPort = target.port;
    if (!ParseHostPort(pattern, patternHost, patternPort, true) || patternPort != target.port)
    {
        return false;
    }
    if (patternHost.find('*') != std::string::npos)
    {
        return MatchWildcard(target.host, patternHost);
    }
    std::array<unsigned char, 16> bytes{};
    if (ParseAddress(patternHost, bytes) != 0)
    {
        return MatchNetwork(target.host, patternHost);
    }
    if (patternHost[0] == '.')
    {
        patternHost.erase(0, 1);
    }
    return target.host == patternHost || (target.host.size() > patternHost.size() && target.host.compare(target.host.size() - patternHost.size(), patternHost.size(), patternHost) == 0 && target.host[target.host.size() - patternHost.size() - 1] == '.');
}
int HexDigit(const char character)
{
    return character >= '0' && character <= '9' ? character - '0' : character >= 'a' && character <= 'f' ? character - 'a' + 10 : character >= 'A' && character <= 'F' ? character - 'A' + 10 : -1;
}
bool DecodeCredential(const std::string& encoded, std::string& decoded)
{
    for (std::size_t index = 0; index < encoded.size(); index++)
    {
        if (encoded[index] == '%')
        {
            if (index + 2 >= encoded.size() || HexDigit(encoded[index + 1]) < 0 || HexDigit(encoded[index + 2]) < 0)
            {
                return false;
            }
            decoded.push_back(static_cast<char>(HexDigit(encoded[index + 1]) * 16 + HexDigit(encoded[index + 2])));
            index += 2;
        }
        else
        {
            decoded.push_back(encoded[index]);
        }
    }
    return decoded.size() <= maxHostBytes && IsValidText(decoded) && decoded.find('\t') == std::string::npos;
}
Result<ProxyOptions> ParseEndpoint(std::string endpoint, const bool isSocksKey)
{
    ProxyOptions options;
    options.mode = ProxyMode::Custom;
    const auto schemeEnd = endpoint.find("://");
    auto scheme = schemeEnd == std::string::npos ? std::string() : LowerAscii(endpoint.substr(0, schemeEnd));
    if (schemeEnd != std::string::npos)
    {
        endpoint.erase(0, schemeEnd + 3);
    }
    if (scheme == "socks5" || scheme == "socks5h")
    {
        options.type = ProxyType::Socks5;
    }
    else if ((!scheme.empty() && scheme != "http") || isSocksKey)
    {
        return Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::UnsupportedInput));
    }
    options.port = options.type == ProxyType::Socks5 ? 1080 : 80;
    if (!scheme.empty() && !endpoint.empty() && endpoint.back() == '/')
    {
        endpoint.pop_back();
    }
    const auto at = endpoint.find('@');
    if (at != std::string::npos)
    {
        const auto credentials = endpoint.substr(0, at);
        const auto colon = credentials.find(':');
        if (!DecodeCredential(credentials.substr(0, colon), options.username) || (colon != std::string::npos && !DecodeCredential(credentials.substr(colon + 1), options.password)))
        {
            return Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::InvalidArgument));
        }
        endpoint.erase(0, at + 1);
    }
    if (!ParseHostPort(endpoint, options.host, options.port))
    {
        return Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    return Result<ProxyOptions>::Success(std::move(options));
}
#ifdef _WIN32
Result<std::string> FromWide(const wchar_t* text)
{
    if (text == nullptr)
    {
        return Result<std::string>::Success(std::string());
    }
    std::size_t length = 0;
    while (length <= maxTextBytes && text[length] != L'\0')
    {
        length++;
    }
    if (length > maxTextBytes)
    {
        return Result<std::string>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    if (length == 0)
    {
        return Result<std::string>::Success(std::string());
    }
    const auto numBytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, static_cast<int>(length), nullptr, 0, nullptr, nullptr);
    if (numBytes <= 0 || numBytes > static_cast<int>(maxTextBytes))
    {
        return Result<std::string>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    std::string result(static_cast<std::size_t>(numBytes), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, static_cast<int>(length), &result[0], numBytes, nullptr, nullptr) != numBytes)
    {
        return Result<std::string>::Failure(ProxyFailure());
    }
    return Result<std::string>::Success(std::move(result));
}
Result<std::wstring> ToWide(const std::string& text)
{
    const auto numCharacters = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (numCharacters <= 0)
    {
        return Result<std::wstring>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    std::wstring result(static_cast<std::size_t>(numCharacters), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), &result[0], numCharacters) != numCharacters)
    {
        return Result<std::wstring>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    return Result<std::wstring>::Success(std::move(result));
}
#else
Result<std::string> ReadEnvironment(const char* lowerName, const char* upperName)
{
    const auto* value = std::getenv(lowerName);
    if ((value == nullptr || *value == '\0') && upperName != nullptr)
    {
        value = std::getenv(upperName);
    }
    if (value == nullptr)
    {
        return Result<std::string>::Success(std::string());
    }
    std::size_t length = 0;
    while (length <= maxTextBytes && value[length] != '\0')
    {
        length++;
    }
    if (length > maxTextBytes)
    {
        return Result<std::string>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    const std::string text(value, length);
    return IsValidText(text) ? Result<std::string>::Success(text) : Result<std::string>::Failure(ProxyFailure(StatusCode::InvalidArgument));
}
std::string EscapeEnvironmentEndpoint(const std::string& value)
{
    std::string escaped;
    for (const auto character : value)
    {
        if (character == ';')
        {
            escaped += "%3B";
        }
        else
        {
            escaped.push_back(character);
        }
    }
    return escaped;
}
#endif
} // namespace

Result<SystemProxyConfig> ReadSystemProxyConfig()
{
    SystemProxyConfig config;
#ifdef _WIN32
    struct NativeConfig
    {
        WINHTTP_CURRENT_USER_IE_PROXY_CONFIG value{};
        ~NativeConfig()
        {
            GlobalFree(value.lpszAutoConfigUrl);
            GlobalFree(value.lpszProxy);
            GlobalFree(value.lpszProxyBypass);
        }
    } native;
    if (!WinHttpGetIEProxyConfigForCurrentUser(&native.value))
    {
        return Result<SystemProxyConfig>::Failure(ProxyFailure());
    }
    const auto automatic = FromWide(native.value.lpszAutoConfigUrl);
    const auto proxy = FromWide(native.value.lpszProxy);
    const auto bypass = FromWide(native.value.lpszProxyBypass);
    if (!automatic.IsSuccess() || !proxy.IsSuccess() || !bypass.IsSuccess())
    {
        return Result<SystemProxyConfig>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    config.autoDetect = native.value.fAutoDetect != FALSE;
    config.autoConfigUrl = *automatic.GetValue();
    config.proxy = *proxy.GetValue();
    config.bypass = *bypass.GetValue();
#else
    const auto http = ReadEnvironment("http_proxy", nullptr);
    const auto https = ReadEnvironment("https_proxy", "HTTPS_PROXY");
    const auto all = ReadEnvironment("all_proxy", "ALL_PROXY");
    const auto bypass = ReadEnvironment("no_proxy", "NO_PROXY");
    if (!http.IsSuccess() || !https.IsSuccess() || !all.IsSuccess() || !bypass.IsSuccess())
    {
        return Result<SystemProxyConfig>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    if (!http.GetValue()->empty())
    {
        config.proxy += "http=" + EscapeEnvironmentEndpoint(*http.GetValue()) + ";";
    }
    if (!https.GetValue()->empty())
    {
        config.proxy += "https=" + EscapeEnvironmentEndpoint(*https.GetValue()) + ";";
    }
    if (!all.GetValue()->empty())
    {
        config.proxy += "all=" + EscapeEnvironmentEndpoint(*all.GetValue());
    }
    config.bypass = *bypass.GetValue();
#endif
    return IsValidConfig(config) ? Result<SystemProxyConfig>::Success(std::move(config)) : Result<SystemProxyConfig>::Failure(ProxyFailure(StatusCode::InvalidArgument));
}

bool IsProxyBypassed(const std::string& url, const std::vector<std::string>& bypassHosts)
{
    if (bypassHosts.size() > maxBypassHosts)
    {
        return false;
    }
    const auto target = ParseTarget(url);
    if (!target.IsSuccess())
    {
        return false;
    }
    std::size_t numTextBytes = 0;
    for (const auto& pattern : bypassHosts)
    {
        numTextBytes += pattern.size();
        if (pattern.size() > maxHostBytes || numTextBytes > maxTextBytes || !IsValidText(pattern))
        {
            return false;
        }
    }
    for (const auto& pattern : bypassHosts)
    {
        if (MatchBypass(*target.GetValue(), pattern))
        {
            return true;
        }
    }
    return false;
}

Result<ProxyOptions> ResolveSystemProxyConfig(const std::string& url, const SystemProxyConfig& config)
{
    if (!IsValidConfig(config))
    {
        return Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    const auto target = ParseTarget(url);
    if (!target.IsSuccess())
    {
        return Result<ProxyOptions>::Failure(target.GetStatus());
    }
    const auto bypass = Split(config.bypass, ";, \t");
    if (bypass.size() > maxBypassHosts || std::any_of(bypass.begin(), bypass.end(), [](const std::string& value)
                                                  {
                                                      return value.size() > maxHostBytes;
                                                  }))
    {
        return Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    if (config.autoDetect || !config.autoConfigUrl.empty())
    {
        return Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::NotReady));
    }
    if (IsProxyBypassed(url, bypass))
    {
        return Result<ProxyOptions>::Success(ProxyOptions());
    }
    const auto entries = Split(config.proxy, "; \t");
    if (entries.size() > maxBypassHosts)
    {
        return Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    std::string selected;
    std::string fallback;
    std::string socks;
    for (const auto& entry : entries)
    {
        const auto equal = entry.find('=');
        // URL中的userinfo可能含有等号，不把它误当协议键。
        const auto schemeEnd = entry.find("://");
        if (equal == std::string::npos || (schemeEnd != std::string::npos && equal > schemeEnd))
        {
            if (fallback.empty())
            {
                fallback = entry;
            }
            continue;
        }
        const auto key = LowerAscii(entry.substr(0, equal));
        const auto endpoint = entry.substr(equal + 1);
        if (endpoint.empty())
        {
            return Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::InvalidArgument));
        }
        if (key == (target.GetValue()->isHttps ? "https" : "http") && selected.empty())
        {
            selected = endpoint;
        }
        else if (key == "all" && fallback.empty())
        {
            fallback = endpoint;
        }
        else if (key == "socks" && socks.empty())
        {
            socks = endpoint;
        }
        else if (key != "http" && key != "https" && key != "socks" && key != "ftp" && key != "all")
        {
            return Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::UnsupportedInput));
        }
    }
    if (!selected.empty())
    {
        return ParseEndpoint(selected, false);
    }
    if (!fallback.empty())
    {
        return ParseEndpoint(fallback, false);
    }
    return socks.empty() ? Result<ProxyOptions>::Success(ProxyOptions()) : ParseEndpoint(socks, true);
}

struct SystemProxyResolution::Impl
{
    AllocationLease lease; // 必须先声明，最后才退额；宽字符、结果及原生退休记录先析构。
    std::chrono::steady_clock::time_point deadline;
    Result<ProxyOptions> result;
    ProxyOptions manualFallback;
    bool ready = false;
    Impl(AllocationLease lease, const std::chrono::steady_clock::time_point deadline) : lease(std::move(lease)), deadline(deadline), result(Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::NotReady)))
    {
    }
    ~Impl()
    {
#ifdef _WIN32
        CloseNative();
        std::unique_lock<std::mutex> lock(mutex);
        // 普通调用者已等待IsIdle；这里只为异常路径保留真实原生退休，不遗留后台回调。
        while (!sessionClosed || !resolverClosed)
        {
            closedCondition.wait_for(lock, std::chrono::milliseconds(100));
            if (!sessionClosed || !resolverClosed)
            {
                lock.unlock();
                CloseNative();
                lock.lock();
            }
        }
#endif
    }
    void Finish(Result<ProxyOptions> completed)
    {
        result = std::move(completed);
        ready = true;
#ifdef _WIN32
        CloseNative();
#endif
    }
    Result<ProxyOptions> ApplyManualFallback(Result<ProxyOptions> completed) const
    {
        // 自动发现失败时可尝试系统明确配置的手动端点；没有端点时保持原错误，绝不补DIRECT。
        return !completed.IsSuccess() && completed.GetStatus().GetCode() == StatusCode::TransportError && manualFallback.mode == ProxyMode::Custom ? Result<ProxyOptions>::Success(manualFallback) : completed;
    }
#ifdef _WIN32
    static void CALLBACK NativeCallback(HINTERNET handle, const DWORD_PTR context, const DWORD status, void* information, const DWORD numInformationBytes) noexcept
    {
        if (context == 0)
        {
            return;
        }
        auto& state = *reinterpret_cast<Impl*>(context);
        const std::lock_guard<std::mutex> lock(state.mutex);
        if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING)
        {
            if (handle == state.resolver)
            {
                state.resolverClosed = true;
            }
            if (handle == state.session)
            {
                state.sessionClosed = true;
            }
            state.closedCondition.notify_all();
        }
        else if (status == WINHTTP_CALLBACK_STATUS_GETPROXYFORURL_COMPLETE)
        {
            state.nativeComplete = true;
            state.nativeError = ERROR_SUCCESS;
        }
        else if (status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR)
        {
            state.nativeComplete = true;
            state.nativeError = information != nullptr && numInformationBytes >= sizeof(WINHTTP_ASYNC_RESULT) ? static_cast<const WINHTTP_ASYNC_RESULT*>(information)->dwError : ERROR_WINHTTP_INTERNAL_ERROR;
        }
    }
    void CloseNative()
    {
        if (resolver != nullptr && !resolverClosing)
        {
            resolverClosing = true;
            if (!WinHttpCloseHandle(resolver))
            {
                resolverClosing = false;
            }
        }
        if (session != nullptr && !sessionClosing)
        {
            sessionClosing = true;
            if (!WinHttpCloseHandle(session))
            {
                sessionClosing = false;
            }
        }
    }
    Status StartNative(const std::string& url, const SystemProxyConfig& config)
    {
        const auto convertedUrl = ToWide(url);
        if (!convertedUrl.IsSuccess())
        {
            return convertedUrl.GetStatus();
        }
        wideUrl = *convertedUrl.GetValue();
        if (!config.autoConfigUrl.empty())
        {
            const auto convertedPac = ToWide(config.autoConfigUrl);
            if (!convertedPac.IsSuccess())
            {
                return convertedPac.GetStatus();
            }
            widePac = *convertedPac.GetValue();
        }
        session = WinHttpOpen(L"MapWeaver", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
        if (session == nullptr)
        {
            return ProxyFailure();
        }
        DWORD_PTR context = reinterpret_cast<DWORD_PTR>(this);
        if (!WinHttpSetOption(session, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)))
        {
            WinHttpCloseHandle(session);
            session = nullptr;
            return ProxyFailure();
        }
        if (WinHttpSetStatusCallback(session, NativeCallback, WINHTTP_CALLBACK_FLAG_REQUEST_ERROR | WINHTTP_CALLBACK_FLAG_GETPROXYFORURL_COMPLETE | WINHTTP_CALLBACK_FLAG_HANDLES, 0) == WINHTTP_INVALID_STATUS_CALLBACK)
        {
            WinHttpCloseHandle(session);
            session = nullptr;
            return ProxyFailure();
        }
        sessionClosed = false;
        const auto timeout = GetHttpTimeoutMilliseconds(deadline - std::chrono::steady_clock::now());
        if (timeout <= 0)
        {
            return ProxyFailure(StatusCode::DeadlineExceeded);
        }
        const auto nativeTimeout = static_cast<int>((std::min)(timeout, static_cast<std::int64_t>(std::numeric_limits<int>::max())));
        if (!WinHttpSetTimeouts(session, nativeTimeout, nativeTimeout, nativeTimeout, nativeTimeout) || WinHttpCreateProxyResolver(session, &resolver) != ERROR_SUCCESS)
        {
            return ProxyFailure();
        }
        resolverClosed = false;
        if (!WinHttpSetOption(resolver, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)))
        {
            // resolver继承父session的非空context，关闭通知仍可安全收束。
            return ProxyFailure();
        }
        nativeOptions.dwFlags = (config.autoDetect ? WINHTTP_AUTOPROXY_AUTO_DETECT : 0) | (!widePac.empty() ? WINHTTP_AUTOPROXY_CONFIG_URL : 0);
        nativeOptions.dwAutoDetectFlags = config.autoDetect ? WINHTTP_AUTO_DETECT_TYPE_DHCP | WINHTTP_AUTO_DETECT_TYPE_DNS_A : 0;
        nativeOptions.lpszAutoConfigUrl = widePac.empty() ? nullptr : widePac.c_str();
        nativeOptions.fAutoLogonIfChallenged = FALSE;
        const auto error = WinHttpGetProxyForUrlEx(resolver, wideUrl.c_str(), &nativeOptions, context);
        if (error != ERROR_IO_PENDING && error != ERROR_SUCCESS)
        {
            return ProxyFailure(error == ERROR_NOT_ENOUGH_MEMORY ? StatusCode::ResourceExhausted : StatusCode::TransportError);
        }
        if (error == ERROR_SUCCESS)
        {
            const std::lock_guard<std::mutex> lock(mutex);
            nativeComplete = true;
        }
        return Status::Ok();
    }
    Result<ProxyOptions> ReadNativeResult()
    {
        struct NativeResult
        {
            WINHTTP_PROXY_RESULT value{};
            ~NativeResult()
            {
                WinHttpFreeProxyResult(&value);
            }
        } native;
        if (WinHttpGetProxyResult(resolver, &native.value) != ERROR_SUCCESS || native.value.cEntries == 0 || native.value.cEntries > maxBypassHosts || native.value.pEntries == nullptr)
        {
            return Result<ProxyOptions>::Failure(ProxyFailure());
        }
        const auto& first = native.value.pEntries[0];
        if (!first.fProxy)
        {
            return Result<ProxyOptions>::Success(ProxyOptions());
        }
        // WINHTTP的SOCKS结果不带版本，不能把PAC的SOCKS4误解释为SOCKS5。
        if (first.ProxyScheme != INTERNET_SCHEME_HTTP)
        {
            return Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::UnsupportedInput));
        }
        const auto host = FromWide(first.pwszProxy);
        if (!host.IsSuccess() || host.GetValue()->empty() || first.ProxyPort == 0)
        {
            return Result<ProxyOptions>::Failure(ProxyFailure());
        }
        const auto authority = host.GetValue()->front() == '[' || host.GetValue()->find(':') == std::string::npos ? *host.GetValue() : "[" + *host.GetValue() + "]";
        return ParseEndpoint(authority + ":" + std::to_string(first.ProxyPort), false);
    }
    HINTERNET session = nullptr;
    HINTERNET resolver = nullptr;
    bool sessionClosing = false;
    bool resolverClosing = false;
    mutable std::mutex mutex;
    std::condition_variable closedCondition;
    bool sessionClosed = true;
    bool resolverClosed = true;
    bool nativeComplete = false;
    DWORD nativeError = ERROR_SUCCESS;
    std::wstring wideUrl;
    std::wstring widePac;
    WINHTTP_AUTOPROXY_OPTIONS nativeOptions{};
#endif
};

SystemProxyResolution::SystemProxyResolution(std::unique_ptr<Impl> implementation) : implementation(std::move(implementation))
{
}
SystemProxyResolution::~SystemProxyResolution() = default;

Result<std::shared_ptr<SystemProxyResolution>> SystemProxyResolution::Create(const std::string& url, const SystemProxyConfig& config, BudgetLedger ledger, const std::chrono::steady_clock::time_point deadline)
{
    if (std::chrono::steady_clock::now() >= deadline)
    {
        return Result<std::shared_ptr<SystemProxyResolution>>::Failure(ProxyFailure(StatusCode::DeadlineExceeded));
    }
    if (url.size() > maxTextBytes || !IsValidConfig(config))
    {
        return Result<std::shared_ptr<SystemProxyResolution>>::Failure(ProxyFailure(StatusCode::InvalidArgument));
    }
    // 有界输入/宽字符副本、解析输出和原生句柄管理的保守预留；不是WinHTTP服务进程RSS上限。
    const auto reserved = ledger.TryReserve(65536 + 8 * (url.size() + config.proxy.size() + config.bypass.size() + config.autoConfigUrl.size()));
    if (!reserved.IsSuccess())
    {
        return Result<std::shared_ptr<SystemProxyResolution>>::Failure(reserved.GetStatus());
    }
    try
    {
        const auto manual = ResolveSystemProxyConfig(url, config);
        auto state = std::unique_ptr<Impl>(new Impl(*reserved.GetValue(), deadline));
        auto resolution = std::shared_ptr<SystemProxyResolution>(new SystemProxyResolution(std::move(state)));
        if (manual.IsSuccess() || manual.GetStatus().GetCode() != StatusCode::NotReady)
        {
            resolution->implementation->Finish(manual);
            return Result<std::shared_ptr<SystemProxyResolution>>::Success(std::move(resolution));
        }
        SystemProxyConfig manualConfig;
        manualConfig.proxy = config.proxy;
        manualConfig.bypass = config.bypass;
        const auto fallback = ResolveSystemProxyConfig(url, manualConfig);
        if (fallback.IsSuccess() && fallback.GetValue()->mode == ProxyMode::Custom)
        {
            resolution->implementation->manualFallback = *fallback.GetValue();
        }
#ifdef _WIN32
        const auto started = resolution->implementation->StartNative(url, config);
        if (!started.IsSuccess())
        {
            resolution->implementation->Finish(resolution->implementation->ApplyManualFallback(Result<ProxyOptions>::Failure(started)));
        }
#else
        resolution->implementation->Finish(Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::UnsupportedInput)));
#endif
        return Result<std::shared_ptr<SystemProxyResolution>>::Success(std::move(resolution));
    }
    catch (const std::bad_alloc&)
    {
        return Result<std::shared_ptr<SystemProxyResolution>>::Failure(ProxyFailure(StatusCode::ResourceExhausted));
    }
}

void SystemProxyResolution::Poll()
{
    if (implementation->ready)
    {
#ifdef _WIN32
        implementation->CloseNative();
#endif
        return;
    }
    if (std::chrono::steady_clock::now() >= implementation->deadline)
    {
        implementation->Finish(Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::DeadlineExceeded)));
        return;
    }
#ifdef _WIN32
    bool completed = false;
    DWORD error = ERROR_SUCCESS;
    {
        const std::lock_guard<std::mutex> lock(implementation->mutex);
        completed = implementation->nativeComplete;
        error = implementation->nativeError;
    }
    if (completed)
    {
        implementation->Finish(implementation->ApplyManualFallback(error == ERROR_SUCCESS ? implementation->ReadNativeResult() : Result<ProxyOptions>::Failure(ProxyFailure(error == ERROR_NOT_ENOUGH_MEMORY ? StatusCode::ResourceExhausted : StatusCode::TransportError))));
    }
#endif
}

void SystemProxyResolution::Cancel()
{
    if (!implementation->ready)
    {
        implementation->Finish(Result<ProxyOptions>::Failure(ProxyFailure(StatusCode::Canceled)));
    }
}

bool SystemProxyResolution::IsReady() const noexcept
{
    return implementation->ready;
}

bool SystemProxyResolution::IsIdle() const noexcept
{
#ifdef _WIN32
    const std::lock_guard<std::mutex> lock(implementation->mutex);
    return implementation->sessionClosed && implementation->resolverClosed;
#else
    return true;
#endif
}

Result<ProxyOptions> SystemProxyResolution::GetResult() const
{
    return implementation->result;
}
} // namespace detail
} // namespace mapweaver
