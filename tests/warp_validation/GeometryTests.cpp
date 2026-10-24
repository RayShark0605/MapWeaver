#include "support/Fixtures.h"
#include <catch2/catch_amalgamated.hpp>
#include <cmath>
#include <limits>
#include <memory>

using namespace warp_validation;

TEST_CASE("NonSquareAxesAndExactCallback")
{
    const auto options = DefaultOptions();
    WarpValidationOperation* operation = nullptr;
    REQUIRE(WarpValidationCreate(&options, &operation) == WarpOk);
    const auto destroy = std::unique_ptr<WarpValidationOperation, decltype(&WarpValidationDestroy)>(operation, WarpValidationDestroy);
    Image source(3, 2);
    for (size_t index = 0; index < 6; index++)
    {
        source.rgba[index * 4] = static_cast<float>(index) / 8.0f;
        source.rgba[index * 4 + 3] = 1.0f;
    }
    Image target(2, 3);
    auto spec = IdentityCase();
    spec.geometry = WarpAffine;
    spec.affine[1] = 0.0;
    spec.affine[2] = 1.0;
    spec.affine[4] = 1.0;
    spec.affine[5] = 0.0;
    const auto input = source.GetSource();
    auto output = target.GetOutput();
    WarpObservation observation{};
    REQUIRE(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpOk);
    CHECK(observation.numTransformerCalls > 0);
    CHECK(observation.numTransformedPoints >= 6);
    CHECK(observation.isQuiescent == 1);
    for (size_t row = 0; row < 3; row++)
    {
        for (size_t column = 0; column < 2; column++)
        {
            CHECK(target.rgba[(row * 2 + column) * 4] == source.rgba[(column * 3 + row) * 4]);
        }
    }
    spec.affine[1] = 1200.0 / 3937.0;
    spec.affine[2] = 0.0;
    spec.affine[4] = 0.0;
    spec.affine[5] = 1.0;
    REQUIRE(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpOk);
    // 精确US survey foot到米映射；两个目标列中心均落在源第一列，不偷偷改编码尺寸。
    CHECK(target.rgba[0] == source.rgba[0]);
    CHECK(target.rgba[4] == source.rgba[0]);
    CHECK(target.rgba[8] == source.rgba[12]);
    CHECK(output.width == 2);
    CHECK(output.height == 3);
}

TEST_CASE("RestrictedProjHasNoImplicitResources")
{
    const auto options = DefaultOptions();
    WarpValidationOperation* operation = nullptr;
    REQUIRE(WarpValidationCreate(&options, &operation) == WarpOk);
    const auto destroy = std::unique_ptr<WarpValidationOperation, decltype(&WarpValidationDestroy)>(operation, WarpValidationDestroy);
    Image source(2, 3);
    Image target(2, 3);
    for (size_t index = 0; index < 6; index++)
    {
        source.rgba[index * 4] = 0.25f;
        source.rgba[index * 4 + 3] = 1.0f;
    }
    auto spec = IdentityCase();
    spec.geometry = WarpProj;
    spec.sourceToWorld[0] = WebMercatorX(12.0) - 500.0;
    spec.sourceToWorld[1] = 1000.0;
    spec.sourceToWorld[3] = WebMercatorY(34.0) - 500.0;
    spec.sourceToWorld[5] = 1000.0;
    spec.targetToWorld[0] = 11.998;
    spec.targetToWorld[1] = 0.004;
    spec.targetToWorld[3] = 33.998;
    spec.targetToWorld[5] = 0.004;
    const auto input = source.GetSource();
    auto output = target.GetOutput();
    WarpObservation observation{};
    REQUIRE(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpOk);
    CHECK(observation.probeNativeFirst == 34.0);
    CHECK(observation.probeNativeSecond == 12.0);
    CHECK(std::abs(observation.probeProjectedX - WebMercatorX(12.0)) < 1e-6);
    CHECK(std::abs(observation.probeProjectedY - WebMercatorY(34.0)) < 1e-6);
    CHECK(observation.numTransformerCalls > 0);
    CHECK(observation.numDeniedExternalAccesses == 0);
    CHECK(target.rgba[0] == 0.25f);
    CHECK(target.rgba[3] == 1.0f);
    spec.probeMissingResource = 1;
    CHECK(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpBackendFailure);
    CHECK(observation.numDeniedExternalAccesses > 0);
    auto missingOptions = options;
    missingOptions.resourceDirectoryUtf8 = "relative-missing-resource";
    WarpValidationOperation* missing = operation;
    CHECK(WarpValidationCreate(&missingOptions, &missing) != WarpOk);
    CHECK(missing == nullptr);
}

TEST_CASE("InvalidBuffersFailBeforeBackendWrites")
{
    const auto options = DefaultOptions();
    WarpValidationOperation* operation = nullptr;
    REQUIRE(WarpValidationCreate(&options, &operation) == WarpOk);
    const auto destroy = std::unique_ptr<WarpValidationOperation, decltype(&WarpValidationDestroy)>(operation, WarpValidationDestroy);
    Image source(2, 3);
    Image target(2, 3);
    const auto original = target.rgba;
    auto input = source.GetSource();
    auto output = target.GetOutput();
    const auto spec = IdentityCase();
    WarpObservation observation{};
    CHECK(WarpValidationRun(nullptr, &spec, &input, &output, &observation) == WarpInvalidInput);
    input.strideBytes = 1;
    CHECK(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpInvalidInput);
    input = source.GetSource();
    input.strideBytes = std::numeric_limits<size_t>::max();
    CHECK(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpInvalidInput);
    input = source.GetSource();
    auto invalidSpec = spec;
    invalidSpec.affine[1] = std::numeric_limits<double>::quiet_NaN();
    CHECK(WarpValidationRun(operation, &invalidSpec, &input, &output, &observation) == WarpInvalidInput);
    output.coverage = reinterpret_cast<float*>(reinterpret_cast<unsigned char*>(target.coverage.data()) + 1);
    CHECK(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpInvalidInput);
    CHECK(target.rgba == original);
}
