#include <catch2/catch_amalgamated.hpp>
#include "budget/BudgetLedger.h"
#include "runtime/WorkScheduler.h"
#include <mapweaver/Runtime.h>
#include <mapweaver/NotificationTicket.h>

#include <limits>
#include <mutex>
#include <thread>
#include <type_traits>
#include <vector>

using namespace mapweaver;
using namespace mapweaver::detail;

TEST_CASE("BudgetCountsUntilLastOwner")
{
    BudgetLedger ledger(64);
    AllocationLease retained;
    {
        const auto reservation = ledger.TryReserve(48);
        REQUIRE(reservation.IsSuccess());
        retained = *reservation.GetValue();
        const auto alias = retained;
        CHECK(ledger.GetUsedBytes() == 48);
        const auto tooLarge = ledger.TryReserve(17);
        CHECK_FALSE(tooLarge.IsSuccess());
        CHECK(tooLarge.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    }
    CHECK(ledger.GetUsedBytes() == 48);
    retained = AllocationLease();
    CHECK(ledger.GetUsedBytes() == 0);
    CHECK(ledger.TryReserve(64).IsSuccess());
    CHECK_FALSE(ledger.TryReserve(65).IsSuccess());
}

TEST_CASE("BudgetOverflowAndConcurrentReservation")
{
    BudgetLedger huge(std::numeric_limits<std::uint64_t>::max());
    const auto reservation = huge.TryReserve(std::numeric_limits<std::uint64_t>::max() - 8);
    REQUIRE(reservation.IsSuccess());
    CHECK_FALSE(huge.TryReserve(17).IsSuccess());
    BudgetLedger ledger(16);
    std::mutex mutex;
    std::vector<AllocationLease> leases;
    std::vector<std::thread> threads;
    for (int index = 0; index < 4; index++)
    {
        threads.emplace_back([&]
                             {
                                 const auto result = ledger.TryReserve(10);
                                 if (result.IsSuccess())
                                 {
                                     const std::lock_guard<std::mutex> lock(mutex);
                                     leases.push_back(*result.GetValue());
                                 }
                             });
    }
    for (auto& thread : threads)
    {
        thread.join();
    }
    CHECK(leases.size() == 1);
    CHECK(ledger.GetUsedBytes() == 10);
    leases.clear();
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("BudgetReservationSplitDoesNotDoubleChargeOrReleaseChildren")
{
    BudgetLedger ledger(64);
    AllocationLease parent;
    {
        const auto reserved = ledger.TryReserve(64);
        REQUIRE(reserved.IsSuccess());
        parent = *reserved.GetValue();
    }
    AllocationLease retained;
    {
        const auto child = ledger.TrySplit(parent, 48);
        REQUIRE(child.IsSuccess());
        retained = *child.GetValue();
        CHECK(child.GetValue()->GetNumBytes() == 48);
        CHECK(parent.GetNumBytes() == 16);
        CHECK(ledger.GetUsedBytes() == 64);
        CHECK_FALSE(ledger.TryReserve(1).IsSuccess());
        CHECK(ledger.TrySplit(parent, 17).GetStatus().GetCode() == StatusCode::ResourceExhausted);
        {
            const auto alias = parent;
            CHECK(ledger.TrySplit(parent, 1).GetStatus().GetCode() == StatusCode::InvalidArgument);
            CHECK(alias.GetNumBytes() == 16);
        }
        BudgetLedger unrelated(64);
        CHECK(unrelated.TrySplit(parent, 1).GetStatus().GetCode() == StatusCode::InvalidArgument);
        CHECK(unrelated.GetUsedBytes() == 0);
        parent = AllocationLease();
        CHECK(ledger.GetUsedBytes() == 48);
    }
    CHECK(ledger.GetUsedBytes() == 48);
    std::thread release([lease = std::move(retained)]() mutable
                        {
                            lease = AllocationLease();
                        });
    release.join();
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("BudgetLimitsRejectInvalidConfiguration")
{
    RuntimeOptions options;
    options.budgetLimits.numSessionTasks = options.budgetLimits.numTasks + 1;
    CHECK_FALSE(Runtime::Create(options).IsSuccess());
    options = RuntimeOptions();
    options.budgetLimits.numSourceTransfers = options.budgetLimits.numTransfers + 1;
    CHECK_FALSE(Runtime::Create(options).IsSuccess());
    options = RuntimeOptions();
    options.budgetLimits.numTotalBytes = 0;
    CHECK_FALSE(Runtime::Create(options).IsSuccess());
    options = RuntimeOptions();
    options.budgetLimits.numAutomaticRetries = 2;
    CHECK_FALSE(Runtime::Create(options).IsSuccess());
    options = RuntimeOptions();
    options.budgetLimits.queueTimeout = std::chrono::milliseconds(0);
    CHECK_FALSE(Runtime::Create(options).IsSuccess());
}

TEST_CASE("SessionFairnessOneAndFour")
{
    const BudgetLimits limits;
    WorkScheduler scheduler(limits);
    REQUIRE(scheduler.Enqueue(1, 1, WorkPriority::Background, WorkDomain::Cpu).IsSuccess());
    for (std::uint64_t index = 2; index < 8; index++)
    {
        REQUIRE(scheduler.Enqueue(1, index, WorkPriority::Interactive, WorkDomain::Cpu).IsSuccess());
        REQUIRE(scheduler.Enqueue(2, 100 + index, WorkPriority::Interactive, WorkDomain::Cpu).IsSuccess());
    }
    for (std::uint64_t index = 2; index < 6; index++)
    {
        const auto first = scheduler.TakeNext(WorkDomain::Cpu);
        REQUIRE(first.IsSuccess());
        CHECK(first.GetValue()->sessionId == 1);
        CHECK(first.GetValue()->workId == index);
        scheduler.Complete(first.GetValue()->workId);
        const auto second = scheduler.TakeNext(WorkDomain::Cpu);
        REQUIRE(second.IsSuccess());
        CHECK(second.GetValue()->sessionId == 2);
        scheduler.Complete(second.GetValue()->workId);
    }
    const auto oldest = scheduler.TakeNext(WorkDomain::Cpu);
    REQUIRE(oldest.IsSuccess());
    CHECK(oldest.GetValue()->workId == 1);
}

TEST_CASE("CoreFacadesAreIdentityObjects")
{
    CHECK_FALSE(std::is_copy_constructible<Runtime>::value);
    CHECK_FALSE(std::is_copy_constructible<MapSession>::value);
    CHECK_FALSE(std::is_copy_constructible<NotificationBinding>::value);
    CHECK_FALSE(std::is_copy_constructible<NotificationTicket>::value);
}

TEST_CASE("ApprovedDefaultBudgetAndFiniteDurations")
{
    const BudgetLimits limits;
    CHECK(limits.numTotalBytes == 536870912);
    CHECK(limits.numCacheTargetBytes == 134217728);
    CHECK(limits.numSessions == 16);
    CHECK(limits.numBindings == 64);
    CHECK(limits.numTasks == 64);
    CHECK(limits.numSessionTasks == 8);
    CHECK(limits.numWorkNodes == 256);
    CHECK(limits.numSessionWorkNodes == 64);
    CHECK(limits.numTransfers == 16);
    CHECK(limits.numSourceTransfers == 4);
    CHECK(limits.numCpuSlots == 2);
    CHECK(limits.numStorageSlots == 1);
    CHECK(limits.numEncodedBodyBytes == 67108864);
    CHECK(limits.numDecodedBodyBytes == 134217728);
    CHECK(limits.numMetadataBytes == 8388608);
    CHECK(limits.numImageBodyBytes == 67108864);
    CHECK(limits.numImageSidePixels == 32768);
    CHECK(limits.numImagePixels == 16777216);
    CHECK(limits.numIccBytes == 16777216);
    CHECK(limits.numTraversalNodes == 100000);
    CHECK(limits.numTraversalDepth == 64);
    CHECK(limits.numPlanUnits == 65536);
    CHECK(limits.numNotificationTickets == 64);
    CHECK_FALSE(limits.diskCacheEnabled);
    CHECK(limits.numDiskPayloadBytes == 1073741824);
    CHECK(limits.numDiskTotalBytes == 2147483648ULL);
    CHECK(limits.numDiskRecords == 8192);
    CHECK(limits.queueTimeout == std::chrono::seconds(10));
    CHECK(limits.connectTimeout == std::chrono::seconds(10));
    CHECK(limits.transferTimeout == std::chrono::seconds(30));
    CHECK(limits.cpuTimeout == std::chrono::seconds(20));
    CHECK(limits.viewDeadline == std::chrono::seconds(60));
    CHECK(limits.metadataDeadline == std::chrono::seconds(30));
    CHECK(limits.identifyDeadline == std::chrono::seconds(30));
    CHECK(limits.numAutomaticRetries == 1);
    CHECK(limits.retryJitter == std::chrono::milliseconds(500));
    CHECK(limits.retryWait == std::chrono::seconds(30));
    CHECK(limits.numSessionWorkPerRound == 1);
    CHECK(limits.numConsecutiveInteractive == 4);
    RuntimeOptions options;
    options.budgetLimits.queueTimeout = std::chrono::milliseconds::max();
    CHECK_FALSE(Runtime::Create(options).IsSuccess());
    options = RuntimeOptions();
    options.budgetLimits.numAutomaticRetries = 0;
    options.budgetLimits.retryJitter = std::chrono::milliseconds(0);
    const auto created = Runtime::Create(options);
    REQUIRE(created.IsSuccess());
    (*created.GetValue())->Close();
}
