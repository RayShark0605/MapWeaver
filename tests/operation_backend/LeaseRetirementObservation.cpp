#include "warp/OperationMemory.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <thread>

// 独立观察程序仅在具名窗口记录一个C++块，在其真实free之前/之后建立屏障。
// 不替换产品/SDK分配器，不把进程RSS或全部账本调用纳入该有限观察。
namespace
{
thread_local bool capture = false;
std::atomic<void*> recorded{nullptr};
std::atomic<std::size_t> numRecordedAllocations{0};
std::atomic<std::size_t> numRecordedBytes{0};
std::atomic<bool> physicallyFreed{false};
std::atomic<bool> workerReturned{false};
HANDLE entered = nullptr;
HANDLE proceed = nullptr;
bool controlAfterFree = false;

void* Allocate(const std::size_t numBytes)
{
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

int main(const int numArguments, char** const arguments)
{
    using namespace mapweaver::detail;
    if (numArguments == 2 && std::strcmp(arguments[1], "--after-free-control") == 0)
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
        const OperationMemoryDomain domain(ledger);
        capture = false;
        OperationScope scope(domain.GetProvider(), {});
        memory = MapWeaverOperationMalloc(4096);
        if (memory == nullptr || numRecordedAllocations.load() != 1)
        {
            // 观察对象变化是未证，不能把没有观测到目标块转成通过。
            return 3;
        }
    }
    const auto usedBefore = ledger.GetUsedBytes();
    std::thread worker([memory]()
    {
        MapWeaverOperationFree(memory);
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
    bool fullBudgetAdmitted = false;
    {
        const auto next = ledger.TryReserve(65536);
        fullBudgetAdmitted = next.IsSuccess();
    }
    SetEvent(proceed);
    worker.join();
    const auto usedAfter = ledger.GetUsedBytes();
    const bool cleanupFinished = physicallyFreed.load() && workerReturned.load() && usedAfter == 0;
    const bool satisfied = controlAfterFree
        ? !freeStillPending && workStillPending && cleanupFinished
        : freeStillPending && workStillPending && usedWhileFreePaused >= numRecordedBytes.load() && !fullBudgetAdmitted && cleanupFinished;
    std::printf("{\"recordedCppAllocations\":%zu,\"recordedMetadataBytes\":%zu,\"usedBefore\":%llu,\"usedWhileFreePaused\":%llu,\"metadataFreeStillPending\":%s,\"workerStillPending\":%s,\"fullBudgetAdmittedWhilePaused\":%s,\"metadataFinallyFreed\":%s,\"usedAfterJoin\":%llu,\"afterFreeControl\":%s,\"observedContractSatisfied\":%s}\n",
        numRecordedAllocations.load(), numRecordedBytes.load(), static_cast<unsigned long long>(usedBefore), static_cast<unsigned long long>(usedWhileFreePaused),
        freeStillPending ? "true" : "false", workStillPending ? "true" : "false", fullBudgetAdmitted ? "true" : "false", physicallyFreed.load() ? "true" : "false",
        static_cast<unsigned long long>(usedAfter), controlAfterFree ? "true" : "false", satisfied ? "true" : "false");
    CloseHandle(entered);
    CloseHandle(proceed);
    return satisfied ? 0 : 2;
}
