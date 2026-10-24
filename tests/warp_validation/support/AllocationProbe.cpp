#include "AllocationProbe.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <list>
#include <mutex>
#include <new>
#include <utility>
#ifdef _WIN32
#include <malloc.h>
#endif

namespace warp_validation
{
using mapweaver::detail::AllocationLease;
using mapweaver::detail::BudgetLedger;
struct AllocationState
{
    explicit AllocationState(BudgetLedger ledger) : ledger(std::move(ledger))
    {
    }
    BudgetLedger ledger;
    AllocationLease reservation;
    std::mutex mutex;
    std::atomic<std::uint64_t> ordinal{0};
    std::atomic<std::uint64_t> failAt{0};
    std::atomic<std::uint64_t> allocations{0};
    std::atomic<std::uint64_t> frees{0};
    std::atomic<std::uint64_t> peakBytes{0};
    std::atomic<std::uint64_t> liveBytes{0};
    std::atomic<bool> denied{false};
};
namespace
{
thread_local std::shared_ptr<AllocationState> current;
struct Record
{
    void* pointer;
    std::shared_ptr<AllocationState> owner;
    AllocationLease lease;
    size_t numBytes;
};
struct Registry
{
    std::mutex mutex;
    std::list<Record> records;
};
Registry& GetRegistry()
{
    // 仅验证程序的进程级原拥有索引；不在未观察到真实free时靠静态析构伪造退额。
    static auto* const registry = new Registry;
    return *registry;
}
void UpdatePeak(AllocationState& state)
{
    const auto used = state.ledger.GetUsedBytes();
    auto peak = state.peakBytes.load();
    while (used > peak && !state.peakBytes.compare_exchange_weak(peak, used))
    {
    }
}
bool Reserve(const std::shared_ptr<AllocationState>& owner, const size_t numBytes, AllocationLease& lease)
{
    const auto ordinal = owner->ordinal.fetch_add(1) + 1;
    if (owner->failAt.load() == ordinal)
    {
        owner->denied.store(true);
        return false;
    }
    const std::lock_guard<std::mutex> lock(owner->mutex);
    if (owner->reservation.GetNumBytes() >= numBytes && owner->reservation.GetNumBytes() > 0)
    {
        auto split = owner->ledger.TrySplit(owner->reservation, numBytes);
        if (split.IsSuccess())
        {
            lease = *split.GetValue();
            return true;
        }
    }
    const auto reserved = owner->ledger.TryReserve(numBytes);
    if (!reserved.IsSuccess())
    {
        owner->denied.store(true);
        return false;
    }
    lease = *reserved.GetValue();
    return true;
}
void RawFree(void* pointer, const bool aligned)
{
#ifdef _WIN32
    if (aligned)
    {
        _aligned_free(pointer);
        return;
    }
#else
    (void)aligned;
#endif
    std::free(pointer);
}
void* Allocate(const size_t numBytes, const size_t alignment, const bool zero)
{
    const auto owner = current;
    AllocationLease lease;
    if (owner && !Reserve(owner, numBytes, lease))
    {
        return nullptr;
    }
    void* pointer = nullptr;
    if (alignment != 0)
    {
#ifdef _WIN32
        pointer = _aligned_malloc(numBytes, alignment);
#else
        if (posix_memalign(&pointer, alignment, numBytes) != 0)
        {
            pointer = nullptr;
        }
#endif
    }
    else
    {
        pointer = std::malloc(numBytes);
    }
    if (pointer != nullptr && zero)
    {
        std::memset(pointer, 0, numBytes);
    }
    if (pointer == nullptr || !owner)
    {
        return pointer;
    }
    try
    {
        auto& registry = GetRegistry();
        const std::lock_guard<std::mutex> lock(registry.mutex);
        registry.records.push_back(Record{pointer, owner, lease, numBytes});
    }
    catch (...)
    {
        RawFree(pointer, alignment != 0);
        throw;
    }
    owner->allocations.fetch_add(1);
    owner->liveBytes.fetch_add(numBytes);
    UpdatePeak(*owner);
    return pointer;
}
void Free(void* pointer, const bool aligned)
{
    if (pointer == nullptr)
    {
        return;
    }
    Record record{};
    {
        auto& registry = GetRegistry();
        const std::lock_guard<std::mutex> lock(registry.mutex);
        const auto found = std::find_if(registry.records.begin(), registry.records.end(), [pointer](const Record& record)
        {
            return record.pointer == pointer;
        });
        if (found != registry.records.end())
        {
            record = std::move(*found);
            registry.records.erase(found);
        }
    }
    RawFree(pointer, aligned);
    if (record.owner)
    {
        record.owner->frees.fetch_add(1);
        record.owner->liveBytes.fetch_sub(record.numBytes);
    }
    // record的租约晚于真正RawFree销毁，不因当前TLS域不同而改账。
}
void* Reallocate(void* pointer, const size_t numBytes)
{
    if (pointer == nullptr)
    {
        return Allocate(numBytes, 0, false);
    }
    if (numBytes == 0)
    {
        Free(pointer, false);
        return nullptr;
    }
    auto& registry = GetRegistry();
    const std::lock_guard<std::mutex> lock(registry.mutex);
    const auto found = std::find_if(registry.records.begin(), registry.records.end(), [pointer](const Record& record)
    {
        return record.pointer == pointer;
    });
    if (found == registry.records.end())
    {
        return std::realloc(pointer, numBytes); // 非验证域原块不猜大小/归属，也不伪造完整计量。
    }
    const auto owner = found->owner;
    AllocationLease lease;
    if (!Reserve(owner, numBytes, lease))
    {
        return nullptr;
    }
    // 原块与新块在realloc返回前同时保守入账；失败不释放原租约。
    UpdatePeak(*owner);
    void* const result = std::realloc(pointer, numBytes);
    if (result == nullptr)
    {
        return nullptr;
    }
    const auto numOldBytes = found->numBytes;
    found->pointer = result;
    found->lease = std::move(lease);
    found->numBytes = numBytes;
    owner->liveBytes.fetch_sub(numOldBytes);
    owner->liveBytes.fetch_add(numBytes);
    owner->allocations.fetch_add(1);
    owner->frees.fetch_add(1);
    UpdatePeak(*owner);
    return result;
}
} // namespace

AllocationProbe::AllocationProbe(BudgetLedger ledger, const std::uint64_t numReservationBytes)
    : state(std::make_shared<AllocationState>(std::move(ledger)))
{
    if (numReservationBytes != 0)
    {
        const auto reservation = state->ledger.TryReserve(numReservationBytes);
        if (!reservation.IsSuccess())
        {
            throw std::bad_alloc();
        }
        state->reservation = *reservation.GetValue();
    }
}
void AllocationProbe::ReleaseReservation()
{
    const std::lock_guard<std::mutex> lock(state->mutex);
    state->reservation = {};
}
void AllocationProbe::SetFailAt(const std::uint64_t ordinal)
{
    state->failAt.store(ordinal);
}
std::uint64_t AllocationProbe::GetNumAllocations() const
{
    return state->allocations.load();
}
std::uint64_t AllocationProbe::GetNumFrees() const
{
    return state->frees.load();
}
std::uint64_t AllocationProbe::GetPeakBytes() const
{
    return state->peakBytes.load();
}
std::uint64_t AllocationProbe::GetLiveBytes() const
{
    return state->liveBytes.load();
}
bool AllocationProbe::WasDenied() const
{
    return state->denied.load();
}
AllocationScope::AllocationScope(AllocationProbe& probe) : previous(std::move(current))
{
    current = probe.state;
}
AllocationScope::~AllocationScope()
{
    current = std::move(previous);
}
} // namespace warp_validation

extern "C" void* MapWeaverWarpMalloc(const size_t numBytes) noexcept
{
    try
    {
        return warp_validation::Allocate(numBytes, 0, false);
    }
    catch (...)
    {
        return nullptr;
    }
}
extern "C" void* MapWeaverWarpCalloc(const size_t count, const size_t size) noexcept
{
    if (count != 0 && size > std::numeric_limits<size_t>::max() / count)
    {
        return nullptr;
    }
    try
    {
        return warp_validation::Allocate(count * size, 0, true);
    }
    catch (...)
    {
        return nullptr;
    }
}
extern "C" void* MapWeaverWarpRealloc(void* pointer, const size_t numBytes) noexcept
{
    try
    {
        return warp_validation::Reallocate(pointer, numBytes);
    }
    catch (...)
    {
        return nullptr;
    }
}
extern "C" void MapWeaverWarpFree(void* pointer) noexcept
{
    warp_validation::Free(pointer, false);
}
extern "C" void* MapWeaverWarpAlignedMalloc(const size_t numBytes, const size_t alignment) noexcept
{
    try
    {
        return warp_validation::Allocate(numBytes, alignment, false);
    }
    catch (...)
    {
        return nullptr;
    }
}
extern "C" void MapWeaverWarpAlignedFree(void* pointer) noexcept
{
    warp_validation::Free(pointer, true);
}
