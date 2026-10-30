#include <catch2/catch_amalgamated.hpp>
#include "crs/ProjectionOperation.h"
#include "../support/CrsFixture.h"
#include "../support/MercatorOperationFixture.h"
#include <mapweaver/CoordinateOperationPolicy.h>
#include <mapweaver/CoordinateOperationDescription.h>
#include <chrono>
#include <cmath>
#include <limits>
#include <thread>

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_test;

namespace
{
WorkContext Work()
{
    return {std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(30)};
}

struct ProjectionFixture
{
    CrsFixture crs;
    BudgetLedger ledger{256ULL * 1024 * 1024};
    std::shared_ptr<const ResourceBundle> resources;
    ProjectionFixture()
    {
        ResourceLocations locations;
        locations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
        const auto opened = ResourceBundle::Open(locations, ledger);
        REQUIRE(opened.IsSuccess());
        resources = *opened.GetValue();
    }
};
}

TEST_CASE("BestAvailableCgcs2000KeepsQualityAndStrictDefault")
{
    ProjectionFixture fixture;
    const auto source = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4490"});
    const auto target = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto strict = ProjectionOperation::Create(*source, *target, fixture.resources, fixture.ledger, Work());
    REQUIRE_FALSE(strict.IsSuccess());
    CHECK(strict.GetStatus().GetCode() == StatusCode::UnprovenCrsRelation);
    const auto available = ProjectionOperation::Create(*source, *target, fixture.resources, fixture.ledger, Work(), CoordinateOperationPolicy::BestAvailable);
    INFO(available.GetStatus().GetDiagnostic());
    REQUIRE(available.IsSuccess());
    CoordinateOperationDescription description;
    description.sourceCrs = source;
    description.targetCrs = target;
    (*available.GetValue())->FillDescription(description);
    CHECK(description.sourceCrs == source);
    CHECK(description.targetCrs == target);
    CHECK(description.isBallpark);
    CHECK(description.usedFallback);
    CHECK_FALSE(description.hasAccuracy);
    CHECK_FALSE(description.identity.empty());
    const auto forward = (*available.GetValue())->Transform(ProjectionDirection::Forward, {{23.25, 113.5}}, Work());
    REQUIRE(forward.IsSuccess());
    // 只验证PROJ已声明的近似操作行为，不把数值不变当作大地基准的精确真值。
    CHECK(std::abs((*forward.GetValue())[0] - 23.25) < 1e-10);
    CHECK(std::abs((*forward.GetValue())[1] - 113.5) < 1e-10);
    const auto inverse = (*available.GetValue())->Transform(ProjectionDirection::Inverse, *forward.GetValue(), Work());
    REQUIRE(inverse.IsSuccess());
    CHECK(std::abs((*inverse.GetValue())[0] - 23.25) < 1e-10);
    CHECK(std::abs((*inverse.GetValue())[1] - 113.5) < 1e-10);
}

TEST_CASE("BestAvailableKeepsDefinedOperationsAndRejectsUnknownReferences")
{
    ProjectionFixture fixture;
    const auto geographic = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto mercator = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:3857"});
    const auto normal = ProjectionOperation::Create(*geographic, *mercator, fixture.resources, fixture.ledger, Work(), CoordinateOperationPolicy::BestAvailable);
    REQUIRE(normal.IsSuccess());
    CoordinateOperationDescription description;
    (*normal.GetValue())->FillDescription(description);
    CHECK_FALSE(description.isBallpark);
    CHECK_FALSE(description.usedFallback);
    const auto first = fixture.crs.Resolve(EngineeringDefinition("metre", "1"));
    const auto second = fixture.crs.Resolve(EngineeringDefinition("metre", "1"));
    const auto unknown = ProjectionOperation::Create(*first, *second, fixture.resources, fixture.ledger, Work(), CoordinateOperationPolicy::BestAvailable);
    REQUIRE_FALSE(unknown.IsSuccess());
    CHECK(unknown.GetStatus().GetCode() == StatusCode::UnprovenCrsRelation);
}

TEST_CASE("BestAvailableCanReplaceUnavailablePreferredOperation")
{
    ProjectionFixture fixture;
    const auto source = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:27700"});
    const auto target = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto strict = ProjectionOperation::Create(*source, *target, fixture.resources, fixture.ledger, Work());
    INFO(strict.GetStatus().GetDiagnostic());
    REQUIRE_FALSE(strict.IsSuccess());
    const auto available = ProjectionOperation::Create(*source, *target, fixture.resources, fixture.ledger, Work(), CoordinateOperationPolicy::BestAvailable);
    INFO(available.GetStatus().GetDiagnostic());
    REQUIRE(available.IsSuccess());
    CoordinateOperationDescription description;
    (*available.GetValue())->FillDescription(description);
    CHECK(description.usedFallback);
    CHECK_FALSE(description.identity.empty());
    const auto transformed = (*available.GetValue())->Transform(ProjectionDirection::Forward, {{530000, 180000}}, Work());
    REQUIRE(transformed.IsSuccess());
    CHECK(std::isfinite((*transformed.GetValue())[0]));
    CHECK(std::isfinite((*transformed.GetValue())[1]));
}

TEST_CASE("InvalidCoordinateOperationPolicyIsRejectedAtCreation")
{
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
    options.coordinateOperationPolicy = static_cast<CoordinateOperationPolicy>(99);
    const auto runtime = Runtime::Create(options);
    if (runtime.IsSuccess())
    {
        const auto closed = (*runtime.GetValue())->Close();
        REQUIRE(WaitFor([&]
        {
            return closed->GetState().IsQuiescent();
        }));
    }
    REQUIRE_FALSE(runtime.IsSuccess());
    CHECK(runtime.GetStatus().GetCode() == StatusCode::InvalidArgument);
}

TEST_CASE("ProjectionOperationUsesOriginalAxesAndSameInverse")
{
    ProjectionFixture fixture;
    const auto source = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto target = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:3857"});
    const auto created = ProjectionOperation::Create(*source, *target, fixture.resources, fixture.ledger, Work());
    REQUIRE(created.IsSuccess());
    const auto& operation = *created.GetValue();
    const auto forward = operation->Transform(ProjectionDirection::Forward, {{12, 34}}, Work());
    REQUIRE(forward.IsSuccess());
    const double radians = std::acos(-1.0) / 180;
    const double expectedX = 6378137 * 34 * radians;
    const double expectedY = 6378137 * std::asinh(std::tan(12 * radians));
    CHECK(std::abs((*forward.GetValue())[0] - expectedX) < 1e-7);
    CHECK(std::abs((*forward.GetValue())[1] - expectedY) < 1e-7);
    const auto inverse = operation->Transform(ProjectionDirection::Inverse, *forward.GetValue(), Work());
    REQUIRE(inverse.IsSuccess());
    CHECK(std::abs((*inverse.GetValue())[0] - 12) < 1e-11);
    CHECK(std::abs((*inverse.GetValue())[1] - 34) < 1e-11);
}

TEST_CASE("ProjectionOperationReusesProjForUtmAndCustomMercator")
{
    ProjectionFixture fixture;
    const auto source = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto utm = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:32632"});
    const auto createdUtm = ProjectionOperation::Create(*source, *utm, fixture.resources, fixture.ledger, Work());
    REQUIRE(createdUtm.IsSuccess());
    const auto projected = (*createdUtm.GetValue())->Transform(ProjectionDirection::Forward, {{55, 12}}, Work());
    REQUIRE(projected.IsSuccess());
    CHECK(std::abs((*projected.GetValue())[0] - 691875.632) < 0.001);
    CHECK(std::abs((*projected.GetValue())[1] - 6098907.825) < 0.001);
    const auto restored = (*createdUtm.GetValue())->Transform(ProjectionDirection::Inverse, *projected.GetValue(), Work());
    REQUIRE(restored.IsSuccess());
    CHECK(std::abs((*restored.GetValue())[0] - 55) < 1e-10);
    CHECK(std::abs((*restored.GetValue())[1] - 12) < 1e-10);
    const auto custom = fixture.crs.Resolve(MercatorOperationDefinition());
    const auto createdCustom = ProjectionOperation::Create(*source, *custom, fixture.resources, fixture.ledger, Work());
    INFO(createdCustom.GetStatus().GetDiagnostic());
    REQUIRE(createdCustom.IsSuccess());
    const auto converted = (*createdCustom.GetValue())->Transform(ProjectionDirection::Forward, {{10.375, 12.375}}, Work());
    REQUIRE(converted.IsSuccess());
    const double radians = std::acos(-1.0) / 180;
    const double flattening = 1 / 298.257223563;
    const double eccentricity = std::sqrt(flattening * (2 - flattening));
    const double latitude = 10.375 * radians;
    const double expectedX = 3.25 + 6378137 * 0.9996 * (12.375 - 11) * radians;
    const double expectedY = -4.5 + 6378137 * 0.9996 * (std::atanh(std::sin(latitude)) - eccentricity * std::atanh(eccentricity * std::sin(latitude)));
    CHECK(std::abs((*converted.GetValue())[0] - expectedX) < 1e-7);
    CHECK(std::abs((*converted.GetValue())[1] - expectedY) < 1e-7);
}

TEST_CASE("ProjectionOperationDoesNotGuessLocalReferenceOrCrossOwner")
{
    ProjectionFixture fixture;
    const auto first = fixture.crs.Resolve(EngineeringDefinition("metre", "1"));
    const auto second = fixture.crs.Resolve(EngineeringDefinition("metre", "1"));
    const auto same = ProjectionOperation::Create(*first, *first, fixture.resources, fixture.ledger, Work());
    REQUIRE(same.IsSuccess());
    const auto point = (*same.GetValue())->Transform(ProjectionDirection::Inverse, {{12.5, -34.25}}, Work());
    REQUIRE(point.IsSuccess());
    CHECK((*point.GetValue())[0] == 12.5);
    CHECK((*point.GetValue())[1] == -34.25);
    const auto independent = ProjectionOperation::Create(*first, *second, fixture.resources, fixture.ledger, Work());
    REQUIRE_FALSE(independent.IsSuccess());
    CHECK(independent.GetStatus().GetCode() == StatusCode::UnprovenCrsRelation);
    CrsFixture foreign;
    const auto other = foreign.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto mixed = ProjectionOperation::Create(*first, *other, fixture.resources, fixture.ledger, Work());
    REQUIRE_FALSE(mixed.IsSuccess());
    CHECK(mixed.GetStatus().GetCode() == StatusCode::InvalidArgument);
}

TEST_CASE("ProjectionOperationUsesCurrentWorkAndKeepsResourceLifetime")
{
    ProjectionFixture fixture;
    const auto source = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto target = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:3857"});
    const auto baseline = fixture.ledger.GetUsedBytes();
    std::weak_ptr<StopRecord> oldStop;
    std::shared_ptr<ProjectionOperation> operation;
    {
        const auto work = Work();
        oldStop = work.stop;
        const auto created = ProjectionOperation::Create(*source, *target, fixture.resources, fixture.ledger, work);
        REQUIRE(created.IsSuccess());
        operation = *created.GetValue();
    }
    CHECK(oldStop.expired());
    auto canceled = Work();
    canceled.stop->reason.store(StatusCode::Canceled);
    CHECK(operation->Transform(ProjectionDirection::Inverse, {{1000, 2000}}, canceled).GetStatus().GetCode() == StatusCode::Canceled);
    CHECK(ProjectionOperation::Create(*source, *target, fixture.resources, fixture.ledger, canceled).GetStatus().GetCode() == StatusCode::Canceled);
    auto expired = Work();
    expired.deadline = std::chrono::steady_clock::now();
    CHECK(operation->Transform(ProjectionDirection::Inverse, {{1000, 2000}}, expired).GetStatus().GetCode() == StatusCode::DeadlineExceeded);
    CHECK(operation->Transform(ProjectionDirection::Forward, {{91, 12}}, Work()).GetStatus().GetCode() == StatusCode::OutsideDomain);
    CHECK(operation->Transform(ProjectionDirection::Forward, {{std::numeric_limits<double>::quiet_NaN(), 12}}, Work()).GetStatus().GetCode() == StatusCode::InvalidArgument);
    CHECK(operation->Transform(ProjectionDirection::Forward, {{12, 34}}, Work()).IsSuccess());
    CHECK_FALSE(ProjectionOperation::Create(*source, *target, {}, fixture.ledger, Work()).IsSuccess());
    CHECK(ProjectionOperation::Create(*source, *target, fixture.resources, BudgetLedger(1024), Work()).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    std::thread lastRelease([&operation]()
    {
        operation.reset();
    });
    lastRelease.join();
    CHECK(fixture.ledger.GetUsedBytes() == baseline);
}
