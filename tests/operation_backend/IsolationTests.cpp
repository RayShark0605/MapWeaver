#include <catch2/catch_amalgamated.hpp>
#include <array>
#include <cstring>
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

extern "C" std::uint64_t OperationFixtureReadUsed(void* userData) noexcept
{
    try
    {
        return static_cast<const BudgetLedger*>(userData)->GetUsedBytes();
    }
    catch (...)
    {
        if (OperationScope::GetCurrent() != nullptr)
        {
            OperationScope::GetCurrent()->Fail(OperationStatus::NativeFailure);
        }
        return 0;
    }
}

TEST_CASE("ImportedCAllocationUsesAddressSlotsAndOriginalLedger")
{
    BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    OperationScope scope(domain.GetProvider(), {});
    CHECK(OperationFixtureCAllocation(&ledger) == 1);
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
        CHECK(OperationFixtureMemoryForms(mode, &ledger) == 1);
        CHECK(probe.numAllocations == 1);
        CHECK(scope.GetStatus() == OperationStatus::Ok);
        CHECK(ledger.GetUsedBytes() == before);
    }
}

namespace
{
OperationStatus ReturnErrorStop(void* userData) noexcept
{
    return *static_cast<const OperationStatus*>(userData);
}
}

TEST_CASE("PrivateExceptionTextCopiesAndAssignmentAreCharged")
{
    const std::string message(8192, 'e');
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    mapweaver_operation_test::MemoryProviderProbe probe{domain.GetProvider()};
    OperationScope scope(probe.GetProvider(), {});
    OperationFixtureErrorStats observation{};
    REQUIRE(OperationFixtureErrorCopies(message.c_str(), const_cast<BudgetLedger*>(&ledger), &observation) == 1);
    REQUIRE(observation.numObservations == 4);
    for (std::size_t index = 0; index < 4; index++)
    {
        CHECK(observation.textMatches[index]);
    }
    CHECK(observation.usedBytes[0] >= before + 8193);
    CHECK(observation.usedBytes[1] >= before + 2 * 8193);
    CHECK(observation.usedBytes[2] >= before + 3 * 8193);
    CHECK(observation.usedBytes[3] == observation.usedBytes[0]);
    CHECK(probe.numAllocations == 4);
    CHECK(scope.GetStatus() == OperationStatus::Ok);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("LengthErrorPayloadUsesPrivateOwnerWhileCaught")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    mapweaver_operation_test::MemoryProviderProbe probe{domain.GetProvider()};
    OperationScope scope(probe.GetProvider(), {});
    OperationFixtureErrorStats observation{};
    CHECK(OperationFixtureLengthError(const_cast<BudgetLedger*>(&ledger), &observation) == 1);
    CHECK(observation.numObservations == 1);
    CHECK(observation.textMatches[0]);
    CHECK(observation.usedBytes[0] > before);
    CHECK(probe.numAllocations > 0);
    CHECK(scope.GetStatus() == OperationStatus::Ok);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("ExceptionPayloadFailureKeepsOriginalScopeFailure")
{
    const std::string message(8192, 'e');
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    for (std::size_t ordinal = 1; ordinal <= 4; ordinal++)
    {
        CAPTURE(ordinal);
        mapweaver_operation_test::MemoryProviderProbe probe{domain.GetProvider(), 0, ordinal};
        OperationScope scope(probe.GetProvider(), {});
        OperationFixtureErrorStats observation{};
        // 标准异常构造/copy为noexcept；流程结束不是成功，拥有层还须检查原Scope首失败。
        CHECK(OperationFixtureErrorCopies(message.c_str(), const_cast<BudgetLedger*>(&ledger), &observation) == 1);
        CHECK(probe.numAllocations == ordinal);
        CHECK(scope.GetStatus() == OperationStatus::ResourceExhausted);
        CHECK(ledger.GetUsedBytes() == before);
    }
    OperationScope recovery(domain.GetProvider(), {});
    OperationFixtureErrorStats observation{};
    CHECK(OperationFixtureErrorCopies(message.c_str(), const_cast<BudgetLedger*>(&ledger), &observation) == 1);
    CHECK(recovery.GetStatus() == OperationStatus::Ok);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("ExceptionTextCannotBypassStopOrMissingScope")
{
    const std::string message(8192, 'e');
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    for (auto reason : {OperationStatus::Canceled, OperationStatus::DeadlineExceeded})
    {
        mapweaver_operation_test::MemoryProviderProbe probe{domain.GetProvider()};
        OperationScope scope(probe.GetProvider(), {&reason, ReturnErrorStop});
        OperationFixtureErrorStats observation{};
        CHECK(OperationFixtureErrorCopies(message.c_str(), const_cast<BudgetLedger*>(&ledger), &observation) == 1);
        CHECK_FALSE(observation.textMatches[0]);
        CHECK_FALSE(observation.textMatches[2]);
        CHECK(scope.GetStatus() == reason);
        CHECK(probe.numAllocations == 0);
        CHECK(ledger.GetUsedBytes() == before);
    }
    OperationFixtureErrorStats missing{};
    CHECK(OperationFixtureErrorCopies(message.c_str(), const_cast<BudgetLedger*>(&ledger), &missing) == 1);
    CHECK_FALSE(missing.textMatches[0]);
    CHECK_FALSE(missing.textMatches[2]);
    CHECK(ledger.GetUsedBytes() == before);
}
