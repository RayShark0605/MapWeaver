#include "support/Fixtures.h"
#include <catch2/catch_amalgamated.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <memory>

using namespace warp_validation;
using Catch::Approx;

namespace
{
struct SampleResult
{
    float rgba[4]{};
    float coverage = 0.0f;
    WarpObservation observation{};
};
void SetPixel(Image& image, const size_t index, const float red, const float green, const float blue, const float alpha)
{
    image.rgba[index * 4] = red;
    image.rgba[index * 4 + 1] = green;
    image.rgba[index * 4 + 2] = blue;
    image.rgba[index * 4 + 3] = alpha;
}
SampleResult Sample(const Image& source, const WarpCaseSpec& spec, const char* identity)
{
    const auto options = DefaultOptions();
    WarpValidationOperation* operation = nullptr;
    REQUIRE(WarpValidationCreate(&options, &operation) == WarpOk);
    const auto destroy = std::unique_ptr<WarpValidationOperation, decltype(&WarpValidationDestroy)>(operation, WarpValidationDestroy);
    const auto input = source.GetSource();
    SampleResult result;
    WarpOutputView output{result.rgba, &result.coverage, 1, 1, sizeof(result.rgba), sizeof(result.rgba), 1};
    REQUIRE(WarpValidationRun(operation, &spec, &input, &output, &result.observation) == WarpOk);
    std::cout << std::setprecision(17) << "WARP_VALUE {\"id\":\"" << identity << "\",\"red\":" << result.rgba[0] << ",\"alpha\":" << result.rgba[3] << ",\"coverage\":" << result.coverage << "}\n";
    return result;
}
WarpCaseSpec ScaleCase(const WarpSampling sampling, const double scaleX, const double scaleY, const double offsetX = 0.0, const double offsetY = 0.0)
{
    auto spec = IdentityCase(sampling);
    spec.geometry = WarpAffine;
    spec.affine[0] = offsetX;
    spec.affine[1] = scaleX;
    spec.affine[3] = offsetY;
    spec.affine[5] = scaleY;
    return spec;
}
SampleResult RotatedSample(const char* identity)
{
    Image source(4, 4);
    for (size_t row = 0; row < 4; row++)
    {
        for (size_t column = 0; column < 4; column++)
        {
            const float value = row >= 2 ? 1.0f : 0.0f;
            SetPixel(source, row * 4 + column, value, value, value, 1.0f);
        }
    }
    auto spec = ScaleCase(WarpAverage, 1.0, 1.0, 1.0, 2.0);
    spec.affine[2] = 1.0;
    spec.affine[4] = -1.0;
    return Sample(source, spec, identity);
}
SampleResult QuadraticSample(const char* identity)
{
    Image source(2, 1);
    SetPixel(source, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    SetPixel(source, 1, 1.0f, 1.0f, 1.0f, 1.0f);
    auto spec = IdentityCase(WarpAverage);
    spec.geometry = WarpQuadraticColumns;
    return Sample(source, spec, identity);
}
} // namespace

TEST_CASE("CenterGridHalfOpenAndUnequalArea")
{
    Image source(2, 2);
    const float values[]{0.0f, 0.25f, 0.5f, 1.0f};
    for (size_t index = 0; index < 4; index++)
    {
        SetPixel(source, index, values[index], values[index], values[index], 1.0f);
    }
    const auto linear = Sample(source, ScaleCase(WarpBilinear, 1.0, 1.0, 0.25, 0.5), "I-F03-bilinear");
    CHECK(linear.rgba[0] == Approx(0.34375).margin(1e-6));
    const auto nearest = Sample(source, ScaleCase(WarpNearest, 1.0, 1.0, 0.25, 0.5), "I-F03-nearest");
    CHECK(nearest.rgba[0] == 0.5f);
    const auto average = Sample(source, ScaleCase(WarpAverage, 2.0, 2.0), "I-F03-average");
    CHECK(average.rgba[0] == Approx(0.4375).margin(1e-6));
    Image unequal(2, 1);
    SetPixel(unequal, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    SetPixel(unequal, 1, 1.0f, 1.0f, 1.0f, 1.0f);
    const auto weighted = Sample(unequal, ScaleCase(WarpAverage, 1.5, 1.0, 0.5), "unequal-area");
    CHECK(weighted.rgba[0] == Approx(2.0 / 3.0).margin(1e-6));
}

TEST_CASE("LinearPremultipliedColorAndIndependentCoverage")
{
    Image source(2, 1);
    SetPixel(source, 0, 1.0f, 0.0f, 0.0f, 1.0f);
    SetPixel(source, 1, 0.0f, 0.0f, 0.0f, 0.0f); // 隐藏蓝在预乘前已归零，正常透明仍有效。
    const auto result = Sample(source, ScaleCase(WarpAverage, 2.0, 1.0), "premultiplied-transparent");
    CHECK(result.rgba[0] == Approx(0.5).margin(1e-6));
    CHECK(result.rgba[2] == 0.0f);
    CHECK(result.rgba[3] == Approx(0.5).margin(1e-6));
    CHECK(result.coverage == 1.0f);
    const double whiteRed = result.rgba[0] + 1.0 - result.rgba[3];
    const double whiteGreen = result.rgba[1] + 1.0 - result.rgba[3];
    CHECK(whiteRed == 1.0);
    CHECK(whiteGreen == 0.5);
    SetPixel(source, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    SetPixel(source, 1, 1.0f, 1.0f, 1.0f, 1.0f);
    const auto gray = Sample(source, ScaleCase(WarpAverage, 2.0, 1.0), "linear-black-white");
    CHECK(gray.rgba[0] == Approx(0.5).margin(1e-6));
    const auto encoded = static_cast<int>(std::floor((1.055 * std::pow(gray.rgba[0], 1.0 / 2.4) - 0.055) * 255.0 + 0.5));
    CHECK(encoded == 188);
    CHECK(encoded != 128);
}

TEST_CASE("ZeroContributionAndGdalMaskAreDifferentModes")
{
    Image source(2, 1);
    SetPixel(source, 0, 1.0f, 0.0f, 0.0f, 1.0f);
    SetPixel(source, 1, 0.0f, 0.0f, 1.0f, 1.0f);
    source.validity[1] = 0;
    auto spec = ScaleCase(WarpAverage, 2.0, 1.0);
    const auto zero = Sample(source, spec, "half-invalid-zero");
    CHECK(zero.rgba[0] == Approx(0.5).margin(1e-6));
    CHECK(zero.rgba[3] == Approx(0.5).margin(1e-6));
    CHECK(zero.coverage == Approx(0.5).margin(1e-6));
    spec.useGdalValidityMask = 1;
    const auto masked = Sample(source, spec, "half-invalid-mask");
    CHECK(masked.rgba[3] == 1.0f);
    CHECK(masked.coverage == 1.0f);
    spec = ScaleCase(WarpBilinear, 1.0, 1.0, 0.5);
    const auto neighbor = Sample(source, spec, "neighbor-invalid-zero");
    CHECK(neighbor.rgba[3] == Approx(0.5).margin(1e-6));
    spec = ScaleCase(WarpNearest, 1.0, 1.0, 1.5);
    const auto rightBoundary = Sample(source, spec, "outside-right-half-open");
    CHECK(rightBoundary.rgba[3] == 0.0f);
}

TEST_CASE("RotatedAverageMustUseTargetArea", "[contract]")
{
    const auto result = RotatedSample("rotated-target-area");
    CHECK(result.rgba[0] == Approx(0.5).margin(1e-6));
}
TEST_CASE("ObservedAreaAndEdgeDifferences")
{
    // 先有独立严格测试的真实失败，再固定这些表征值；它们不是项目数学真值。
    CHECK(RotatedSample("observed-rotated").rgba[0] == 1.0f);
    CHECK(QuadraticSample("observed-quadratic").rgba[0] == 0.5f);
    Image source(1, 1);
    SetPixel(source, 0, 1.0f, 0.0f, 0.0f, 1.0f);
    CHECK(Sample(source, ScaleCase(WarpBilinear, 1.0, 1.0, -0.25), "observed-outside-neighbor").rgba[3] == 1.0f);
    CHECK(Sample(source, ScaleCase(WarpAverage, 2.0, 1.0, -1.0), "observed-half-outside").rgba[3] == 1.0f);
    Image invalid(2, 2);
    for (size_t index = 0; index < 4; index++)
    {
        SetPixel(invalid, index, 1.0f, 0.0f, 0.0f, 1.0f);
    }
    invalid.validity[0] = 0;
    CHECK(Sample(invalid, ScaleCase(WarpBilinear, 1.0, 1.0, 0.25, 0.25), "observed-invalid-center").rgba[3] == 0.4375f);
}
TEST_CASE("IdentityPreservesFloatBitsAndInitializesPadding")
{
    const auto options = DefaultOptions();
    WarpValidationOperation* operation = nullptr;
    REQUIRE(WarpValidationCreate(&options, &operation) == WarpOk);
    const auto destroy = std::unique_ptr<WarpValidationOperation, decltype(&WarpValidationDestroy)>(operation, WarpValidationDestroy);
    Image source(2, 3);
    for (size_t index = 0; index < 6; index++)
    {
        SetPixel(source, index, static_cast<float>(index) / 8.0f, 0.125f, 0.25f, 1.0f);
    }
    float padded[36];
    std::fill(padded, padded + 36, 99.0f);
    float coverage[6]{};
    const auto input = source.GetSource();
    WarpOutputView output{padded, coverage, 2, 3, 12 * sizeof(float), sizeof(padded), 6};
    const auto spec = IdentityCase();
    WarpObservation observation{};
    REQUIRE(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpOk);
    for (size_t row = 0; row < 3; row++)
    {
        CHECK(std::memcmp(padded + row * 12, source.rgba.data() + row * 8, 8 * sizeof(float)) == 0);
        for (size_t padding = 8; padding < 12; padding++)
        {
            CHECK(padded[row * 12 + padding] == 0.0f);
        }
    }
}
TEST_CASE("NonlinearAverageMustUseTargetArea", "[contract]")
{
    const auto result = QuadraticSample("quadratic-target-area");
    CHECK(result.rgba[0] == Approx(1.0 - 1.0 / std::sqrt(2.0)).margin(1e-6));
}
TEST_CASE("InvalidCenterCannotBorrowValidNeighbors", "[contract]")
{
    Image source(2, 2);
    for (size_t index = 0; index < 4; index++)
    {
        SetPixel(source, index, 1.0f, 0.0f, 0.0f, 1.0f);
    }
    source.validity[0] = 0;
    const auto result = Sample(source, ScaleCase(WarpBilinear, 1.0, 1.0, 0.25, 0.25), "invalid-center-zero");
    CHECK(result.rgba[3] == 0.0f);
    CHECK(result.coverage == 0.0f);
}
TEST_CASE("OutsideBilinearNeighborMustNotClamp", "[contract]")
{
    Image source(1, 1);
    SetPixel(source, 0, 1.0f, 0.0f, 0.0f, 1.0f);
    const auto result = Sample(source, ScaleCase(WarpBilinear, 1.0, 1.0, -0.25), "outside-neighbor-bilinear");
    CHECK(result.rgba[3] == Approx(0.75).margin(1e-6));
}
TEST_CASE("HalfOutsideAreaMustKeepFullDenominator", "[contract]")
{
    Image source(1, 1);
    SetPixel(source, 0, 1.0f, 0.0f, 0.0f, 1.0f);
    const auto result = Sample(source, ScaleCase(WarpAverage, 2.0, 1.0, -1.0), "half-outside-average");
    CHECK(result.rgba[0] == Approx(0.5).margin(1e-6));
    CHECK(result.rgba[3] == Approx(0.5).margin(1e-6));
}
