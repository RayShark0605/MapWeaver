#include "KernelMemory.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <utility>

namespace mapweaver
{
namespace detail
{
struct KernelMemoryState
{
    KernelMemoryState(BudgetLedger ledger, AllocationLease lease)
        : ledger(std::move(ledger)), lease(std::move(lease))
    {
    }
    std::atomic<std::uint64_t> numReferences{1};
    BudgetLedger ledger;
    AllocationLease lease;
    std::atomic<std::uint64_t> numLiveBlocks{0};
    std::atomic<std::uint64_t> numLiveBytes{0};
    std::atomic<std::uint64_t> numDenied{0};
};

namespace
{
void RetainState(KernelMemoryState* const state) noexcept
{
    if (state != nullptr)
    {
        state->numReferences.fetch_add(1, std::memory_order_relaxed);
    }
}

void ReleaseState(KernelMemoryState* const state) noexcept
{
    if (state != nullptr && state->numReferences.fetch_sub(1, std::memory_order_acq_rel) == 1)
    {
        const auto lease = std::move(state->lease);
        // 状态与账本记录是两块存储；局部租约必须晚于状态的真实delete退出。
        delete state;
    }
}

struct StateReference
{
    explicit StateReference(KernelMemoryState* const state) noexcept : state(state)
    {
        RetainState(state);
    }
    ~StateReference()
    {
        ReleaseState(state);
    }
    StateReference(const StateReference&) = delete;
    StateReference& operator=(const StateReference&) = delete;
    KernelMemoryState* const state;
};

struct KernelBlock
{
    AllocationLease lease;
    KernelMemoryState* owner;
    std::size_t numBytes;
};

KernelBlock* ReadBlock(void* memory) noexcept
{
    return *(static_cast<KernelBlock**>(memory) - 1);
}
} // namespace

KernelMemoryDomain::KernelMemoryDomain(BudgetLedger ledger)
{
    // 保留既有具名元数据余量，不以增额掩盖释放时序；不是进程RSS保证。
    const auto reserved = ledger.TryReserve(sizeof(KernelMemoryState) + 512);
    if (!reserved.IsSuccess())
    {
        throw std::bad_alloc();
    }
    state = new KernelMemoryState(std::move(ledger), *reserved.GetValue());
}

KernelMemoryDomain::KernelMemoryDomain(const KernelMemoryDomain& other) noexcept : state(other.state)
{
    RetainState(state);
}
KernelMemoryDomain::KernelMemoryDomain(KernelMemoryDomain&& other) noexcept : state(other.state)
{
    other.state = nullptr;
}
KernelMemoryDomain& KernelMemoryDomain::operator=(const KernelMemoryDomain& other) noexcept
{
    RetainState(other.state);
    auto* const previous = state;
    state = other.state;
    ReleaseState(previous);
    return *this;
}
KernelMemoryDomain& KernelMemoryDomain::operator=(KernelMemoryDomain&& other) noexcept
{
    if (this != &other)
    {
        auto* const previous = state;
        state = other.state;
        other.state = nullptr;
        ReleaseState(previous);
    }
    return *this;
}
KernelMemoryDomain::~KernelMemoryDomain()
{
    ReleaseState(state);
}

void* KernelMemoryDomain::GetUserData() const noexcept
{
    return state;
}
std::uint64_t KernelMemoryDomain::GetNumLiveBlocks() const noexcept
{
    return state ? state->numLiveBlocks.load() : 0;
}
std::uint64_t KernelMemoryDomain::GetNumLiveBytes() const noexcept
{
    return state ? state->numLiveBytes.load() : 0;
}
std::uint64_t KernelMemoryDomain::GetNumDeniedAllocations() const noexcept
{
    return state ? state->numDenied.load() : 0;
}

void* KernelMemoryDomain::Allocate(void* userData, const std::size_t numBytes, const std::size_t alignment) noexcept
{
    auto* const domain = static_cast<KernelMemoryState*>(userData);
    if (domain == nullptr)
    {
        return nullptr;
    }
    const auto deny = [domain]() noexcept -> void*
    {
        domain->numDenied.fetch_add(1);
        return nullptr;
    };
    if (numBytes == 0 || alignment == 0 || (alignment & (alignment - 1)) != 0)
    {
        return deny();
    }
    const auto effectiveAlignment = std::max<std::size_t>(alignment, 16);
    constexpr auto numHeaderBytes = sizeof(KernelBlock) + sizeof(KernelBlock*);
    constexpr auto maximum = std::numeric_limits<std::size_t>::max();
    if (numBytes > maximum - numHeaderBytes || effectiveAlignment - 1 > maximum - numHeaderBytes - numBytes)
    {
        return deny();
    }
    const auto numPhysicalBytes = numHeaderBytes + numBytes + effectiveAlignment - 1;
    if (numPhysicalBytes > std::numeric_limits<std::uint64_t>::max() - 256)
    {
        return deny();
    }
    try
    {
        const StateReference owner(domain);
        const auto reserved = domain->ledger.TryReserve(static_cast<std::uint64_t>(numPhysicalBytes) + 256);
        if (!reserved.IsSuccess())
        {
            return deny();
        }
        void* const physical = std::malloc(numPhysicalBytes);
        if (physical == nullptr)
        {
            return deny();
        }
        auto* const block = new (physical) KernelBlock{*reserved.GetValue(), domain, numBytes};
        RetainState(domain);
        const auto firstAddress = reinterpret_cast<std::uintptr_t>(physical) + numHeaderBytes;
        const auto alignedAddress = (firstAddress + effectiveAlignment - 1) & ~(static_cast<std::uintptr_t>(effectiveAlignment) - 1);
        auto* const result = reinterpret_cast<void*>(alignedAddress);
        using BlockPointer = KernelBlock*;
        new (static_cast<unsigned char*>(result) - sizeof(BlockPointer)) BlockPointer(block);
        domain->numLiveBlocks.fetch_add(1);
        domain->numLiveBytes.fetch_add(numBytes);
        return result;
    }
    catch (...)
    {
        return deny();
    }
}

void KernelMemoryDomain::Free(void*, void* memory) noexcept
{
    if (memory == nullptr)
    {
        return;
    }
    auto* const block = ReadBlock(memory);
    const auto numBytes = block->numBytes;
    auto* const owner = block->owner;
    const auto lease = std::move(block->lease);
    block->~KernelBlock();
    std::free(block);
    owner->numLiveBlocks.fetch_sub(1);
    owner->numLiveBytes.fetch_sub(numBytes);
    ReleaseState(owner);
    // 局部lease晚于真正物理free销毁；owner亦保留到计数完成。
}

void* KernelMemoryDomain::Reallocate(void* userData, void* memory, const std::size_t numBytes, const std::size_t alignment) noexcept
{
    if (memory == nullptr)
    {
        return Allocate(userData, numBytes, alignment);
    }
    if (numBytes == 0)
    {
        Free(nullptr, memory);
        return nullptr;
    }
    const auto* const oldBlock = ReadBlock(memory);
    auto* const owner = oldBlock->owner;
    const StateReference keepAlive(owner);
    const auto numCopyBytes = std::min(oldBlock->numBytes, numBytes);
    void* const replacement = Allocate(owner, numBytes, alignment);
    if (replacement != nullptr)
    {
        std::memcpy(replacement, memory, numCopyBytes);
        Free(nullptr, memory);
    }
    return replacement;
}
} // namespace detail
} // namespace mapweaver
