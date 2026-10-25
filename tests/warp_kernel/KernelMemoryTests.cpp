#include <catch2/catch_amalgamated.hpp>
#include "warp/KernelMemory.h"
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <thread>
#include <utility>

using mapweaver::detail::BudgetLedger;
using mapweaver::detail::KernelMemoryDomain;

TEST_CASE("KernelMemoryChargesAlignedPhysicalBlocksUntilFree")
{
    const BudgetLedger ledger(1024 * 1024);
    const KernelMemoryDomain domain(ledger);
    const auto initial = ledger.GetUsedBytes();
    REQUIRE(initial > 0);
    void* const memory = KernelMemoryDomain::Allocate(domain.GetUserData(), 1024, 64);
    REQUIRE(memory != nullptr);
    CHECK(reinterpret_cast<std::uintptr_t>(memory) % 64 == 0);
    CHECK(ledger.GetUsedBytes() >= initial + 1024);
    CHECK(domain.GetNumLiveBlocks() == 1);
    CHECK(domain.GetNumLiveBytes() == 1024);
    KernelMemoryDomain::Free(nullptr, memory);
    CHECK(ledger.GetUsedBytes() == initial);
    CHECK(domain.GetNumLiveBlocks() == 0);
}

TEST_CASE("KernelMemoryOwnerSurvivesFacadeAndForeignThread")
{
    const BudgetLedger ledger(1024 * 1024);
    void* retained = nullptr;
    {
        const KernelMemoryDomain domain(ledger);
        retained = KernelMemoryDomain::Allocate(domain.GetUserData(), 4096, 16);
        REQUIRE(retained != nullptr);
    }
    CHECK(ledger.GetUsedBytes() >= 4096);
    std::thread release([retained]()
    {
        KernelMemoryDomain::Free(nullptr, retained);
    });
    release.join();
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("KernelMemoryCrossDomainReallocationRetainsOriginalOwner")
{
    const BudgetLedger firstLedger(1024 * 1024);
    const BudgetLedger secondLedger(1024 * 1024);
    const KernelMemoryDomain first(firstLedger);
    const KernelMemoryDomain second(secondLedger);
    const auto firstInitial = firstLedger.GetUsedBytes();
    const auto secondInitial = secondLedger.GetUsedBytes();
    void* const original = KernelMemoryDomain::Allocate(first.GetUserData(), 64, 16);
    REQUIRE(original != nullptr);
    std::memset(original, 0x5a, 64);
    void* const enlarged = KernelMemoryDomain::Reallocate(second.GetUserData(), original, 4096, 64);
    REQUIRE(enlarged != nullptr);
    CHECK(firstLedger.GetUsedBytes() >= firstInitial + 4096);
    CHECK(secondLedger.GetUsedBytes() == secondInitial);
    const auto* const bytes = static_cast<const unsigned char*>(enlarged);
    for (std::size_t index = 0; index < 64; index++)
    {
        CHECK(bytes[index] == 0x5a);
    }
    void* const refused = KernelMemoryDomain::Reallocate(second.GetUserData(), enlarged, std::numeric_limits<std::size_t>::max(), 16);
    CHECK(refused == nullptr);
    CHECK(first.GetNumDeniedAllocations() > 0);
    CHECK(second.GetNumDeniedAllocations() == 0);
    CHECK(bytes[0] == 0x5a);
    KernelMemoryDomain::Free(second.GetUserData(), enlarged);
    CHECK(firstLedger.GetUsedBytes() == firstInitial);
    CHECK(secondLedger.GetUsedBytes() == secondInitial);
}

TEST_CASE("KernelMemoryBudgetAndInvalidAlignmentCannotProduceUnchargedBlock")
{
    const BudgetLedger empty(0);
    CHECK_THROWS_AS(KernelMemoryDomain(empty), std::bad_alloc);
    CHECK(empty.GetUsedBytes() == 0);
    const BudgetLedger ledger(4096);
    const KernelMemoryDomain domain(ledger);
    const auto initial = ledger.GetUsedBytes();
    CHECK(KernelMemoryDomain::Allocate(domain.GetUserData(), 8192, 16) == nullptr);
    CHECK(KernelMemoryDomain::Allocate(domain.GetUserData(), 16, 3) == nullptr);
    CHECK(KernelMemoryDomain::Allocate(nullptr, 64, 16) == nullptr);
    CHECK(ledger.GetUsedBytes() == initial);
    CHECK(domain.GetNumLiveBlocks() == 0);
}

TEST_CASE("KernelMemoryCopiesShareCountersAndReleaseOverwrittenDomain")
{
    const BudgetLedger ledger(65536);
    const BudgetLedger unrelated(65536);
    {
        const KernelMemoryDomain first(ledger);
        KernelMemoryDomain overwritten(unrelated);
        auto alias = first;
        const auto initial = ledger.GetUsedBytes();
        overwritten = alias;
        CHECK(unrelated.GetUsedBytes() == 0);
        CHECK(ledger.GetUsedBytes() == initial);
        void* const memory = KernelMemoryDomain::Allocate(overwritten.GetUserData(), 64, 16);
        REQUIRE(memory != nullptr);
        CHECK(first.GetNumLiveBlocks() == 1);
        CHECK(alias.GetNumLiveBytes() == 64);
        auto moved = std::move(alias);
        CHECK(alias.GetUserData() == nullptr);
        CHECK(alias.GetNumLiveBlocks() == 0);
        CHECK(moved.GetNumLiveBytes() == 64);
        KernelMemoryDomain::Free(nullptr, memory);
        CHECK(first.GetNumLiveBlocks() == 0);
        CHECK(overwritten.GetNumLiveBytes() == 0);
        CHECK(ledger.GetUsedBytes() == initial);
    }
    CHECK(ledger.GetUsedBytes() == 0);
    CHECK(unrelated.GetUsedBytes() == 0);
}
