#include "../support/WmsFixture.h"
#include <mapweaver/WmsDiagnostic.h>
#include "wms/WmsCrsPool.h"
#include <atomic>
#include <thread>

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_test;

TEST_CASE("WmsMetadataContractAndEmptyCrsList", "[wms-metadata]")
{
    const WmsLayerInfo empty;
    CHECK(empty.GetCrsIdentifiers().empty());
    CHECK(empty.metadataStatus.IsSuccess());
    const WmsStyle style;
    CHECK(style.metadataStatus.IsSuccess());
    WmsDiagnostic diagnostic;
    diagnostic.severity = WmsDiagnosticSeverity::Warning;
    diagnostic.code = WmsDiagnosticCode::MissingTitle;
    diagnostic.action = WmsDiagnosticAction::DisplayLabelFallback;
    diagnostic.field = WmsDiagnosticField::Title;
    CHECK(diagnostic.layerId == 0);
    CHECK(diagnostic.numOccurrences == 1);
    WmsFixture fixture;
    const auto source = fixture.Source();
    CHECK(source->GetDiagnostics().empty());
}

TEST_CASE("WmsCrsPoolSharesExactOrderAndIsolatesAdditions", "[wms-metadata]")
{
    WmsFixture fixture;
    {
        WmsCrsPool pool(fixture.ledger, fixture.context, fixture.limits);
        const auto first = pool.Intern({}, {"EPSG:4326", "CRS:84"});
        REQUIRE(first.IsSuccess());
        const auto same = pool.Intern(*first.GetValue(), {"CRS:84"});
        REQUIRE(same.IsSuccess());
        CHECK(*same.GetValue() == *first.GetValue());
        const auto identical = pool.Intern({}, {"EPSG:4326", "CRS:84"});
        REQUIRE(identical.IsSuccess());
        CHECK(*identical.GetValue() == *first.GetValue());
        const auto reordered = pool.Intern({}, {"CRS:84", "EPSG:4326"});
        REQUIRE(reordered.IsSuccess());
        CHECK(*reordered.GetValue() != *first.GetValue());
        const auto extended = pool.Intern(*first.GetValue(), {"EPSG:32650"});
        REQUIRE(extended.IsSuccess());
        WmsLayerInfo parent;
        WmsLayerInfo child;
        WmsLayerAccess::SetCrsList(parent, *first.GetValue());
        WmsLayerAccess::SetCrsList(child, *extended.GetValue());
        CHECK(parent.GetCrsIdentifiers() == std::vector<std::string>{"EPSG:4326", "CRS:84"});
        CHECK(child.GetCrsIdentifiers() == std::vector<std::string>{"EPSG:4326", "CRS:84", "EPSG:32650"});
        CHECK(pool.GetLists().size() == 3);
        CHECK(fixture.ledger.GetUsedBytes() > 0);
    }
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("WmsRetainedLayerKeepsOriginalCrsLease", "[wms-metadata]")
{
    WmsFixture fixture;
    std::shared_ptr<const WmsLayerInfo> retained;
    {
        const auto parsed = fixture.Parse(XmlText());
        REQUIRE(parsed.IsSuccess());
        retained = std::make_shared<WmsLayerInfo>((*parsed.GetValue())->layers[2]);
        CHECK(retained->GetCrsIdentifiers().size() == 4);
    }
    CHECK(fixture.ledger.GetUsedBytes() > 0);
    std::atomic<bool> readable{false};
    std::thread lastOwner([retained = std::move(retained), &readable]
                          {
                              readable.store(retained->GetCrsIdentifiers().size() == 4);
                          });
    lastOwner.join();
    CHECK(readable.load());
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("WmsCrsDistinctListsAndStopRespectBudget", "[wms-metadata]")
{
    WmsFixture fixture;
    fixture.limits.numPlanUnits = 32;
    {
        WmsCrsPool pool(fixture.ledger, fixture.context, fixture.limits);
        const auto first = pool.Intern({}, {"A", "B", "C", "D", "E", "F", "G", "H"});
        REQUIRE(first.IsSuccess());
        const auto second = pool.Intern(*first.GetValue(), {"I"});
        REQUIRE(second.IsSuccess());
        CHECK(pool.Intern(*second.GetValue(), {"J"}).GetStatus().GetCode() == StatusCode::ResourceExhausted);
        CHECK(pool.GetLists().size() == 2);
        fixture.context.stop->reason.store(StatusCode::Canceled);
        CHECK(pool.Intern(*first.GetValue(), {}).GetStatus().GetCode() == StatusCode::Canceled);
    }
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}
