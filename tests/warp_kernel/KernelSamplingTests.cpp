#include <catch2/catch_amalgamated.hpp>
#include "support/KernelFixtures.h"
#include "warp/AffineAreaKernel.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <vector>

using namespace mapweaver::detail;
using namespace mapweaver_kernel_test;
using Catch::Approx;

namespace
{
struct SampleResult
{
    KernelStatus status = KernelStatus::NativeFailure;
    std::array<float, 4> rgba{{-7, -7, -7, -7}};
    KernelObservation observation;
};

SampleResult Sample(KernelSampling sampling, std::uint32_t width, std::uint32_t height, const std::vector<float>& source, const std::vector<std::uint8_t>& validity, const std::array<double, 6>& affine, bool failForwardCorners = false)
{
    KernelFixture fixture;
    fixture.useAffine = true;
    fixture.affine = affine;
    fixture.allForwardPointsFail = failForwardCorners;
    SampleResult result;
    auto request = fixture.MakeRequest(sampling);
    request.sourceWidth = width;
    request.sourceHeight = height;
    request.sourceRgba = source.data();
    request.sourceStrideBytes = width * 4 * sizeof(float);
    request.sourceCapacityBytes = source.size() * sizeof(float);
    request.sourceValidity = validity.data();
    request.validityCapacityBytes = validity.size();
    request.targetWidth = 1;
    request.targetHeight = 1;
    request.targetRgba = result.rgba.data();
    request.targetStrideBytes = sizeof(result.rgba);
    request.targetCapacityBytes = sizeof(result.rgba);
    const WorkContext context{std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(30)};
    AffineAreaKernel area({affine}, {width, height}, fixture.ledger, context);
    const auto areaProvider = area.GetProvider();
    if (sampling == KernelSampling::TargetArea)
    {
        request.areaProvider = &areaProvider;
    }
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    result.status = MapWeaverRunKernel(&request, &callbacks, &observation);
    result.observation = observation;
    return result;
}
} // namespace

TEST_CASE("HalfOpenNearestDoesNotClampRightOrBottom")
{
    const std::vector<float> source{0, 0, 0, 1, 0.25f, 0.25f, 0.25f, 1, 0.5f, 0.5f, 0.5f, 1, 1, 1, 1, 1};
    const std::vector<std::uint8_t> valid(4, 1);
    const auto nearest = Sample(KernelSampling::Nearest, 2, 2, source, valid, {{0.25, 1, 0, 0.5, 0, 1}});
    REQUIRE(nearest.status == KernelStatus::Ok);
    CHECK(nearest.rgba[0] == 0.5f);
    const auto right = Sample(KernelSampling::Nearest, 2, 2, source, valid, {{1.5, 1, 0, 0, 0, 1}});
    REQUIRE(right.status == KernelStatus::Ok);
    CHECK(right.rgba[3] == 0.0f);
    const auto bottom = Sample(KernelSampling::Nearest, 2, 2, source, valid, {{0, 1, 0, 1.5, 0, 1}});
    REQUIRE(bottom.status == KernelStatus::Ok);
    CHECK(bottom.rgba[3] == 0.0f);
    const auto nearCellBoundary = Sample(KernelSampling::Nearest, 2, 2, source, valid, {{std::nextafter(1.0, 0.0) - 0.5, 1, 0, 0, 0, 1}});
    REQUIRE(nearCellBoundary.status == KernelStatus::Ok);
    CHECK(nearCellBoundary.rgba[0] == 0.0f);
    const auto justInside = Sample(KernelSampling::Nearest, 2, 2, source, valid, {{std::nextafter(2.0, 0.0) - 0.5, 1, 0, 0, 0, 1}});
    REQUIRE(justInside.status == KernelStatus::Ok);
    CHECK(justInside.rgba[0] == 0.25f);
    CHECK(justInside.rgba[3] == 1.0f);
}

TEST_CASE("InvalidCenterCannotBorrowNeighbors")
{
    const auto sampling = GENERATE(KernelSampling::Nearest, KernelSampling::Bilinear);
    const std::vector<float> source{1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1};
    const auto sample = Sample(sampling, 2, 2, source, {0, 1, 1, 1}, {{0.25, 1, 0, 0.25, 0, 1}});
    REQUIRE(sample.status == KernelStatus::Ok);
    CHECK(sample.rgba[0] == 0.0f);
    CHECK(sample.rgba[3] == 0.0f);
    const auto failedCorners = Sample(sampling, 2, 2, source, {0, 1, 1, 1}, {{0.25, 1, 0, 0.25, 0, 1}}, true);
    REQUIRE(failedCorners.status == KernelStatus::Ok);
    CHECK(failedCorners.rgba[3] == 0.0f);
}

TEST_CASE("BilinearMissingNeighborKeepsZeroWeight")
{
    const auto outside = Sample(KernelSampling::Bilinear, 1, 1, {1, 0, 0, 1}, {1}, {{-0.25, 1, 0, 0, 0, 1}});
    REQUIRE(outside.status == KernelStatus::Ok);
    CHECK(outside.rgba[0] == Approx(0.75).margin(1e-6));
    CHECK(outside.rgba[3] == Approx(0.75).margin(1e-6));
    const auto invalidNeighbor = Sample(KernelSampling::Bilinear, 2, 2, {1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1}, {1, 0, 1, 1}, {{0.25, 1, 0, 0, 0, 1}});
    REQUIRE(invalidNeighbor.status == KernelStatus::Ok);
    CHECK(invalidNeighbor.rgba[3] == Approx(0.75).margin(1e-6));
    const auto centerGrid = Sample(KernelSampling::Bilinear, 2, 2, {0, 0, 0, 1, 0.25f, 0.25f, 0.25f, 1, 0.5f, 0.5f, 0.5f, 1, 1, 1, 1, 1}, {1, 1, 1, 1}, {{0.25, 1, 0, 0.5, 0, 1}});
    REQUIRE(centerGrid.status == KernelStatus::Ok);
    CHECK(centerGrid.rgba[0] == Approx(0.34375).margin(1e-6));
}

TEST_CASE("RotatedAverageKeepsTargetMeasure")
{
    std::vector<float> source(16 * 4, 0.0f);
    for (std::size_t pixel = 0; pixel < 16; pixel++)
    {
        source[pixel * 4] = pixel / 4 >= 2 ? 1.0f : 0.0f;
        source[pixel * 4 + 3] = 1.0f;
    }
    const auto sample = Sample(KernelSampling::TargetArea, 4, 4, source, std::vector<std::uint8_t>(16, 1), {{1, 1, 1, 2, -1, 1}});
    REQUIRE(sample.status == KernelStatus::Ok);
    CHECK(sample.rgba[0] == Approx(0.5).margin(1e-6));
    CHECK(sample.rgba[3] == 1.0f);
    CHECK(sample.observation.numAreaPaths == 1);
    CHECK(sample.observation.numAreaPixels == 1);
    CHECK(sample.observation.numCoveredAreaPixels == 1);
}

TEST_CASE("HalfOutsideKeepsFullDenominator")
{
    const auto sample = Sample(KernelSampling::TargetArea, 1, 1, {1, 0, 0, 1}, {1}, {{-1, 2, 0, 0, 0, 1}});
    REQUIRE(sample.status == KernelStatus::Ok);
    CHECK(sample.rgba[0] == Approx(0.5).margin(1e-6));
    CHECK(sample.rgba[3] == Approx(0.5).margin(1e-6));
}
