#include "../support/WmsFixture.h"
#include "wms/WmsCrsPool.h"
#include <regex>

using namespace mapweaver;
using namespace mapweaver_test;

TEST_CASE("InheritanceNamedParentAndDefaultStyle")
{
    WmsFixture fixture;
    const auto parsed = fixture.Parse(XmlText());
    REQUIRE(parsed.IsSuccess());
    const auto& document = **parsed.GetValue();
    REQUIRE(document.layers.size() == 4);
    CHECK(document.layers[0].name.empty());
    CHECK(document.layers[1].name == "parent");
    CHECK(document.layers[1].parentLayerId == 1);
    CHECK(document.layers[2].parentLayerId == 2);
    CHECK(document.layers[2].styles[0].name == "paint & blue+green");
    CHECK(document.layers[2].styles[0].title == "Not a request name");
    CHECK(document.layers[2].GetCrsIdentifiers().size() == 4);
    CHECK(document.layers[2].boundingBoxes[1].bounds == std::array<double, 4>{{12, 22, 60, 44}});
    CHECK(document.layers[3].boundingBoxes[1].bounds == std::array<double, 4>{{10, 20, 70, 50}});
    CHECK(document.layers[2].layerId != document.layers[3].layerId);
    const auto legacy = fixture.Parse(XmlText("capabilities-111.xml"));
    REQUIRE(legacy.IsSuccess());
    CHECK((*legacy.GetValue())->version == WmsVersion::V111);
    CHECK((*legacy.GetValue())->layers[2].GetCrsIdentifiers().size() == 3);
    REQUIRE((*legacy.GetValue())->layers[2].dimensions.size() == 1);
    CHECK((*legacy.GetValue())->layers[2].dimensions[0].defaultValue == "2026-01-01");
}

TEST_CASE("TwoFormatsAreNotSingleton")
{
    WmsFixture fixture;
    const auto source = fixture.Source();
    REQUIRE(source->GetFormats() == std::vector<std::string>{"image/png", "image/jpeg"});
    CHECK(fixture.Layer(source).IsSuccess());
    CHECK(fixture.Layer(source, "EPSG:4326", "image/jpeg").GetStatus().GetCode() == StatusCode::UnsupportedInput);
}

TEST_CASE("CapabilitiesNamespacesEntitiesAndErrors")
{
    WmsFixture fixture;
    auto prefixed = XmlText();
    ReplaceText(prefixed, "xmlns:link=", "xmlns:different=");
    for (auto offset = prefixed.find("link:href"); offset != std::string::npos; offset = prefixed.find("link:href"))
    {
        prefixed.replace(offset, 9, "different:href");
    }
    CHECK(fixture.Parse(prefixed).IsSuccess());
    auto wrong = XmlText();
    ReplaceText(wrong, "http://www.opengis.net/wms", "https://namespace.invalid/wrong");
    CHECK_FALSE(fixture.Parse(wrong).IsSuccess());
    for (const auto& document : std::vector<std::string>{"<html>private fixture sentinel</html>", "<ServiceExceptionReport><ServiceException>private fixture sentinel</ServiceException></ServiceExceptionReport>", "<!DOCTYPE WMS_Capabilities [<!ENTITY value 'private fixture sentinel'>]>" + XmlText().substr(XmlText().find("<WMS_Capabilities")), "<WMS_Capabilities version='1.3.0'>"})
    {
        const auto result = fixture.Parse(document);
        CHECK_FALSE(result.IsSuccess());
        CHECK(result.GetStatus().GetDiagnostic().find("private fixture sentinel") == std::string::npos);
    }
    CHECK(fixture.Parse(XmlText("capabilities-111.xml")).IsSuccess());
}

TEST_CASE("CapabilitiesLimitsDuplicatesAndInheritanceExpansion")
{
    WmsFixture fixture;
    auto duplicate = XmlText();
    ReplaceText(duplicate, "<Name>parent</Name>", "<Name>parent</Name><Name>other</Name>");
    {
        const auto parsed = fixture.Parse(duplicate);
        REQUIRE(parsed.IsSuccess());
        CHECK_FALSE((*parsed.GetValue())->layers[1].metadataStatus.IsSuccess());
        CHECK((*parsed.GetValue())->layers[2].metadataStatus.IsSuccess());
        CHECK((*parsed.GetValue())->layers[3].metadataStatus.IsSuccess());
        CHECK_FALSE((*parsed.GetValue())->diagnostics.empty());
    }
    auto style = XmlText();
    ReplaceText(style, "<Name>parent</Name>", "<Name>parent</Name><Style><Name>paint &amp; blue+green</Name><Title>Override</Title></Style>");
    {
        const auto parsed = fixture.Parse(style);
        REQUIRE(parsed.IsSuccess());
        CHECK((*parsed.GetValue())->layers[1].styles[0].title == "Override");
        CHECK((*parsed.GetValue())->layers[0].styles[0].title == "Not a request name");
        CHECK((*parsed.GetValue())->diagnostics[0].code == WmsDiagnosticCode::ChildStyleOverride);
    }
    fixture.limits.numTraversalDepth = 3;
    CHECK(fixture.Parse(XmlText()).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    fixture.limits.numTraversalDepth = 64;
    fixture.limits.numTraversalNodes = 5;
    CHECK(fixture.Parse(XmlText()).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    fixture.limits.numTraversalNodes = 100000;
    fixture.limits.numPlanUnits = 4;
    CHECK(fixture.Parse(XmlText()).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    fixture.limits.numPlanUnits = 65536;
    fixture.limits.numMetadataBytes = 16;
    CHECK(fixture.Parse(XmlText()).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("CapabilitiesStructuralRulesDoNotGuessUnknownSemantics")
{
    WmsFixture fixture;
    auto prefixed = XmlText();
    ReplaceText(prefixed, "xmlns=", "xmlns:wm=");
    prefixed = std::regex_replace(prefixed, std::regex("<(/?)([A-Za-z][A-Za-z0-9]*)"), "<$1wm:$2");
    CHECK(fixture.Parse(prefixed).IsSuccess());
    auto missingServiceName = XmlText();
    ReplaceText(missingServiceName, "<Name>WMS</Name>", "");
    {
        const auto parsed = fixture.Parse(missingServiceName);
        REQUIRE(parsed.IsSuccess());
        CHECK((*parsed.GetValue())->diagnostics[0].code == WmsDiagnosticCode::NonStandardServiceName);
    }
    auto base = XmlText();
    ReplaceText(base, "<Capability>", "<Capability xml:base='different/'>");
    CHECK_FALSE(fixture.Parse(base).IsSuccess());
    auto legacy = XmlText("capabilities-111.xml");
    ReplaceText(legacy, "<Name>parent</Name>", "<Name>parent</Name><Dimension name='time' units='other'/>");
    {
        const auto parsed = fixture.Parse(legacy);
        REQUIRE(parsed.IsSuccess());
        CHECK_FALSE((*parsed.GetValue())->layers[1].metadataStatus.IsSuccess());
        CHECK((*parsed.GetValue())->layers[0].metadataStatus.IsSuccess());
    }
    auto entity = XmlText("capabilities-111.xml");
    ReplaceText(entity, "Controlled legacy service", "&notDeclared;");
    CHECK_FALSE(fixture.Parse(entity).IsSuccess());
    auto field = XmlText();
    ReplaceText(field, "Named parent", std::string(65537, 'x'));
    CHECK(fixture.Parse(field).GetStatus().GetCode() == StatusCode::ResourceExhausted);
}

TEST_CASE("CapabilitiesAccountingRetentionCancellationAndUtf16")
{
    WmsFixture fixture;
    {
        const auto document = fixture.Parse(XmlText());
        REQUIRE(document.IsSuccess());
        CHECK(fixture.ledger.GetUsedBytes() > 0);
        const auto copy = *document.GetValue();
        const auto used = fixture.ledger.GetUsedBytes();
        const auto second = copy;
        CHECK(fixture.ledger.GetUsedBytes() == used);
    }
    CHECK(fixture.ledger.GetUsedBytes() == 0);
    auto ascii = XmlText();
    ReplaceText(ascii, "encoding=\"UTF-8\"", "encoding=\"UTF-16\"");
    std::string utf16("\xff\xfe", 2);
    for (const auto character : ascii)
    {
        utf16.push_back(character);
        utf16.push_back(0);
    }
    CHECK(fixture.Parse(utf16).IsSuccess());
    fixture.context.stop->reason.store(StatusCode::Canceled);
    CHECK(fixture.Parse(XmlText()).GetStatus().GetCode() == StatusCode::Canceled);
    fixture.context.stop->reason.store(StatusCode::Ok);
    fixture.context.deadline = std::chrono::steady_clock::now();
    CHECK(fixture.Parse(XmlText()).GetStatus().GetCode() == StatusCode::DeadlineExceeded);
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("WmsDimensionNamesUnitsAndInheritedExtents")
{
    WmsFixture fixture;
    auto legacy = XmlText("capabilities-111.xml");
    ReplaceText(legacy, "<Name>parent</Name>", "<Name>parent</Name><Extent name='TIME' default='2026-02-01' nearestValue='1' multipleValues='1'>2026-02-01</Extent>");
    const auto parsed = fixture.Parse(legacy);
    REQUIRE(parsed.IsSuccess());
    REQUIRE((*parsed.GetValue())->layers[1].dimensions.size() == 1);
    CHECK((*parsed.GetValue())->layers[1].dimensions[0].defaultValue == "2026-02-01");
    CHECK((*parsed.GetValue())->layers[1].dimensions[0].nearestValue);
    CHECK((*parsed.GetValue())->layers[1].dimensions[0].multipleValues);
    auto modern = XmlText();
    ReplaceText(modern, "<Name>parent</Name>", "<Name>parent</Name><Dimension name='Time' units='ISO8601' default='2026-01-01'>2026-01-01</Dimension>");
    ReplaceText(modern, "<Name>child</Name>", "<Name>child</Name><Dimension name='time' units='other' default='1'>1</Dimension>");
    {
        const auto conflicting = fixture.Parse(modern);
        REQUIRE(conflicting.IsSuccess());
        CHECK((*conflicting.GetValue())->layers[1].metadataStatus.IsSuccess());
        CHECK_FALSE((*conflicting.GetValue())->layers[2].metadataStatus.IsSuccess());
        CHECK((*conflicting.GetValue())->layers[3].metadataStatus.IsSuccess());
    }
    ReplaceText(modern, "units='other' default='1'>1", "units='ISO8601' default='2026-02-01'>2026-02-01");
    CHECK(fixture.Parse(modern).IsSuccess());
}

TEST_CASE("WmsParserAllocationRefusalReturnsEveryLease")
{
    const auto xml = XmlText();
    for (const auto headroom : {0ULL, 4096ULL, 32768ULL})
    {
        WmsFixture fixture;
        fixture.ledger = mapweaver::detail::BudgetLedger(65536 + xml.size() * 128 + headroom);
        const auto parsed = fixture.Parse(xml);
        CHECK(parsed.GetStatus().GetCode() == StatusCode::ResourceExhausted);
        CHECK(fixture.ledger.GetUsedBytes() == 0);
    }
}

TEST_CASE("WmsTypedNumbersAndBooleansRespectVersionLexicalRules")
{
    WmsFixture fixture;
    auto modern = XmlText();
    ReplaceText(modern, "queryable=\"1\"", "queryable=\" true \" fixedWidth=' +3 ' noSubsets='false'");
    ReplaceText(modern, "minx=\"20\"", "minx=\" 20 \"");
    const auto parsed = fixture.Parse(modern);
    REQUIRE(parsed.IsSuccess());
    CHECK((*parsed.GetValue())->layers[1].queryable);
    CHECK_FALSE((*parsed.GetValue())->layers[1].noSubsets);
    CHECK((*parsed.GetValue())->layers[1].fixedWidth == 3);
    CHECK((*parsed.GetValue())->layers[1].boundingBoxes[0].bounds[0] == 20);
    auto legacy = XmlText("capabilities-111.xml");
    ReplaceText(legacy, "<Layer>", "<Layer queryable='true'>");
    const auto ignored = fixture.Parse(legacy);
    REQUIRE(ignored.IsSuccess());
    CHECK_FALSE((*ignored.GetValue())->layers[0].queryable);
    CHECK((*ignored.GetValue())->diagnostics[0].action == WmsDiagnosticAction::IgnoredField);
}

TEST_CASE("WmsProvidedCapabilitiesKeepRealStructure", "[provided]")
{
    const auto sampleIndex = GENERATE(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34);
    const std::array<std::size_t, 34> expectedLayers{{33, 4, 457, 16, 5, 4, 80, 14, 3, 2, 1608, 1096, 845, 227, 193, 103, 81, 18, 20, 6, 2, 2, 17, 145, 12, 12, 3, 7, 7, 11, 2, 2, 2, 2}};
    const auto file = std::string("real-world/sample-") + (sampleIndex < 10 ? "0" : "") + std::to_string(sampleIndex) + ".xml";
    WmsFixture fixture;
    const auto parsed = fixture.Parse(XmlText(file));
    INFO("Provided fixture " << sampleIndex << ", status " << static_cast<int>(parsed.GetStatus().GetCode()));
    REQUIRE(parsed.IsSuccess());
    CHECK((*parsed.GetValue())->layers.size() == expectedLayers[sampleIndex - 1]);
    const bool legacy = sampleIndex == 8 || sampleIndex == 10 || sampleIndex == 18 || sampleIndex == 24 || sampleIndex == 28 || sampleIndex >= 30;
    CHECK((*parsed.GetValue())->version == (legacy ? WmsVersion::V111 : WmsVersion::V130));
}

TEST_CASE("WmsLargeProvidedCapabilitiesShareDefaultPlanBudget", "[provided-budget]")
{
    const auto sampleIndex = GENERATE(1, 3, 13);
    const std::size_t expectedLayers = sampleIndex == 1 ? 33 : sampleIndex == 3 ? 457 : 845;
    const std::size_t expectedStored = sampleIndex == 1 ? 5854 : sampleIndex == 3 ? 193 : 7963;
    const std::size_t expectedReferenced = sampleIndex == 1 ? 193182 : sampleIndex == 3 ? 88201 : 6728735;
    const auto xml = XmlText(std::string("real-world/sample-") + (sampleIndex < 10 ? "0" : "") + std::to_string(sampleIndex) + ".xml");
    WmsFixture fixture;
    {
        const auto parsed = fixture.Parse(xml);
        REQUIRE(parsed.IsSuccess());
        CHECK((*parsed.GetValue())->layers.size() == expectedLayers);
        REQUIRE((*parsed.GetValue())->crsLists.size() == 1);
        CHECK((*parsed.GetValue())->crsLists[0]->identifiers.size() == expectedStored);
        std::size_t numReferencedEntries = 0;
        for (const auto& layer : (*parsed.GetValue())->layers)
        {
            CHECK(detail::WmsLayerAccess::GetCrsList(layer) == (*parsed.GetValue())->crsLists[0]);
            numReferencedEntries += layer.GetCrsIdentifiers().size();
        }
        CHECK(numReferencedEntries == expectedReferenced);
        CHECK(fixture.limits.numPlanUnits == 65536);
        CHECK(fixture.limits.numTotalBytes == 512ULL * 1024 * 1024);
        CHECK(fixture.ledger.GetUsedBytes() < fixture.limits.numTotalBytes);
    }
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("WmsGlobalCandidatesRespectOnePlanBudget")
{
    const std::string base = "<WMS_Capabilities xmlns='http://www.opengis.net/wms' xmlns:link='http://www.w3.org/1999/xlink' version='1.3.0'><Service><Name>WMS</Name></Service><Capability><Request><GetMap><Format>image/png</Format><DCPType><HTTP><Get><OnlineResource link:href='https://maps.invalid/map'/></Get></HTTP></DCPType></GetMap></Request><Layer><Title>Group</Title></Layer></Capability></WMS_Capabilities>";
    for (const auto field : {0, 1, 2})
    {
        WmsFixture fixture;
        fixture.limits.numPlanUnits = 8;
        REQUIRE(fixture.Parse(base).IsSuccess());
        auto xml = base;
        std::string declarations;
        for (std::size_t index = 0; index < 16; index++)
        {
            declarations += field == 1 ? "<DCPType><HTTP><Get><OnlineResource link:href='https://maps.invalid/map/" + std::to_string(index) + "'/></Get></HTTP></DCPType>" : "<Format>image/fixture-" + std::to_string(index) + "</Format>";
        }
        ReplaceText(xml, field == 2 ? "</Request>" : "</GetMap>", field == 2 ? "</Request><Exception>" + declarations + "</Exception>" : declarations + "</GetMap>");
        {
            const auto parsed = fixture.Parse(xml);
            CHECK(parsed.GetStatus().GetCode() == StatusCode::ResourceExhausted);
        }
        CHECK(fixture.ledger.GetUsedBytes() == 0);
    }
}
