#include <catch2/catch_amalgamated.hpp>
#include <mapweaver/CrsCatalog.h>
#include <mapweaver/CrsMetadataSnapshot.h>
#include "../support/CrsFixture.h"
#include <algorithm>

using namespace mapweaver;
using namespace mapweaver_test;
namespace
{
TaskOutcome Await(const Result<std::shared_ptr<TaskHandle>>& started)
{
    REQUIRE(started.IsSuccess());
    const auto task = *started.GetValue();
    REQUIRE(WaitFor([&]
                    {
                        return task->GetOutcome().IsSuccess();
                    }));
    return *task->GetOutcome().GetValue();
}
}
TEST_CASE("CatalogUsesFixedDatabaseBeyondCommonCodes")
{
    CrsFixture fixture;
    const auto generation = fixture.session->GetState().generation;
    const auto result = Await(fixture.session->ListCrs({})).GetCrsCatalog();
    REQUIRE(result.IsSuccess());
    const auto& entries = (*result.GetValue())->GetEntries();
    REQUIRE(entries.size() > 1000);
    for (const auto& identifier : {"EPSG:2000", "EPSG:4326", "EPSG:3857", "ESRI:102726"})
    {
        const auto found = std::find_if(entries.begin(), entries.end(), [&](const CrsCatalogEntry& entry)
                                        {
                                            return entry.identifier == identifier;
                                        });
        REQUIRE(found != entries.end());
        CHECK(!found->name.empty());
        CHECK(!found->deprecated);
    }
    CHECK(fixture.session->GetState().generation == generation);
    CHECK((*result.GetValue())->GetDatabaseHash() == fixture.Resolve({CrsDialect::Authority, "EPSG:4326"})->GetDatabaseHash());
}
TEST_CASE("CatalogDeprecatedAuthorityAndMetadataAgree")
{
    CrsFixture fixture;
    CrsCatalogQuery query;
    query.authority = "EPSG";
    const auto current = Await(fixture.session->ListCrs(query)).GetCrsCatalog();
    REQUIRE(current.IsSuccess());
    query.includeDeprecated = true;
    const auto all = Await(fixture.session->ListCrs(query)).GetCrsCatalog();
    REQUIRE(all.IsSuccess());
    CHECK((*all.GetValue())->GetEntries().size() > (*current.GetValue())->GetEntries().size());
    for (const auto& entry : (*all.GetValue())->GetEntries())
    {
        CHECK(entry.authority == "EPSG");
    }
    const auto metadata = Await(fixture.session->InspectCrs({CrsDialect::Authority, "EPSG:4326"})).GetCrsMetadata();
    REQUIRE(metadata.IsSuccess());
    const auto snapshot = *metadata.GetValue();
    CHECK(snapshot->GetName() == "WGS 84");
    CHECK(snapshot->GetEllipsoidName() == "WGS 84");
    CHECK(!snapshot->GetDatumName().empty());
    CHECK(snapshot->GetAreaOfUse().hasBounds);
    CHECK(snapshot->GetAreaOfUse().westLongitudeDegrees == -180.0);
    CHECK(snapshot->GetAreaOfUse().northLatitudeDegrees == 90.0);
    REQUIRE(snapshot->GetResolvedCrs().IsSuccess());
    CHECK(snapshot->GetCanonicalWkt() == (*snapshot->GetResolvedCrs().GetValue())->GetCanonicalWkt());
}
TEST_CASE("InspectionKeepsWktAxesAreaAndSeparateAdmission")
{
    CrsFixture fixture;
    const auto projected = Await(fixture.session->InspectCrs({CrsDialect::Authority, "EPSG:3857"})).GetCrsMetadata();
    REQUIRE(projected.IsSuccess());
    CHECK(!(*projected.GetValue())->GetProjectionMethodName().empty());
    CHECK((*projected.GetValue())->GetAxes().size() == 2);
    const auto dimensional = Await(fixture.session->InspectCrs({CrsDialect::Authority, "EPSG:4979"})).GetCrsMetadata();
    REQUIRE(dimensional.IsSuccess());
    CHECK((*dimensional.GetValue())->GetAxes().size() == 3);
    CHECK(!(*dimensional.GetValue())->GetCanonicalWkt().empty());
    CHECK((*dimensional.GetValue())->GetResolvedCrs().GetStatus().GetCode() == StatusCode::MissingCoordinateComponent);
    const auto local = Await(fixture.session->InspectCrs(EngineeringDefinition("metre", "1"))).GetCrsMetadata();
    REQUIRE(local.IsSuccess());
    CHECK(!(*local.GetValue())->GetAreaOfUse().hasBounds);
    CHECK((*local.GetValue())->GetResolvedCrs().IsSuccess());
}
TEST_CASE("CatalogStopBudgetWrongKindAndRetainedLifetime")
{
    std::shared_ptr<const CrsCatalogSnapshot> retained;
    {
        CrsFixture fixture;
        const auto result = Await(fixture.session->ListCrs({}));
        REQUIRE(result.GetCrsCatalog().IsSuccess());
        retained = *result.GetCrsCatalog().GetValue();
        CHECK(result.GetCrs().GetStatus().GetCode() == StatusCode::WrongResultKind);
        const auto pending = fixture.session->ListCrs({});
        REQUIRE(pending.IsSuccess());
        REQUIRE((*pending.GetValue())->Cancel().IsSuccess());
        CHECK(Await(pending).GetCompletionStatus().GetCode() == StatusCode::Canceled);
    }
    CHECK(retained->GetEntries().size() > 1000);
    RuntimeOptions options;
    options.budgetLimits.numTraversalNodes = 1;
    CrsFixture limited(options);
    CHECK(Await(limited.session->ListCrs({})).GetCompletionStatus().GetCode() == StatusCode::ResourceExhausted);
}
