#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

static_assert(__cplusplus == 201703L, "This independent original-library observation requires C++17");

// 原固定PROJ内部C++函数；只观察原库，不将它作为私有后端入口。
void pj_clear_sqlite_cache();

namespace
{
bool observing = false;
std::size_t numAllocations = 0;
std::size_t numRequestedBytes = 0;
struct ObservedBlock
{
    void* memory;
    std::size_t numBytes;
};
ObservedBlock observedBlocks[32]{};
bool recordOverflow = false;

void* Allocate(const std::size_t numBytes)
{
    void* const memory = std::malloc(numBytes == 0 ? 1 : numBytes);
    if (memory == nullptr)
    {
        throw std::bad_alloc();
    }
    if (observing)
    {
        numAllocations++;
        numRequestedBytes += numBytes;
        bool recorded = false;
        for (auto& block : observedBlocks)
        {
            if (block.memory == nullptr)
            {
                block = {memory, numBytes};
                recorded = true;
                break;
            }
        }
        recordOverflow = recordOverflow || !recorded;
    }
    return memory;
}

void Free(void* const memory) noexcept
{
    ObservedBlock* observedBlock = nullptr;
    for (auto& block : observedBlocks)
    {
        if (memory != nullptr && block.memory == memory)
        {
            observedBlock = &block;
            break;
        }
    }
    std::free(memory);
    if (observedBlock != nullptr)
    {
        *observedBlock = {};
    }
}

struct Observation
{
    std::size_t numAllocations;
    std::size_t numRequestedBytes;
    std::size_t numLiveBlocks;
    std::size_t numLiveBytes;
    bool threw;
};

Observation ReadObservation(const bool threw)
{
    std::size_t numLiveBlocks = 0;
    std::size_t numLiveBytes = 0;
    for (const auto& block : observedBlocks)
    {
        if (block.memory != nullptr)
        {
            numLiveBlocks++;
            numLiveBytes += block.numBytes;
        }
    }
    return {numAllocations, numRequestedBytes, numLiveBlocks, numLiveBytes, threw};
}

Observation ClearCache()
{
    numAllocations = 0;
    numRequestedBytes = 0;
    bool threw = false;
    observing = true;
    try
    {
        pj_clear_sqlite_cache();
    }
    catch (...)
    {
        threw = true;
    }
    observing = false;
    return ReadObservation(threw);
}

int CheckRecordControl()
{
    observing = true;
    void* const memory = ::operator new(37);
    observing = false;
    const Observation beforeFree = ReadObservation(false);
    ::operator delete(memory);
    const Observation afterFree = ReadObservation(false);
    const bool passed = !recordOverflow && beforeFree.numAllocations == 1 && beforeFree.numRequestedBytes == 37 && beforeFree.numLiveBlocks == 1
        && beforeFree.numLiveBytes == 37 && afterFree.numLiveBlocks == 0 && afterFree.numLiveBytes == 0;
    std::printf("{\"mode\":\"record-control\",\"matchedBeforeFree\":%zu,\"matchedAfterFree\":%zu,\"passed\":%s,\"qualification\":\"NotQualified\"}\n",
        beforeFree.numLiveBlocks, afterFree.numLiveBlocks, passed ? "true" : "false");
    return passed ? 0 : 2;
}
} // namespace

// 仅本测试进程的C++替换函数；不安装钩子、不记录地址，不覆盖C/CRT内部堆。
void* operator new(const std::size_t numBytes)
{
    return Allocate(numBytes);
}

void* operator new[](const std::size_t numBytes)
{
    return Allocate(numBytes);
}

void operator delete(void* const memory) noexcept
{
    Free(memory);
}

void operator delete[](void* const memory) noexcept
{
    Free(memory);
}

void operator delete(void* const memory, std::size_t) noexcept
{
    Free(memory);
}

void operator delete[](void* const memory, std::size_t) noexcept
{
    Free(memory);
}

int main(const int argc, char** const argv)
{
    if (argc == 2 && std::strcmp(argv[1], "record-control") == 0)
    {
        return CheckRecordControl();
    }
    if (argc != 2 || (std::strcmp(argv[1], "cold-noheap") != 0 && std::strcmp(argv[1], "warm-noheap") != 0 && std::strcmp(argv[1], "warm-retired") != 0))
    {
        return 64;
    }
    const Observation cold = ClearCache();
    const bool warmMode = std::strcmp(argv[1], "cold-noheap") != 0;
    const Observation selected = warmMode ? ClearCache() : cold;
    std::printf("{\"mode\":\"%s\",\"coldAllocations\":%zu,\"coldRequestedBytes\":%zu,\"coldLiveBlocks\":%zu,\"coldLiveBytes\":%zu,\"selectedAllocations\":%zu,\"selectedRequestedBytes\":%zu,\"selectedLiveBlocks\":%zu,\"selectedLiveBytes\":%zu,\"recordOverflow\":%s,\"threw\":%s,\"qualification\":\"NotQualified\"}\n",
        argv[1], cold.numAllocations, cold.numRequestedBytes, cold.numLiveBlocks, cold.numLiveBytes, selected.numAllocations, selected.numRequestedBytes, selected.numLiveBlocks, selected.numLiveBytes,
        recordOverflow ? "true" : "false", cold.threw || selected.threw ? "true" : "false");
    const bool passed = std::strcmp(argv[1], "warm-retired") == 0 ? selected.numLiveBlocks == 0 : selected.numAllocations == 0;
    return cold.threw || selected.threw || recordOverflow ? 3 : passed ? 0 : 2;
}
