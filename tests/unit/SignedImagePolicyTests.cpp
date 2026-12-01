#include "http/SignedImageReference.h"
#include <catch2/catch_amalgamated.hpp>

using namespace mapweaver;

TEST_CASE("SignedExportOriginEffectivePortAndOpaqueQuery")
{
    const auto base = detail::ValidateUrl("https://maps.example.invalid/arc/MapServer/export?f=json", false);
    REQUIRE(base.IsSuccess());
    detail::BudgetLedger ledger(1024 * 1024);
    const std::string original = "HTTPS://MAPS.EXAMPLE.INVALID:00443/object%2fKey?z=2&Sig=sample%2b+%20&a=1&a=2";
    const auto same = detail::SignedImageReference::Resolve(base.GetValue()->value, *base.GetValue(), original, {}, ledger);
    REQUIRE(same.IsSuccess());
    REQUIRE(same.GetValue()->signature);
    CHECK(same.GetValue()->routingUrl.find('?') == std::string::npos);
    CHECK(same.GetValue()->routingUrl.find("object") == std::string::npos);
    CHECK(same.GetValue()->signature->GetWireUrl() == original);
    const auto relative = detail::SignedImageReference::Resolve(base.GetValue()->value, *base.GetValue(), "../out/./a%2Fkey?Signature=leaf%2b+one", {}, ledger);
    REQUIRE(relative.IsSuccess());
    CHECK(relative.GetValue()->signature->GetWireUrl() == "https://maps.example.invalid/arc/out/a%2Fkey?Signature=leaf%2b+one");
    CHECK_FALSE(detail::ValidateUrl(original, true).IsSuccess());
    const auto ipv6 = detail::ValidateUrl("https://[2001:db8::1]/export", false);
    REQUIRE(ipv6.IsSuccess());
    const auto ipv6Data = detail::SignedImageReference::Resolve(ipv6.GetValue()->value, *ipv6.GetValue(), "https://[2001:db8:0:0:0:0:0:1]:443/map?sig=sample", {}, ledger);
    REQUIRE(ipv6Data.IsSuccess());
    CHECK(ipv6Data.GetValue()->signature);
    const auto otherPort = detail::SignedImageReference::Resolve(base.GetValue()->value, *base.GetValue(), "https://maps.example.invalid:8443/map?sig=sample", {}, ledger);
    CHECK(otherPort.GetStatus().GetCode() == StatusCode::CredentialTargetRejected);
    const auto offsite = "https://objects.example.invalid";
    const auto encodedKey = std::string(offsite) + "/bucket/a%2fb?X-Amz-Signature=sample";
    const auto fullOrigin = detail::SignedImageReference::Resolve(base.GetValue()->value, *base.GetValue(), encodedKey, {offsite}, ledger);
    REQUIRE(fullOrigin.IsSuccess());
    CHECK(fullOrigin.GetValue()->signature->GetWireUrl() == encodedKey);
    const auto constrainedPath = detail::SignedImageReference::Resolve(base.GetValue()->value, *base.GetValue(), encodedKey, {std::string(offsite) + "/bucket"}, ledger);
    CHECK(constrainedPath.GetStatus().GetCode() == StatusCode::CredentialTargetRejected);
    for (const auto& href : {"/map?X-Goog-Credential=sample", "/map?sig=sample&password=sample", "/map?sig=%0Dsample", "/map?sig=sample#fragment"})
    {
        CHECK_FALSE(detail::SignedImageReference::Resolve(base.GetValue()->value, *base.GetValue(), href, {}, ledger).IsSuccess());
    }
    const auto plain = detail::SignedImageReference::Resolve(base.GetValue()->value, *base.GetValue(), std::string(offsite) + "/map?expires=999&view=two", {}, ledger);
    REQUIRE(plain.IsSuccess());
    CHECK_FALSE(plain.GetValue()->signature);
    detail::BudgetLedger depleted(1);
    CHECK(detail::SignedImageReference::Resolve(base.GetValue()->value, *base.GetValue(), original, {}, depleted).GetStatus().GetCode() == StatusCode::ResourceExhausted);
}
