#include <mapweaver/Runtime.h>
#include <mapweaver/ProxyOptions.h>
#include <catch2/catch_amalgamated.hpp>

using namespace mapweaver;

TEST_CASE("ProxyOptionsValidateAndUpdateWithoutChangingRuntime")
{
    RuntimeOptions options;
    const auto created = Runtime::Create(options);
    REQUIRE(created.IsSuccess());
    const auto runtime = *created.GetValue();
    CHECK(runtime->GetProxyOptions().mode == ProxyMode::Direct);
    ProxyOptions proxy;
    proxy.mode = ProxyMode::Custom;
    proxy.host = "proxy.example.invalid";
    proxy.port = 8080;
    REQUIRE(runtime->SetProxyOptions(proxy).IsSuccess());
    CHECK(runtime->GetProxyOptions().host == proxy.host);
    proxy.port = 0;
    CHECK_FALSE(runtime->SetProxyOptions(proxy).IsSuccess());
    CHECK(runtime->GetProxyOptions().port == 8080);
    proxy.port = 8080;
    for (const auto& invalidHost : {"http:proxy", "[not-an-ipv6]", "user@proxy.example.invalid", "proxy.example.invalid/path"})
    {
        proxy.host = invalidHost;
        CHECK_FALSE(runtime->SetProxyOptions(proxy).IsSuccess());
        CHECK(runtime->GetProxyOptions().host == "proxy.example.invalid");
    }
    runtime->Close();
    CHECK(runtime->SetProxyOptions(ProxyOptions()).GetCode() == StatusCode::Closed);
}
