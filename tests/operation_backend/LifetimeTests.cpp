#include <catch2/catch_amalgamated.hpp>
#include "warp/OperationMemory.h"
#include "warp/native/OperationLifetime.h"
#include "support/MemoryProviderProbe.h"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

using namespace mapweaver::detail;
static_assert(__cplusplus == 201402L, "The epoch caller must remain an actual C++14 consumer");

namespace
{
// 只观察真实代控制器；目录中的对象是自有测试对象，不是PROJ准入替身。
struct DirectoryProbe
{
    std::array<int, 32> constructed{};
    std::array<int, 32> destroyed{};
    std::size_t numConstructed = 0;
    std::size_t numDestroyed = 0;
    bool failRoot = false;
    bool borrowDuringInit = false;
    bool borrowDuringCleanup = false;
    OperationStatus cleanupBorrowStatus = OperationStatus::NativeFailure;
    const void* cleanupBorrowedObject = nullptr;
};

struct DirectoryObject
{
    void* payload;
    void* epoch;
};

OperationStatus ConstructDependency(void*, void* storage, void* userData, bool* constructed) noexcept
{
    auto& probe = *static_cast<DirectoryProbe*>(userData);
    void* const payload = MapWeaverOperationMalloc(73);
    if (payload == nullptr)
    {
        return MapWeaverOperationCheckStop();
    }
    new (storage) DirectoryObject{payload, nullptr};
    *constructed = true;
    probe.constructed[probe.numConstructed++] = 1;
    return OperationStatus::Ok;
}

OperationStatus ConstructRoot(void* epoch, void* storage, void* userData, bool* constructed) noexcept
{
    auto& probe = *static_cast<DirectoryProbe*>(userData);
    void* dependency = nullptr;
    const auto dependencyStatus = GetOperationEpochObject(epoch, 1, &dependency);
    if (dependencyStatus != OperationStatus::Ok)
    {
        return dependencyStatus;
    }
    if (dependency == nullptr || probe.failRoot)
    {
        return MapWeaverOperationFail(OperationStatus::ResourceExhausted);
    }
    if (probe.borrowDuringInit)
    {
        const void* borrowed = nullptr;
        return BorrowOperationEpochObject(epoch, 1, &borrowed);
    }
    void* const payload = MapWeaverOperationMalloc(29);
    if (payload == nullptr)
    {
        return MapWeaverOperationCheckStop();
    }
    new (storage) DirectoryObject{payload, epoch};
    *constructed = true;
    probe.constructed[probe.numConstructed++] = 0;
    return OperationStatus::Ok;
}

void DestroyRoot(void* storage, void* userData) noexcept
{
    auto& probe = *static_cast<DirectoryProbe*>(userData);
    auto* const object = static_cast<DirectoryObject*>(storage);
    probe.destroyed[probe.numDestroyed++] = 0;
    if (probe.borrowDuringCleanup)
    {
        probe.cleanupBorrowStatus = BorrowOperationEpochObject(object->epoch, 1, &probe.cleanupBorrowedObject);
    }
    MapWeaverOperationFree(object->payload);
    object->~DirectoryObject();
}

void DestroyDependency(void* storage, void* userData) noexcept
{
    auto& probe = *static_cast<DirectoryProbe*>(userData);
    auto* const object = static_cast<DirectoryObject*>(storage);
    probe.destroyed[probe.numDestroyed++] = 1;
    MapWeaverOperationFree(object->payload);
    object->~DirectoryObject();
}

std::array<OperationEpochEntry, 2> MakeEntries(DirectoryProbe& probe)
{
    return {{{sizeof(DirectoryObject), alignof(DirectoryObject), &probe, ConstructRoot, DestroyRoot},
             {sizeof(DirectoryObject), alignof(DirectoryObject), &probe, ConstructDependency, DestroyDependency}}};
}

struct StopProbe
{
    std::atomic<bool> stopped{false};
    std::atomic<unsigned int> numChecks{0};
    static OperationStatus Check(void* userData) noexcept
    {
        auto& probe = *static_cast<StopProbe*>(userData);
        probe.numChecks.fetch_add(1);
        return probe.stopped.load() ? OperationStatus::Canceled : OperationStatus::Ok;
    }
};

struct WaitingStopProbe
{
    std::mutex mutex;
    std::condition_variable condition;
    unsigned int numChecks = 0;
    bool stopped = false;
    static OperationStatus Check(void* userData) noexcept
    {
        auto& probe = *static_cast<WaitingStopProbe*>(userData);
        std::lock_guard<std::mutex> lock(probe.mutex);
        probe.numChecks++;
        probe.condition.notify_all();
        return probe.stopped ? OperationStatus::Canceled : OperationStatus::Ok;
    }
};

struct FreeGate
{
    OperationMemoryProvider original;
    std::mutex mutex;
    std::condition_variable condition;
    void* firstBlock = nullptr;
    bool entered = false;
    bool released = false;

    static void* Allocate(void* userData, const std::size_t numBytes, const std::size_t alignment) noexcept
    {
        auto& gate = *static_cast<FreeGate*>(userData);
        void* const result = gate.original.allocate(gate.original.userData, numBytes, alignment);
        if (gate.firstBlock == nullptr)
        {
            gate.firstBlock = result;
        }
        return result;
    }
    static void Free(void* userData, void* memory) noexcept
    {
        auto& gate = *static_cast<FreeGate*>(userData);
        if (memory == gate.firstBlock)
        {
            std::unique_lock<std::mutex> lock(gate.mutex);
            gate.entered = true;
            gate.condition.notify_all();
            gate.condition.wait(lock, [&gate] { return gate.released; });
        }
        gate.original.free(gate.original.userData, memory);
    }
    static void Retain(void* userData) noexcept
    {
        auto& gate = *static_cast<FreeGate*>(userData);
        gate.original.retain(gate.original.userData);
    }
    static void Release(void* userData) noexcept
    {
        auto& gate = *static_cast<FreeGate*>(userData);
        gate.original.release(gate.original.userData);
    }
    OperationMemoryProvider GetProvider() noexcept
    {
        return {this, Allocate, Free, Retain, Release};
    }
};
}

TEST_CASE("FailedColdStartCanRetryInSameProcess")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    DirectoryProbe probe;
    const auto entries = MakeEntries(probe);
    const OperationEpochDirectory directory{entries.data(), entries.size()};
    probe.failRoot = true;
    {
        OperationScope scope(domain.GetProvider(), {});
        void* epoch = reinterpret_cast<void*>(1);
        CHECK(AcquireOperationEpoch(directory, &epoch) == OperationStatus::ResourceExhausted);
        CHECK(epoch == nullptr);
        CHECK(ledger.GetUsedBytes() == before);
        REQUIRE(probe.numConstructed == 1);
        REQUIRE(probe.numDestroyed == 1);
        CHECK(probe.constructed[0] == 1);
        CHECK(probe.destroyed[0] == 1);
    }
    probe.failRoot = false;
    {
        OperationScope scope(domain.GetProvider(), {});
        void* epoch = nullptr;
        REQUIRE(AcquireOperationEpoch(directory, &epoch) == OperationStatus::Ok);
        REQUIRE(epoch != nullptr);
        CHECK(ledger.GetUsedBytes() > before);
        ReleaseOperationEpoch(epoch);
        CHECK(ledger.GetUsedBytes() == before);
    }
}

TEST_CASE("NestedObjectsRetireInCompletionOrder")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    DirectoryProbe probe;
    const auto entries = MakeEntries(probe);
    const OperationEpochDirectory directory{entries.data(), entries.size()};
    OperationScope scope(domain.GetProvider(), {});
    void* epoch = nullptr;
    REQUIRE(AcquireOperationEpoch(directory, &epoch) == OperationStatus::Ok);
    REQUIRE(probe.numConstructed == 2);
    CHECK(probe.constructed[0] == 1);
    CHECK(probe.constructed[1] == 0);
    void* first = nullptr;
    void* again = nullptr;
    REQUIRE(GetOperationEpochObject(epoch, 0, &first) == OperationStatus::Ok);
    REQUIRE(GetOperationEpochObject(epoch, 0, &again) == OperationStatus::Ok);
    CHECK(first == again);
    CHECK(probe.numConstructed == 2);
    ReleaseOperationEpoch(epoch);
    REQUIRE(probe.numDestroyed == 2);
    CHECK(probe.destroyed[0] == 0);
    CHECK(probe.destroyed[1] == 1);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("SharedGlobalsOutliveFirstRuntimeWithoutStopCapture")
{
    const BudgetLedger firstLedger(65536);
    const BudgetLedger secondLedger(65536);
    DirectoryProbe probe;
    const auto entries = MakeEntries(probe);
    const OperationEpochDirectory directory{entries.data(), entries.size()};
    StopProbe firstStop;
    void* firstEpoch = nullptr;
    {
        const OperationMemoryDomain firstDomain(firstLedger);
        OperationScope scope(firstDomain.GetProvider(), {&firstStop, StopProbe::Check});
        REQUIRE(AcquireOperationEpoch(directory, &firstEpoch) == OperationStatus::Ok);
    }
    const auto firstRetained = firstLedger.GetUsedBytes();
    REQUIRE(firstRetained > 0);
    const auto firstChecks = firstStop.numChecks.load();
    firstStop.stopped.store(true);
    {
        const OperationMemoryDomain secondDomain(secondLedger);
        const auto secondBefore = secondLedger.GetUsedBytes();
        OperationScope scope(secondDomain.GetProvider(), {});
        void* secondEpoch = nullptr;
        REQUIRE(AcquireOperationEpoch(directory, &secondEpoch) == OperationStatus::Ok);
        CHECK(secondEpoch == firstEpoch);
        CHECK(firstLedger.GetUsedBytes() == firstRetained);
        CHECK(secondLedger.GetUsedBytes() == secondBefore);
        ReleaseOperationEpoch(firstEpoch);
        CHECK(firstLedger.GetUsedBytes() == firstRetained);
        void* object = nullptr;
        CHECK(GetOperationEpochObject(secondEpoch, 0, &object) == OperationStatus::Ok);
        CHECK(object != nullptr);
        CHECK(firstStop.numChecks.load() == firstChecks);
        ReleaseOperationEpoch(secondEpoch);
        CHECK(firstLedger.GetUsedBytes() == 0);
        CHECK(secondLedger.GetUsedBytes() == secondBefore);
    }
    CHECK(secondLedger.GetUsedBytes() == 0);
}

TEST_CASE("LastLeaseRetiresBeforeNewEpoch")
{
    const BudgetLedger firstLedger(65536);
    const BudgetLedger secondLedger(65536);
    const OperationMemoryDomain firstDomain(firstLedger);
    const OperationMemoryDomain secondDomain(secondLedger);
    const auto firstBefore = firstLedger.GetUsedBytes();
    const auto secondBefore = secondLedger.GetUsedBytes();
    DirectoryProbe probe;
    const auto entries = MakeEntries(probe);
    const OperationEpochDirectory directory{entries.data(), entries.size()};
    FreeGate gate{firstDomain.GetProvider()};
    StopProbe coldStop;
    void* firstEpoch = nullptr;
    {
        OperationScope scope(gate.GetProvider(), {&coldStop, StopProbe::Check});
        REQUIRE(AcquireOperationEpoch(directory, &firstEpoch) == OperationStatus::Ok);
    }
    std::atomic<bool> returned{false};
    std::thread retiring([&] { ReleaseOperationEpoch(firstEpoch); returned.store(true); });
    bool observed = false;
    {
        std::unique_lock<std::mutex> lock(gate.mutex);
        observed = gate.condition.wait_for(lock, std::chrono::seconds(2), [&] { return gate.entered; });
    }
    CHECK(observed);
    CHECK_FALSE(returned.load());
    CHECK(firstLedger.GetUsedBytes() > firstBefore);
    WaitingStopProbe waitingStop;
    OperationStatus waitingStatus = OperationStatus::Ok;
    void* nextEpoch = reinterpret_cast<void*>(1);
    std::atomic<bool> waiterReturned{false};
    std::thread waiter([&]
    {
        OperationScope scope(secondDomain.GetProvider(), {&waitingStop, WaitingStopProbe::Check});
        waitingStatus = AcquireOperationEpoch(directory, &nextEpoch);
        if (waitingStatus == OperationStatus::Ok)
        {
            ReleaseOperationEpoch(nextEpoch);
        }
        waiterReturned.store(true);
        waitingStop.condition.notify_all();
    });
    bool waiterChecked = false;
    {
        std::unique_lock<std::mutex> lock(waitingStop.mutex);
        // 若旧代已提前开放，新冷启动会在同一实际冷启动检查总数内返回。
        // 超过该数仍未返回证明它在等待Retiring，而不是仅在首次停止门前暂停。
        waiterChecked = waitingStop.condition.wait_for(lock, std::chrono::seconds(2), [&] { return waitingStop.numChecks > coldStop.numChecks.load() || waiterReturned.load(); });
        CHECK_FALSE(waiterReturned.load());
        waitingStop.stopped = true;
    }
    waiter.join();
    CHECK(waiterChecked);
    CHECK(waitingStatus == OperationStatus::Canceled);
    CHECK(nextEpoch == nullptr);
    CHECK(secondLedger.GetUsedBytes() == secondBefore);
    CHECK(probe.numConstructed == 2);
    {
        std::lock_guard<std::mutex> lock(gate.mutex);
        gate.released = true;
    }
    gate.condition.notify_all();
    retiring.join();
    REQUIRE(observed);
    CHECK(firstLedger.GetUsedBytes() == firstBefore);
    {
        OperationScope scope(secondDomain.GetProvider(), {});
        void* reinitializedEpoch = nullptr;
        REQUIRE(AcquireOperationEpoch(directory, &reinitializedEpoch) == OperationStatus::Ok);
        CHECK(probe.numConstructed == 4);
        ReleaseOperationEpoch(reinitializedEpoch);
        CHECK(secondLedger.GetUsedBytes() == secondBefore);
    }
}

TEST_CASE("ReadyBorrowDoesNotLazilyConstructOrWait")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    DirectoryProbe probe;
    const auto entries = MakeEntries(probe);
    const OperationEpochDirectory directory{entries.data(), entries.size()};
    probe.borrowDuringInit = true;
    {
        OperationScope scope(domain.GetProvider(), {});
        void* epoch = reinterpret_cast<void*>(1);
        CHECK(AcquireOperationEpoch(directory, &epoch) == OperationStatus::NativeFailure);
        CHECK(epoch == nullptr);
        CHECK(ledger.GetUsedBytes() == before);
        CHECK(probe.numConstructed == 1);
        CHECK(probe.numDestroyed == 1);
    }
    probe.borrowDuringInit = false;
    probe.borrowDuringCleanup = true;
    mapweaver_operation_test::MemoryProviderProbe memory{domain.GetProvider()};
    void* epoch = nullptr;
    const void* dependency = nullptr;
    {
        OperationScope scope(memory.GetProvider(), {});
        REQUIRE(AcquireOperationEpoch(directory, &epoch) == OperationStatus::Ok);
        const auto allocated = memory.numAllocations;
        REQUIRE(allocated > 0);
        REQUIRE(BorrowOperationEpochObject(epoch, 1, &dependency) == OperationStatus::Ok);
        const void* again = nullptr;
        CHECK(BorrowOperationEpochObject(epoch, 1, &again) == OperationStatus::Ok);
        CHECK(again == dependency);
        CHECK(memory.numAllocations == allocated);
    }
    const void* missingScope = reinterpret_cast<void*>(1);
    CHECK(BorrowOperationEpochObject(epoch, 1, &missingScope) == OperationStatus::InvalidArgument);
    CHECK(missingScope == nullptr);
    StopProbe stop;
    stop.stopped.store(true);
    {
        OperationScope scope(memory.GetProvider(), {&stop, StopProbe::Check});
        const void* canceled = reinterpret_cast<void*>(1);
        CHECK(BorrowOperationEpochObject(epoch, 1, &canceled) == OperationStatus::Canceled);
        CHECK(canceled == nullptr);
        ReleaseOperationEpoch(epoch);
    }
    CHECK(probe.cleanupBorrowStatus == OperationStatus::Ok);
    CHECK(probe.cleanupBorrowedObject == dependency);
    CHECK(ledger.GetUsedBytes() == before);
}
