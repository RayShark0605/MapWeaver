#include "OperationMemory.h"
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
struct OperationMemoryState
{
    OperationMemoryState(BudgetLedger ledger, AllocationLease lease)
        : ledger(std::move(ledger)), lease(std::move(lease))
    {
    }
    std::atomic<std::uint64_t> numReferences{1};
    BudgetLedger ledger;
    AllocationLease lease;
};

namespace
{
// 仅覆盖共享账本的具名AllocationRecord存储；不是后端工作余量。
// 当前工具链的实际申请必须由独立观察核对，其他配置未因此获得资源准入。
constexpr std::size_t numLeaseMetadataBytes = 64;
thread_local OperationScope* currentScope = nullptr;

struct DomainBlock
{
    OperationMemoryState* owner;
    AllocationLease lease;
};

struct NativeBlock
{
    OperationMemoryProvider owner;
    std::size_t numBytes;
    std::size_t alignment;
};

bool IsValid(const OperationMemoryProvider& provider) noexcept
{
    return provider.userData != nullptr && provider.allocate != nullptr && provider.free != nullptr && provider.retain != nullptr && provider.release != nullptr;
}

bool PhysicalSize(const std::size_t numBytes, const std::size_t alignment, const std::size_t numHeaderBytes, std::size_t& numPhysicalBytes) noexcept
{
    constexpr auto maximum = std::numeric_limits<std::size_t>::max();
    if (alignment == 0 || (alignment & (alignment - 1)) != 0 || numBytes > maximum - numHeaderBytes || alignment - 1 > maximum - numHeaderBytes - numBytes)
    {
        return false;
    }
    numPhysicalBytes = numHeaderBytes + numBytes + alignment - 1;
    return true;
}

template<class Block>
void* PlaceBackPointer(Block* block, const std::size_t alignment) noexcept
{
    const auto first = reinterpret_cast<std::uintptr_t>(block) + sizeof(Block) + sizeof(Block*);
    const auto address = (first + alignment - 1) & ~(static_cast<std::uintptr_t>(alignment) - 1);
    auto* const result = reinterpret_cast<void*>(address);
    using Pointer = Block*;
    new (static_cast<unsigned char*>(result) - sizeof(Pointer)) Pointer(block);
    return result;
}

template<class Block>
Block* ReadBackPointer(const void* memory) noexcept
{
    return *(static_cast<Block* const*>(memory) - 1);
}

void RetainDomain(void* userData) noexcept
{
    static_cast<OperationMemoryState*>(userData)->numReferences.fetch_add(1, std::memory_order_relaxed);
}

void ReleaseDomain(void* userData) noexcept
{
    auto* const owner = static_cast<OperationMemoryState*>(userData);
    if (owner->numReferences.fetch_sub(1, std::memory_order_acq_rel) == 1)
    {
        const auto lease = std::move(owner->lease);
        owner->~OperationMemoryState();
        std::free(owner);
    }
}

void* AllocateDomain(void* userData, const std::size_t numBytes, const std::size_t alignment) noexcept
{
    auto* const owner = static_cast<OperationMemoryState*>(userData);
    if (owner == nullptr || numBytes == 0 || alignment == 0 || (alignment & (alignment - 1)) != 0)
    {
        return nullptr;
    }
    const auto effectiveAlignment = std::max(alignment, alignof(std::max_align_t));
    std::size_t numPhysicalBytes = 0;
    if (!PhysicalSize(numBytes, effectiveAlignment, sizeof(DomainBlock) + sizeof(DomainBlock*), numPhysicalBytes) || numPhysicalBytes > std::numeric_limits<std::uint64_t>::max() - numLeaseMetadataBytes)
    {
        return nullptr;
    }
    try
    {
        const auto reserved = owner->ledger.TryReserve(numPhysicalBytes + numLeaseMetadataBytes);
        if (!reserved.IsSuccess())
        {
            return nullptr;
        }
        void* const storage = std::malloc(numPhysicalBytes);
        if (storage == nullptr)
        {
            return nullptr;
        }
        auto* const block = new (storage) DomainBlock{owner, *reserved.GetValue()};
        RetainDomain(owner);
        return PlaceBackPointer(block, effectiveAlignment);
    }
    catch (...)
    {
        return nullptr;
    }
}

void FreeDomain(void*, void* memory) noexcept
{
    if (memory == nullptr)
    {
        return;
    }
    auto* const block = ReadBackPointer<DomainBlock>(memory);
    auto* const owner = block->owner;
    const auto lease = std::move(block->lease);
    block->~DomainBlock();
    std::free(block);
    ReleaseDomain(owner);
}

void* AllocateNative(const OperationMemoryProvider& owner, const std::size_t requestedBytes, const std::size_t requestedAlignment) noexcept
{
    auto* const scope = OperationScope::GetCurrent();
    if (scope == nullptr || scope->CheckStop() != OperationStatus::Ok)
    {
        return nullptr;
    }
    if (!IsValid(owner) || requestedAlignment == 0 || (requestedAlignment & (requestedAlignment - 1)) != 0)
    {
        scope->Fail(OperationStatus::InvalidArgument);
        return nullptr;
    }
    const auto numBytes = std::max<std::size_t>(requestedBytes, 1);
    const auto alignment = std::max(requestedAlignment, alignof(std::max_align_t));
    std::size_t numPhysicalBytes = 0;
    if (!PhysicalSize(numBytes, alignment, sizeof(NativeBlock) + sizeof(NativeBlock*), numPhysicalBytes))
    {
        scope->Fail(OperationStatus::ResourceExhausted);
        return nullptr;
    }
    void* storage = nullptr;
    try
    {
        storage = owner.allocate(owner.userData, numPhysicalBytes, alignof(NativeBlock));
    }
    catch (...)
    {
        // 运行于C++14拥有侧；callback异常在此销毁，不进入私有标准库的捕获/复制域。
        // 仅对未交出块的失败返回封闭，不承诺回收违反协议后隐藏的分配。
        scope->Fail(OperationStatus::NativeFailure);
        return nullptr;
    }
    if (storage == nullptr)
    {
        scope->Fail(OperationStatus::ResourceExhausted);
        return nullptr;
    }
    if (reinterpret_cast<std::uintptr_t>(storage) % alignof(NativeBlock) != 0)
    {
        owner.free(owner.userData, storage);
        scope->Fail(OperationStatus::NativeFailure);
        return nullptr;
    }
    if (scope->CheckStop() != OperationStatus::Ok)
    {
        owner.free(owner.userData, storage);
        return nullptr;
    }
    owner.retain(owner.userData);
    auto* const block = new (storage) NativeBlock{owner, numBytes, alignment};
    return PlaceBackPointer(block, alignment);
}
} // namespace

OperationMemoryDomain::OperationMemoryDomain(BudgetLedger ledger)
    : state(nullptr)
{
    const auto reserved = ledger.TryReserve(sizeof(OperationMemoryState) + numLeaseMetadataBytes);
    if (!reserved.IsSuccess())
    {
        throw std::bad_alloc();
    }
    void* const storage = std::malloc(sizeof(OperationMemoryState));
    if (storage == nullptr)
    {
        throw std::bad_alloc();
    }
    state = new (storage) OperationMemoryState(std::move(ledger), *reserved.GetValue());
}

OperationMemoryDomain::~OperationMemoryDomain()
{
    ReleaseDomain(state);
}

OperationMemoryProvider OperationMemoryDomain::GetProvider() const noexcept
{
    return {state, AllocateDomain, FreeDomain, RetainDomain, ReleaseDomain};
}

OperationScope::OperationScope(const OperationMemoryProvider& memory, const OperationStopProvider& stop) noexcept
    : memory(memory), stop(stop), previous(currentScope)
{
    if (IsValid(memory))
    {
        memory.retain(memory.userData);
        retained = true;
    }
    else
    {
        status = OperationStatus::InvalidArgument;
    }
    currentScope = this;
}

OperationScope::~OperationScope()
{
    currentScope = previous;
    if (retained)
    {
        memory.release(memory.userData);
    }
}

OperationStatus OperationScope::CheckStop() noexcept
{
    if (status == OperationStatus::Ok && stop.check != nullptr)
    {
        try
        {
            const auto observed = stop.check(stop.userData);
            if (observed == OperationStatus::Canceled || observed == OperationStatus::DeadlineExceeded)
            {
                Fail(observed);
            }
            else if (observed != OperationStatus::Ok)
            {
                Fail(OperationStatus::NativeFailure);
            }
        }
        catch (...)
        {
            Fail(OperationStatus::NativeFailure);
        }
    }
    return status;
}

void OperationScope::Fail(const OperationStatus failure) noexcept
{
    if (status == OperationStatus::Ok)
    {
        status = failure;
    }
}

OperationStatus OperationScope::GetStatus() const noexcept
{
    return status;
}

const OperationMemoryProvider& OperationScope::GetMemoryProvider() const noexcept
{
    return memory;
}

OperationScope* OperationScope::GetCurrent() noexcept
{
    return currentScope;
}

OperationStatus OperationScope::ReadNativeErrorNumber(std::int32_t* valueOut) noexcept
{
    const auto observed = CheckStop();
    if (observed != OperationStatus::Ok)
    {
        return observed;
    }
    if (valueOut == nullptr)
    {
        Fail(OperationStatus::InvalidArgument);
        return GetStatus();
    }
    *valueOut = nativeErrorNumber;
    return OperationStatus::Ok;
}

OperationStatus OperationScope::WriteNativeErrorNumber(const std::int32_t value) noexcept
{
    const auto observed = CheckStop();
    if (observed == OperationStatus::Ok)
    {
        nativeErrorNumber = value;
    }
    return observed;
}
} // namespace detail
} // namespace mapweaver

using namespace mapweaver::detail;

void* MapWeaverOperationMalloc(const std::size_t numBytes) noexcept
{
    return MapWeaverOperationAlignedMalloc(numBytes, std::max<std::size_t>(16, alignof(std::max_align_t)));
}

void* MapWeaverOperationAlignedMalloc(const std::size_t numBytes, const std::size_t alignment) noexcept
{
    auto* const scope = OperationScope::GetCurrent();
    return scope == nullptr ? nullptr : AllocateNative(scope->GetMemoryProvider(), numBytes, alignment);
}

void* MapWeaverOperationCalloc(const std::size_t count, const std::size_t numBytes) noexcept
{
    if (count != 0 && numBytes > std::numeric_limits<std::size_t>::max() / count)
    {
        auto* const scope = OperationScope::GetCurrent();
        if (scope != nullptr && scope->CheckStop() == OperationStatus::Ok)
        {
            scope->Fail(OperationStatus::ResourceExhausted);
        }
        return nullptr;
    }
    void* const memory = MapWeaverOperationMalloc(count * numBytes);
    if (memory != nullptr)
    {
        std::memset(memory, 0, MapWeaverOperationAllocationSize(memory));
        auto* const scope = OperationScope::GetCurrent();
        if (scope == nullptr || scope->CheckStop() != OperationStatus::Ok)
        {
            MapWeaverOperationFree(memory);
            return nullptr;
        }
    }
    return memory;
}

void* MapWeaverOperationRealloc(void* memory, const std::size_t numBytes) noexcept
{
    if (memory == nullptr)
    {
        return MapWeaverOperationMalloc(numBytes);
    }
    if (numBytes == 0)
    {
        MapWeaverOperationFree(memory);
        return nullptr;
    }
    const auto* const block = ReadBackPointer<NativeBlock>(memory);
    void* const replacement = AllocateNative(block->owner, numBytes, block->alignment);
    if (replacement != nullptr)
    {
        std::memcpy(replacement, memory, std::min(numBytes, block->numBytes));
        auto* const scope = OperationScope::GetCurrent();
        if (scope == nullptr || scope->CheckStop() != OperationStatus::Ok)
        {
            MapWeaverOperationFree(replacement);
            return nullptr;
        }
        MapWeaverOperationFree(memory);
    }
    return replacement;
}

void MapWeaverOperationFree(void* memory) noexcept
{
    if (memory == nullptr)
    {
        return;
    }
    auto* const block = ReadBackPointer<NativeBlock>(memory);
    const auto owner = block->owner;
    block->~NativeBlock();
    owner.free(owner.userData, block);
    owner.release(owner.userData);
}

std::size_t MapWeaverOperationAllocationSize(const void* memory) noexcept
{
    return memory == nullptr ? 0 : ReadBackPointer<NativeBlock>(memory)->numBytes;
}

OperationStatus MapWeaverOperationCheckStop() noexcept
{
    auto* const scope = OperationScope::GetCurrent();
    return scope == nullptr ? OperationStatus::InvalidArgument : scope->CheckStop();
}

OperationStatus MapWeaverOperationReadErrno(std::int32_t* valueOut) noexcept
{
    auto* const scope = OperationScope::GetCurrent();
    return scope == nullptr ? OperationStatus::InvalidArgument : scope->ReadNativeErrorNumber(valueOut);
}

OperationStatus MapWeaverOperationWriteErrno(const std::int32_t value) noexcept
{
    auto* const scope = OperationScope::GetCurrent();
    return scope == nullptr ? OperationStatus::InvalidArgument : scope->WriteNativeErrorNumber(value);
}

OperationStatus MapWeaverOperationFail(const OperationStatus failure) noexcept
{
    auto* const scope = OperationScope::GetCurrent();
    if (scope == nullptr)
    {
        return OperationStatus::InvalidArgument;
    }
    switch (failure)
    {
    case OperationStatus::Ok:
        break;
    case OperationStatus::InvalidArgument:
    case OperationStatus::ResourceExhausted:
    case OperationStatus::Canceled:
    case OperationStatus::DeadlineExceeded:
    case OperationStatus::NativeFailure:
        scope->Fail(failure);
        break;
    default:
        scope->Fail(OperationStatus::NativeFailure);
        break;
    }
    return scope->GetStatus();
}

void MapWeaverOperationWriteError(OperationStatus status, OperationError* error) noexcept
{
    if (error == nullptr)
    {
        return;
    }
    const char* message = "Operation failed";
    switch (status)
    {
    case OperationStatus::Ok: message = ""; break;
    case OperationStatus::InvalidArgument: message = "Invalid operation input"; break;
    case OperationStatus::ResourceExhausted: message = "Operation resource limit"; break;
    case OperationStatus::Canceled: message = "Operation canceled"; break;
    case OperationStatus::DeadlineExceeded: message = "Operation deadline exceeded"; break;
    case OperationStatus::NativeFailure: break;
    default: status = OperationStatus::NativeFailure; break;
    }
    error->status = status;
    if (error->capacity == 0 || error->message == nullptr)
    {
        return;
    }
    std::size_t index = 0;
    while (index < error->capacity - 1 && message[index] != '\0')
    {
        error->message[index] = message[index];
        index++;
    }
    error->message[index] = '\0';
}
