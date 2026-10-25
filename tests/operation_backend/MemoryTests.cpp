#include <catch2/catch_amalgamated.hpp>
#include "warp/OperationMemory.h"
#include "support/MemoryProviderProbe.h"
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <thread>

using mapweaver::detail::BudgetLedger;
using mapweaver::detail::OperationMemoryDomain;
using mapweaver::detail::OperationScope;
using mapweaver::detail::OperationStatus;
using mapweaver::detail::OperationStopProvider;

static_assert(__cplusplus == 201402L, "The operation owning layer must compile as C++14");

TEST_CASE("PhysicalSizeAndAlignmentAreCharged")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    REQUIRE(before > 0);
    const auto provider = domain.GetProvider();
    void* memory = nullptr;
    {
        OperationScope scope(provider, OperationStopProvider{});
        memory = MapWeaverOperationAlignedMalloc(1024, 64);
        REQUIRE(memory != nullptr);
        CHECK(reinterpret_cast<std::uintptr_t>(memory) % 64 == 0);
        CHECK(MapWeaverOperationAllocationSize(memory) == 1024);
        CHECK(ledger.GetUsedBytes() > before + 1024);
        CHECK(scope.GetStatus() == OperationStatus::Ok);
    }
    CHECK(ledger.GetUsedBytes() > before + 1024);
    MapWeaverOperationFree(memory);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("ForeignThreadFreeRetainsOwner")
{
    const BudgetLedger ledger(65536);
    void* memory = nullptr;
    {
        const OperationMemoryDomain domain(ledger);
        OperationScope scope(domain.GetProvider(), OperationStopProvider{});
        memory = MapWeaverOperationMalloc(4096);
        REQUIRE(memory != nullptr);
        std::memset(memory, 0x5a, 4096);
    }
    CHECK(ledger.GetUsedBytes() > 4096);
    std::thread worker([memory]()
    {
        MapWeaverOperationFree(memory);
    });
    worker.join();
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("CrossDomainReallocCannotBorrowSecondLedger")
{
    constexpr std::uint64_t numFirstLimitBytes = 16384;
    BudgetLedger firstLedger(numFirstLimitBytes);
    const BudgetLedger secondLedger(1024 * 1024);
    const OperationMemoryDomain first(firstLedger);
    const OperationMemoryDomain second(secondLedger);
    const auto firstBaseline = firstLedger.GetUsedBytes();
    const auto secondBaseline = secondLedger.GetUsedBytes();
    void* memory = nullptr;
    {
        OperationScope scope(first.GetProvider(), OperationStopProvider{});
        memory = MapWeaverOperationMalloc(4096);
        REQUIRE(memory != nullptr);
        std::memset(memory, 0xa5, 4096);
    }
    {
        const auto saturated = firstLedger.TryReserve(numFirstLimitBytes - firstLedger.GetUsedBytes());
        REQUIRE(saturated.IsSuccess());
        OperationScope scope(second.GetProvider(), OperationStopProvider{});
        CHECK(MapWeaverOperationRealloc(memory, 8192) == nullptr);
        CHECK(scope.GetStatus() == OperationStatus::ResourceExhausted);
        CHECK(MapWeaverOperationAllocationSize(memory) == 4096);
        CHECK(static_cast<const unsigned char*>(memory)[4095] == 0xa5);
        CHECK(firstLedger.GetUsedBytes() == numFirstLimitBytes);
        CHECK(secondLedger.GetUsedBytes() == secondBaseline);
    }
    {
        OperationScope scope(second.GetProvider(), OperationStopProvider{});
        void* const larger = MapWeaverOperationRealloc(memory, 8192);
        REQUIRE(larger != nullptr);
        CHECK(static_cast<const unsigned char*>(larger)[4095] == 0xa5);
        CHECK(firstLedger.GetUsedBytes() > firstBaseline + 8192);
        CHECK(secondLedger.GetUsedBytes() == secondBaseline);
        MapWeaverOperationFree(larger);
    }
    CHECK(firstLedger.GetUsedBytes() == firstBaseline);
    CHECK(secondLedger.GetUsedBytes() == secondBaseline);
}

TEST_CASE("MissingScopeFailsClosed")
{
    CHECK(MapWeaverOperationMalloc(32) == nullptr);
    CHECK(MapWeaverOperationCalloc(1, 32) == nullptr);
    CHECK(MapWeaverOperationAlignedMalloc(32, 64) == nullptr);
    MapWeaverOperationFree(nullptr);
    const BudgetLedger emptyLedger(0);
    CHECK_THROWS_AS(OperationMemoryDomain(emptyLedger), std::bad_alloc);
    CHECK(emptyLedger.GetUsedBytes() == 0);
    OperationScope invalid({}, {});
    CHECK(invalid.GetStatus() == OperationStatus::InvalidArgument);
    CHECK(MapWeaverOperationMalloc(32) == nullptr);
}

TEST_CASE("ZeroOverflowAndOriginalAlignmentKeepAllocationProtocol")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    {
        OperationScope scope(domain.GetProvider(), {});
        void* const zero = MapWeaverOperationMalloc(0);
        REQUIRE(zero != nullptr);
        CHECK(MapWeaverOperationAllocationSize(zero) >= 1);
        MapWeaverOperationFree(zero);
        void* const cleared = MapWeaverOperationCalloc(3, 7);
        REQUIRE(cleared != nullptr);
        const auto* const bytes = static_cast<const unsigned char*>(cleared);
        for (std::size_t index = 0; index < 21; index++)
        {
            CHECK(bytes[index] == 0);
        }
        CHECK(MapWeaverOperationRealloc(cleared, 0) == nullptr);
    }
    {
        OperationScope scope(domain.GetProvider(), {});
        CHECK(MapWeaverOperationCalloc(std::numeric_limits<std::size_t>::max(), 2) == nullptr);
        CHECK(scope.GetStatus() == OperationStatus::ResourceExhausted);
    }
    {
        OperationScope scope(domain.GetProvider(), {});
        CHECK(MapWeaverOperationAlignedMalloc(64, 3) == nullptr);
        CHECK(scope.GetStatus() == OperationStatus::InvalidArgument);
    }
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("RetainedProviderDoesNotBorrowFacadeLifetime")
{
    const BudgetLedger ledger(65536);
    mapweaver::detail::OperationMemoryProvider retained{};
    {
        const OperationMemoryDomain domain(ledger);
        retained = domain.GetProvider();
        retained.retain(retained.userData);
    }
    REQUIRE(ledger.GetUsedBytes() > 0);
    {
        OperationScope scope(retained, {});
        void* const memory = MapWeaverOperationMalloc(256);
        REQUIRE(memory != nullptr);
        MapWeaverOperationFree(memory);
    }
    retained.release(retained.userData);
    CHECK(ledger.GetUsedBytes() == 0);
}

namespace
{
OperationStatus ReturnStop(void* userData) noexcept
{
    return *static_cast<const OperationStatus*>(userData);
}

struct StopAfterChecks
{
    std::size_t numChecks = 0;
};

OperationStatus StopOnThirdCheck(void* userData) noexcept
{
    auto* const state = static_cast<StopAfterChecks*>(userData);
    state->numChecks++;
    return state->numChecks >= 3 ? OperationStatus::Canceled : OperationStatus::Ok;
}
}

TEST_CASE("ScopeStopAndFailureKeepFirstReasonWithoutRetainingStopInBlocks")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    auto reason = OperationStatus::Ok;
    void* memory = nullptr;
    {
        OperationScope scope(domain.GetProvider(), {&reason, ReturnStop});
        memory = MapWeaverOperationMalloc(512);
        REQUIRE(memory != nullptr);
        reason = OperationStatus::Canceled;
        CHECK(MapWeaverOperationMalloc(512) == nullptr);
        scope.Fail(OperationStatus::ResourceExhausted);
        CHECK(scope.GetStatus() == OperationStatus::Canceled);
    }
    reason = OperationStatus::DeadlineExceeded;
    MapWeaverOperationFree(memory);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("ZeroFillAndReallocationCopyRecheckStopBeforeHandout")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    {
        StopAfterChecks stop;
        OperationScope scope(domain.GetProvider(), {&stop, StopOnThirdCheck});
        void* const memory = MapWeaverOperationCalloc(4, 32);
        CHECK(memory == nullptr);
        CHECK(scope.GetStatus() == OperationStatus::Canceled);
        MapWeaverOperationFree(memory);
        CHECK(ledger.GetUsedBytes() == before);
    }
    void* original = nullptr;
    {
        OperationScope scope(domain.GetProvider(), {});
        original = MapWeaverOperationMalloc(64);
        REQUIRE(original != nullptr);
        std::memset(original, 0x5a, 64);
    }
    {
        StopAfterChecks stop;
        OperationScope scope(domain.GetProvider(), {&stop, StopOnThirdCheck});
        void* const replacement = MapWeaverOperationRealloc(original, 128);
        CHECK(replacement == nullptr);
        CHECK(scope.GetStatus() == OperationStatus::Canceled);
        if (replacement == nullptr)
        {
            CHECK(MapWeaverOperationAllocationSize(original) == 64);
            CHECK(static_cast<const unsigned char*>(original)[63] == 0x5a);
            MapWeaverOperationFree(original);
        }
        else
        {
            MapWeaverOperationFree(replacement);
        }
    }
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("DefaultNativeAllocationKeepsAlignmentWithMinimalProvider")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    mapweaver_operation_test::MemoryProviderProbe probe{domain.GetProvider(), 0, 0, true};
    OperationScope scope(probe.GetProvider(), {});
    void* const memory = MapWeaverOperationMalloc(128);
    REQUIRE(memory != nullptr);
    // 默认C++ new在本x64原生组合要求16字节；提供者只需满足请求的头对齐。
    CHECK(reinterpret_cast<std::uintptr_t>(memory) % 16 == 0);
    MapWeaverOperationFree(memory);
    CHECK(ledger.GetUsedBytes() == before);
}
