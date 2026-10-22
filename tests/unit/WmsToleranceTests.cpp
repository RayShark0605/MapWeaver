#include "../support/WmsFixture.h"
#include <algorithm>

using namespace mapweaver;
using namespace mapweaver_test;

namespace
{
std::string CapabilitiesForLayers(const std::string& layers, const std::string& serviceName = "<Name>WMS</Name>")
{
    return "<WMS_Capabilities xmlns='http://www.opengis.net/wms' xmlns:xlink='http://www.w3.org/1999/xlink' version='1.3.0'><Service>" + serviceName + "<Title>Fixture</Title></Service><Capability><Request><GetMap><Format>image/png</Format><DCPType><HTTP><Get><OnlineResource xlink:href='https://maps.invalid/map'/></Get></HTTP></DCPType></GetMap></Request>" + layers + "</Capability></WMS_Capabilities>";
}
std::uint64_t CountDiagnostic(const detail::WmsDocument& document, const std::uint64_t layerId, const WmsDiagnosticCode code, const WmsDiagnosticAction action)
{
    std::uint64_t count = 0;
    for (const auto& diagnostic : document.diagnostics)
    {
        if (diagnostic.layerId == layerId && diagnostic.code == code && diagnostic.action == action)
        {
            count += diagnostic.numOccurrences;
        }
    }
    return count;
}
} // namespace

TEST_CASE("WmsServiceLabelsDoNotChangeRequestIdentity", "[wms-tolerance]")
{
    WmsFixture fixture;
    for (const auto& serviceName : {"", "<Name/>", "<Name>service label</Name>"})
    {
        const auto parsed = fixture.Parse(CapabilitiesForLayers("<Layer><CRS>EPSG:4326</CRS><Layer><Name> exact layer </Name><Title/><Style><Name> exact style </Name></Style></Layer></Layer>", serviceName));
        REQUIRE(parsed.IsSuccess());
        const auto& document = **parsed.GetValue();
        REQUIRE(document.layers.size() == 2);
        CHECK(document.layers[0].name.empty());
        CHECK(document.layers[0].title.empty());
        CHECK(document.layers[1].name == " exact layer ");
        CHECK(document.layers[1].title == " exact layer ");
        CHECK(document.layers[1].metadataStatus.IsSuccess());
        REQUIRE(document.layers[1].styles.size() == 1);
        CHECK(document.layers[1].styles[0].name == " exact style ");
        CHECK(document.layers[1].styles[0].title == " exact style ");
        CHECK(document.layers[1].styles[0].metadataStatus.IsSuccess());
        CHECK(CountDiagnostic(document, 0, WmsDiagnosticCode::NonStandardServiceName, WmsDiagnosticAction::PreservedWithWarning) == 1);
        CHECK(CountDiagnostic(document, 1, WmsDiagnosticCode::MissingTitle, WmsDiagnosticAction::DisplayLabelFallback) == 1);
        CHECK(CountDiagnostic(document, 2, WmsDiagnosticCode::MissingTitle, WmsDiagnosticAction::DisplayLabelFallback) == 2);
    }
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("WmsBadBoundsDoNotResurrectInheritedValues", "[wms-tolerance]")
{
    const std::string geographic = "<EX_GeographicBoundingBox><westBoundLongitude>0</westBoundLongitude><eastBoundLongitude>2</eastBoundLongitude><southBoundLatitude>0</southBoundLatitude><northBoundLatitude>2</northBoundLatitude></EX_GeographicBoundingBox>";
    auto badGeographic = geographic;
    ReplaceText(badGeographic, ">2</east", ">-1</east");
    WmsFixture fixture;
    const auto parsed = fixture.Parse(CapabilitiesForLayers("<Layer noSubsets='true'><Title>Group</Title><CRS>EPSG:4326</CRS><CRS>CRS:84</CRS><BoundingBox CRS='EPSG:4326' minx='0' miny='0' maxx='2' maxy='2'/>" + geographic + "<Layer><Name>bad range</Name><Title>Child</Title><BoundingBox CRS='EPSG:4326' minx='nan' miny='0' maxx='2' maxy='2'/><BoundingBox CRS='CRS:84' minx='0' miny='0' maxx='1' maxy='1'/>" + badGeographic + "<Layer><Name>repaired</Name><Title>Repaired</Title><BoundingBox CRS='EPSG:4326' minx='0' miny='0' maxx='1' maxy='1'/></Layer></Layer><Layer><Name>sibling</Name><Title>Sibling</Title></Layer></Layer>"));
    REQUIRE(parsed.IsSuccess());
    const auto& document = **parsed.GetValue();
    REQUIRE(document.layers.size() == 4);
    REQUIRE(document.layers[1].boundingBoxes.size() == 1);
    CHECK(document.layers[1].boundingBoxes[0].crsIdentifier == "CRS:84");
    CHECK_FALSE(document.layers[1].hasGeographicBounds);
    CHECK(document.layers[1].noSubsets);
    CHECK(document.layers[1].metadataStatus.IsSuccess());
    CHECK(document.layers[2].boundingBoxes.size() == 2);
    CHECK_FALSE(document.layers[2].hasGeographicBounds);
    CHECK(document.layers[3].boundingBoxes[0].bounds[2] == 2);
    CHECK(document.layers[3].hasGeographicBounds);
    CHECK(CountDiagnostic(document, 2, WmsDiagnosticCode::InvalidBounds, WmsDiagnosticAction::IgnoredField) == 2);
    for (const auto& value : {"-1", "0", "nan", "inf", "not-a-number"})
    {
        const auto invalid = fixture.Parse(CapabilitiesForLayers(std::string("<Layer><Title>Group</Title><BoundingBox CRS='CRS:84' minx='0' miny='0' maxx='") + value + "' maxy='2'/></Layer>"));
        REQUIRE(invalid.IsSuccess());
        CHECK((*invalid.GetValue())->layers[0].boundingBoxes.empty());
    }
}

TEST_CASE("WmsChildStyleOverrideAndSameLevelConflicts", "[wms-tolerance]")
{
    WmsFixture fixture;
    const auto parsed = fixture.Parse(CapabilitiesForLayers("<Layer><Title>Group</Title><CRS>EPSG:4326</CRS><Style><Name>paint</Name><Title>Parent</Title></Style><Style><Name>safe</Name><Title>Safe</Title></Style><Layer><Name>override</Name><Title>Child</Title><Style><Name>paint</Name><Title>Child paint</Title></Style></Layer><Layer><Name>sibling</Name><Title>Sibling</Title></Layer><Layer><Name>duplicate</Name><Title>Duplicate</Title><Style><Name>local</Name><Title>Same</Title></Style><Style><Name>local</Name><Title>Same</Title></Style></Layer><Layer><Name>conflict</Name><Title>Conflict</Title><Style><Name>local</Name><Title>First</Title></Style><Style><Name>local</Name><Title>Second</Title></Style><Style><Title>Unknown identity</Title></Style></Layer></Layer>"));
    REQUIRE(parsed.IsSuccess());
    const auto& document = **parsed.GetValue();
    REQUIRE(document.layers.size() == 5);
    CHECK(document.layers[0].styles[0].title == "Parent");
    CHECK(document.layers[1].styles[0].title == "Child paint");
    CHECK(document.layers[2].styles[0].title == "Parent");
    CHECK(document.layers[3].styles.size() == 3);
    CHECK(document.layers[3].styles[2].metadataStatus.IsSuccess());
    REQUIRE(document.layers[4].styles.size() == 4);
    CHECK_FALSE(document.layers[4].styles[2].metadataStatus.IsSuccess());
    CHECK(document.layers[4].styles[2].name == "local");
    CHECK_FALSE(document.layers[4].styles[3].metadataStatus.IsSuccess());
    CHECK(document.layers[4].styles[3].name.empty());
    CHECK(document.layers[4].styles[1].metadataStatus.IsSuccess());
    CHECK(document.layers[4].metadataStatus.IsSuccess());
    CHECK(CountDiagnostic(document, 2, WmsDiagnosticCode::ChildStyleOverride, WmsDiagnosticAction::UsedChildDeclaration) == 1);
    CHECK(CountDiagnostic(document, 4, WmsDiagnosticCode::DuplicateStyle, WmsDiagnosticAction::MergedEquivalent) == 1);
    CHECK(CountDiagnostic(document, 5, WmsDiagnosticCode::ConflictingStyle, WmsDiagnosticAction::DisabledCandidate) == 1);
}

TEST_CASE("WmsInvalidFieldPropagationAndExplicitRepair", "[wms-tolerance]")
{
    WmsFixture fixture;
    const auto parsed = fixture.Parse(CapabilitiesForLayers("<Layer noSubsets='unknown' fixedWidth='bad'><Title>Root</Title><CRS>EPSG:4326</CRS><Dimension name='time' units='ISO8601' default='2026-01-01'>2026-01-01</Dimension><Layer noSubsets='false'><Name>partly fixed</Name><Title>Partial</Title><Layer fixedWidth='256'><Name>bad units</Name><Title>Units</Title><Dimension name='time' units='other' default='1'>1</Dimension><Layer><Name>fixed</Name><Title>Fixed</Title><Dimension name='time' units='ISO8601' default='2026-02-01'>2026-02-01</Dimension></Layer></Layer></Layer><Layer><Name>unfixed</Name><Title>Unfixed</Title></Layer></Layer>"));
    REQUIRE(parsed.IsSuccess());
    const auto& document = **parsed.GetValue();
    REQUIRE(document.layers.size() == 5);
    CHECK_FALSE(document.layers[0].metadataStatus.IsSuccess());
    CHECK_FALSE(document.layers[1].metadataStatus.IsSuccess());
    CHECK_FALSE(document.layers[2].metadataStatus.IsSuccess());
    CHECK(document.layers[2].dimensions.empty());
    CHECK(document.layers[3].metadataStatus.IsSuccess());
    CHECK(document.layers[3].fixedWidth == 256);
    CHECK_FALSE(document.layers[3].noSubsets);
    CHECK(document.layers[3].dimensions[0].units == "ISO8601");
    CHECK_FALSE(document.layers[4].metadataStatus.IsSuccess());
    CHECK(CountDiagnostic(document, 5, WmsDiagnosticCode::InvalidInheritedMetadata, WmsDiagnosticAction::DisabledCandidate) > 0);
    const auto identities = fixture.Parse(CapabilitiesForLayers("<Layer><Title>Root</Title><Layer><Name>a</Name><Name>b</Name><Title>Unknown</Title><Layer><Name>known child</Name><Title>Known</Title></Layer></Layer><Layer><Name>first</Name><Title>First</Title><Dimension name='distance' units='m' default='1'>1</Dimension></Layer><Layer><Name>second</Name><Title>Second</Title><Dimension name='distance' units='ft' default='1'>1</Dimension></Layer></Layer>"));
    REQUIRE(identities.IsSuccess());
    CHECK_FALSE((*identities.GetValue())->layers[1].metadataStatus.IsSuccess());
    CHECK((*identities.GetValue())->layers[1].name.empty());
    CHECK((*identities.GetValue())->layers[2].metadataStatus.IsSuccess());
    CHECK((*identities.GetValue())->layers[3].metadataStatus.IsSuccess());
    CHECK((*identities.GetValue())->layers[4].metadataStatus.IsSuccess());
    const auto conflict = fixture.Parse(CapabilitiesForLayers("<Layer><Title>Root</Title><Dimension name='distance' units='m' default='1'>1</Dimension><Dimension name='distance' units='ft' default='1'>1</Dimension><Layer><Name>confirmed</Name><Title>Confirmed</Title><Dimension name='distance' units='ft' default='1'>1</Dimension></Layer></Layer>"));
    REQUIRE(conflict.IsSuccess());
    CHECK_FALSE((*conflict.GetValue())->layers[0].metadataStatus.IsSuccess());
    CHECK((*conflict.GetValue())->layers[1].metadataStatus.IsSuccess());
    const auto crs = fixture.Parse(CapabilitiesForLayers("<Layer><Title>Root</Title><CRS/><Layer><Name>inherited</Name><Title>Inherited</Title><Layer><Name>explicit</Name><Title>Explicit</Title><CRS>EPSG:4326</CRS></Layer></Layer></Layer>"));
    REQUIRE(crs.IsSuccess());
    CHECK_FALSE((*crs.GetValue())->layers[1].metadataStatus.IsSuccess());
    CHECK((*crs.GetValue())->layers[2].metadataStatus.IsSuccess());
    auto legacy = XmlText("capabilities-111.xml");
    ReplaceText(legacy, "<Name>parent</Name>", "<Name>parent</Name><Dimension name='time' units='other'/><Layer><Name>fixed</Name><Title>Fixed</Title><Dimension name='time' units='ISO8601'/><Extent name='time' default='2026-02-01'>2026-02-01</Extent></Layer>");
    const auto legacyRepair = fixture.Parse(legacy);
    REQUIRE(legacyRepair.IsSuccess());
    CHECK_FALSE((*legacyRepair.GetValue())->layers[1].metadataStatus.IsSuccess());
    CHECK((*legacyRepair.GetValue())->layers[2].metadataStatus.IsSuccess());
    CHECK((*legacyRepair.GetValue())->layers[2].dimensions[0].defaultValue == "2026-02-01");
}

TEST_CASE("WmsNoUsableLayersStillExposeDiagnostics", "[wms-tolerance]")
{
    WmsFixture fixture;
    const auto parsed = fixture.Parse(CapabilitiesForLayers("<Layer><Layer><Name>one</Name><Name>two</Name><Title>Unknown</Title></Layer><Layer><Name> </Name><Title>Empty identity</Title></Layer></Layer>"));
    REQUIRE(parsed.IsSuccess());
    const auto& document = **parsed.GetValue();
    REQUIRE(document.layers.size() == 3);
    CHECK(std::none_of(document.layers.begin(), document.layers.end(), [](const WmsLayerInfo& layer)
                       {
                           return !layer.name.empty() && layer.metadataStatus.IsSuccess();
                       }));
    CHECK_FALSE(document.diagnostics.empty());
    CHECK(CountDiagnostic(document, 2, WmsDiagnosticCode::InvalidLayerMetadata, WmsDiagnosticAction::DisabledCandidate) == 1);
}
