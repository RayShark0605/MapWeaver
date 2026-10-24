#include <catch2/catch_amalgamated.hpp>
#include "warp/AffineArea.h"
#include "support/KernelFixtures.h"
#include <chrono>
#include <cmath>
#include <memory>
#include <thread>

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_kernel_test;

namespace
{
WorkContext AreaContext()
{
    return {std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(30)};
}

void CheckWeight(const AreaWeight& weight, std::uint32_t column, std::uint32_t row, double expected)
{
    CHECK(weight.sourceColumn == column);
    CHECK(weight.sourceRow == row);
    const auto bounds = ExactBinary64Bounds(weight.fraction);
    CHECK(bounds.lower == expected);
    CHECK(bounds.upper == expected);
}
}

TEST_CASE("AffineRotatedWeightsUseCompleteTargetDenominator")
{
    const BudgetLedger ledger(4 * 1024 * 1024);
    const auto context = AreaContext();
    const auto result = BuildAffineAreaWeights({{{1, 1, 1, 2, -1, 1}}}, {0, 0, 1, 1}, {4, 4}, ledger, context);
    REQUIRE(result.IsSuccess());
    const auto& weights = *result.GetValue();
    REQUIRE(weights.GetNumWeights() == 4);
    ExactArithmeticDomain domain(ledger, context);
    ExactArithmeticScope scope(domain);
    CheckWeight(weights.GetWeights()[0], 1, 1, 0.25);
    CheckWeight(weights.GetWeights()[1], 2, 1, 0.25);
    CheckWeight(weights.GetWeights()[2], 1, 2, 0.25);
    CheckWeight(weights.GetWeights()[3], 2, 2, 0.25);
    CHECK(ExactBinary64Bounds(weights.GetFullSourceArea()).lower == 2);
}

TEST_CASE("AffineOutsideAndNegativeOrientationNeverRenormalize")
{
    const BudgetLedger ledger(4 * 1024 * 1024);
    const auto context = AreaContext();
    ExactArithmeticDomain domain(ledger, context);
    ExactArithmeticScope scope(domain);
    for (const auto scale : {2.0, -2.0})
    {
        const double origin = scale > 0 ? -1 : 1;
        const auto result = BuildAffineAreaWeights({{{origin, scale, 0, 0, 0, 1}}}, {0, 0, 1, 1}, {1, 1}, ledger, context);
        REQUIRE(result.IsSuccess());
        REQUIRE(result.GetValue()->GetNumWeights() == 1);
        CheckWeight(result.GetValue()->GetWeights()[0], 0, 0, 0.5);
    }
    const auto outside = BuildAffineAreaWeights({{{2, 1, 0, 0, 0, 1}}}, {0, 0, 1, 1}, {1, 1}, ledger, context);
    REQUIRE(outside.IsSuccess());
    CHECK(outside.GetValue()->GetNumWeights() == 0);
}

TEST_CASE("AffineThinOverlapAndRationalIntersectionStayExact")
{
    const BudgetLedger ledger(4 * 1024 * 1024);
    const auto context = AreaContext();
    ExactArithmeticDomain domain(ledger, context);
    ExactArithmeticScope scope(domain);
    const auto thin = BuildAffineAreaWeights({{{1 - std::ldexp(1.0, -40), 1, 0, 0, 0, 1}}}, {0, 0, 1, 1}, {1, 1}, ledger, context);
    REQUIRE(thin.IsSuccess());
    REQUIRE(thin.GetValue()->GetNumWeights() == 1);
    CheckWeight(thin.GetValue()->GetWeights()[0], 0, 0, std::ldexp(1.0, -40));
    // x=3u，y=u+v；与源格[0,1]^2交叠的源面积为5/6，完整源面积为3。
    const auto rational = BuildAffineAreaWeights({{{0, 3, 0, 0, 1, 1}}}, {0, 0, 1, 1}, {1, 1}, ledger, context);
    REQUIRE(rational.IsSuccess());
    REQUIRE(rational.GetValue()->GetNumWeights() == 1);
    const auto expected = ExactDivide(ExactFromBinary64(5), ExactFromBinary64(18));
    CHECK(ExactCompare(rational.GetValue()->GetWeights()[0].fraction, expected) == 0);
}

TEST_CASE("AffineWeightsRetainOriginalLedgerUntilForeignThreadRelease")
{
    const BudgetLedger ledger(4 * 1024 * 1024);
    {
        auto result = BuildAffineAreaWeights({{{0, 3, 0, 0, 1, 1}}}, {0, 0, 1, 1}, {1, 1}, ledger, AreaContext());
        REQUIRE(result.IsSuccess());
        REQUIRE(ledger.GetUsedBytes() > 0);
        std::thread release([value = std::move(result)]() mutable
        {
            value = Result<AreaWeights>::Failure(Status::Error(StatusCode::Canceled, OperationStage::Processing, {}));
        });
        release.join();
    }
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("AffineResourceAndStopFailuresCannotReturnPartialWeights")
{
    const BudgetLedger ledger(4 * 1024 * 1024);
    const auto context = AreaContext();
    AffineAreaLimits limits;
    limits.numMaxSourceCandidates = 3;
    const auto bounded = BuildAffineAreaWeights({{{0, 2, 0, 0, 0, 2}}}, {0, 0, 1, 1}, {4, 4}, ledger, context, limits);
    REQUIRE_FALSE(bounded.IsSuccess());
    CHECK(bounded.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(ledger.GetUsedBytes() == 0);
    const auto singular = BuildAffineAreaWeights({{{0, 1, 1, 0, 1, 1}}}, {0, 0, 1, 1}, {4, 4}, ledger, context);
    CHECK_FALSE(singular.IsSuccess());
    const auto lowBudget = BuildAffineAreaWeights({{{0, 1, 0, 0, 0, 1}}}, {0, 0, 1, 1}, {1, 1}, BudgetLedger(1), context);
    CHECK_FALSE(lowBudget.IsSuccess());
    CHECK(lowBudget.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    context.stop->reason.store(StatusCode::Canceled);
    const auto stopped = BuildAffineAreaWeights({{{0, 1, 0, 0, 0, 1}}}, {0, 0, 1, 1}, {1, 1}, ledger, context);
    CHECK_FALSE(stopped.IsSuccess());
    CHECK(stopped.GetStatus().GetCode() == StatusCode::Canceled);
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("AffineEachActualProviderFailureRetiresAllWeightsAndLimbs")
{
    std::uint64_t numAllocations = 0;
    {
        KernelFixture fixture(8 * 1024 * 1024);
        const auto result = BuildAffineAreaWeights({{{0, 3, 0, 0, 1, 1}}}, {0, 0, 1, 1}, {2, 2}, fixture.ledger, AreaContext(), {}, {&fixture, KernelFixture::Allocate, KernelFixture::Free});
        REQUIRE(result.IsSuccess());
        numAllocations = fixture.numAllocateAttempts;
        REQUIRE(numAllocations > 0);
    }
    for (std::uint64_t ordinal = 1; ordinal <= numAllocations; ordinal++)
    {
        INFO("area allocation failure " << ordinal);
        KernelFixture fixture(8 * 1024 * 1024);
        const auto initial = fixture.ledger.GetUsedBytes();
        fixture.failOrdinal = ordinal;
        const auto result = BuildAffineAreaWeights({{{0, 3, 0, 0, 1, 1}}}, {0, 0, 1, 1}, {2, 2}, fixture.ledger, AreaContext(), {}, {&fixture, KernelFixture::Allocate, KernelFixture::Free});
        REQUIRE_FALSE(result.IsSuccess());
        CHECK(result.GetStatus().GetCode() == StatusCode::ResourceExhausted);
        CHECK(fixture.memory.GetNumLiveBlocks() == 0);
        CHECK(fixture.ledger.GetUsedBytes() == initial);
    }
}

TEST_CASE("AffineDefaultLimitsDoNotDenyAnAdmittedOrdinaryGridBuffer")
{
    const BudgetLedger ledger(4 * 1024 * 1024);
    const auto context = AreaContext();
    const auto result = BuildAffineAreaWeights({{{0, 32, 0, 0, 0, 32}}}, {0, 0, 1, 1}, {32, 32}, ledger, context);
    REQUIRE(result.IsSuccess());
    REQUIRE(result.GetValue()->GetNumWeights() == 1024);
    ExactArithmeticDomain domain(ledger, context);
    ExactArithmeticScope scope(domain);
    for (std::uint64_t index = 0; index < 1024; index++)
    {
        CheckWeight(result.GetValue()->GetWeights()[index], static_cast<std::uint32_t>(index % 32), static_cast<std::uint32_t>(index / 32), 1.0 / 1024);
    }
}
