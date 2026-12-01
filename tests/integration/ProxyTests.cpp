/** @file 通过公开C++14运行时验证受控代理；不读取或修改真实系统代理。 */
#include "../support/ControlledClock.h"
#include <catch2/catch_amalgamated.hpp>
#include <mapweaver/FrameSnapshot.h>
#include <mapweaver/Runtime.h>
#include <mapweaver/WmsSourceSnapshot.h>
#include <proj/internal/vendor/nlohmann/json.hpp>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace mapweaver;
using namespace mapweaver_test;

namespace
{
#ifdef _WIN32
std::wstring NativePath(const std::string& path)
{
    const auto numCharacters = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.c_str(), -1, nullptr, 0);
    REQUIRE(numCharacters > 0);
    std::wstring nativePath(static_cast<std::size_t>(numCharacters), L'\0');
    REQUIRE(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.c_str(), -1, &nativePath[0], numCharacters) == numCharacters);
    return nativePath;
}
#endif

std::ifstream OpenInput(const std::string& path)
{
#ifdef _WIN32
    return std::ifstream(NativePath(path).c_str(), std::ios::binary);
#else
    return std::ifstream(path, std::ios::binary);
#endif
}

std::string FixturePath()
{
#ifdef _WIN32
    const auto numCharacters = GetEnvironmentVariableW(L"MAPWEAVER_PROXY_FIXTURE", nullptr, 0);
    REQUIRE(numCharacters > 0);
    std::wstring nativePath(numCharacters, L'\0');
    REQUIRE(GetEnvironmentVariableW(L"MAPWEAVER_PROXY_FIXTURE", &nativePath[0], numCharacters) > 0);
    const auto numBytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, nativePath.c_str(), -1, nullptr, 0, nullptr, nullptr);
    REQUIRE(numBytes > 0);
    std::string path(static_cast<std::size_t>(numBytes), '\0');
    REQUIRE(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, nativePath.c_str(), -1, &path[0], numBytes, nullptr, nullptr) == numBytes);
    path.pop_back();
    return path;
#else
    const auto* path = std::getenv("MAPWEAVER_PROXY_FIXTURE");
    REQUIRE(path != nullptr);
    return path;
#endif
}

TaskOutcome Await(const std::shared_ptr<TaskHandle>& task)
{
    REQUIRE(WaitFor([&]
    {
        return task->GetOutcome().IsSuccess();
    }));
    return *task->GetOutcome().GetValue();
}

class ProxyFixture
{
public:
    ProxyFixture()
    {
        auto input = OpenInput(FixturePath());
        REQUIRE(input.good());
        metadata = nlohmann::json::parse(input);
    }

    ProxyOptions Proxy(const std::string& name, const ProxyType type = ProxyType::Http) const
    {
        const auto& endpoint = metadata.at("proxies").at(name);
        ProxyOptions options;
        options.mode = ProxyMode::Custom;
        options.type = type;
        options.host = endpoint.at("host").get<std::string>();
        options.port = endpoint.at("port").get<std::uint16_t>();
        if (name == "httpAuth" || name == "socks5Auth")
        {
            options.username = "fixture-user";
            options.password = "fixture-password";
        }
        return options;
    }

    std::shared_ptr<Runtime> Create(const ProxyOptions& proxy = ProxyOptions(), const std::chrono::milliseconds deadline = std::chrono::seconds(4), const std::uint32_t numRetries = 0) const
    {
        RuntimeOptions options;
        options.resourceLocations.resourceDirectory = metadata.at("resources").at("trusted").get<std::string>();
        options.proxyOptions = proxy;
        options.budgetLimits.metadataDeadline = deadline;
        options.budgetLimits.numAutomaticRetries = numRetries;
        options.budgetLimits.retryJitter = std::chrono::milliseconds(0);
        const auto result = Runtime::Create(options);
        INFO(result.GetStatus().GetDiagnostic());
        REQUIRE(result.IsSuccess());
        return *result.GetValue();
    }

    std::shared_ptr<MapSession> Session(const std::shared_ptr<Runtime>& runtime) const
    {
        const auto result = runtime->CreateMapSession();
        REQUIRE(result.IsSuccess());
        return *result.GetValue();
    }

    WmsConnectionSpec Connection(const std::string& target = "http", const std::string& route = "/wms/capabilities130") const
    {
        WmsConnectionSpec connection;
        connection.url = metadata.at("urls").at(target).get<std::string>() + route;
        connection.allowHttp = target != "valid";
        return connection;
    }

    std::shared_ptr<TaskHandle> Start(const std::shared_ptr<MapSession>& session, const WmsConnectionSpec& connection) const
    {
        const auto result = session->DiscoverWms(connection);
        REQUIRE(result.IsSuccess());
        return *result.GetValue();
    }

    TaskOutcome Discover(const std::shared_ptr<MapSession>& session, const WmsConnectionSpec& connection) const
    {
        return Await(Start(session, connection));
    }

    void Close(const std::shared_ptr<Runtime>& runtime) const
    {
        const auto close = runtime->Close();
        REQUIRE(WaitFor([&]
        {
            return close->GetState().IsQuiescent();
        }));
        CHECK(close->GetState().AreOwnedThreadsStopped());
    }

    std::vector<nlohmann::json> Events() const
    {
        auto input = OpenInput(metadata.at("proxyLog").get<std::string>());
        REQUIRE(input.good());
        std::vector<nlohmann::json> events;
        std::string line;
        while (std::getline(input, line))
        {
            // 写线程仅追加；读取中出现的未完成尾行留到下一次轮询。
            if (!input.eof() && !line.empty())
            {
                events.push_back(nlohmann::json::parse(line));
            }
        }
        return events;
    }

    unsigned Count(const std::string& proxy, const std::string& event, const std::string& route = "") const
    {
        unsigned count = 0;
        for (const auto& entry : Events())
        {
            if (entry.at("proxy") == proxy && entry.at("event") == event && (route.empty() || entry.value("route", "") == route))
            {
                count++;
            }
        }
        return count;
    }

    void CheckNoCredentialLeak() const
    {
        for (const auto& entry : Events())
        {
            if (entry.at("proxy") == "origin")
            {
                CHECK_FALSE(entry.value("proxyAuthorizationPresent", false));
                CHECK_FALSE(entry.value("credentialSentinelPresent", false));
            }
        }
        CHECK(Count("environmentTrap", "rejected") == 0);
    }

    void Release(const std::string& name) const
    {
        const auto path = metadata.at("controlDirectory").get<std::string>() + "/" + name + ".release";
#ifdef _WIN32
        std::ofstream output(NativePath(path).c_str(), std::ios::binary);
#else
        std::ofstream output(path, std::ios::binary);
#endif
        REQUIRE(output.good());
        output << "release\n";
        output.close();
        REQUIRE(output.good());
    }

    nlohmann::json metadata;
};

void CheckDiscovered(const TaskOutcome& outcome)
{
    INFO(outcome.GetCompletionStatus().GetDiagnostic());
    REQUIRE(outcome.GetCompletionStatus().IsSuccess());
    REQUIRE(outcome.GetWmsSource().IsSuccess());
    CHECK((*outcome.GetWmsSource().GetValue())->GetVersion() == WmsVersion::V130);
}
} // namespace

TEST_CASE("ProxyHttpForwardAndAuthentication")
{
    ProxyFixture fixture;
    for (const auto& proxyName : {"http", "httpAuth"})
    {
        const auto runtime = fixture.Create(fixture.Proxy(proxyName));
        const auto session = fixture.Session(runtime);
        CheckDiscovered(fixture.Discover(session, fixture.Connection()));
        CHECK(fixture.Count(proxyName, "http-forward") == 1);
        if (std::string(proxyName) == "httpAuth")
        {
            CHECK(fixture.Count(proxyName, "auth-accepted") >= 1);
        }
        CHECK(session->GetState().generation == 0);
        fixture.Close(runtime);
    }
    CHECK(fixture.Count("origin", "source", "/wms/capabilities130") == 2);
    fixture.CheckNoCredentialLeak();
}

TEST_CASE("ProxyHttpsConnectAndAuthentication")
{
    ProxyFixture fixture;
    for (const auto& proxyName : {"http", "httpAuth"})
    {
        const auto runtime = fixture.Create(fixture.Proxy(proxyName));
        const auto session = fixture.Session(runtime);
        CheckDiscovered(fixture.Discover(session, fixture.Connection("valid")));
        CHECK(fixture.Count(proxyName, "connect") == 1);
        CHECK(fixture.Count(proxyName, "http-forward") == 0);
        fixture.Close(runtime);
    }
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = fixture.metadata.at("resources").at("wrong").get<std::string>();
    options.proxyOptions = fixture.Proxy("http");
    options.budgetLimits.numAutomaticRetries = 0;
    const auto created = Runtime::Create(options);
    REQUIRE(created.IsSuccess());
    const auto runtime = *created.GetValue();
    const auto rejected = fixture.Discover(fixture.Session(runtime), fixture.Connection("valid"));
    CHECK(rejected.GetCompletionStatus().GetCode() == StatusCode::TlsValidationFailed);
    CHECK_FALSE(rejected.GetWmsSource().IsSuccess());
    fixture.Close(runtime);
    CHECK(fixture.Count("origin", "source", "/wms/capabilities130") == 2);
    fixture.CheckNoCredentialLeak();
}

TEST_CASE("ProxySocks5ResolvesAtProxy")
{
    ProxyFixture fixture;
    for (const auto& proxyName : {"socks5", "socks5Auth"})
    {
        const auto runtime = fixture.Create(fixture.Proxy(proxyName, ProxyType::Socks5));
        CheckDiscovered(fixture.Discover(fixture.Session(runtime), fixture.Connection("socksSynthetic")));
        CHECK(fixture.Count(proxyName, "socks-connect") == 1);
        CHECK(fixture.Count(proxyName, "remote-dns") == 1);
        if (std::string(proxyName) == "socks5Auth")
        {
            CHECK(fixture.Count(proxyName, "auth-accepted") == 1);
        }
        fixture.Close(runtime);
    }
    CHECK(fixture.Count("origin", "source", "/wms/capabilities130") == 2);
    fixture.CheckNoCredentialLeak();
}

TEST_CASE("ProxyExplicitDirectAndBypassIgnoreEnvironment")
{
    ProxyFixture fixture;
    const auto runtime = fixture.Create();
    const auto session = fixture.Session(runtime);
    CHECK(runtime->GetProxyOptions().mode == ProxyMode::Direct);
    CheckDiscovered(fixture.Discover(session, fixture.Connection()));
    CHECK(fixture.Count("httpAuth", "http-forward") == 0);
    auto custom = fixture.Proxy("httpAuth");
    custom.bypassHosts = {"localhost"};
    REQUIRE(runtime->SetProxyOptions(custom).IsSuccess());
    CheckDiscovered(fixture.Discover(session, fixture.Connection()));
    CHECK(fixture.Count("httpAuth", "http-forward") == 0);
    custom.bypassHosts.clear();
    REQUIRE(runtime->SetProxyOptions(custom).IsSuccess());
    CheckDiscovered(fixture.Discover(session, fixture.Connection()));
    CHECK(fixture.Count("httpAuth", "http-forward") == 1);
    REQUIRE(runtime->SetProxyOptions(ProxyOptions()).IsSuccess());
    CheckDiscovered(fixture.Discover(session, fixture.Connection()));
    CHECK(fixture.Count("httpAuth", "http-forward") == 1);
    CHECK(fixture.Count("origin", "source", "/wms/capabilities130") == 4);
    fixture.Close(runtime);
    fixture.CheckNoCredentialLeak();
}

TEST_CASE("ProxyFailureDoesNotFallback")
{
    ProxyFixture fixture;
    for (const auto& proxyName : {"httpReject", "httpAuth", "socks5Auth"})
    {
        auto proxy = fixture.Proxy(proxyName, std::string(proxyName) == "socks5Auth" ? ProxyType::Socks5 : ProxyType::Http);
        if (std::string(proxyName) != "httpReject")
        {
            proxy.password = "wrong-proxy-password";
        }
        const auto runtime = fixture.Create(proxy);
        const auto outcome = fixture.Discover(fixture.Session(runtime), fixture.Connection());
        const auto& status = outcome.GetCompletionStatus();
        CHECK_FALSE(status.IsSuccess());
        if (std::string(proxyName) != "httpReject")
        {
            CHECK(status.GetCode() == StatusCode::ProxyAuthenticationFailed);
        }
        CHECK_FALSE(outcome.GetWmsSource().IsSuccess());
        CHECK(status.GetDiagnostic().find("fixture-password") == std::string::npos);
        CHECK(status.GetDiagnostic().find("wrong-proxy-password") == std::string::npos);
        CHECK(status.GetDiagnostic().find("fixture-user") == std::string::npos);
        fixture.Close(runtime);
    }
    CHECK(fixture.Count("httpReject", "rejected") >= 1);
    CHECK(fixture.Count("httpAuth", "auth-rejected") >= 1);
    CHECK(fixture.Count("socks5Auth", "auth-rejected") >= 1);
    CHECK(fixture.Count("origin", "source") == 0);
    fixture.CheckNoCredentialLeak();
}

TEST_CASE("ProxyUpdatesOnlyNewRequestsAndKeepsInflightSnapshot")
{
    ProxyFixture fixture;
    const auto runtime = fixture.Create(fixture.Proxy("httpHeld"), std::chrono::seconds(4), 1);
    const auto session = fixture.Session(runtime);
    const auto retained = fixture.Discover(session, fixture.Connection("http", "/scene/red/capabilities"));
    CheckDiscovered(retained);
    WmsLayerSelection selection;
    selection.source = *retained.GetWmsSource().GetValue();
    selection.layerId = 2;
    selection.format = "image/png";
    selection.crsIdentifier = "CRS:84";
    const auto layer = runtime->CreateLayerSource(selection);
    REQUIRE(layer.IsSuccess());
    SceneSpec scene;
    scene.layers.push_back({*layer.GetValue(), true});
    scene.view.crs = (*layer.GetValue())->GetCrs();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid.numColumns = 3;
    scene.view.grid.numRows = 2;
    scene.view.grid.transform = {{10.0, 20.0, 0.0, 50.0, 0.0, -15.0}};
    const auto applied = session->ApplyScene(scene);
    REQUIRE(applied.IsSuccess());
    const auto frameOutcome = Await(*applied.GetValue());
    REQUIRE(frameOutcome.GetCompletionStatus().IsSuccess());
    const auto frame = *frameOutcome.GetFrame().GetValue();
    const auto generation = session->GetState().generation;
    REQUIRE(generation > 0);
    const auto held = fixture.Start(session, fixture.Connection("http", "/proxy/held-redirect"));
    REQUIRE(WaitFor([&]
    {
        return fixture.Count("httpHeld", "held", "/proxy/held-redirect") == 1;
    }));
    REQUIRE(runtime->SetProxyOptions(fixture.Proxy("httpSecond")).IsSuccess());
    CHECK(runtime->GetProxyOptions().port == fixture.Proxy("httpSecond").port);
    CHECK(session->GetState().generation == generation);
    CheckDiscovered(fixture.Discover(session, fixture.Connection()));
    CHECK(fixture.Count("httpSecond", "http-forward") == 1);
    CHECK_FALSE(held->GetOutcome().IsSuccess());
    fixture.Release("redirect");
    CheckDiscovered(Await(held));
    CHECK(fixture.Count("httpHeld", "http-forward", "/wms/capabilities130") == 1);
    CHECK(fixture.Count("httpSecond", "http-forward") == 1);
    CHECK(session->GetState().generation == generation);
    REQUIRE(frame->GetPixels(PixelFormat::Rgba8Srgb).IsSuccess());
    CHECK(frame->GetMetadata().generation == generation);
    CHECK((*layer.GetValue())->GetWmsSelection()->source == *retained.GetWmsSource().GetValue());
    REQUIRE(runtime->SetProxyOptions(fixture.Proxy("httpHeld")).IsSuccess());
    const auto retrying = fixture.Start(session, fixture.Connection("http", "/proxy/held-retry"));
    REQUIRE(WaitFor([&]
    {
        return fixture.Count("httpHeld", "held", "/proxy/held-retry") == 1;
    }));
    REQUIRE(runtime->SetProxyOptions(fixture.Proxy("httpSecond")).IsSuccess());
    fixture.Release("retry");
    CheckDiscovered(Await(retrying));
    CHECK(fixture.Count("httpHeld", "retry-forward", "/proxy/held-retry") == 1);
    CHECK(fixture.Count("httpSecond", "http-forward") == 1);
    CHECK(session->GetState().generation == generation);
    const auto refreshed = session->Refresh();
    REQUIRE(refreshed.IsSuccess());
    REQUIRE(Await(*refreshed.GetValue()).GetCompletionStatus().IsSuccess());
    CHECK(fixture.Count("httpSecond", "http-forward", "/scene/red/map") == 1);
    fixture.Close(runtime);
    fixture.CheckNoCredentialLeak();
}

TEST_CASE("ProxyCancelDeadlineAndClose")
{
    ProxyFixture fixture;
    for (const auto& action : {"cancel", "deadline", "close"})
    {
        const auto route = std::string("/proxy/hold/") + action;
        const auto runtime = fixture.Create(fixture.Proxy("httpHeld"), std::string(action) == "deadline" ? std::chrono::milliseconds(500) : std::chrono::seconds(4));
        const auto session = fixture.Session(runtime);
        const auto task = fixture.Start(session, fixture.Connection("http", route));
        REQUIRE(WaitFor([&]
        {
            return fixture.Count("httpHeld", "held", route) == 1;
        }));
        if (std::string(action) == "cancel")
        {
            REQUIRE(task->Cancel().IsSuccess());
        }
        else if (std::string(action) == "close")
        {
            fixture.Close(runtime);
        }
        const auto outcome = Await(task);
        CHECK(outcome.GetCompletionStatus().GetCode() == (std::string(action) == "deadline" ? StatusCode::DeadlineExceeded : StatusCode::Canceled));
        CHECK_FALSE(outcome.GetWmsSource().IsSuccess());
        REQUIRE(WaitFor([&]
        {
            return fixture.Count("httpHeld", "peer-closed", route) == 1;
        }));
        fixture.Close(runtime);
    }
    CHECK(fixture.Count("origin", "source") == 0);
    fixture.CheckNoCredentialLeak();
}
