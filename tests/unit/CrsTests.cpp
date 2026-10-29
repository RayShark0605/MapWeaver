#include <catch2/catch_amalgamated.hpp>
#include <mapweaver/CrsDefinition.h>
#include <mapweaver/CrsSnapshot.h>
#include <mapweaver/Runtime.h>
#include "../support/ControlledClock.h"
#include "../support/CrsFixture.h"
#include "../support/DerivedProjectedFixture.h"
#include "crs/CrsResolver.h"
#include "../support/ManualNotificationContext.h"
#include <proj/internal/vendor/nlohmann/json.hpp>
#include <fstream>
#include <sqlite3.h>

using namespace mapweaver;
using namespace mapweaver_test;

TEST_CASE("CrsDerivedProjectedReferenceIncludesBaseAndAffine")
{
    CrsFixture fixture;
    const auto first = fixture.Resolve(DerivedProjectedDefinition());
    const auto changedBase = fixture.Resolve(DerivedProjectedDefinition("9"));
    const auto changedAffine = fixture.Resolve(DerivedProjectedDefinition("3", "5"));
    CHECK(first->GetKind() == CrsKind::Projected);
    REQUIRE(first->GetAxes().size() == 2);
    CHECK(first->GetAxes()[0].direction == "east");
    CHECK(first->GetAxes()[1].direction == "north");
    CHECK(first->GetAxes()[0].unitToSi == 1);
    CHECK(first->GetCanonicalWkt().find("DERIVEDPROJCRS[") == 0);
    const auto firstRecord = detail::CrsResolver::ShareRecord(*first);
    CHECK(firstRecord->referenceIdentity != detail::CrsResolver::ShareRecord(*changedBase)->referenceIdentity);
    CHECK(firstRecord->referenceIdentity != detail::CrsResolver::ShareRecord(*changedAffine)->referenceIdentity);
    const auto reference = nlohmann::json::parse(firstRecord->referenceIdentity);
    CHECK(reference.at("derived_projected").get<bool>());
    CHECK(reference.at("base_reference").at("method") == "EPSG:9807");
    CHECK(reference.at("method") == "EPSG:9624");
    CHECK(reference.at("base_axes").size() == 2);
}

TEST_CASE("CrsDerivedProjectedDoesNotBorrowBaseAuthority")
{
    CrsFixture fixture;
    auto definition = DerivedProjectedDefinition();
    definition.text.insert(definition.text.size() - 1, ",ID[\"EPSG\",32631]");
    const auto outcome = fixture.ResolveOutcome(definition);
    CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::InvalidCrs);
}

TEST_CASE("CrsDerivedProjectedDoesNotSilentlyDropThirdAxis")
{
    CrsFixture fixture;
    auto definition = DerivedProjectedDefinition();
    const std::string marker = "CS[Cartesian,2]";
    definition.text.replace(definition.text.find(marker), marker.size(), "CS[Cartesian,3]");
    definition.text.insert(definition.text.size() - 1, ",AXIS[\"height\",up,ORDER[3],LENGTHUNIT[\"metre\",1]]");
    const auto outcome = fixture.ResolveOutcome(definition);
    CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::MissingCoordinateComponent);
}

TEST_CASE("CrsPrivateRecordPreservesOriginalIdentityAndLifetime")
{
    std::shared_ptr<const detail::CrsRecord> retained;
    {
        CrsFixture fixture;
        const auto snapshot = fixture.Resolve({CrsDialect::Authority, "EPSG:4326"});
        const auto first = detail::CrsResolver::ShareRecord(*snapshot);
        const auto second = detail::CrsResolver::ShareRecord(*snapshot);
        REQUIRE(first != nullptr);
        REQUIRE(second != nullptr);
        CHECK(first == second);
        CHECK(first->hasRegisteredReference);
        CHECK(first->ownerIdentity != nullptr);
        CHECK(first->canonicalWkt == snapshot->GetCanonicalWkt());
        CHECK(first->databaseHash == snapshot->GetDatabaseHash());
        CHECK(first->axes.size() == 2);
        retained = first;
    }
    REQUIRE(retained != nullptr);
    CHECK(retained->kind == CrsKind::Geographic);
    CHECK(retained->axes[0].direction == "north");
    CHECK(retained->axes[1].direction == "east");
}

TEST_CASE("CrsPrivateRecordDoesNotJoinEqualLocalDefinitions")
{
    CrsFixture fixture;
    const auto first = fixture.Resolve(EngineeringDefinition("metre", "1"));
    const auto second = fixture.Resolve(EngineeringDefinition("metre", "1"));
    const auto firstRecord = detail::CrsResolver::ShareRecord(*first);
    const auto secondRecord = detail::CrsResolver::ShareRecord(*second);
    REQUIRE(firstRecord != nullptr);
    REQUIRE(secondRecord != nullptr);
    CHECK(firstRecord != secondRecord);
    CHECK(firstRecord->ownerIdentity == secondRecord->ownerIdentity);
    CHECK(firstRecord->canonicalWkt == secondRecord->canonicalWkt);
    CHECK_FALSE(firstRecord->hasRegisteredReference);
    CHECK_FALSE(secondRecord->hasRegisteredReference);
}

TEST_CASE("CrsDialectsAndAxes")
{
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
    const auto created = Runtime::Create(options);
    REQUIRE(created.IsSuccess());
    const auto runtime = *created.GetValue();
    const auto sessionResult = runtime->CreateMapSession();
    REQUIRE(sessionResult.IsSuccess());
    const auto session = *sessionResult.GetValue();
    const auto before = session->GetState();
    const auto submitted = session->ResolveCrs(CrsDefinition{CrsDialect::Authority, "EPSG:4326"});
    REQUIRE(submitted.IsSuccess());
    const auto task = *submitted.GetValue();
    REQUIRE(WaitFor([&]
                    {
                        return task->GetOutcome().IsSuccess();
                    }));
    const auto outcome = task->GetOutcome();
    INFO("completion code=" << static_cast<int>(outcome.GetValue()->GetCompletionStatus().GetCode()) << " diagnostic=" << outcome.GetValue()->GetCompletionStatus().GetDiagnostic());
    REQUIRE(outcome.GetValue()->GetCompletionStatus().IsSuccess());
    const auto resolved = outcome.GetValue()->GetCrs();
    REQUIRE(resolved.IsSuccess());
    const auto snapshot = *resolved.GetValue();
    REQUIRE(snapshot->GetAxes().size() == 2);
    CHECK(snapshot->GetAxes()[0].direction == "north");
    CHECK(snapshot->GetAxes()[1].direction == "east");
    CHECK(session->GetState().generation == before.generation);
    CHECK(session->Refresh().GetStatus().GetCode() == StatusCode::NoScene);
    const auto close = runtime->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    CHECK(snapshot->GetAxes()[0].direction == "north");
}

TEST_CASE("AllSelectedCrsDialectsPreserveAxes")
{
    std::ifstream input(MAPWEAVER_TEST_CRS_DEFINITIONS);
    REQUIRE(input.good());
    const auto definitions = nlohmann::json::parse(input);
    REQUIRE(definitions.size() == 5);
    CrsFixture fixture;
    for (const auto& item : definitions)
    {
        INFO(item.at("name").get<std::string>());
        const auto snapshot = fixture.Resolve({static_cast<CrsDialect>(item.at("dialect").get<int>()), item.at("text").get<std::string>()});
        CHECK(snapshot->GetKind() == CrsKind::Geographic);
        REQUIRE(snapshot->GetAxes().size() == 2);
        CHECK(snapshot->GetAxes()[0].direction == item.at("firstDirection").get<std::string>());
    }
}

TEST_CASE("NonWhitelistAndEngineering")
{
    CrsFixture fixture;
    const auto projected = fixture.Resolve({CrsDialect::Authority, "EPSG:32650"});
    CHECK(projected->GetKind() == CrsKind::Projected);
    CHECK(projected->GetAxes()[0].direction == "east");
    CHECK(projected->GetAxes()[0].unitToSi == 1.0);
    const auto engineering = fixture.Resolve(EngineeringDefinition("metre", "1"));
    CHECK(engineering->GetKind() == CrsKind::Engineering);
    CHECK(engineering->GetAxes()[1].direction == "north");
    const auto urn = fixture.Resolve({CrsDialect::Authority, "urn:ogc:def:crs:EPSG::32650"});
    CHECK(urn->GetKind() == CrsKind::Projected);
}

TEST_CASE("UnknownAliasMissingResourcesAndOblique")
{
    CrsFixture fixture;
    const auto before = fixture.session->GetState();
    for (const auto* text : {"CUSTOM:unconfigured", "4326", "WGS 84"})
    {
        const auto outcome = fixture.ResolveOutcome({CrsDialect::Authority, text});
        CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::InvalidCrs);
        CHECK_FALSE(outcome.GetCrs().IsSuccess());
    }
    for (const auto* text : {"EPSG:4979", "EPSG:4978", "EPSG:9000"})
    {
        CHECK(fixture.ResolveOutcome({CrsDialect::Authority, text}).GetCompletionStatus().GetCode() == StatusCode::MissingCoordinateComponent);
    }
    CHECK(fixture.ResolveOutcome({CrsDialect::Proj, "+proj=longlat +nadgrids=unapproved-grid +type=crs"}).GetCompletionStatus().GetCode() == StatusCode::MissingResource);
    CHECK(fixture.ResolveOutcome({CrsDialect::Proj, "+proj=pipeline +step +proj=unitconvert +xy_in=deg +xy_out=rad"}).GetCompletionStatus().GetCode() == StatusCode::InvalidCrs);
    const auto oblique = fixture.Resolve(EngineeringDefinition("metre", "1", "southEast", "northEast"));
    CHECK(oblique->GetAxes()[0].direction == "southEast");
    CHECK_FALSE(oblique->GetDefaultDisplayMapping().IsSuccess());
    CHECK(fixture.session->GetState().generation == before.generation);
    CHECK(fixture.session->GetState().currentTaskId == before.currentTaskId);
}

TEST_CASE("KnownAuthorityCannotBeRedefined")
{
    CrsFixture fixture;
    const CrsDefinition definition{CrsDialect::Wkt, "GEOGCRS[\"False WGS 84\",DATUM[\"Different frame\",ELLIPSOID[\"Different ellipsoid\",6400000,300]],CS[ellipsoidal,2],AXIS[\"latitude\",north,ORDER[1]],AXIS[\"longitude\",east,ORDER[2]],ANGLEUNIT[\"degree\",0.017453292519943295],ID[\"EPSG\",4326]]"};
    CHECK(fixture.ResolveOutcome(definition).GetCompletionStatus().GetCode() == StatusCode::InvalidCrs);
}

TEST_CASE("CrsHonorsMetadataAndTraversalOverrides")
{
    RuntimeOptions options;
    options.budgetLimits.numTraversalDepth = 2;
    CrsFixture fixture(options);
    CHECK(fixture.ResolveOutcome(EngineeringDefinition("metre", "1")).GetCompletionStatus().GetCode() == StatusCode::ResourceExhausted);
    RuntimeOptions smallOptions;
    smallOptions.budgetLimits.numMetadataBytes = 16;
    CrsFixture small(smallOptions);
    const auto rejected = small.session->ResolveCrs(EngineeringDefinition("metre", "1"));
    CHECK_FALSE(rejected.IsSuccess());
    CHECK(rejected.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    RuntimeOptions nodeOptions;
    nodeOptions.budgetLimits.numTraversalNodes = 2;
    CrsFixture fewNodes(nodeOptions);
    CHECK(fewNodes.ResolveOutcome({CrsDialect::Authority, "EPSG:4326"}).GetCompletionStatus().GetCode() == StatusCode::ResourceExhausted);
    RuntimeOptions inputOptions;
    inputOptions.budgetLimits.numTraversalNodes = 100;
    CrsFixture inputNodes(inputOptions);
    std::ifstream fixtureInput(MAPWEAVER_TEST_CRS_DEFINITIONS);
    const auto fixtures = nlohmann::json::parse(fixtureInput);
    auto inputDefinition = nlohmann::json::parse(fixtures[3].at("text").get<std::string>());
    REQUIRE(inputNodes.ResolveOutcome({CrsDialect::ProjJson, inputDefinition.dump()}).GetCompletionStatus().IsSuccess());
    for (int index = 0; index < 200; index++)
    {
        inputDefinition["uninterpreted_field_" + std::to_string(index)] = index;
    }
    CHECK(inputNodes.ResolveOutcome({CrsDialect::ProjJson, inputDefinition.dump()}).GetCompletionStatus().GetCode() == StatusCode::ResourceExhausted);
}

TEST_CASE("AuthorityVersionAndUtf8AreNotGuessed")
{
    CrsFixture fixture;
    CHECK_FALSE(fixture.ResolveOutcome({CrsDialect::Authority, "urn:ogc:def:crs:EPSG:unavailable-version:4326"}).GetCompletionStatus().IsSuccess());
    CHECK_FALSE(fixture.ResolveOutcome({CrsDialect::Authority, "https://www.opengis.net/def/crs/EPSG/unavailable-version/4326"}).GetCompletionStatus().IsSuccess());
    const auto valid = fixture.Resolve({CrsDialect::Authority, "https://www.opengis.net/def/crs/EPSG/0/4326"});
    CHECK(valid->GetAxes()[0].direction == "north");
    std::string malformed = "GEOGCRS[\"";
    malformed += static_cast<char>(0xc3);
    malformed += "(\"]";
    CHECK(fixture.ResolveOutcome({CrsDialect::Wkt, malformed}).GetCompletionStatus().GetCode() == StatusCode::InvalidArgument);
}

TEST_CASE("SecondAuthorityCannotHideRedefinition")
{
    CrsFixture fixture;
    const CrsDefinition definition{CrsDialect::Wkt, "GEOGCRS[\"False WGS 84\",DATUM[\"Different frame\",ELLIPSOID[\"Different ellipsoid\",6400000,300]],CS[ellipsoidal,2],AXIS[\"latitude\",north,ORDER[1]],AXIS[\"longitude\",east,ORDER[2]],ANGLEUNIT[\"degree\",0.017453292519943295],ID[\"CUSTOM\",\"fixture\"],ID[\"EPSG\",4326]]"};
    CHECK(fixture.ResolveOutcome(definition).GetCompletionStatus().GetCode() == StatusCode::InvalidCrs);
}

TEST_CASE("PolarAxesAreNotForcedIntoEastNorth")
{
    CrsFixture fixture;
    const auto snapshot = fixture.Resolve({CrsDialect::Authority, "EPSG:3413"});
    REQUIRE(snapshot->GetAxes().size() == 2);
    CHECK(snapshot->GetAxes()[0].direction == "south");
    CHECK(snapshot->GetAxes()[1].direction == "south");
    CHECK_FALSE(snapshot->GetDefaultDisplayMapping().IsSuccess());
    CHECK(snapshot->GetCanonicalWkt().find("MERIDIAN[") != std::string::npos);
}

TEST_CASE("CrsDeadlinePreservesQueryAndReleasesBackend")
{
    RuntimeOptions options;
    options.budgetLimits.cpuTimeout = std::chrono::milliseconds(1);
    CrsFixture fixture(options);
    const auto outcome = fixture.ResolveOutcome({CrsDialect::Authority, "EPSG:4326"});
    CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::DeadlineExceeded);
    CHECK_FALSE(outcome.GetCrs().IsSuccess());
    CHECK(fixture.session->GetState().generation == 0);
    const auto close = fixture.runtime->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    CHECK(sqlite3_memory_used() == 0);
}

TEST_CASE("ConcurrentCrsTasksCloseWithoutGlobalDatabaseRetention")
{
    CrsFixture fixture;
    const auto otherSession = fixture.runtime->CreateMapSession();
    REQUIRE(otherSession.IsSuccess());
    std::vector<std::shared_ptr<TaskHandle>> tasks;
    for (int index = 0; index < 6; index++)
    {
        const auto& session = index % 2 == 0 ? fixture.session : *otherSession.GetValue();
        const auto submitted = session->ResolveCrs({CrsDialect::Authority, index % 2 == 0 ? "EPSG:32650" : "EPSG:4326"});
        REQUIRE(submitted.IsSuccess());
        tasks.push_back(*submitted.GetValue());
    }
    for (const auto& task : tasks)
    {
        REQUIRE(WaitFor([&]
                        {
                            return task->GetOutcome().IsSuccess();
                        }));
        REQUIRE(task->GetOutcome().GetValue()->GetCrs().IsSuccess());
    }
    const auto held = *tasks[0]->GetOutcome().GetValue()->GetCrs().GetValue();
    const auto close = fixture.runtime->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    CHECK(sqlite3_memory_used() == 0);
    CHECK(held->GetKind() == CrsKind::Projected);
    CHECK(held->GetAxes()[0].unitToSi == 1.0);
}

TEST_CASE("NativeParserSafetyDepthIsExplicit")
{
    RuntimeOptions options;
    options.budgetLimits.numTraversalDepth = 1000;
    CrsFixture fixture(options);
    std::string text = "GEOGCRS[\"fixture\",";
    for (int depth = 0; depth < 100; depth++)
    {
        text += "EXTENSION[\"nested\",";
    }
    text += "\"leaf\"";
    text.append(101, ']');
    CHECK(fixture.ResolveOutcome({CrsDialect::Wkt, text}).GetCompletionStatus().GetCode() == StatusCode::ResourceExhausted);
}

TEST_CASE("WktBackslashIsNotAJsonEscape")
{
    CrsFixture fixture;
    auto definition = EngineeringDefinition("metre", "1");
    definition.text.replace(definition.text.find("Fixture local plane"), 19, "Fixture local plane\\");
    const auto snapshot = fixture.Resolve(definition);
    CHECK(snapshot->GetKind() == CrsKind::Engineering);
    CHECK(snapshot->GetDefinition().text == definition.text);
}

TEST_CASE("CrsFailureKeepsAcceptedMapIntent")
{
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
    RuntimeFixture fixture(options);
    REQUIRE(fixture.Submit(FailureWork(true)).IsSuccess());
    const auto before = fixture.session->GetState();
    REQUIRE(before.generation == 1);
    const auto submitted = fixture.session->ResolveCrs({CrsDialect::Authority, "CUSTOM:unknown"});
    REQUIRE(submitted.IsSuccess());
    const auto task = *submitted.GetValue();
    REQUIRE(WaitFor([&]
                    {
                        return task->GetOutcome().IsSuccess();
                    }));
    CHECK(task->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::InvalidCrs);
    CHECK(fixture.session->GetState().generation == before.generation);
    CHECK(fixture.session->GetState().currentTaskId == before.currentTaskId);
}
