#include <catch2/catch_amalgamated.hpp>
#include "warp/RasterWarp.h"
#include "../support/CrsFixture.h"
#include <chrono>
#include <cmath>

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_test;

namespace
{
WorkContext Work()
{
    return {std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(30)};
}
struct Fixture
{
    CrsFixture crs;
    BudgetLedger ledger{256ULL * 1024 * 1024};
    std::shared_ptr<const ResourceBundle> resources;
    Fixture()
    {
        ResourceLocations locations;
        locations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
        const auto opened = ResourceBundle::Open(locations, ledger);
        REQUIRE(opened.IsSuccess());
        resources = *opened.GetValue();
    }
    ViewSpec View(const std::shared_ptr<const CrsSnapshot>& target)
    {
        ViewSpec view;
        view.crs = target;
        view.displayMapping = *target->GetDefaultDisplayMapping().GetValue();
        view.grid.numColumns = 4;
        view.grid.numRows = 3;
        view.grid.transform = {{1113194.9079327357, 55659.7453966368, 0, 2273030.9269876895, 0, -55659.7453966368}};
        return view;
    }
};
}

TEST_CASE("RasterWarpPlanMapsAllActualCentersThroughSameOperation")
{
    Fixture fixture;
    const auto source = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto target = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:3857"});
    const auto view = fixture.View(target);
    const auto planned = PlanRasterWarp(*source, view, fixture.resources, fixture.ledger, Work(), {});
    INFO(planned.GetStatus().GetDiagnostic());
    REQUIRE(planned.IsSuccess());
    const auto& plan = **planned.GetValue();
    CHECK(plan.request.requestGrid.numColumns >= 2);
    CHECK(plan.request.requestGrid.numRows >= 2);
    const double degrees = 180 / std::acos(-1.0);
    for (std::uint32_t row = 0; row < view.grid.numRows; row++)
    {
        for (std::uint32_t column = 0; column < view.grid.numColumns; column++)
        {
            const std::array<double, 2> pixel{{column + 0.5, row + 0.5}};
            const auto transformed = TransformRasterPoint(plan, true, pixel, Work());
            REQUIRE(transformed.IsSuccess());
            const auto world = *GetPixelCenter(view.grid, column, row).GetValue();
            const double longitude = world[0] / 6378137 * degrees;
            const double latitude = std::atan(std::sinh(world[1] / 6378137)) * degrees;
            const auto& grid = plan.request.requestGrid;
            CHECK(std::abs((*transformed.GetValue())[0] - (longitude - grid.transform[0]) / grid.transform[1]) < 1e-9);
            CHECK(std::abs((*transformed.GetValue())[1] - (latitude - grid.transform[3]) / grid.transform[5]) < 1e-9);
            CHECK((*transformed.GetValue())[0] >= 0.5);
            CHECK((*transformed.GetValue())[0] < grid.numColumns - 0.5);
            CHECK((*transformed.GetValue())[1] >= 0.5);
            CHECK((*transformed.GetValue())[1] < grid.numRows - 0.5);
            const auto restored = TransformRasterPoint(plan, false, *transformed.GetValue(), Work());
            REQUIRE(restored.IsSuccess());
            CHECK(std::abs((*restored.GetValue())[0] - pixel[0]) < 1e-9);
            CHECK(std::abs((*restored.GetValue())[1] - pixel[1]) < 1e-9);
        }
    }
}

TEST_CASE("RasterWarpNearestUsesRealNonlinearImageAndPremultipliedAlpha")
{
    Fixture fixture;
    const auto sourceCrs = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto target = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:3857"});
    const auto view = fixture.View(target);
    const auto planned = PlanRasterWarp(*sourceCrs, view, fixture.resources, fixture.ledger, Work(), {});
    REQUIRE(planned.IsSuccess());
    const auto& plan = **planned.GetValue();
    RgbaImage source;
    source.width = plan.request.requestGrid.numColumns;
    source.height = plan.request.requestGrid.numRows;
    source.pixels.resize(static_cast<std::size_t>(source.width) * source.height * 4);
    for (std::uint32_t row = 0; row < source.height; row++)
    {
        for (std::uint32_t column = 0; column < source.width; column++)
        {
            const auto offset = (static_cast<std::size_t>(row) * source.width + column) * 4;
            source.pixels[offset] = static_cast<std::uint8_t>((20 + column * 17) % 256);
            source.pixels[offset + 1] = static_cast<std::uint8_t>((30 + row * 29) % 256);
            source.pixels[offset + 2] = 177;
            source.pixels[offset + 3] = (row + column) % 4 == 0 ? 0 : (row + column) % 3 == 0 ? 128 : 255;
        }
    }
    const auto warped = WarpRasterImage(source, plan, KernelSampling::Nearest, fixture.ledger, Work(), {});
    INFO(warped.GetStatus().GetDiagnostic());
    REQUIRE(warped.IsSuccess());
    const auto& output = **warped.GetValue();
    CHECK(output.width == view.grid.numColumns);
    CHECK(output.height == view.grid.numRows);
    const double degrees = 180 / std::acos(-1.0);
    for (std::uint32_t row = 0; row < output.height; row++)
    {
        for (std::uint32_t column = 0; column < output.width; column++)
        {
            const auto world = *GetPixelCenter(view.grid, column, row).GetValue();
            const auto& grid = plan.request.requestGrid;
            const auto sourceColumn = static_cast<std::uint32_t>(std::floor((world[0] / 6378137 * degrees - grid.transform[0]) / grid.transform[1]));
            const auto sourceRow = static_cast<std::uint32_t>(std::floor((std::atan(std::sinh(world[1] / 6378137)) * degrees - grid.transform[3]) / grid.transform[5]));
            const auto sourceOffset = (static_cast<std::size_t>(sourceRow) * source.width + sourceColumn) * 4;
            const auto targetOffset = (static_cast<std::size_t>(row) * output.width + column) * 4;
            const double alpha = source.pixels[sourceOffset + 3] / 255.0;
            for (std::size_t channel = 0; channel < 3; channel++)
            {
                CHECK(std::abs(output.pixels[targetOffset + channel] - DecodeSrgb(source.pixels[sourceOffset + channel]) * alpha) < 1e-6);
            }
            CHECK(std::abs(output.pixels[targetOffset + 3] - alpha) < 1e-6);
        }
    }
}

TEST_CASE("RasterWarpBilinearWorksInLinearNotEncodedColor")
{
    Fixture fixture;
    const auto crs = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:3857"});
    const auto operation = ProjectionOperation::Create(*crs, *crs, fixture.resources, fixture.ledger, Work());
    REQUIRE(operation.IsSuccess());
    RasterWarpPlan plan;
    plan.operation = *operation.GetValue();
    plan.target = fixture.View(crs);
    plan.target.grid.numColumns = 1;
    plan.target.grid.numRows = 1;
    plan.target.grid.transform = {{0.5, 1, 0, 1.5, 0, -1}};
    plan.sourceMapping = *crs->GetDefaultDisplayMapping().GetValue();
    plan.request.requestGrid.numColumns = 2;
    plan.request.requestGrid.numRows = 2;
    plan.request.requestGrid.transform = {{0, 1, 0, 2, 0, -1}};
    RgbaImage source;
    source.width = 2;
    source.height = 2;
    source.pixels = {0, 0, 0, 255, 255, 255, 255, 255, 0, 0, 0, 255, 255, 255, 255, 255};
    const auto warped = WarpRasterImage(source, plan, KernelSampling::Bilinear, fixture.ledger, Work(), {});
    REQUIRE(warped.IsSuccess());
    const auto& pixels = (*warped.GetValue())->pixels;
    CHECK(std::abs(pixels[0] - 0.5) < 1e-6);
    CHECK(std::abs(pixels[1] - 0.5) < 1e-6);
    CHECK(std::abs(pixels[2] - 0.5) < 1e-6);
    CHECK(pixels[3] == 1);
}

TEST_CASE("RasterWarpPlanAndImageKeepCurrentStopAndRejectLimits")
{
    Fixture fixture;
    const auto source = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto target = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:3857"});
    const auto view = fixture.View(target);
    const auto planned = PlanRasterWarp(*source, view, fixture.resources, fixture.ledger, Work(), {});
    REQUIRE(planned.IsSuccess());
    auto limits = BudgetLimits();
    limits.numImageSidePixels = 1;
    const auto tooLarge = PlanRasterWarp(*source, view, fixture.resources, fixture.ledger, Work(), limits);
    REQUIRE_FALSE(tooLarge.IsSuccess());
    CHECK(tooLarge.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    const auto canceled = Work();
    canceled.stop->reason.store(StatusCode::Canceled);
    CHECK(PlanRasterWarp(*source, view, fixture.resources, fixture.ledger, canceled, {}).GetStatus().GetCode() == StatusCode::Canceled);
    RgbaImage sourceImage;
    sourceImage.width = (*planned.GetValue())->request.requestGrid.numColumns;
    sourceImage.height = (*planned.GetValue())->request.requestGrid.numRows;
    sourceImage.pixels.resize(static_cast<std::size_t>(sourceImage.width) * sourceImage.height * 4, 255);
    CHECK(WarpRasterImage(sourceImage, **planned.GetValue(), KernelSampling::Nearest, fixture.ledger, canceled, {}).GetStatus().GetCode() == StatusCode::Canceled);
    auto expired = Work();
    expired.deadline = std::chrono::steady_clock::now();
    CHECK(WarpRasterImage(sourceImage, **planned.GetValue(), KernelSampling::Nearest, fixture.ledger, expired, {}).GetStatus().GetCode() == StatusCode::DeadlineExceeded);
    const auto before = fixture.ledger.GetUsedBytes();
    sourceImage.width++;
    CHECK(WarpRasterImage(sourceImage, **planned.GetValue(), KernelSampling::Nearest, fixture.ledger, Work(), {}).GetStatus().GetCode() == StatusCode::InvalidImage);
    CHECK(fixture.ledger.GetUsedBytes() == before);
}

TEST_CASE("RasterAutomaticUsesAreaWhenAnisotropicDeterminantIsOne")
{
    Fixture fixture;
    const auto crs = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:3857"});
    const auto operation = ProjectionOperation::Create(*crs, *crs, fixture.resources, fixture.ledger, Work());
    REQUIRE(operation.IsSuccess());
    RasterWarpPlan plan;
    plan.operation = *operation.GetValue();
    plan.target = fixture.View(crs);
    plan.target.grid.numColumns = 1;
    plan.target.grid.numRows = 1;
    plan.target.grid.transform = {{0.25, 0.5, 0, 2.75, 0, -2}};
    plan.sourceMapping = *crs->GetDefaultDisplayMapping().GetValue();
    plan.request.requestGrid.numColumns = 1;
    plan.request.requestGrid.numRows = 3;
    plan.request.requestGrid.transform = {{0, 1, 0, 3, 0, -1}};
    RgbaImage source;
    source.width = 1;
    source.height = 3;
    source.pixels = {0, 0, 0, 255, 255, 255, 255, 255, 0, 0, 0, 255};
    RasterWarpSummary summary;
    const auto warped = WarpRasterImage(source, plan, SamplingPolicy::Automatic, fixture.ledger, Work(), {}, &summary);
    INFO(warped.GetStatus().GetDiagnostic());
    REQUIRE(warped.IsSuccess());
    CHECK(summary.numAreaPixels == 1);
    CHECK(summary.numBilinearPixels == 0);
    CHECK(std::abs((*warped.GetValue())->pixels[0] - 0.5) < 1e-6);
    CHECK((*warped.GetValue())->pixels[3] == 1);
}

TEST_CASE("RasterAutomaticRecordsLocalMixInsteadOfOneGlobalAlgorithm")
{
    Fixture fixture;
    const auto sourceCrs = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:3857"});
    const auto targetCrs = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto operation = ProjectionOperation::Create(*sourceCrs, *targetCrs, fixture.resources, fixture.ledger, Work());
    REQUIRE(operation.IsSuccess());
    RasterWarpPlan plan;
    plan.operation = *operation.GetValue();
    plan.sourceMapping = *sourceCrs->GetDefaultDisplayMapping().GetValue();
    plan.target = fixture.View(targetCrs);
    plan.target.grid.numColumns = 1;
    plan.target.grid.numRows = 2;
    plan.target.grid.transform = {{1, 1, 0, 60, 0, -30}};
    plan.request.requestGrid.numColumns = 2;
    plan.request.requestGrid.numRows = 5;
    plan.request.requestGrid.transform = {{-200000, 400000, 0, 16000000, 0, -4000000}};
    RgbaImage source;
    source.width = 2;
    source.height = 5;
    source.pixels.resize(40, 255);
    RasterWarpSummary summary;
    const auto warped = WarpRasterImage(source, plan, SamplingPolicy::Automatic, fixture.ledger, Work(), {}, &summary);
    INFO(warped.GetStatus().GetDiagnostic());
    REQUIRE(warped.IsSuccess());
    CHECK(summary.numAreaPixels == 1);
    CHECK(summary.numBilinearPixels == 1);
    for (const auto value : (*warped.GetValue())->pixels)
    {
        CHECK(std::abs(value - 1) < 1e-6);
    }
}

TEST_CASE("RasterAutomaticMercatorAreaUsesActualForwardBoundaries")
{
    Fixture fixture;
    const auto sourceCrs = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:4326"});
    const auto targetCrs = fixture.crs.Resolve({CrsDialect::Authority, "EPSG:3857"});
    const auto operation = ProjectionOperation::Create(*sourceCrs, *targetCrs, fixture.resources, fixture.ledger, Work());
    REQUIRE(operation.IsSuccess());
    RasterWarpPlan plan;
    plan.operation = *operation.GetValue();
    plan.sourceMapping = *sourceCrs->GetDefaultDisplayMapping().GetValue();
    plan.target = fixture.View(targetCrs);
    plan.target.grid.numColumns = 1;
    plan.target.grid.numRows = 1;
    const double pi = std::acos(-1.0);
    const auto mercatorY = [pi](const double latitude)
    {
        return 6378137 * std::log(std::tan(pi / 4 + latitude * pi / 360));
    };
    plan.target.grid.transform = {{0, 6378137 * pi / 180, 0, mercatorY(45), 0, mercatorY(15) - mercatorY(45)}};
    plan.request.requestGrid.numColumns = 1;
    plan.request.requestGrid.numRows = 3;
    plan.request.requestGrid.transform = {{0, 1, 0, 60, 0, -20}};
    RgbaImage source;
    source.width = 1;
    source.height = 3;
    source.pixels = {0, 0, 0, 255, 255, 255, 255, 255, 0, 0, 0, 255};
    RasterWarpSummary summary;
    const auto result = WarpRasterImage(source, plan, SamplingPolicy::Automatic, fixture.ledger, Work(), {}, &summary);
    REQUIRE(result.IsSuccess());
    const double truth = (mercatorY(40) - mercatorY(20)) / (mercatorY(45) - mercatorY(15));
    CHECK(std::abs((*result.GetValue())->pixels[0] - truth) < 1e-6);
    CHECK(std::abs(truth - 2.0 / 3) > 0.001);
    CHECK(summary.numAreaPixels == 1);
    CHECK(summary.numAreaRectangles == 1);
    CHECK(summary.numFullCoveragePixels == 1);
}
