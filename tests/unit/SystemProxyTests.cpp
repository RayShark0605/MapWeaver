#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#endif
#include <catch2/catch_amalgamated.hpp>
#include "http/SystemProxy.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>

using namespace mapweaver;
using namespace mapweaver::detail;

#ifdef _WIN32
namespace
{
class PacFixture
{
public:
    PacFixture(std::string body, const bool delayed = false) : body(std::move(body)), delayed(delayed)
    {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
        {
            throw std::runtime_error("Fixture Winsock startup failed");
        }
        listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in endpoint{};
        endpoint.sin_family = AF_INET;
        endpoint.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (listener == INVALID_SOCKET || bind(listener, reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)) != 0 || listen(listener, 4) != 0)
        {
            if (listener != INVALID_SOCKET)
            {
                closesocket(listener);
            }
            WSACleanup();
            throw std::runtime_error("Fixture PAC listener failed");
        }
        int numEndpointBytes = sizeof(endpoint);
        if (getsockname(listener, reinterpret_cast<sockaddr*>(&endpoint), &numEndpointBytes) != 0)
        {
            closesocket(listener);
            WSACleanup();
            throw std::runtime_error("Fixture PAC address failed");
        }
        url = "http://127.0.0.1:" + std::to_string(ntohs(endpoint.sin_port)) + "/fixture.pac";
        worker = std::thread([this]
                             {
                                 Serve();
                             });
    }
    ~PacFixture()
    {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
            released.notify_all();
        }
        if (worker.joinable())
        {
            worker.join();
        }
        closesocket(listener);
        WSACleanup();
    }
    const std::string& GetUrl() const
    {
        return url;
    }
    unsigned GetNumRequests() const
    {
        return numRequests.load();
    }

private:
    void Serve()
    {
        while (!stopping.load())
        {
            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(listener, &readable);
            timeval timeout{0, 50000};
            if (select(0, &readable, nullptr, nullptr, &timeout) <= 0)
            {
                continue;
            }
            const auto connection = accept(listener, nullptr, nullptr);
            if (connection == INVALID_SOCKET)
            {
                continue;
            }
            const DWORD receiveTimeout = 500;
            setsockopt(connection, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&receiveTimeout), sizeof(receiveTimeout));
            char request[8192]{};
            if (recv(connection, request, sizeof(request), 0) > 0)
            {
                numRequests++;
                if (delayed)
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    released.wait(lock, [this]
                                  {
                                      return stopping.load();
                                  });
                }
                if (!stopping.load())
                {
                    const auto response = "HTTP/1.1 200 OK\r\nContent-Type: application/x-ns-proxy-autoconfig\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                    send(connection, response.data(), static_cast<int>(response.size()), 0);
                }
            }
            shutdown(connection, SD_BOTH);
            closesocket(connection);
        }
    }
    std::string body;
    bool delayed;
    SOCKET listener = INVALID_SOCKET;
    std::string url;
    std::atomic<unsigned> numRequests{0};
    std::atomic<bool> stopping{false};
    std::mutex mutex;
    std::condition_variable released;
    std::thread worker;
};

void WaitForResolution(const std::shared_ptr<SystemProxyResolution>& resolution, const std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while ((!resolution->IsReady() || !resolution->IsIdle()) && std::chrono::steady_clock::now() < deadline)
    {
        resolution->Poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
} // namespace
#endif

TEST_CASE("SystemProxyManualSelectsTargetProtocolAndSocks")
{
    SystemProxyConfig config;
    config.proxy = "http=first.example.invalid:8080;https=second.example.invalid:8443;socks=socks.example.invalid:1080";
    const auto http = ResolveSystemProxyConfig("http://maps.example.invalid/wms", config);
    REQUIRE(http.IsSuccess());
    CHECK(http.GetValue()->mode == ProxyMode::Custom);
    CHECK(http.GetValue()->type == ProxyType::Http);
    CHECK(http.GetValue()->host == "first.example.invalid");
    CHECK(http.GetValue()->port == 8080);
    const auto https = ResolveSystemProxyConfig("https://maps.example.invalid/wms", config);
    REQUIRE(https.IsSuccess());
    CHECK(https.GetValue()->type == ProxyType::Http);
    CHECK(https.GetValue()->host == "second.example.invalid");
    CHECK(https.GetValue()->port == 8443);
    config.proxy = "socks=socks5://[2001:db8::5]:1081";
    const auto socks = ResolveSystemProxyConfig("https://maps.example.invalid/wms", config);
    REQUIRE(socks.IsSuccess());
    CHECK(socks.GetValue()->type == ProxyType::Socks5);
    CHECK(socks.GetValue()->host == "2001:db8::5");
    CHECK(socks.GetValue()->port == 1081);
}

TEST_CASE("SystemProxyNoConfigurationAndUnconfiguredProtocolAreDirect")
{
    SystemProxyConfig config;
    const auto empty = ResolveSystemProxyConfig("https://maps.example.invalid/wms", config);
    REQUIRE(empty.IsSuccess());
    CHECK(empty.GetValue()->mode == ProxyMode::Direct);
    config.proxy = "http=proxy.example.invalid:80";
    const auto unmatched = ResolveSystemProxyConfig("https://maps.example.invalid/wms", config);
    REQUIRE(unmatched.IsSuccess());
    CHECK(unmatched.GetValue()->mode == ProxyMode::Direct);
    config.autoDetect = true;
    const auto automatic = ResolveSystemProxyConfig("https://maps.example.invalid/wms", config);
    REQUIRE_FALSE(automatic.IsSuccess());
    CHECK(automatic.GetStatus().GetCode() == StatusCode::NotReady);
}

TEST_CASE("SystemProxyBypassMatchesHostPortWildcardAndLiteralNetworks")
{
    const std::vector<std::string> bypass{"<local>", "*.example.invalid", "other.invalid:8443", "192.0.2.0/24", "2001:db8::/32", "[::1]:8443"};
    CHECK(IsProxyBypassed("https://intranet/wms", bypass));
    CHECK(IsProxyBypassed("https://a.b.EXAMPLE.invalid/wms", bypass));
    CHECK_FALSE(IsProxyBypassed("https://example.invalid.attacker.invalid/wms", bypass));
    CHECK(IsProxyBypassed("https://other.invalid:8443/wms", bypass));
    CHECK_FALSE(IsProxyBypassed("https://other.invalid/wms", bypass));
    CHECK(IsProxyBypassed("http://192.0.2.73/wms", bypass));
    CHECK_FALSE(IsProxyBypassed("http://192.0.3.73/wms", bypass));
    CHECK(IsProxyBypassed("https://[2001:db8:12::7]/wms", bypass));
    CHECK(IsProxyBypassed("https://[2001:db8:12::7]/wms", {"[2001:db8::]/32"}));
    CHECK_FALSE(IsProxyBypassed("https://[2001:db9::7]/wms", bypass));
    CHECK(IsProxyBypassed("https://[::1]:8443/wms", bypass));
    CHECK_FALSE(IsProxyBypassed("https://[::1]/wms", bypass));
    CHECK(IsProxyBypassed("https://maps.example.invalid/wms", {".example.invalid"}));
    CHECK(IsProxyBypassed("https://example.invalid/wms", {"example.invalid"}));
    CHECK_FALSE(IsProxyBypassed("https://notexample.invalid/wms", {"example.invalid"}));
    CHECK_FALSE(IsProxyBypassed("http://192.0.2.1/wms", {"192.0.2.0/99"}));
    CHECK_FALSE(IsProxyBypassed("invalid-url", {"*"}));
    CHECK_FALSE(IsProxyBypassed("http://192.0.2.1/wms", {std::string(4097, '*')}));
    CHECK_FALSE(IsProxyBypassed("https://maps.example.invalid/wms", std::vector<std::string>(257, "*")));
    CHECK_FALSE(IsProxyBypassed("https://maps.example.invalid/wms", std::vector<std::string>(17, std::string(4096, '*'))));
}

TEST_CASE("SystemProxyConfigurationBypassAndSecretsAreBounded")
{
    SystemProxyConfig config;
    config.proxy = "proxy.example.invalid:3128";
    config.bypass = "<local>; *.example.invalid,192.0.2.0/24";
    const auto bypass = ResolveSystemProxyConfig("https://maps.example.invalid/wms", config);
    REQUIRE(bypass.IsSuccess());
    CHECK(bypass.GetValue()->mode == ProxyMode::Direct);
    const auto remote = ResolveSystemProxyConfig("https://elsewhere.invalid/wms", config);
    REQUIRE(remote.IsSuccess());
    CHECK(remote.GetValue()->mode == ProxyMode::Custom);
    const std::string sentinel = "fixture-private-sentinel";
    for (const auto& endpoint : std::vector<std::string>{"https://proxy.example.invalid:443", "proxy.example.invalid:70000", "proxy.example.invalid:0", "proxy.example.invalid:abc", "proxy.example.invalid:80/" + sentinel, sentinel + "\r\n", std::string(65537, 'x')})
    {
        config.proxy = endpoint;
        config.bypass.clear();
        const auto rejected = ResolveSystemProxyConfig("https://elsewhere.invalid/wms", config);
        CHECK_FALSE(rejected.IsSuccess());
        CHECK(rejected.GetStatus().GetDiagnostic().find(sentinel) == std::string::npos);
    }
}

TEST_CASE("SystemProxyResolutionKeepsBudgetDeadlineAndCancellation")
{
    BudgetLedger ledger(1024 * 1024);
    SystemProxyConfig config;
    config.proxy = "proxy.example.invalid:3128";
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    auto resolution = SystemProxyResolution::Create("https://maps.example.invalid/wms", config, ledger, deadline);
    REQUIRE(resolution.IsSuccess());
    REQUIRE((*resolution.GetValue())->IsReady());
    CHECK((*resolution.GetValue())->IsIdle());
    CHECK((*resolution.GetValue())->GetResult().IsSuccess());
    CHECK(ledger.GetUsedBytes() > 0);
    resolution = Result<std::shared_ptr<SystemProxyResolution>>::Failure(Status::Error(StatusCode::Canceled, OperationStage::Processing, "fixture"));
    CHECK(ledger.GetUsedBytes() == 0);
    const auto expired = SystemProxyResolution::Create("https://maps.example.invalid/wms", config, ledger, std::chrono::steady_clock::now() - std::chrono::milliseconds(1));
    REQUIRE_FALSE(expired.IsSuccess());
    CHECK(expired.GetStatus().GetCode() == StatusCode::DeadlineExceeded);
    BudgetLedger tiny(8);
    const auto denied = SystemProxyResolution::Create("https://maps.example.invalid/wms", config, tiny, deadline);
    REQUIRE_FALSE(denied.IsSuccess());
    CHECK(denied.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(tiny.GetUsedBytes() == 0);
}

TEST_CASE("SystemProxyEnvironmentSnapshotPreservesProtocolAndCredentialMeaning")
{
    SystemProxyConfig config;
    config.proxy = "http=http://first.example.invalid;https=http://fixture%3Duser:fixture%3Bpass@second.example.invalid:8443;all=socks5h://fallback.example.invalid:1080";
    const auto http = ResolveSystemProxyConfig("http://maps.example.invalid/wms", config);
    REQUIRE(http.IsSuccess());
    CHECK(http.GetValue()->host == "first.example.invalid");
    CHECK(http.GetValue()->port == 80);
    const auto https = ResolveSystemProxyConfig("https://maps.example.invalid/wms", config);
    REQUIRE(https.IsSuccess());
    CHECK(https.GetValue()->host == "second.example.invalid");
    CHECK(https.GetValue()->username == "fixture=user");
    CHECK(https.GetValue()->password == "fixture;pass");
    config.proxy = "all=socks5h://fallback.example.invalid";
    const auto all = ResolveSystemProxyConfig("https://maps.example.invalid/wms", config);
    REQUIRE(all.IsSuccess());
    CHECK(all.GetValue()->type == ProxyType::Socks5);
    CHECK(all.GetValue()->host == "fallback.example.invalid");
    CHECK(all.GetValue()->port == 1080);
    config.proxy = "http://fixture:password%00@proxy.example.invalid:80";
    CHECK_FALSE(ResolveSystemProxyConfig("https://maps.example.invalid/wms", config).IsSuccess());
}

#ifdef _WIN32
TEST_CASE("SystemProxyPacUsesRealAsyncResolutionAndRetiresCallbacks")
{
    const auto useIpv6 = GENERATE(false, true);
    const std::string expectedHost = useIpv6 ? "2001:db8::5" : "pac.example.invalid";
    PacFixture fixture(useIpv6 ? "function FindProxyForURL(url, host) { return 'PROXY [2001:db8::5]:3187; DIRECT'; }" : "function FindProxyForURL(url, host) { return 'PROXY pac.example.invalid:3187; DIRECT'; }");
    SystemProxyConfig config;
    config.autoConfigUrl = fixture.GetUrl();
    config.proxy = "manual.example.invalid:3188";
    config.bypass = "*.example.invalid"; // 手动例外只作用于手动配置，不覆盖PAC的明确选择。
    BudgetLedger ledger(1024 * 1024);
    const auto startedAt = std::chrono::steady_clock::now();
    auto created = SystemProxyResolution::Create("https://maps.example.invalid/wms", config, ledger, startedAt + std::chrono::seconds(10));
    REQUIRE(created.IsSuccess());
    CHECK(std::chrono::steady_clock::now() - startedAt < std::chrono::seconds(1));
    WaitForResolution(*created.GetValue(), std::chrono::seconds(10));
    REQUIRE((*created.GetValue())->IsReady());
    REQUIRE((*created.GetValue())->IsIdle());
    const auto result = (*created.GetValue())->GetResult();
    REQUIRE(result.IsSuccess());
    CHECK(result.GetValue()->mode == ProxyMode::Custom);
    CHECK(result.GetValue()->type == ProxyType::Http);
    CHECK(result.GetValue()->host == expectedHost);
    CHECK(result.GetValue()->port == 3187);
    CHECK(fixture.GetNumRequests() > 0);
    CHECK(ledger.GetUsedBytes() > 0);
    created = Result<std::shared_ptr<SystemProxyResolution>>::Failure(Status::Error(StatusCode::Canceled, OperationStage::Processing, "fixture"));
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("SystemProxyPacDirectAndFailureAreNotConfused")
{
    for (const auto valid : {true, false})
    {
        PacFixture fixture(valid ? "function FindProxyForURL(url, host) { return 'DIRECT'; }" : "not a valid PAC script");
        SystemProxyConfig config;
        config.autoConfigUrl = fixture.GetUrl();
        BudgetLedger ledger(1024 * 1024);
        const auto created = SystemProxyResolution::Create("https://maps.example.invalid/wms", config, ledger, std::chrono::steady_clock::now() + std::chrono::seconds(10));
        REQUIRE(created.IsSuccess());
        WaitForResolution(*created.GetValue(), std::chrono::seconds(10));
        REQUIRE((*created.GetValue())->IsReady());
        REQUIRE((*created.GetValue())->IsIdle());
        const auto result = (*created.GetValue())->GetResult();
        CHECK(result.IsSuccess() == valid);
        if (valid)
        {
            REQUIRE(result.IsSuccess());
            CHECK(result.GetValue()->mode == ProxyMode::Direct);
        }
        else
        {
            CHECK(result.GetStatus().GetCode() == StatusCode::TransportError);
        }
        CHECK(fixture.GetNumRequests() > 0);
    }
}

TEST_CASE("SystemProxyPacFailureOnlyFallsBackToConfiguredManualProxy")
{
    PacFixture fixture("not a valid PAC script");
    SystemProxyConfig config;
    config.autoConfigUrl = fixture.GetUrl();
    config.proxy = "https=manual.example.invalid:3188";
    BudgetLedger ledger(1024 * 1024);
    const auto created = SystemProxyResolution::Create("https://maps.example.invalid/wms", config, ledger, std::chrono::steady_clock::now() + std::chrono::seconds(10));
    REQUIRE(created.IsSuccess());
    WaitForResolution(*created.GetValue(), std::chrono::seconds(10));
    REQUIRE((*created.GetValue())->IsReady());
    REQUIRE((*created.GetValue())->IsIdle());
    const auto result = (*created.GetValue())->GetResult();
    REQUIRE(result.IsSuccess());
    CHECK(result.GetValue()->mode == ProxyMode::Custom);
    CHECK(result.GetValue()->host == "manual.example.invalid");
    CHECK(result.GetValue()->port == 3188);
    CHECK(fixture.GetNumRequests() > 0);
}

TEST_CASE("SystemProxyPacCancellationAndDeadlineCloseRealHandles")
{
    for (const auto cancel : {true, false})
    {
        PacFixture fixture("function FindProxyForURL(url, host) { return 'DIRECT'; }", true);
        SystemProxyConfig config;
        config.autoConfigUrl = fixture.GetUrl();
        BudgetLedger ledger(1024 * 1024);
        const auto deadline = std::chrono::steady_clock::now() + (cancel ? std::chrono::seconds(10) : std::chrono::milliseconds(500));
        const auto created = SystemProxyResolution::Create("https://maps.example.invalid/wms", config, ledger, deadline);
        REQUIRE(created.IsSuccess());
        const auto requestDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (fixture.GetNumRequests() == 0 && !(*created.GetValue())->IsReady() && std::chrono::steady_clock::now() < requestDeadline)
        {
            (*created.GetValue())->Poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        REQUIRE(fixture.GetNumRequests() > 0);
        if (cancel)
        {
            (*created.GetValue())->Cancel();
        }
        WaitForResolution(*created.GetValue(), std::chrono::seconds(3));
        REQUIRE((*created.GetValue())->IsReady());
        REQUIRE((*created.GetValue())->IsIdle());
        const auto result = (*created.GetValue())->GetResult();
        CHECK_FALSE(result.IsSuccess());
        CHECK(result.GetStatus().GetCode() == (cancel ? StatusCode::Canceled : StatusCode::DeadlineExceeded));
    }
}

TEST_CASE("SystemProxyPacOwnedDestructionWaitsForRealRetirement")
{
    for (unsigned iteration = 0; iteration < 4; iteration++)
    {
        PacFixture fixture("function FindProxyForURL(url, host) { return 'DIRECT'; }", true);
        SystemProxyConfig config;
        config.autoConfigUrl = fixture.GetUrl();
        BudgetLedger ledger(1024 * 1024);
        auto created = SystemProxyResolution::Create("https://maps.example.invalid/wms", config, ledger, std::chrono::steady_clock::now() + std::chrono::seconds(10));
        REQUIRE(created.IsSuccess());
        const auto requestDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (fixture.GetNumRequests() == 0 && !(*created.GetValue())->IsReady() && std::chrono::steady_clock::now() < requestDeadline)
        {
            (*created.GetValue())->Poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        REQUIRE(fixture.GetNumRequests() > 0);
        CHECK_FALSE((*created.GetValue())->IsIdle());
        CHECK_FALSE((*created.GetValue())->GetResult().IsSuccess());
        const auto closedAt = std::chrono::steady_clock::now();
        created = Result<std::shared_ptr<SystemProxyResolution>>::Failure(Status::Error(StatusCode::Canceled, OperationStage::Processing, "fixture"));
        CHECK(std::chrono::steady_clock::now() - closedAt < std::chrono::seconds(1));
        CHECK(ledger.GetUsedBytes() == 0);
    }
}
#endif
