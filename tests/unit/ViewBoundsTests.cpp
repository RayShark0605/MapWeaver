#include <catch2/catch_amalgamated.hpp>
#include <mapweaver/ViewBoundsSnapshot.h>
#include "../support/CrsFixture.h"
#include <cmath>
#include <limits>

using namespace mapweaver;
using namespace mapweaver_test;
namespace
{
TaskOutcome AwaitBounds(const Result<std::shared_ptr<TaskHandle>>& started)
{
    REQUIRE(started.IsSuccess());
    const auto task = *started.GetValue();
    REQUIRE(WaitFor([&]
                    {
                        return task->GetOutcome().IsSuccess();
                    }));
    return *task->GetOutcome().GetValue();
}
ViewBoundsSpec GeographicView(CrsFixture& fixture)
{
    ViewBoundsSpec spec;
    spec.sourceView.crs = fixture.Resolve({CrsDialect::Authority, "EPSG:4326"});
    spec.sourceView.displayMapping = *spec.sourceView.crs->GetDefaultDisplayMapping().GetValue();
    spec.sourceView.grid.numColumns = 100;
    spec.sourceView.grid.numRows = 100;
    spec.sourceView.grid.transform = {{10.0, 0.1, 0.0, 50.0, 0.0, -0.1}};
    spec.targetCrs = fixture.Resolve({CrsDialect::Authority, "EPSG:3857"});
    spec.targetDisplayMapping = *spec.targetCrs->GetDefaultDisplayMapping().GetValue();
    return spec;
}
}
TEST_CASE("CurrentViewportUsesNativeAxesAndMercatorTruth")
{
    CrsFixture fixture;
    const auto generation = fixture.session->GetState().generation;
    const auto spec = GeographicView(fixture);
    const auto result = AwaitBounds(fixture.session->ResolveViewBounds(spec)).GetViewBounds();
    REQUIRE(result.IsSuccess());
    const auto& extent = (*result.GetValue())->GetExtent();
    const double radians = std::acos(-1.0) / 180.0;
    CHECK(extent[0] == Catch::Approx(6378137.0 * 10.0 * radians));
    CHECK(extent[2] == Catch::Approx(6378137.0 * 20.0 * radians));
    CHECK(extent[1] == Catch::Approx(6378137.0 * std::log(std::tan(std::acos(-1.0) / 4.0 + 40.0 * radians / 2.0))));
    CHECK(extent[3] == Catch::Approx(6378137.0 * std::log(std::tan(std::acos(-1.0) / 4.0 + 50.0 * radians / 2.0))));
    CHECK(fixture.session->GetState().generation == generation);
    CHECK((*result.GetValue())->GetPieces().size() == 1);
    ViewBoundsSpec inverse;
    inverse.sourceView = spec.sourceView;
    inverse.sourceView.crs = spec.targetCrs;
    inverse.sourceView.displayMapping = spec.targetDisplayMapping;
    inverse.sourceView.grid.transform = {{extent[0], (extent[2] - extent[0]) / 100.0, 0.0, extent[3], 0.0, (extent[1] - extent[3]) / 100.0}};
    inverse.targetCrs = spec.sourceView.crs;
    inverse.targetDisplayMapping = spec.sourceView.displayMapping;
    const auto roundTrip = AwaitBounds(fixture.session->ResolveViewBounds(inverse)).GetViewBounds();
    REQUIRE(roundTrip.IsSuccess());
    const std::array<double, 4> expected{{10.0, 40.0, 20.0, 50.0}};
    for (std::size_t index = 0; index < 4; index++)
    {
        CHECK((*roundTrip.GetValue())->GetExtent()[index] == Catch::Approx(expected[index]));
    }
}
TEST_CASE("ViewBoundsRejectForeignUnknownAndInvalidGrids")
{
    CrsFixture fixture;
    auto spec = GeographicView(fixture);
    CrsFixture foreign;
    spec.targetCrs = foreign.Resolve({CrsDialect::Authority, "EPSG:3857"});
    CHECK(fixture.session->ResolveViewBounds(spec).GetStatus().GetCode() == StatusCode::InvalidArgument);
    spec.targetCrs = fixture.Resolve(EngineeringDefinition("metre", "1"));
    CHECK(!AwaitBounds(fixture.session->ResolveViewBounds(spec)).GetCompletionStatus().IsSuccess());
    spec.targetCrs = spec.sourceView.crs;
    spec.sourceView.grid.transform[0] = std::numeric_limits<double>::infinity();
    CHECK(!fixture.session->ResolveViewBounds(spec).IsSuccess());
}
TEST_CASE("ViewBoundsPreservesOriginalUnitsAndAntimeridianPieces")
{
    CrsFixture fixture;
    auto spec = GeographicView(fixture);
    spec.sourceView.crs = fixture.Resolve({CrsDialect::Authority, "EPSG:3857"});
    spec.sourceView.displayMapping = *spec.sourceView.crs->GetDefaultDisplayMapping().GetValue();
    const double metresPerDegree = 6378137.0 * std::acos(-1.0) / 180.0;
    spec.sourceView.grid.transform = {{170.0 * metresPerDegree, 0.2 * metresPerDegree, 0.0, 1000000.0, 0.0, -20000.0}};
    spec.targetCrs = fixture.Resolve({CrsDialect::Authority, "EPSG:4326"});
    spec.targetDisplayMapping = *spec.targetCrs->GetDefaultDisplayMapping().GetValue();
    const auto result = AwaitBounds(fixture.session->ResolveViewBounds(spec)).GetViewBounds();
    REQUIRE(result.IsSuccess());
    CHECK((*result.GetValue())->GetPieces().size() == 2);
    CHECK((*result.GetValue())->GetExtent()[0] == -180.0);
    CHECK((*result.GetValue())->GetExtent()[2] == 180.0);
    spec.sourceView.crs = fixture.Resolve(EngineeringDefinition("foot", "0.3048"));
    spec.targetCrs = spec.sourceView.crs;
    spec.sourceView.grid.transform = {{10, 1, 0, 200, 0, -1}};
    spec.sourceView.displayMapping = *spec.sourceView.crs->GetDefaultDisplayMapping().GetValue();
    spec.targetDisplayMapping = spec.sourceView.displayMapping;
    const auto local = AwaitBounds(fixture.session->ResolveViewBounds(spec)).GetViewBounds();
    REQUIRE(local.IsSuccess());
    CHECK(((*local.GetValue())->GetExtent() == std::array<double, 4>{{10, 100, 110, 200}}));
}
TEST_CASE("ViewBoundsCancellationWrongKindAndRetainedLifetime")
{
    std::shared_ptr<const ViewBoundsSnapshot> retained;
    {
        CrsFixture fixture;
        const auto spec = GeographicView(fixture);
        const auto outcome = AwaitBounds(fixture.session->ResolveViewBounds(spec));
        REQUIRE(outcome.GetViewBounds().IsSuccess());
        CHECK(outcome.GetBounds().GetStatus().GetCode() == StatusCode::WrongResultKind);
        retained = *outcome.GetViewBounds().GetValue();
        const auto pending = fixture.session->ResolveViewBounds(spec);
        REQUIRE(pending.IsSuccess());
        (*pending.GetValue())->Cancel();
        CHECK(AwaitBounds(pending).GetCompletionStatus().GetCode() == StatusCode::Canceled);
    }
    CHECK(!retained->GetDatabaseHash().empty());
    CHECK(retained->GetSpec().targetCrs);
    CHECK(std::isfinite(retained->GetExtent()[0]));
}
