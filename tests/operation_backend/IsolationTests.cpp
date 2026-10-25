#include <catch2/catch_amalgamated.hpp>
#include "warp/OperationMemory.h"
#include "support/NativeFixture.h"
#include "support/MemoryProviderProbe.h"
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using mapweaver::detail::BudgetLedger;
using mapweaver::detail::OperationMemoryDomain;
using mapweaver::detail::OperationScope;
using mapweaver::detail::OperationStatus;

static_assert(__cplusplus == 201402L, "The host fixture must remain a C++14 consumer");

TEST_CASE("HostAndPrivateStringNeverShareAllocator")
{
    const BudgetLedger ledger(1024 * 1024);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    OperationScope scope(domain.GetProvider(), {});
    void* value = nullptr;
    REQUIRE(OperationFixtureCreate(&value) == 0);
    REQUIRE(value != nullptr);
    CHECK(OperationFixtureChecksum(value) == 4426);
    const auto withNative = ledger.GetUsedBytes();
    CHECK(withNative > before + 4096);
    {
        const std::string hostText(4096, 'b');
        const std::vector<int> hostNumbers(257, 5);
        const auto hostShared = std::make_shared<int>(73);
        CHECK(hostText.size() + hostNumbers.size() + *hostShared == 4426);
        CHECK(ledger.GetUsedBytes() == withNative);
    }
    OperationFixtureDestroy(value);
    CHECK(ledger.GetUsedBytes() == before);
    CHECK(scope.GetStatus() == OperationStatus::Ok);
}

TEST_CASE("PrivateCppAllocationCannotStartWithoutScope")
{
    void* value = nullptr;
    const auto status = OperationFixtureCreate(&value);
    CHECK(status == 1);
    CHECK(value == nullptr);
    OperationFixtureDestroy(value);
}

TEST_CASE("PrivateCppObjectsRetireOnForeignThreadAfterFacade")
{
    const BudgetLedger ledger(1024 * 1024);
    void* value = nullptr;
    {
        const OperationMemoryDomain domain(ledger);
        OperationScope scope(domain.GetProvider(), {});
        REQUIRE(OperationFixtureCreate(&value) == 0);
        REQUIRE(value != nullptr);
    }
    CHECK(ledger.GetUsedBytes() > 4096);
    std::thread worker([value]()
    {
        OperationFixtureDestroy(value);
    });
    worker.join();
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("NothrowAndCtorFailureDeleteKeepProtocol")
{
    const BudgetLedger ledger(1024 * 1024);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    for (std::uint32_t mode = 0; mode < 3; mode++)
    {
        OperationScope scope(domain.GetProvider(), {});
        CHECK(OperationFixtureAllocationProtocol(mode) == 1);
        CHECK(ledger.GetUsedBytes() == before);
        CHECK(scope.GetStatus() == (mode == 0 ? OperationStatus::ResourceExhausted : OperationStatus::Ok));
    }
}

namespace
{
void ThrowHostException()
{
    throw std::runtime_error("host exception");
}

std::uint32_t CatchPrivateException(void (*callback)())
{
    try
    {
        callback();
    }
    catch (const std::bad_alloc&)
    {
        return 1;
    }
    return 0;
}

std::uint64_t ReadUsed(void* userData)
{
    return static_cast<const BudgetLedger*>(userData)->GetUsedBytes();
}
}

TEST_CASE("StandardExceptionsStayCatchable")
{
    const BudgetLedger ledger(1024 * 1024);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    OperationScope scope(domain.GetProvider(), {});
    CHECK(OperationFixtureAllocationProtocol(3) == 1);
    CHECK(OperationFixtureCatchHost(ThrowHostException) == 1);
    CHECK(OperationFixtureThrowToHost(CatchPrivateException) == 1);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("ImportedCAllocationUsesAddressSlotsAndOriginalLedger")
{
    BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    OperationScope scope(domain.GetProvider(), {});
    CHECK(OperationFixtureCAllocation(&ledger, ReadUsed) == 1);
}

TEST_CASE("PrivateContainerAllocationFailuresReleasePartialObjects")
{
    const BudgetLedger ledger(1024 * 1024);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    std::size_t numAllocations = 0;
    {
        mapweaver_operation_test::MemoryProviderProbe probe{domain.GetProvider()};
        OperationScope scope(probe.GetProvider(), {});
        void* value = nullptr;
        REQUIRE(OperationFixtureCreate(&value) == 0);
        REQUIRE(value != nullptr);
        numAllocations = probe.numAllocations;
        OperationFixtureDestroy(value);
    }
    REQUIRE(numAllocations >= 4);
    for (std::size_t ordinal = 1; ordinal <= numAllocations; ordinal++)
    {
        mapweaver_operation_test::MemoryProviderProbe probe{domain.GetProvider(), 0, ordinal};
        OperationScope scope(probe.GetProvider(), {});
        void* value = nullptr;
        CHECK(OperationFixtureCreate(&value) == 1);
        CHECK(value == nullptr);
        CHECK(probe.numAllocations == ordinal);
        CHECK(scope.GetStatus() == OperationStatus::ResourceExhausted);
        CHECK(ledger.GetUsedBytes() == before);
        OperationFixtureDestroy(value);
    }
}

TEST_CASE("ScalarArraySizedAlignedAndNothrowFormsUsePrivateOwner")
{
    BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    for (std::uint32_t mode = 0; mode < 12; mode++)
    {
        CAPTURE(mode);
        mapweaver_operation_test::MemoryProviderProbe probe{domain.GetProvider()};
        OperationScope scope(probe.GetProvider(), {});
        CHECK(OperationFixtureMemoryForms(mode, &ledger, ReadUsed) == 1);
        CHECK(probe.numAllocations == 1);
        CHECK(scope.GetStatus() == OperationStatus::Ok);
        CHECK(ledger.GetUsedBytes() == before);
    }
}
