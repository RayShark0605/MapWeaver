#include <catch2/catch_amalgamated.hpp>
#include "warp/ExactArithmetic.h"
#include "support/KernelFixtures.h"
#include "support/NewObserver.h"
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <thread>

using namespace mapweaver::detail;
using namespace mapweaver_kernel_test;

namespace
{
WorkContext Context()
{
    return {std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(30)};
}

std::uint64_t DoubleBits(double value)
{
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

std::uint32_t FloatBits(float value)
{
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

ExactRational ExactCancellation()
{
    const auto large = ExactFromBinary64(std::ldexp(1.0, 1000));
    const auto small = ExactFromBinary64(0.125);
    return ExactSubtract(ExactAdd(large, small), large);
}
} // namespace

TEST_CASE("ExactBinaryInputsDoNotLoseSmallTermsOrInventTightBounds")
{
    const BudgetLedger ledger(2 * 1024 * 1024);
    ExactArithmeticDomain domain(ledger, Context());
    ExactArithmeticScope scope(domain);
    const auto restored = ExactBinary64Bounds(ExactCancellation());
    CHECK(restored.lower == 0.125);
    CHECK(restored.upper == 0.125);
    const auto twoThirds = ExactDivide(ExactFromBinary64(2), ExactFromBinary64(3));
    const auto enclosed = ExactBinary64Bounds(twoThirds);
    CHECK(DoubleBits(enclosed.lower) == 0x3fe5555555555555ULL);
    CHECK(DoubleBits(enclosed.upper) == 0x3fe5555555555556ULL);
    const auto negative = ExactBinary64Bounds(ExactMultiply(twoThirds, ExactFromBinary64(-1)));
    CHECK(negative.lower == -enclosed.upper);
    CHECK(negative.upper == -enclosed.lower);
    const double tiny = std::numeric_limits<double>::denorm_min();
    const auto subnormal = ExactBinary64Bounds(ExactFromBinary64(tiny));
    CHECK(subnormal.lower == tiny);
    CHECK(subnormal.upper == tiny);
    CHECK_THROWS_AS(ExactFromBinary64(std::numeric_limits<double>::infinity()), ExactArithmeticFailure);
}

TEST_CASE("ExactFloat32RoundUsesNearestEvenAndReportsUnmetError")
{
    ExactArithmeticDomain domain(BudgetLedger(2 * 1024 * 1024), Context());
    ExactArithmeticScope scope(domain);
    const auto third = ExactDivide(ExactFromBinary64(1), ExactFromBinary64(3));
    CHECK(FloatBits(ExactRoundToFloat32(third, 1e-6)) == 0x3eaaaaabU);
    CHECK_THROWS_AS(ExactRoundToFloat32(third, 0.0), ExactArithmeticFailure);
    CHECK(ExactRoundToFloat32(ExactFromBinary64(0.5), 0.0) == 0.5f);
    CHECK(FloatBits(ExactRoundToFloat32(ExactFromBinary64(1.0 + std::ldexp(1.0, -24)), 1e-6)) == 0x3f800000U);
    CHECK(FloatBits(ExactRoundToFloat32(ExactFromBinary64(1.0 + 3 * std::ldexp(1.0, -24)), 1e-6)) == 0x3f800002U);
    CHECK(FloatBits(ExactRoundToFloat32(ExactFromBinary64(-std::ldexp(1.0, -150)), 1e-6)) == 0x80000000U);
}

TEST_CASE("ExactWorkingLimbsAreMeteredAndEachProviderFaultCleans")
{
    std::uint64_t numAllocations = 0;
    {
        KernelFixture fixture;
        ExactArithmeticDomain domain(fixture.ledger, Context());
        const auto initial = fixture.ledger.GetUsedBytes();
        ExactArithmeticScope scope(domain, {&fixture, KernelFixture::Allocate, KernelFixture::Free});
        BeginCppAllocationObservation();
        const auto value = ExactCancellation();
        const auto cpp = EndCppAllocationObservation();
        CHECK(cpp.numAllocations == 0);
        CHECK(ExactBinary64Bounds(value).lower == 0.125);
        numAllocations = fixture.numAllocateAttempts;
        CHECK(numAllocations > 0);
        CHECK(fixture.ledger.GetUsedBytes() >= initial);
    }
    for (std::uint64_t ordinal = 1; ordinal <= numAllocations; ordinal++)
    {
        INFO("real numeric provider fault " << ordinal);
        KernelFixture fixture;
        fixture.failOrdinal = ordinal;
        ExactArithmeticDomain domain(fixture.ledger, Context());
        const auto initial = fixture.ledger.GetUsedBytes();
        ExactArithmeticScope scope(domain, {&fixture, KernelFixture::Allocate, KernelFixture::Free});
        CHECK_THROWS_AS(ExactCancellation(), ExactArithmeticFailure);
        CHECK(fixture.memory.GetNumLiveBlocks() == 0);
        CHECK(fixture.ledger.GetUsedBytes() == initial);
    }
}

TEST_CASE("ExactRetainedLimbsReleaseOriginalLedgerInAnotherScope")
{
    const BudgetLedger first(2 * 1024 * 1024);
    const BudgetLedger second(2 * 1024 * 1024);
    std::unique_ptr<ExactRational> retained;
    {
        ExactArithmeticDomain domain(first, Context());
        ExactArithmeticScope scope(domain);
        retained = std::make_unique<ExactRational>(ExactFromBinary64(std::ldexp(1.0, 1000)));
    }
    REQUIRE(first.GetUsedBytes() > 0);
    {
        ExactArithmeticDomain domain(second, Context());
        ExactArithmeticScope scope(domain);
        const auto firstCharge = first.GetUsedBytes();
        const auto copied = ExactAdd(*retained, ExactFromBinary64(0.125));
        CHECK(first.GetUsedBytes() == firstCharge);
        const auto secondCharge = second.GetUsedBytes();
        retained.reset();
        CHECK(first.GetUsedBytes() == 0);
        CHECK(second.GetUsedBytes() == secondCharge);
        CHECK(ExactCompare(copied, ExactFromBinary64(1.0)) > 0);
    }
    CHECK(second.GetUsedBytes() == 0);
}

TEST_CASE("ExactBitOperationAndWallClockLimitsCannotBecomeSuccess")
{
    const BudgetLedger ledger(2 * 1024 * 1024);
    ExactArithmeticLimits limits;
    limits.numMaxIntegerBits = 128;
    ExactArithmeticDomain limited(ledger, Context(), limits);
    {
        ExactArithmeticScope scope(limited);
        CHECK_THROWS_AS(ExactFromBinary64(std::ldexp(1.0, 1000)), ExactArithmeticFailure);
    }
    limits.numMaxIntegerBits = 8192;
    limits.numMaxOperations = 2;
    ExactArithmeticDomain operations(ledger, Context(), limits);
    {
        ExactArithmeticScope scope(operations);
        const auto one = ExactFromBinary64(1);
        const auto two = ExactFromBinary64(2);
        CHECK_THROWS_AS(ExactAdd(one, two), ExactArithmeticFailure);
    }
    auto context = Context();
    context.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(20);
    ExactArithmeticDomain timed(ledger, context);
    ExactArithmeticScope scope(timed);
    std::this_thread::sleep_until(context.deadline);
    try
    {
        ExactFromBinary64(1);
        FAIL("an elapsed wall-clock deadline must deny the result");
    }
    catch (const ExactArithmeticFailure& failure)
    {
        CHECK(failure.GetCode() == ExactFailureCode::DeadlineExceeded);
    }
}

TEST_CASE("ExactAllocatorRejectsMisalignmentAndCountsPhysicalBytes")
{
    struct MisalignedProvider
    {
        KernelMemoryDomain memory{BudgetLedger(4096)};
        static void* Allocate(void* argument, std::size_t numBytes, std::size_t alignment)
        {
            auto& provider = *static_cast<MisalignedProvider*>(argument);
            auto* const block = static_cast<unsigned char*>(KernelMemoryDomain::Allocate(provider.memory.GetUserData(), numBytes + alignment, alignment));
            return block == nullptr ? nullptr : block + 1;
        }
        static void Free(void* argument, void* block)
        {
            auto& provider = *static_cast<MisalignedProvider*>(argument);
            KernelMemoryDomain::Free(provider.memory.GetUserData(), static_cast<unsigned char*>(block) - 1);
        }
    } provider;
    ExactArithmeticDomain domain(BudgetLedger(4096), Context());
    {
        ExactArithmeticScope scope(domain, {&provider, MisalignedProvider::Allocate, MisalignedProvider::Free});
        bool rejected = false;
        void* block = nullptr;
        try
        {
            block = AllocateExactBytes(32, 8);
        }
        catch (const ExactArithmeticFailure& failure)
        {
            rejected = failure.GetCode() == ExactFailureCode::BackendFailure;
        }
        FreeExactBytes(block);
        CHECK(rejected);
        CHECK(provider.memory.GetNumLiveBlocks() == 0);
    }
    ExactArithmeticLimits limits;
    limits.numMaxAllocationBytes = 64;
    ExactArithmeticDomain limited(BudgetLedger(4096), Context(), limits);
    ExactArithmeticScope scope(limited);
    bool rejected = false;
    void* block = nullptr;
    try
    {
        block = AllocateExactBytes(64, 8);
    }
    catch (const ExactArithmeticFailure& failure)
    {
        rejected = failure.GetCode() == ExactFailureCode::ResourceExhausted;
    }
    FreeExactBytes(block);
    CHECK(rejected);
}

TEST_CASE("ExactLimbOwnerSurvivesLastReleaseInForeignThread")
{
    const BudgetLedger ledger(2 * 1024 * 1024);
    std::unique_ptr<ExactRational> retained;
    {
        ExactArithmeticDomain domain(ledger, Context());
        ExactArithmeticScope scope(domain);
        retained = std::make_unique<ExactRational>(ExactFromBinary64(std::ldexp(1.0, 1000)));
    }
    REQUIRE(ledger.GetUsedBytes() > 0);
    std::thread release([value = std::move(retained)]() mutable
    {
        value.reset();
    });
    release.join();
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("ExactWorkingLimbCapacityCannotBypassBitLimit")
{
    ExactArithmeticLimits limits;
    limits.numMaxIntegerBits = 128;
    ExactArithmeticDomain domain(BudgetLedger(4096), Context(), limits);
    ExactArithmeticScope scope(domain);
    ExactAllocator<boost::multiprecision::limb_type> allocator;
    const auto count = 128 / (8 * sizeof(boost::multiprecision::limb_type)) + 1;
    bool rejected = false;
    boost::multiprecision::limb_type* block = nullptr;
    try
    {
        block = allocator.allocate(count);
    }
    catch (const ExactArithmeticFailure& failure)
    {
        rejected = failure.GetCode() == ExactFailureCode::ResourceExhausted;
    }
    allocator.deallocate(block, count);
    CHECK(rejected);
}

TEST_CASE("ExactBorrowedOperandCannotBypassReceivingDomainBitLimit")
{
    const BudgetLedger original(2 * 1024 * 1024);
    std::unique_ptr<ExactRational> retained;
    {
        ExactArithmeticDomain domain(original, Context());
        ExactArithmeticScope scope(domain);
        retained = std::make_unique<ExactRational>(ExactFromBinary64(std::ldexp(1.0, 1000)));
    }
    const auto originalCharge = original.GetUsedBytes();
    ExactArithmeticLimits limits;
    limits.numMaxIntegerBits = 128;
    ExactArithmeticDomain receiving(BudgetLedger(4096), Context(), limits);
    ExactArithmeticScope scope(receiving);
    try
    {
        ExactCompare(*retained, ExactRational(0));
        FAIL("a borrowed operand must satisfy the receiving domain bit limit");
    }
    catch (const ExactArithmeticFailure& failure)
    {
        CHECK(failure.GetCode() == ExactFailureCode::ResourceExhausted);
    }
    CHECK(original.GetUsedBytes() == originalCharge);
}
