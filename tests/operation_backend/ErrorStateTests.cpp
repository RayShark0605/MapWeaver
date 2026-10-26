#include <catch2/catch_amalgamated.hpp>
#include "warp/OperationMemory.h"
#include "support/ErrorStateFixture.h"
#include "support/MemoryProviderProbe.h"
#include "support/NewObserver.h"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <thread>

using namespace mapweaver::detail;
using mapweaver_operation_test::ErrorStateObservation;
using mapweaver_operation_test::MemoryProviderProbe;

static_assert(__cplusplus == 201402L, "The error-state caller requires C++14");

namespace
{
enum class PauseKind
{
    Nested,
    InvalidNested,
    Barrier
};

struct PauseState
{
    PauseKind kind;
    OperationMemoryProvider provider;
    std::atomic<unsigned int>* ready = nullptr;
    OperationStatus nestedStatus = OperationStatus::NativeFailure;
    ErrorStateObservation nested{71, 73};
};

struct StopState
{
    unsigned int numChecks = 0;
    unsigned int stopAt;
    OperationStatus reason;

    static OperationStatus Check(void* userData) noexcept
    {
        auto& state = *static_cast<StopState*>(userData);
        state.numChecks++;
        return state.numChecks >= state.stopAt ? state.reason : OperationStatus::Ok;
    }
};
}

OperationStatus OperationErrorStateFixturePause(void* userData) noexcept
{
    if (userData == nullptr)
    {
        return OperationStatus::Ok;
    }
    auto& state = *static_cast<PauseState*>(userData);
    if (state.kind == PauseKind::Barrier)
    {
        state.ready->fetch_add(1, std::memory_order_release);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (state.ready->load(std::memory_order_acquire) != 2)
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return OperationStatus::NativeFailure;
            }
            std::this_thread::yield();
        }
        return OperationStatus::Ok;
    }
    const auto provider = state.kind == PauseKind::InvalidNested ? OperationMemoryProvider{} : state.provider;
    OperationScope scope(provider, {});
    state.nestedStatus = OperationErrorStateFixtureRun(41, nullptr, &state.nested);
    return OperationStatus::Ok;
}

TEST_CASE("MissingErrorScopeFailsWithoutChangingOutput")
{
    std::int32_t value = 37;
    CHECK(MapWeaverOperationReadErrno(&value) == OperationStatus::InvalidArgument);
    CHECK(MapWeaverOperationReadErrno(nullptr) == OperationStatus::InvalidArgument);
    CHECK(MapWeaverOperationWriteErrno(41) == OperationStatus::InvalidArgument);
    CHECK(value == 37);
    ErrorStateObservation observation{43, 47};
    CHECK(OperationErrorStateFixtureRun(53, nullptr, &observation) == OperationStatus::InvalidArgument);
    CHECK(observation.before == 43);
    CHECK(observation.after == 47);
}

TEST_CASE("ErrorScopeStartsZeroAndPreservesHostErrno")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const int previousErrno = errno;
    errno = 31;
    ErrorStateObservation first{43, 47};
    OperationStatus firstStatus;
    {
        OperationScope scope(domain.GetProvider(), {});
        firstStatus = OperationErrorStateFixtureRun(37, nullptr, &first);
    }
    ErrorStateObservation second{43, 47};
    OperationStatus secondStatus;
    {
        OperationScope scope(domain.GetProvider(), {});
        secondStatus = OperationErrorStateFixtureRun(-41, nullptr, &second);
    }
    const int observedErrno = errno;
    errno = previousErrno;
    REQUIRE(firstStatus == OperationStatus::Ok);
    REQUIRE(secondStatus == OperationStatus::Ok);
    CHECK(first.before == 0);
    CHECK(first.after == 37);
    CHECK(second.before == 0);
    CHECK(second.after == -41);
    CHECK(observedErrno == 31);
}

TEST_CASE("NestedErrorScopesRestoreOriginalState")
{
    const BudgetLedger firstLedger(65536);
    const BudgetLedger secondLedger(65536);
    const OperationMemoryDomain first(firstLedger);
    const OperationMemoryDomain second(secondLedger);
    const auto firstBaseline = firstLedger.GetUsedBytes();
    const auto secondBaseline = secondLedger.GetUsedBytes();
    PauseState pause{PauseKind::Nested, second.GetProvider()};
    OperationScope scope(first.GetProvider(), {});
    ErrorStateObservation observation{};
    REQUIRE(OperationErrorStateFixtureRun(37, &pause, &observation) == OperationStatus::Ok);
    CHECK(observation.before == 0);
    CHECK(observation.after == 37);
    CHECK(pause.nestedStatus == OperationStatus::Ok);
    CHECK(pause.nested.before == 0);
    CHECK(pause.nested.after == 41);
    CHECK(firstLedger.GetUsedBytes() == firstBaseline);
    CHECK(secondLedger.GetUsedBytes() == secondBaseline);
}

TEST_CASE("InvalidInnerErrorScopeNeverFallsBackToOuter")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    PauseState pause{PauseKind::InvalidNested, domain.GetProvider()};
    OperationScope scope(domain.GetProvider(), {});
    ErrorStateObservation observation{};
    REQUIRE(OperationErrorStateFixtureRun(37, &pause, &observation) == OperationStatus::Ok);
    CHECK(observation.after == 37);
    CHECK(scope.GetStatus() == OperationStatus::Ok);
    CHECK(pause.nestedStatus == OperationStatus::InvalidArgument);
    CHECK(pause.nested.before == 71);
    CHECK(pause.nested.after == 73);
}

TEST_CASE("ConcurrentErrorScopesDoNotShareState")
{
    const BudgetLedger firstLedger(65536);
    const BudgetLedger secondLedger(65536);
    const OperationMemoryDomain first(firstLedger);
    const OperationMemoryDomain second(secondLedger);
    std::atomic<unsigned int> ready{0};
    PauseState firstPause{PauseKind::Barrier, first.GetProvider(), &ready};
    PauseState secondPause{PauseKind::Barrier, second.GetProvider(), &ready};
    ErrorStateObservation firstObservation{};
    ErrorStateObservation secondObservation{};
    OperationStatus firstStatus = OperationStatus::NativeFailure;
    OperationStatus secondStatus = OperationStatus::NativeFailure;
    std::thread firstWorker([&]
    {
        OperationScope scope(first.GetProvider(), {});
        firstStatus = OperationErrorStateFixtureRun(37, &firstPause, &firstObservation);
    });
    std::thread secondWorker([&]
    {
        OperationScope scope(second.GetProvider(), {});
        secondStatus = OperationErrorStateFixtureRun(41, &secondPause, &secondObservation);
    });
    firstWorker.join();
    secondWorker.join();
    CHECK(firstStatus == OperationStatus::Ok);
    CHECK(secondStatus == OperationStatus::Ok);
    CHECK(firstObservation.after == 37);
    CHECK(secondObservation.after == 41);
}

TEST_CASE("ErrorStateStopAndFirstFailurePreventPublication")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    for (const auto reason : {OperationStatus::Canceled, OperationStatus::DeadlineExceeded})
    {
        for (unsigned int stopAt = 1; stopAt <= 4; stopAt++)
        {
            StopState stop{0, stopAt, reason};
            OperationScope scope(domain.GetProvider(), {&stop, StopState::Check});
            ErrorStateObservation observation{43, 47};
            CHECK(OperationErrorStateFixtureRun(37, nullptr, &observation) == reason);
            CHECK(observation.before == 43);
            CHECK(observation.after == 47);
            CHECK(MapWeaverOperationReadErrno(nullptr) == reason);
            CHECK(MapWeaverOperationWriteErrno(41) == reason);
            CHECK(MapWeaverOperationFail(OperationStatus::NativeFailure) == reason);
            CHECK(scope.GetStatus() == reason);
        }
    }
}

TEST_CASE("ErrorStateNullOutputNeverCreatesFallback")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    OperationScope scope(domain.GetProvider(), {});
    CHECK(MapWeaverOperationReadErrno(nullptr) == OperationStatus::InvalidArgument);
    CHECK(MapWeaverOperationWriteErrno(37) == OperationStatus::InvalidArgument);
    CHECK(scope.GetStatus() == OperationStatus::InvalidArgument);
}

TEST_CASE("ErrorStateUsesNoOwningAllocation")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    MemoryProviderProbe probe{domain.GetProvider()};
    OperationScope scope(probe.GetProvider(), {});
    const auto baseline = ledger.GetUsedBytes();
    ErrorStateObservation observation{};
    mapweaver_kernel_test::BeginCppAllocationObservation();
    const auto status = OperationErrorStateFixtureRun(37, nullptr, &observation);
    const auto allocations = mapweaver_kernel_test::EndCppAllocationObservation();
    CHECK(status == OperationStatus::Ok);
    CHECK(observation.after == 37);
    CHECK(allocations.numAllocations == 0);
    CHECK(probe.numAllocations == 0);
    CHECK(ledger.GetUsedBytes() == baseline);
}
