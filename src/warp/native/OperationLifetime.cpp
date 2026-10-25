#include "OperationLifetime.h"
#include <atomic>
#include <limits>
#include <new>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <time.h>
#endif

namespace mapweaver
{
namespace detail
{
namespace
{
enum class EpochPhase
{
    Empty,
    Initializing,
    Ready,
    Retiring
};

enum class SlotPhase
{
    Empty,
    Constructing,
    Ready
};

constexpr std::size_t noEntry = std::numeric_limits<std::size_t>::max();

struct EpochSlot
{
    void* storage;
    std::size_t previousCompleted;
    SlotPhase phase;
};

struct OperationEpoch
{
    OperationEpochDirectory directory;
    EpochSlot* slots;
    std::size_t lastCompleted;
    std::uint64_t numReferences;
    bool published;
};

// 控制器仅含可常量初始化的门、状态和裸指针；没有启动堆、退出析构或拥有型TLS。
std::atomic_flag controlGate = ATOMIC_FLAG_INIT;
EpochPhase currentPhase = EpochPhase::Empty;
OperationEpoch* currentEpoch = nullptr;
thread_local OperationEpoch* initializingEpoch = nullptr;
thread_local OperationEpoch* retiringEpoch = nullptr;

void WaitOneMillisecond() noexcept
{
#if defined(_WIN32)
    Sleep(1);
#else
    const timespec interval{0, 1000000};
    nanosleep(&interval, nullptr);
#endif
}

void LockForCleanup() noexcept
{
    while (controlGate.test_and_set(std::memory_order_acquire))
    {
        WaitOneMillisecond();
    }
}

void Unlock() noexcept
{
    controlGate.clear(std::memory_order_release);
}

bool AddAligned(const std::size_t value, const std::size_t alignment, const std::size_t numBytes, std::size_t& result) noexcept
{
    constexpr auto maximum = std::numeric_limits<std::size_t>::max();
    if (alignment == 0 || (alignment & (alignment - 1)) != 0 || value > maximum - (alignment - 1))
    {
        return false;
    }
    const auto aligned = (value + alignment - 1) & ~(alignment - 1);
    if (numBytes > maximum - aligned)
    {
        return false;
    }
    result = aligned + numBytes;
    return true;
}

OperationStatus DescribeStorage(const OperationEpochDirectory& directory, std::size_t& slotOffset, std::size_t& numBytes, std::size_t& alignment) noexcept
{
    if (directory.entries == nullptr || directory.numEntries == 0 || directory.numEntries > std::numeric_limits<std::size_t>::max() / sizeof(EpochSlot))
    {
        return MapWeaverOperationFail(OperationStatus::InvalidArgument);
    }
    std::size_t afterSlots = 0;
    if (!AddAligned(sizeof(OperationEpoch), alignof(EpochSlot), directory.numEntries * sizeof(EpochSlot), afterSlots))
    {
        return MapWeaverOperationFail(OperationStatus::ResourceExhausted);
    }
    slotOffset = afterSlots - directory.numEntries * sizeof(EpochSlot);
    numBytes = afterSlots;
    alignment = alignof(OperationEpoch) > alignof(EpochSlot) ? alignof(OperationEpoch) : alignof(EpochSlot);
    for (std::size_t index = 0; index < directory.numEntries; index++)
    {
        if (MapWeaverOperationCheckStop() != OperationStatus::Ok)
        {
            return MapWeaverOperationCheckStop();
        }
        const auto& entry = directory.entries[index];
        if (entry.numBytes == 0 || entry.construct == nullptr || entry.destroy == nullptr || entry.alignment == 0 || (entry.alignment & (entry.alignment - 1)) != 0)
        {
            return MapWeaverOperationFail(OperationStatus::InvalidArgument);
        }
        if (!AddAligned(numBytes, entry.alignment, entry.numBytes, numBytes))
        {
            return MapWeaverOperationFail(OperationStatus::ResourceExhausted);
        }
        if (entry.alignment > alignment)
        {
            alignment = entry.alignment;
        }
    }
    return OperationStatus::Ok;
}

void DestroyEpoch(OperationEpoch* epoch) noexcept
{
    auto* const previous = retiringEpoch;
    retiringEpoch = epoch;
    while (epoch->lastCompleted != noEntry)
    {
        const auto index = epoch->lastCompleted;
        auto& slot = epoch->slots[index];
        epoch->lastCompleted = slot.previousCompleted;
        const auto& entry = epoch->directory.entries[index];
        entry.destroy(slot.storage, entry.userData);
        slot.phase = SlotPhase::Empty;
    }
    retiringEpoch = previous;
    epoch->~OperationEpoch();
    MapWeaverOperationFree(epoch);
}

OperationStatus CreateEpoch(const OperationEpochDirectory& directory, OperationEpoch*& epoch) noexcept
{
    std::size_t slotOffset = 0;
    std::size_t numBytes = 0;
    std::size_t alignment = 0;
    const auto described = DescribeStorage(directory, slotOffset, numBytes, alignment);
    if (described != OperationStatus::Ok)
    {
        return described;
    }
    void* const storage = MapWeaverOperationAlignedMalloc(numBytes, alignment);
    if (storage == nullptr)
    {
        return MapWeaverOperationCheckStop();
    }
    auto* const bytes = static_cast<unsigned char*>(storage);
    auto* const slots = reinterpret_cast<EpochSlot*>(bytes + slotOffset);
    epoch = new (storage) OperationEpoch{directory, slots, noEntry, 1, false};
    std::size_t offset = slotOffset + directory.numEntries * sizeof(EpochSlot);
    for (std::size_t index = 0; index < directory.numEntries; index++)
    {
        const auto& entry = directory.entries[index];
        std::size_t end = 0;
        // 已检查的不可变目录产生同一布局；物化时不引入第二种尺寸规则。
        AddAligned(offset, entry.alignment, entry.numBytes, end);
        new (slots + index) EpochSlot{bytes + end - entry.numBytes, noEntry, SlotPhase::Empty};
        offset = end;
    }
    auto* const previous = initializingEpoch;
    initializingEpoch = epoch;
    auto status = OperationStatus::Ok;
    for (std::size_t index = 0; index < directory.numEntries; index++)
    {
        void* object = nullptr;
        status = GetOperationEpochObject(epoch, index, &object);
        if (status != OperationStatus::Ok)
        {
            break;
        }
    }
    initializingEpoch = previous;
    if (status != OperationStatus::Ok)
    {
        DestroyEpoch(epoch);
        epoch = nullptr;
    }
    return status;
}

void PublishEmpty() noexcept
{
    LockForCleanup();
    currentEpoch = nullptr;
    currentPhase = EpochPhase::Empty;
    Unlock();
}
} // namespace

OperationStatus AcquireOperationEpoch(const OperationEpochDirectory& directory, void** epochOut) noexcept
{
    if (epochOut == nullptr)
    {
        return MapWeaverOperationFail(OperationStatus::InvalidArgument);
    }
    *epochOut = nullptr;
    if (initializingEpoch != nullptr || retiringEpoch != nullptr)
    {
        return MapWeaverOperationFail(OperationStatus::NativeFailure);
    }
    for (;;)
    {
        const auto status = MapWeaverOperationCheckStop();
        if (status != OperationStatus::Ok)
        {
            return status;
        }
        if (controlGate.test_and_set(std::memory_order_acquire))
        {
            WaitOneMillisecond();
            continue;
        }
        if (currentPhase == EpochPhase::Ready)
        {
            auto* const epoch = currentEpoch;
            if (epoch->directory.entries != directory.entries || epoch->directory.numEntries != directory.numEntries)
            {
                Unlock();
                return MapWeaverOperationFail(OperationStatus::InvalidArgument);
            }
            if (epoch->numReferences == std::numeric_limits<std::uint64_t>::max())
            {
                Unlock();
                return MapWeaverOperationFail(OperationStatus::ResourceExhausted);
            }
            epoch->numReferences++;
            Unlock();
            const auto finalStatus = MapWeaverOperationCheckStop();
            if (finalStatus != OperationStatus::Ok)
            {
                ReleaseOperationEpoch(epoch);
                return finalStatus;
            }
            *epochOut = epoch;
            return OperationStatus::Ok;
        }
        if (currentPhase != EpochPhase::Empty)
        {
            Unlock();
            WaitOneMillisecond();
            continue;
        }
        currentPhase = EpochPhase::Initializing;
        Unlock();
        OperationEpoch* epoch = nullptr;
        const auto created = CreateEpoch(directory, epoch);
        const auto finalStatus = MapWeaverOperationCheckStop();
        if (created != OperationStatus::Ok || finalStatus != OperationStatus::Ok)
        {
            if (epoch != nullptr)
            {
                DestroyEpoch(epoch);
            }
            PublishEmpty();
            return created != OperationStatus::Ok ? created : finalStatus;
        }
        LockForCleanup();
        epoch->published = true;
        currentEpoch = epoch;
        currentPhase = EpochPhase::Ready;
        Unlock();
        *epochOut = epoch;
        return OperationStatus::Ok;
    }
}

OperationStatus GetOperationEpochObject(void* opaqueEpoch, const std::size_t index, void** objectOut) noexcept
{
    if (objectOut == nullptr)
    {
        return MapWeaverOperationFail(OperationStatus::InvalidArgument);
    }
    *objectOut = nullptr;
    auto* const epoch = static_cast<OperationEpoch*>(opaqueEpoch);
    if (epoch == nullptr || index >= epoch->directory.numEntries)
    {
        return MapWeaverOperationFail(OperationStatus::InvalidArgument);
    }
    if (retiringEpoch != epoch)
    {
        const auto status = MapWeaverOperationCheckStop();
        if (status != OperationStatus::Ok)
        {
            return status;
        }
    }
    auto& slot = epoch->slots[index];
    if (slot.phase != SlotPhase::Ready)
    {
        if (initializingEpoch != epoch || slot.phase == SlotPhase::Constructing)
        {
            return MapWeaverOperationFail(OperationStatus::NativeFailure);
        }
        slot.phase = SlotPhase::Constructing;
        bool constructed = false;
        const auto& entry = epoch->directory.entries[index];
        const auto constructedStatus = entry.construct(epoch, slot.storage, entry.userData, &constructed);
        if (constructed)
        {
            slot.phase = SlotPhase::Ready;
            slot.previousCompleted = epoch->lastCompleted;
            epoch->lastCompleted = index;
        }
        else
        {
            slot.phase = SlotPhase::Empty;
        }
        if (constructedStatus != OperationStatus::Ok || !constructed)
        {
            return MapWeaverOperationFail(constructedStatus == OperationStatus::Ok ? OperationStatus::NativeFailure : constructedStatus);
        }
        const auto finalStatus = MapWeaverOperationCheckStop();
        if (finalStatus != OperationStatus::Ok)
        {
            return finalStatus;
        }
    }
    *objectOut = slot.storage;
    return OperationStatus::Ok;
}

OperationStatus BorrowOperationEpochObject(void* opaqueEpoch, const std::size_t index, const void** objectOut) noexcept
{
    if (objectOut == nullptr)
    {
        return MapWeaverOperationFail(OperationStatus::InvalidArgument);
    }
    *objectOut = nullptr;
    const auto* const epoch = static_cast<const OperationEpoch*>(opaqueEpoch);
    if (epoch == nullptr || index >= epoch->directory.numEntries)
    {
        return MapWeaverOperationFail(OperationStatus::InvalidArgument);
    }
    const bool cleanup = retiringEpoch == epoch;
    if ((!epoch->published && !cleanup) || epoch->slots[index].phase != SlotPhase::Ready)
    {
        return MapWeaverOperationFail(OperationStatus::NativeFailure);
    }
    if (!cleanup)
    {
        const auto status = MapWeaverOperationCheckStop();
        if (status != OperationStatus::Ok)
        {
            return status;
        }
    }
    *objectOut = epoch->slots[index].storage;
    return OperationStatus::Ok;
}

void ReleaseOperationEpoch(void* opaqueEpoch) noexcept
{
    if (opaqueEpoch == nullptr)
    {
        return;
    }
    auto* const epoch = static_cast<OperationEpoch*>(opaqueEpoch);
    LockForCleanup();
    epoch->numReferences--;
    if (epoch->numReferences != 0)
    {
        Unlock();
        return;
    }
    epoch->published = false;
    currentPhase = EpochPhase::Retiring;
    Unlock();
    DestroyEpoch(epoch);
    PublishEmpty();
}
} // namespace detail
} // namespace mapweaver
