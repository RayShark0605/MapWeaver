#include <catch2/catch_amalgamated.hpp>
#include "warp/RasterAreaWeights.h"
#include <chrono>
#include <cmath>

using namespace mapweaver;
using namespace mapweaver::detail;

namespace
{
WorkContext Work()
{
    return {std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(30)};
}

Result<std::array<double, 2>> Map(void* argument, const std::array<double, 2>& point)
{
    const auto mode = *static_cast<const int*>(argument);
    if (mode == 0)
    {
        return Result<std::array<double, 2>>::Success({{2 * point[0] * point[0], point[1]}});
    }
    if (mode == 1)
    {
        return Result<std::array<double, 2>>::Success({{2 * point[0] - 1, point[1]}});
    }
    if (mode == 2)
    {
        return Result<std::array<double, 2>>::Success({{point[0] + point[1] - 0.5, -point[0] + point[1] + 0.5}});
    }
    if (mode == 3)
    {
        return Result<std::array<double, 2>>::Success({{point[0], 1 + point[1] + std::sin(2 * std::acos(-1.0) * point[0])}});
    }
    if (mode == 5)
    {
        return Result<std::array<double, 2>>::Success({{8 * point[0], 8 * point[1]}});
    }
    return Result<std::array<double, 2>>::Failure(Status::Error(StatusCode::OutsideDomain, OperationStage::Processing, {}));
}

double WeightAt(const RasterAreaWeights& result, const std::uint32_t column, const std::uint32_t row)
{
    double total = 0;
    for (const auto& weight : result.weights)
    {
        if (weight.sourceColumn == column && weight.sourceRow == row)
        {
            total += weight.weight;
        }
    }
    return total;
}
}

TEST_CASE("RasterAreaQuadraticUsesTargetMeasureNotSourceAverage")
{
    const BudgetLedger ledger(64 * 1024 * 1024);
    int mode = 0;
    const auto result = BuildRasterAreaWeights({&mode, Map}, 0, 0, 2, 1, ledger, Work());
    INFO(result.GetStatus().GetDiagnostic());
    REQUIRE(result.IsSuccess());
    const auto& weights = **result.GetValue();
    CHECK(std::abs(WeightAt(weights, 1, 0) - (1 - 1 / std::sqrt(2.0))) < 8e-7);
    CHECK(std::abs(WeightAt(weights, 0, 0) + WeightAt(weights, 1, 0) - 1) < 1e-10);
    CHECK(weights.estimatedWeightChange <= 1e-7);
}

TEST_CASE("RasterAreaOutsideAndRotationKeepFullTargetDenominator")
{
    const BudgetLedger ledger(16 * 1024 * 1024);
    for (int mode : {1, 2})
    {
        const auto result = BuildRasterAreaWeights({&mode, Map}, 0, 0, 1, 1, ledger, Work());
        INFO("mode=" << mode << " " << result.GetStatus().GetDiagnostic());
        REQUIRE(result.IsSuccess());
        CHECK(std::abs(WeightAt(**result.GetValue(), 0, 0) - 0.5) < 1e-12);
    }
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("RasterAreaDoesNotAcceptNineCoincidentShearSamples")
{
    const BudgetLedger ledger(64 * 1024 * 1024);
    int mode = 3;
    const auto result = BuildRasterAreaWeights({&mode, Map}, 0, 0, 1, 3, ledger, Work());
    INFO("status=" << static_cast<int>(result.GetStatus().GetCode()) << " " << result.GetStatus().GetDiagnostic());
    REQUIRE(result.IsSuccess());
    const auto& weights = **result.GetValue();
    const double expected = 1 / std::acos(-1.0);
    CHECK(std::abs(WeightAt(weights, 0, 0) - expected) < 2e-6);
    CHECK(std::abs(WeightAt(weights, 0, 2) - expected) < 2e-6);
    CHECK(std::abs(WeightAt(weights, 0, 1) - (1 - 2 * expected)) < 2e-6);
}

TEST_CASE("RasterAreaUncertaintyAndCurrentStopNeverBecomeTransparentSuccess")
{
    const BudgetLedger ledger(16 * 1024 * 1024);
    int mode = 4;
    const auto unknown = BuildRasterAreaWeights({&mode, Map}, 0, 0, 1, 1, ledger, Work());
    REQUIRE_FALSE(unknown.IsSuccess());
    CHECK(unknown.GetStatus().GetCode() == StatusCode::UnprovenGeometry);
    mode = 0;
    auto limits = RasterAreaLimits();
    limits.numMaxDepth = 1;
    const auto limited = BuildRasterAreaWeights({&mode, Map}, 0, 0, 2, 1, ledger, Work(), limits);
    REQUIRE_FALSE(limited.IsSuccess());
    CHECK(limited.GetStatus().GetCode() == StatusCode::AccuracyNotAchieved);
    const auto canceled = Work();
    canceled.stop->reason.store(StatusCode::Canceled);
    CHECK(BuildRasterAreaWeights({&mode, Map}, 0, 0, 2, 1, ledger, canceled).GetStatus().GetCode() == StatusCode::Canceled);
    auto expired = Work();
    expired.deadline = std::chrono::steady_clock::now();
    CHECK(BuildRasterAreaWeights({&mode, Map}, 0, 0, 2, 1, ledger, expired).GetStatus().GetCode() == StatusCode::DeadlineExceeded);
    CHECK(BuildRasterAreaWeights({&mode, Map}, 0, 0, 2, 1, BudgetLedger(64), Work()).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("RasterAreaLargeFootprintSpillsWithoutChangingOrderedWeightsOrOwnership")
{
    const BudgetLedger ledger(16 * 1024 * 1024);
    int mode = 5;
    {
        const auto result = BuildRasterAreaWeights({&mode, Map}, 0, 0, 8, 8, ledger, Work());
        REQUIRE(result.IsSuccess());
        const auto& weights = **result.GetValue();
        REQUIRE(weights.weights.size() == 64);
        CHECK(ledger.GetUsedBytes() > 0);
        for (std::size_t index = 0; index < weights.weights.size(); index++)
        {
            CHECK(weights.weights[index].sourceColumn == index % 8);
            CHECK(weights.weights[index].sourceRow == index / 8);
            CHECK(std::abs(weights.weights[index].weight - 1.0 / 64) < 1e-13);
        }
    }
    CHECK(ledger.GetUsedBytes() == 0);
}
