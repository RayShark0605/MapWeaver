#include "OAuthLoopback.h"
#include "../http/ConnectionAuth.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace mapweaver
{
namespace detail
{
namespace
{
#ifdef _WIN32
using NativeSocket = SOCKET;
using SocketSize = int;
constexpr NativeSocket invalidSocket = INVALID_SOCKET;
#else
using NativeSocket = int;
using SocketSize = socklen_t;
constexpr NativeSocket invalidSocket = -1;
#endif
using Clock = std::chrono::steady_clock;
using Answer = Result<std::string>;
Status CallbackError(const StatusCode code, const char* text)
{
    return Status::Error(code, OperationStage::Processing, text);
}
void CloseSocket(NativeSocket& socket) noexcept
{
    if (socket != invalidSocket)
    {
#ifdef _WIN32
        closesocket(socket);
#else
        close(socket);
#endif
        socket = invalidSocket;
    }
}
bool NonBlocking(const NativeSocket socket)
{
#ifdef _WIN32
    u_long mode = 1;
    return ioctlsocket(socket, FIONBIO, &mode) == 0;
#else
    const int flags = fcntl(socket, F_GETFL, 0);
    return flags >= 0 && fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0 && fcntl(socket, F_SETFD, FD_CLOEXEC) == 0;
#endif
}
bool WouldBlock()
{
#ifdef _WIN32
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}
struct LocalSocket
{
    NativeSocket value = invalidSocket;
    LocalSocket() = default;
    explicit LocalSocket(const NativeSocket socket)
        : value(socket)
    {
    }
    LocalSocket(const LocalSocket&) = delete;
    LocalSocket& operator=(const LocalSocket&) = delete;
    LocalSocket(LocalSocket&& other) noexcept
        : value(other.value)
    {
        other.value = invalidSocket;
    }
    LocalSocket& operator=(LocalSocket&& other) noexcept
    {
        if (this != &other)
        {
            CloseSocket(value);
            value = other.value;
            other.value = invalidSocket;
        }
        return *this;
    }
    ~LocalSocket()
    {
        CloseSocket(value);
    }
};
enum class BindResult
{
    Bound,
    FamilyUnavailable,
    Failed
};
BindResult Listen(const int family, std::uint16_t& port, LocalSocket& result)
{
#ifdef _WIN32
    LocalSocket socket(WSASocketW(family, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT));
#else
    LocalSocket socket(::socket(family, SOCK_STREAM, IPPROTO_TCP));
#endif
    if (socket.value == invalidSocket)
    {
#ifdef _WIN32
        return WSAGetLastError() == WSAEAFNOSUPPORT ? BindResult::FamilyUnavailable : BindResult::Failed;
#else
        return errno == EAFNOSUPPORT ? BindResult::FamilyUnavailable : BindResult::Failed;
#endif
    }
    if (!NonBlocking(socket.value))
    {
        return BindResult::Failed;
    }
    const int enabled = 1;
#ifdef _WIN32
    if (setsockopt(socket.value, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&enabled), sizeof(enabled)) != 0)
    {
        return BindResult::Failed;
    }
#endif
    sockaddr_storage address{};
    SocketSize length = 0;
    if (family == AF_INET6)
    {
        if (setsockopt(socket.value, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&enabled), sizeof(enabled)) != 0)
        {
            return BindResult::Failed;
        }
        auto& address6 = *reinterpret_cast<sockaddr_in6*>(&address);
        address6.sin6_family = AF_INET6;
        address6.sin6_addr = in6addr_loopback;
        address6.sin6_port = htons(port);
        length = sizeof(address6);
    }
    else
    {
        auto& address4 = *reinterpret_cast<sockaddr_in*>(&address);
        address4.sin_family = AF_INET;
        address4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address4.sin_port = htons(port);
        length = sizeof(address4);
    }
    if (bind(socket.value, reinterpret_cast<const sockaddr*>(&address), length) != 0)
    {
#ifdef _WIN32
        return WSAGetLastError() == WSAEADDRNOTAVAIL ? BindResult::FamilyUnavailable : BindResult::Failed;
#else
        return errno == EADDRNOTAVAIL ? BindResult::FamilyUnavailable : BindResult::Failed;
#endif
    }
    if (listen(socket.value, 4) != 0 || getsockname(socket.value, reinterpret_cast<sockaddr*>(&address), &length) != 0)
    {
        return BindResult::Failed;
    }
    port = ntohs(family == AF_INET ? reinterpret_cast<const sockaddr_in*>(&address)->sin_port : reinterpret_cast<const sockaddr_in6*>(&address)->sin6_port);
    result = std::move(socket);
    return BindResult::Bound;
}
int HexDigit(const char value)
{
    if (value >= '0' && value <= '9')
    {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f')
    {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F')
    {
        return value - 'A' + 10;
    }
    return -1;
}
bool DecodePart(const std::string& value, std::string& out)
{
    out.clear();
    for (std::size_t index = 0; index < value.size(); index++)
    {
        unsigned char digit = static_cast<unsigned char>(value[index]);
        if (digit == '%')
        {
            if (index + 2 >= value.size())
            {
                return false;
            }
            const int first = HexDigit(value[index + 1]), second = HexDigit(value[index + 2]);
            if (first < 0 || second < 0)
            {
                return false;
            }
            digit = static_cast<unsigned char>(16 * first + second);
            index += 2;
        }
        else if (digit == '+')
        {
            digit = ' ';
        }
        if (digit < 32 || digit == 127)
        {
            return false;
        }
        out.push_back(static_cast<char>(digit));
    }
    return true;
}
std::string AsciiLower(std::string value)
{
    for (char& character : value)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character + 'a' - 'A');
        }
    }
    return value;
}
struct Fields
{
    std::string state, code, error, issuer;
    ~Fields()
    {
        ClearSecret(state);
        ClearSecret(code);
    }
};
bool ReadRequest(const std::string& request, const std::string& path, const std::string& authority, const std::string& alternateAuthority, Fields& fields)
{
    const auto end = request.find("\r\n");
    const auto space = request.find(' ', 4);
    if (request.compare(0, 4, "GET ") != 0 || end == std::string::npos || space == std::string::npos || space >= end || request.substr(space + 1, end - space - 1) != "HTTP/1.1")
    {
        return false;
    }
    const auto question = request.find('?', 4);
    if (question == std::string::npos || question >= space || request.compare(4, question - 4, path) != 0 || request.find('#', 4) < space)
    {
        return false;
    }
    bool hostSeen = false;
    for (std::size_t start = end + 2; start < request.size();)
    {
        const auto next = request.find("\r\n", start);
        if (next == std::string::npos)
        {
            return false;
        }
        if (start == next)
        {
            break;
        }
        const auto colon = request.find(':', start);
        if (colon >= next || request[start] == ' ' || request[start] == '\t')
        {
            return false;
        }
        if (AsciiLower(request.substr(start, colon - start)) == "host")
        {
            const auto first = request.find_first_not_of(" \t", colon + 1);
            const auto last = request.find_last_not_of(" \t", next - 1);
            if (first >= next || hostSeen)
            {
                return false;
            }
            const auto host = AsciiLower(request.substr(first, last - first + 1));
            if (host != authority && (alternateAuthority.empty() || host != alternateAuthority))
            {
                return false;
            }
            hostSeen = true;
        }
        start = next + 2;
    }
    if (!hostSeen)
    {
        return false;
    }
    bool stateSeen = false, codeSeen = false, errorSeen = false, issuerSeen = false;
    for (std::size_t start = question + 1; start < space;)
    {
        const auto next = std::min(space, request.find('&', start));
        const auto equal = request.find('=', start);
        if (equal >= next)
        {
            return false;
        }
        std::string key;
        if (!DecodePart(request.substr(start, equal - start), key))
        {
            return false;
        }
        std::string* target = nullptr;
        bool* seen = nullptr;
        if (key == "state")
        {
            target = &fields.state;
            seen = &stateSeen;
        }
        else if (key == "code")
        {
            target = &fields.code;
            seen = &codeSeen;
        }
        else if (key == "error")
        {
            target = &fields.error;
            seen = &errorSeen;
        }
        else if (key == "iss")
        {
            target = &fields.issuer;
            seen = &issuerSeen;
        }
        if (target)
        {
            if (*seen || !DecodePart(request.substr(equal + 1, next - equal - 1), *target) || target->empty())
            {
                return false;
            }
            *seen = true;
        }
        start = next + 1;
    }
    return stateSeen && codeSeen != errorSeen;
}
void Reply(const NativeSocket socket, const bool received)
{
    const std::string body = received ? "已收到授权响应，请返回地图应用查看登录结果。" : "这不是当前登录事务的有效回调。";
    const auto response = std::string(received ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 400 Bad Request\r\n") + "Connection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
#ifdef _WIN32
    send(socket, response.data(), static_cast<int>(response.size()), 0);
#else
    send(socket, response.data(), response.size(), MSG_NOSIGNAL);
#endif
}
}
struct OAuthLoopback::State
{
    struct Client
    {
        LocalSocket socket;
        std::string header;
        Clock::time_point accepted;
        ~Client()
        {
            ClearSecret(header);
        }
    };
    std::vector<LocalSocket> listeners;
    std::vector<std::unique_ptr<Client>> clients;
    std::string path, authority, alternateAuthority, redirect;
#ifdef _WIN32
    bool winsock = false;
#endif
    void Stop() noexcept
    {
        clients.clear();
        listeners.clear();
#ifdef _WIN32
        if (winsock)
        {
            WSACleanup();
            winsock = false;
        }
#endif
    }
    ~State()
    {
        Stop();
    }
};
OAuthLoopback::OAuthLoopback(std::unique_ptr<State> value)
    : state(std::move(value))
{
}
OAuthLoopback::~OAuthLoopback() = default;
Result<std::shared_ptr<OAuthLoopback>> OAuthLoopback::Open(const std::string& host, const std::uint16_t requested, const bool allowEphemeral, const std::string& path)
{
    using Output = Result<std::shared_ptr<OAuthLoopback>>;
    const bool localName = host == "localhost", ipv4 = host == "127.0.0.1", ipv6 = host == "::1" || host == "[::1]";
    if ((!localName && !ipv4 && !ipv6) || (!requested && !allowEphemeral) || path.empty() || path.size() > 2048 || path.front() != '/' || path.find("//") == 0 || path.find_first_of("?#\\") != std::string::npos || !ValidateUrl("http://127.0.0.1" + path, true).IsSuccess())
    {
        return Output::Failure(CallbackError(StatusCode::InvalidArgument, "需要明确允许的回环主机、登记路径和端口策略"));
    }
    std::unique_ptr<State> state(new State);
#ifdef _WIN32
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
    {
        return Output::Failure(CallbackError(StatusCode::TransportError, "无法启用回环监听"));
    }
    state->winsock = true;
#endif
    std::uint16_t port = requested;
    for (const int family : {AF_INET, AF_INET6})
    {
        if (!localName && ((family == AF_INET) != ipv4))
        {
            continue;
        }
        LocalSocket listener;
        const auto bound = Listen(family, port, listener);
        if (bound == BindResult::FamilyUnavailable && localName)
        {
            continue;
        }
        if (bound != BindResult::Bound)
        {
            return Output::Failure(CallbackError(StatusCode::TransportError, "无法绑定已登记的回环地址或端口；未改用其他端口"));
        }
        state->listeners.push_back(std::move(listener));
    }
    if (state->listeners.empty())
    {
        return Output::Failure(CallbackError(StatusCode::TransportError, "当前没有可用的本地回环地址"));
    }
    const auto authorityHost = ipv6 ? std::string("[::1]") : host;
    state->authority = authorityHost + ":" + std::to_string(port);
    state->alternateAuthority = port == 80 ? authorityHost : std::string();
    state->path = path;
    state->redirect = "http://" + state->authority + path;
    return Output::Success(std::shared_ptr<OAuthLoopback>(new OAuthLoopback(std::move(state))));
}
const std::string& OAuthLoopback::GetRedirectUri() const noexcept
{
    return state->redirect;
}
void OAuthLoopback::Close() noexcept
{
    state->Stop();
}
Answer OAuthLoopback::Poll(const std::string& expectedState, const std::string& expectedIssuer)
{
    if (state->listeners.empty())
    {
        return Answer::Failure(CallbackError(StatusCode::Closed, "浏览器回环监听已关闭"));
    }
    if (expectedState.empty())
    {
        return Answer::Failure(CallbackError(StatusCode::InvalidArgument, "缺少当前事务标识"));
    }
    for (const auto& listener : state->listeners)
    {
        if (state->clients.size() >= 8)
        {
            break;
        }
        LocalSocket next(accept(listener.value, nullptr, nullptr));
        if (next.value == invalidSocket)
        {
            if (WouldBlock())
            {
                continue;
            }
            Close();
            return Answer::Failure(CallbackError(StatusCode::TransportError, "无法接收浏览器回环请求"));
        }
        if (!NonBlocking(next.value))
        {
            continue;
        }
        std::unique_ptr<State::Client> client(new State::Client);
        client->socket = std::move(next);
        client->accepted = Clock::now();
        state->clients.push_back(std::move(client));
    }
    for (auto item = state->clients.begin(); item != state->clients.end();)
    {
        auto& client = **item;
        bool discard = Clock::now() - client.accepted >= std::chrono::seconds(5);
        std::array<char, 4096> bytes{};
        if (!discard)
        {
            const auto count = recv(client.socket.value, bytes.data(), static_cast<int>(bytes.size()), 0);
            if (count <= 0)
            {
                discard = count == 0 || !WouldBlock();
            }
            else if (client.header.size() + static_cast<std::size_t>(count) > 16384)
            {
                Reply(client.socket.value, false);
                discard = true;
            }
            else
            {
                client.header.append(bytes.data(), static_cast<std::size_t>(count));
                if (client.header.find("\r\n\r\n") != std::string::npos)
                {
                    Fields fields;
                    const bool valid = ReadRequest(client.header, state->path, state->authority, state->alternateAuthority, fields) && fields.state == expectedState && (fields.issuer.empty() || fields.issuer == expectedIssuer);
                    Reply(client.socket.value, valid);
                    if (valid)
                    {
                        Close();
                        if (!fields.error.empty())
                        {
                            return Answer::Failure(CallbackError(fields.error == "access_denied" ? StatusCode::Canceled : StatusCode::OriginAuthenticationFailed, "浏览器授权未获批准"));
                        }
                        return Answer::Success(std::move(fields.code));
                    }
                    discard = true;
                }
            }
        }
        if (discard)
        {
            item = state->clients.erase(item);
        }
        else
        {
            item++;
        }
    }
    return Answer::Failure(Status::Error(StatusCode::NotReady, OperationStage::Processing, {}));
}
}
}
