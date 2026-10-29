#include <catch2/catch_amalgamated.hpp>
#include <mapweaver/PixelGrid.h>
#include "crs/DirectGridPlan.h"
#include "../support/CrsFixture.h"
#include <limits>

using namespace mapweaver;

TEST_CASE("PixelGridPredicatePreservesGeometryContract")
{
    PixelGrid grid;
    grid.numColumns = 3;
    grid.numRows = 2;
    grid.transform = {{7, 2, 0.5, 11, 0.25, -3}};
    CHECK(detail::ValidatePixelGrid(grid).IsSuccess());
    CHECK(detail::IsPixelGridValid(grid));
    grid.numRows = 0;
    CHECK_FALSE(detail::IsPixelGridValid(grid));
    CHECK_FALSE(detail::ValidatePixelGrid(grid).IsSuccess());
    grid.numRows = 2;
    grid.transform = {{7, 2, 4, 11, 3, 6}};
    CHECK_FALSE(detail::IsPixelGridValid(grid));
    CHECK_FALSE(detail::ValidatePixelGrid(grid).IsSuccess());
}
using namespace mapweaver_test;

TEST_CASE("OuterBoundaryCenters")
{
    PixelGrid grid;
    grid.numColumns = 3;
    grid.numRows = 2;
    grid.transform = {{10.0, 20.0, 0.0, 50.0, 0.0, -15.0}};
    const auto first = detail::GetPixelCenter(grid, 0, 0);
    REQUIRE(first.IsSuccess());
    CHECK((*first.GetValue())[0] == 20.0);
    CHECK((*first.GetValue())[1] == 42.5);
    const auto middle = detail::GetPixelCenter(grid, 1, 0);
    REQUIRE(middle.IsSuccess());
    CHECK((*middle.GetValue())[0] == 40.0);
    CHECK((*middle.GetValue())[1] == 42.5);
    const auto last = detail::GetPixelCenter(grid, 2, 1);
    REQUIRE(last.IsSuccess());
    CHECK((*last.GetValue())[0] == 60.0);
    CHECK((*last.GetValue())[1] == 27.5);
    grid.numColumns = 0;
    CHECK_FALSE(detail::GetPixelCenter(grid, 0, 0).IsSuccess());
    grid.numColumns = 3;
    grid.numRows = 0;
    CHECK_FALSE(detail::ValidatePixelGrid(grid).IsSuccess());
}

TEST_CASE("NonFiniteOverflowAndSingularGridAreRejected")
{
    PixelGrid grid;
    grid.numColumns = 3;
    grid.numRows = 2;
    grid.transform = {{10.0, 20.0, 0.0, 50.0, 0.0, -15.0}};
    for (const double invalid : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
    {
        auto changed = grid;
        changed.transform[0] = invalid;
        CHECK_FALSE(detail::ValidatePixelGrid(changed).IsSuccess());
    }
    auto huge = grid;
    huge.transform[1] = std::numeric_limits<double>::max();
    CHECK_FALSE(detail::ValidatePixelGrid(huge).IsSuccess());
    huge = grid;
    huge.numColumns = std::numeric_limits<std::uint32_t>::max();
    huge.numRows = std::numeric_limits<std::uint32_t>::max();
    CHECK_FALSE(detail::ValidatePixelGrid(huge).IsSuccess());
    auto singular = grid;
    singular.transform = {{0, 1, 2, 0, 2, 4}};
    CHECK_FALSE(detail::ValidatePixelGrid(singular).IsSuccess());
}

TEST_CASE("AxisOrderIsNotImageTransposeAndRealWarpIsRejected")
{
    CrsFixture fixture;
    const auto source = fixture.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto target = fixture.Resolve({CrsDialect::Authority, "OGC:CRS84"});
    ViewSpec view;
    view.crs = target;
    view.displayMapping = *target->GetDefaultDisplayMapping().GetValue();
    view.grid.numColumns = 3;
    view.grid.numRows = 2;
    view.grid.transform = {{10, 20, 0, 50, 0, -15}};
    const auto plan = detail::PlanDirectGrid(*source, view);
    REQUIRE(plan.IsSuccess());
    CHECK(plan.GetValue()->requestGrid.numColumns == 3);
    CHECK(plan.GetValue()->requestGrid.numRows == 2);
    CHECK_FALSE(plan.GetValue()->swapDimensions);
    CHECK(plan.GetValue()->sourceBounds == std::array<double, 4>{{10, 20, 70, 50}});
    view.grid.transform[2] = 1;
    CHECK(detail::PlanDirectGrid(*source, view).GetStatus().GetCode() == StatusCode::RequiresClientWarp);
    view.grid.transform = {{10, 20, 0, 100, 0, -15}};
    CHECK(detail::PlanDirectGrid(*source, view).GetStatus().GetCode() == StatusCode::OutsideDomain);
    view.grid.transform = {{10, 20, 0, 50, 0, -15}};
    view.crs = fixture.Resolve({CrsDialect::Authority, "EPSG:4269"});
    view.displayMapping = *view.crs->GetDefaultDisplayMapping().GetValue();
    CHECK(detail::PlanDirectGrid(*source, view).GetStatus().GetCode() == StatusCode::RequiresClientWarp);
}

TEST_CASE("EngineeringUnitsAndLosslessQuarterTurn")
{
    CrsFixture fixture;
    const auto source = fixture.Resolve({CrsDialect::Authority, "EPSG:10481"});
    const auto target = fixture.Resolve({CrsDialect::Authority, "EPSG:10480"});
    ViewSpec view;
    view.crs = target;
    view.displayMapping = *target->GetDefaultDisplayMapping().GetValue();
    view.grid.numColumns = 3;
    view.grid.numRows = 2;
    view.grid.transform = {{10, 20, 0, 50, 0, -15}};
    const auto plan = detail::PlanDirectGrid(*source, view);
    REQUIRE(plan.IsSuccess());
    CHECK(source->GetAxes()[0].unitToSi == Catch::Approx(0.3048006096012192).epsilon(1e-14));
    CHECK(target->GetAxes()[0].unitToSi == 1.0);
    CHECK(plan.GetValue()->sourceBounds[0] == Catch::Approx(32.80833333333333).epsilon(1e-14));
    CHECK(plan.GetValue()->sourceBounds[2] == Catch::Approx(229.65833333333333).epsilon(1e-14));
    const auto engineering = fixture.Resolve(EngineeringDefinition("metre", "1"));
    view.crs = engineering;
    view.displayMapping = *engineering->GetDefaultDisplayMapping().GetValue();
    view.grid.numColumns = 2;
    view.grid.numRows = 3;
    view.grid.transform = {{70, 0, -20, 50, -15, 0}};
    const auto rotated = detail::PlanDirectGrid(*engineering, view);
    REQUIRE(rotated.IsSuccess());
    CHECK(rotated.GetValue()->swapDimensions);
    CHECK(rotated.GetValue()->reverseColumns);
    CHECK_FALSE(rotated.GetValue()->reverseRows);
    CHECK(rotated.GetValue()->requestGrid.numColumns == 3);
    CHECK(rotated.GetValue()->requestGrid.numRows == 2);
    CHECK(rotated.GetValue()->sourceBounds == std::array<double, 4>{{10, 20, 70, 50}});
}

TEST_CASE("IndependentEngineeringFramesAreNotJoinedByName")
{
    CrsFixture fixture;
    const auto first = fixture.Resolve(EngineeringDefinition("metre", "1"));
    const auto independentlyResolved = fixture.Resolve(EngineeringDefinition("metre", "1"));
    ViewSpec view;
    view.crs = independentlyResolved;
    view.displayMapping = *independentlyResolved->GetDefaultDisplayMapping().GetValue();
    view.grid.numColumns = 3;
    view.grid.numRows = 2;
    view.grid.transform = {{10, 20, 0, 50, 0, -15}};
    CHECK(detail::PlanDirectGrid(*first, view).GetStatus().GetCode() == StatusCode::UnprovenCrsRelation);
    view.crs = first;
    CHECK(detail::PlanDirectGrid(*first, view).IsSuccess());
}

TEST_CASE("BboxRoundTripCannotQuietlyChangeTheTargetGrid")
{
    CrsFixture fixture;
    const auto snapshot = fixture.Resolve({CrsDialect::Authority, "EPSG:32650"});
    ViewSpec view;
    view.crs = snapshot;
    view.displayMapping = *snapshot->GetDefaultDisplayMapping().GetValue();
    view.grid.numColumns = 4096;
    view.grid.numRows = 2;
    view.grid.transform = {{500000.0, 1e-10, 0.0, 4000000.0, 0.0, -1.0}};
    REQUIRE(detail::ValidatePixelGrid(view.grid).IsSuccess());
    CHECK(detail::PlanDirectGrid(*snapshot, view).GetStatus().GetCode() == StatusCode::RequiresClientWarp);
}

TEST_CASE("UnknownReferenceRelationshipIsNotClaimedAsWarp")
{
    CrsFixture fixture;
    const std::string firstDefinition = "GEOGCRS[\"Custom geographic\",DATUM[\"Unconnected frame one\",ELLIPSOID[\"Fixture ellipsoid\",6378137,298.257223563]],CS[ellipsoidal,2],AXIS[\"latitude\",north,ORDER[1]],AXIS[\"longitude\",east,ORDER[2]],ANGLEUNIT[\"degree\",0.017453292519943295]]";
    auto secondDefinition = firstDefinition;
    secondDefinition.replace(secondDefinition.find("frame one"), 9, "frame two");
    const auto first = fixture.Resolve({CrsDialect::Wkt, firstDefinition});
    const auto second = fixture.Resolve({CrsDialect::Wkt, secondDefinition});
    ViewSpec view;
    view.crs = second;
    view.displayMapping = *second->GetDefaultDisplayMapping().GetValue();
    view.grid.numColumns = 3;
    view.grid.numRows = 2;
    view.grid.transform = {{10, 20, 0, 50, 0, -15}};
    CHECK(detail::PlanDirectGrid(*first, view).GetStatus().GetCode() == StatusCode::UnprovenCrsRelation);
    CrsFixture foreign;
    view.crs = foreign.Resolve({CrsDialect::Wkt, firstDefinition});
    CHECK(detail::PlanDirectGrid(*first, view).GetStatus().GetCode() == StatusCode::InvalidArgument);
}
