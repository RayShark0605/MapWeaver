#include <catch2/catch_amalgamated.hpp>
#include "http/UrlPolicy.h"
#include "http/HttpDeadline.h"
#include <array>
#include <vector>

using namespace mapweaver;

TEST_CASE("UrlSecretsAndDuplicateKeys")
{
    const std::string secret = "fixture-secret-sentinel";
    const std::vector<std::string> rejected{
        "https://user:" + secret + "@maps.example.invalid/wms",
        "https://maps.example.invalid/wms?token=" + secret,
        "https://maps.example.invalid/wms?%61ccess_token=" + secret,
        "https://maps.example.invalid/wms?Api_Key=" + secret,
        "https://maps.example.invalid/wms?option=value;token=" + secret,
        "https://maps.example.invalid/wms?SERVICE=WMS;service=WMS",
        "https://maps.example.invalid/wms?SERVICE=WMS&service=WMS",
        "https://maps.example.invalid/wms?REQUEST=GetMap&%72equest=GetCapabilities",
        "https://maps.example.invalid/wms?CRS=EPSG%3A4326&crs=EPSG%3A3857"};
    for (const auto& url : rejected)
    {
        const auto result = detail::ValidateUrl(url, false);
        REQUIRE_FALSE(result.IsSuccess());
        CHECK(result.GetStatus().GetDiagnostic().find(secret) == std::string::npos);
        CHECK(result.GetStatus().GetDiagnostic().find(url) == std::string::npos);
    }
    CHECK(detail::ValidateUrl("https://maps.example.invalid/wms?SERVICE=WMS&REQUEST=GetMap&LAYERS=one%2Ctwo", false).IsSuccess());
}

TEST_CASE("UrlPolicyExplicitHttpAndRelativeRedirects")
{
    CHECK_FALSE(detail::ValidateUrl("http://localhost:38479/wms", false).IsSuccess());
    const auto http = detail::ValidateUrl("http://localhost:38479/wms", true);
    REQUIRE(http.IsSuccess());
    CHECK_FALSE(http.GetValue()->isHttps);
    CHECK(detail::ValidateUrl("https://internal_maps.example.invalid/wms", false).IsSuccess());
    // 通用合成地址只核对准入；不扫描或请求真实私网服务。
    for (const auto& octets : std::vector<std::array<unsigned, 4>>{{{10, 0, 0, 1}}, {{172, 16, 0, 1}}, {{192, 168, 0, 1}}, {{127, 0, 0, 1}}})
    {
        const auto address = std::to_string(octets[0]) + "." + std::to_string(octets[1]) + "." + std::to_string(octets[2]) + "." + std::to_string(octets[3]);
        CHECK(detail::ValidateUrl("http://" + address + ":38479/wms", true).IsSuccess());
    }
    CHECK(detail::ValidateUrl("https://[fc00::1]:38479/wms", false).IsSuccess());
    const auto https = detail::ValidateUrl("https://maps.example.invalid/wms", false);
    REQUIRE(https.IsSuccess());
    CHECK(https.GetValue()->isHttps);
    CHECK(detail::ValidateUrl("https://[2001:db8::1]:443/wms", false).IsSuccess());
    CHECK_FALSE(detail::ValidateUrl("https://[1:::2]/wms", false).IsSuccess());
    CHECK(detail::ResolveRedirect(*https.GetValue(), "../other?SERVICE=WMS").IsSuccess());
    const auto declaredHttp = detail::ResolveRedirect(*https.GetValue(), "http://maps.example.invalid/ows?SERVICE=WMS&");
    REQUIRE(declaredHttp.IsSuccess());
    CHECK(declaredHttp.GetValue()->value == "http://maps.example.invalid/ows?SERVICE=WMS&");
    CHECK_FALSE(declaredHttp.GetValue()->isHttps);
    const auto relativeHttp = detail::ResolveRedirect(*declaredHttp.GetValue(), "next?value=one%2Btwo");
    REQUIRE(relativeHttp.IsSuccess());
    CHECK(relativeHttp.GetValue()->value == "http://maps.example.invalid/next?value=one%2Btwo");
    const auto backToHttps = detail::ResolveRedirect(*relativeHttp.GetValue(), "https://maps.example.invalid/final");
    REQUIRE(backToHttps.IsSuccess());
    CHECK(backToHttps.GetValue()->isHttps);
    CHECK_FALSE(detail::ResolveRedirect(*https.GetValue(), "//user:fixture-secret-sentinel@other.example.invalid/wms").IsSuccess());
}

TEST_CASE("UrlPolicyRejectsAmbiguousAndInvalidInputs")
{
    for (const auto* text : {"file:///resource", "ftp://maps.example.invalid/wms", "https://maps.example.invalid/wms#fragment", "https://maps.example.invalid/wms?token%00=x", "https://maps.example.invalid/wms?REQUEST=%zz", "https://maps.example.invalid/\r\nInjected: yes", "https://maps.example.invalid\\@other.example.invalid/wms"})
    {
        CHECK_FALSE(detail::ValidateUrl(text, true).IsSuccess());
    }
    CHECK_FALSE(detail::ValidateUrl(std::string(70000, 'x'), true).IsSuccess());
}
TEST_CASE("HttpDeadlineConversionDoesNotExpireEarly")
{
    using namespace std::chrono;
    CHECK(mapweaver::detail::GetHttpTimeoutMilliseconds(microseconds(1)) == 1);
    CHECK(mapweaver::detail::GetHttpTimeoutMilliseconds(microseconds(499999)) == 500);
    CHECK(mapweaver::detail::GetHttpTimeoutMilliseconds(milliseconds(500)) == 500);
    CHECK(mapweaver::detail::GetHttpTimeoutMilliseconds(microseconds(0)) == 0);
    CHECK(mapweaver::detail::GetHttpTimeoutMilliseconds(microseconds(-1)) <= 0);
}
