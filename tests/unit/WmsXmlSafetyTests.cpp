#include "../support/WmsFixture.h"
#include "../support/WmsAllocationObserver.h"
#include <algorithm>

using namespace mapweaver;
using namespace mapweaver_test;

TEST_CASE("WmsSafeVendorDoctypeDoesNotEnableEntities", "[wms-xml]")
{
    WmsFixture fixture;
    auto allowed = XmlText("capabilities-111.xml");
    const std::string original = "<!DOCTYPE WMT_MS_Capabilities SYSTEM \"https://schemas.opengis.net/wms/1.1.1/WMS_MS_Capabilities.dtd\">";
    ReplaceText(allowed, original, "<!DOCTYPE WMT_MS_Capabilities [<!ELEMENT VendorSpecificCapabilities EMPTY>]>");
    {
        const auto parsed = fixture.Parse(allowed);
        REQUIRE(parsed.IsSuccess());
        const auto& diagnostics = (*parsed.GetValue())->diagnostics;
        REQUIRE(diagnostics.size() == 1);
        CHECK(diagnostics[0].code == WmsDiagnosticCode::SafeVendorDoctype);
        CHECK(diagnostics[0].severity == WmsDiagnosticSeverity::Information);
        CHECK(diagnostics[0].field == WmsDiagnosticField::Doctype);
        CHECK(diagnostics[0].layerId == 0);
    }
    CHECK(fixture.ledger.GetUsedBytes() == 0);
    for (const auto& declaration : {"<!ENTITY injected 'value'>", "<!ENTITY injected SYSTEM 'file:///not-used'>", "<!ENTITY % parameter 'value'>", "<!ATTLIST Layer queryable CDATA '1'>", "<!NOTATION external SYSTEM 'https://example.invalid/not-used'>", "<!ELEMENT VendorSpecificCapabilities ANY>", "<!ELEMENT Layer EMPTY>", "<!ELEMENT VendorSpecificCapabilities (Layer*)>"})
    {
        auto denied = XmlText("capabilities-111.xml");
        ReplaceText(denied, original, std::string("<!DOCTYPE WMT_MS_Capabilities [") + declaration + "]>");
        CHECK(fixture.Parse(denied).GetStatus().GetCode() == StatusCode::UnsupportedInput);
        CHECK(fixture.ledger.GetUsedBytes() == 0);
    }
    auto wrongVersion = XmlText();
    ReplaceText(wrongVersion, "<WMS_Capabilities", "<!DOCTYPE WMS_Capabilities [<!ELEMENT VendorSpecificCapabilities EMPTY>]><WMS_Capabilities");
    CHECK(fixture.Parse(wrongVersion).GetStatus().GetCode() == StatusCode::UnsupportedInput);
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("WmsExpandedNamespaceCannotEscapeTemporaryBudget", "[wms-xml]")
{
    WmsFixture fixture;
    constexpr std::uint64_t limit = 16ULL * 1024 * 1024;
    fixture.ledger = detail::BudgetLedger(limit);
    auto xml = XmlText();
    std::string expansion = "<x:extension xmlns:x='https://example.invalid/" + std::string(8192, 'n') + "'>";
    for (std::size_t index = 0; index < 6000; index++)
    {
        expansion += "<x:n/>";
    }
    expansion += "</x:extension>";
    ReplaceText(xml, "<Capability>", expansion + "<Capability>");
    BeginWmsAllocationObservation();
    const auto parsed = fixture.Parse(xml);
    const auto peak = EndWmsAllocationObservation();
    INFO("Observed C++ allocations peak=" << peak << ", budget=" << limit);
    CHECK(parsed.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(peak <= limit);
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("WmsDenseLegacySrsCannotEscapeInterpretationBudget", "[wms-xml]")
{
    WmsFixture fixture;
    constexpr std::uint64_t limit = 1024ULL * 1024;
    fixture.ledger = detail::BudgetLedger(limit);
    auto xml = XmlText("capabilities-111.xml");
    std::string identifiers;
    for (std::size_t index = 0; index < 30000; index++)
    {
        identifiers += "a ";
    }
    ReplaceText(xml, "EPSG:4326 CRS:84 EPSG:32650", identifiers);
    BeginWmsAllocationObservation();
    const auto parsed = fixture.Parse(xml);
    const auto peak = EndWmsAllocationObservation();
    INFO("Observed C++ allocations peak=" << peak << ", budget=" << limit);
    CHECK(parsed.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(peak <= limit);
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}
