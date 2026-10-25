#include "warp/KernelMemory.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <thread>
#include <utility>

static_assert(__cplusplus == 201402L, "The owning-state observer must be a real C++14 caller.");

// 仅独立测试程序观察具名构造窗口及实际free；不进入产品或替换宿主分配器。
namespace
{
thread_local bool capture = false;
thread_local bool countCopies = false;
thread_local std::size_t numCopyAllocations = 0;
thread_local mapweaver::detail::BudgetLedger* allocationLedger = nullptr;
thread_local std::size_t allocationOrdinal = 0;
thread_local std::size_t deniedOrdinal = 0;
thread_local std::uint64_t usedDuringAllocation = 0;
std::atomic<void*> recorded{nullptr};
std::atomic<std::size_t> numRecordedAllocations{0};
std::atomic<std::size_t> numRecordedBytes{0};
std::atomic<bool> physicallyFreed{false};
std::atomic<bool> workerReturned{false};
HANDLE entered = nullptr;
HANDLE proceed = nullptr;
bool controlAfterFree = false;
bool rejectObservation = false;

void* Allocate(const std::size_t numBytes)
{
    if (allocationLedger != nullptr)
    {
        std::fputs("allocation-hook: before ledger read\n", stderr);
        usedDuringAllocation = allocationLedger->GetUsedBytes();
        const auto ordinal = allocationOrdinal++;
        if (ordinal == deniedOrdinal)
        {
            allocationLedger = nullptr;
            throw std::bad_alloc();
        }
    }
    if (countCopies)
    {
        numCopyAllocations++;
    }
    void* const memory = std::malloc(numBytes == 0 ? 1 : numBytes);
    if (memory == nullptr)
    {
        throw std::bad_alloc();
    }
    if (capture)
    {
        recorded.store(memory);
        numRecordedAllocations.fetch_add(1);
        numRecordedBytes.store(numBytes);
    }
    return memory;
}

void Free(void* memory) noexcept
{
    if (memory != nullptr && memory == recorded.load())
    {
        recorded.store(nullptr);
        if (controlAfterFree)
        {
            std::free(memory);
            physicallyFreed.store(true);
        }
        SetEvent(entered);
        if (WaitForSingleObject(proceed, 10000) != WAIT_OBJECT_0)
        {
            std::abort();
        }
        if (!controlAfterFree)
        {
            std::free(memory);
            physicallyFreed.store(true);
        }
        return;
    }
    std::free(memory);
}
}

void* operator new(const std::size_t numBytes)
{
    return Allocate(numBytes);
}
void* operator new[](const std::size_t numBytes)
{
    return Allocate(numBytes);
}
void operator delete(void* memory) noexcept
{
    Free(memory);
}
void operator delete[](void* memory) noexcept
{
    Free(memory);
}
void operator delete(void* memory, std::size_t) noexcept
{
    Free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept
{
    Free(memory);
}

int ObserveCopies()
{
    using namespace mapweaver::detail;
    const BudgetLedger ledger(65536);
    const BudgetLedger unrelated(65536);
    bool satisfied = false;
    {
        KernelMemoryDomain first(ledger);
        KernelMemoryDomain second(unrelated);
        const auto initial = ledger.GetUsedBytes();
        countCopies = true;
        auto copy = first;
        auto moved = std::move(copy);
        const bool movedFromEmpty = copy.GetUserData() == nullptr && copy.GetNumLiveBytes() == 0 && copy.GetNumLiveBlocks() == 0 && copy.GetNumDeniedAllocations() == 0;
        copy = first;
        copy = copy;
        copy = std::move(copy);
        second = first;
        moved = std::move(copy);
        countCopies = false;
        satisfied = movedFromEmpty && numCopyAllocations == 0 && ledger.GetUsedBytes() == initial && unrelated.GetUsedBytes() == 0 && moved.GetUserData() == first.GetUserData() && copy.GetUserData() == nullptr;
    }
    satisfied = satisfied && ledger.GetUsedBytes() == 0 && unrelated.GetUsedBytes() == 0;
    std::printf("{\"copyAllocations\":%zu,\"observedContractSatisfied\":%s}\n", numCopyAllocations, satisfied ? "true" : "false");
    return satisfied ? 0 : 2;
}

int ObserveAllocationFailures()
{
    using namespace mapweaver::detail;
    for (std::size_t ordinal = 0; ordinal < 2; ordinal++)
    {
        BudgetLedger ledger(65536);
        allocationOrdinal = 0;
        deniedOrdinal = ordinal;
        usedDuringAllocation = 0;
        allocationLedger = &ledger;
        bool failed = false;
        try
        {
            const KernelMemoryDomain domain(ledger);
        }
        catch (const std::bad_alloc&)
        {
            failed = true;
        }
        allocationLedger = nullptr;
        const bool satisfied = failed && allocationOrdinal == ordinal + 1 && usedDuringAllocation > 0 && ledger.GetUsedBytes() == 0 && ledger.TryReserve(65536).IsSuccess();
        std::printf("{\"ordinal\":%zu,\"allocationFailure\":%s,\"usedDuringAllocation\":%llu,\"observedContractSatisfied\":%s}\n", ordinal, failed ? "true" : "false", static_cast<unsigned long long>(usedDuringAllocation), satisfied ? "true" : "false");
        if (!satisfied)
        {
            return 2;
        }
    }
    return 0;
}

int main(const int numArguments, char** const arguments)
{
    using namespace mapweaver::detail;
    if (numArguments == 2 && std::strcmp(arguments[1], "--copies") == 0)
    {
        return ObserveCopies();
    }
    if (numArguments == 2 && std::strcmp(arguments[1], "--allocation-failures") == 0)
    {
        return ObserveAllocationFailures();
    }
    if (numArguments == 2 && std::strcmp(arguments[1], "--reject-observation-control") == 0)
    {
        rejectObservation = true;
    }
    else if (numArguments == 2 && std::strcmp(arguments[1], "--after-free-control") == 0)
    {
        controlAfterFree = true;
    }
    else if (numArguments != 1)
    {
        return 3;
    }
    entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    proceed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (entered == nullptr || proceed == nullptr)
    {
        return 3;
    }
    BudgetLedger ledger(65536);
    void* memory = nullptr;
    capture = true;
    {
        const KernelMemoryDomain domain(ledger);
        capture = false;
        const auto stateAddress = reinterpret_cast<std::uintptr_t>(domain.GetUserData());
        const auto allocationAddress = reinterpret_cast<std::uintptr_t>(recorded.load());
        if (rejectObservation || numRecordedAllocations.load() != 2 || stateAddress < allocationAddress || stateAddress - allocationAddress >= numRecordedBytes.load())
        {
            // 观察未成立时不能在当前线程析构中等待尚不存在的worker放行。
            recorded.store(nullptr);
            std::puts("observation-rejected-after-construction");
            std::fflush(stdout);
            return 3;
        }
        memory = KernelMemoryDomain::Allocate(domain.GetUserData(), 4096, 16);
        if (memory == nullptr)
        {
            recorded.store(nullptr);
            return 3;
        }
    }
    std::thread worker([memory]()
    {
        KernelMemoryDomain::Free(nullptr, memory);
        workerReturned.store(true);
    });
    if (WaitForSingleObject(entered, 5000) != WAIT_OBJECT_0)
    {
        SetEvent(proceed);
        worker.join();
        return 3;
    }
    const auto usedWhileFreePaused = ledger.GetUsedBytes();
    const bool freeStillPending = !physicallyFreed.load();
    const bool workStillPending = !workerReturned.load();
    const bool fullBudgetAdmitted = ledger.TryReserve(65536).IsSuccess();
    SetEvent(proceed);
    worker.join();
    const auto usedAfterJoin = ledger.GetUsedBytes();
    const bool cleanupFinished = physicallyFreed.load() && workerReturned.load() && usedAfterJoin == 0;
    const bool satisfied = controlAfterFree ? !freeStillPending && workStillPending && cleanupFinished : freeStillPending && workStillPending && usedWhileFreePaused >= numRecordedBytes.load() && !fullBudgetAdmitted && cleanupFinished;
    std::printf("{\"recordedStateBytes\":%zu,\"usedWhileFreePaused\":%llu,\"metadataFreeStillPending\":%s,\"workerStillPending\":%s,\"fullBudgetAdmittedWhilePaused\":%s,\"metadataFinallyFreed\":%s,\"usedAfterJoin\":%llu,\"observedContractSatisfied\":%s}\n", numRecordedBytes.load(), static_cast<unsigned long long>(usedWhileFreePaused), freeStillPending ? "true" : "false", workStillPending ? "true" : "false", fullBudgetAdmitted ? "true" : "false", physicallyFreed.load() ? "true" : "false", static_cast<unsigned long long>(usedAfterJoin), satisfied ? "true" : "false");
    CloseHandle(entered);
    CloseHandle(proceed);
    return satisfied ? 0 : 2;
}
