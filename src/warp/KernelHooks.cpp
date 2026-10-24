#include "KernelHooks.h"
#include <cpl_conv.h>
#include <cpl_error.h>
#include <cstdarg>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>

namespace
{
using namespace mapweaver::detail;
thread_local KernelInvocation* currentInvocation = nullptr;

// 链表节点在原账本真实块内，不用std::map/list或额外堆分配；锁内不调用外部回调。
struct alignas(16) BlockRecord
{
    BlockRecord* next;
    KernelInvocation* owner;
    void* userData;
    void (*free)(void*, void*);
    bool native;
};
std::mutex registryMutex;
BlockRecord* firstBlock = nullptr;
} // namespace

namespace mapweaver
{
namespace detail
{
KernelInvocation::KernelInvocation(const KernelCallbacks& callbacks, KernelObservation& observation) noexcept
    : callbacks(callbacks), observation(observation), previous(currentInvocation)
{
    currentInvocation = this;
}

KernelInvocation::~KernelInvocation()
{
    currentInvocation = previous;
}

KernelInvocation* KernelInvocation::GetCurrent() noexcept
{
    return currentInvocation;
}

void KernelInvocation::Fail(KernelStatus failure) noexcept
{
    if (status == KernelStatus::Ok)
    {
        status = failure;
    }
}

KernelStatus KernelInvocation::GetStatus() const noexcept
{
    return status;
}

bool KernelInvocation::ShouldStop() noexcept
{
    observation.numStopChecks++;
    if (status != KernelStatus::Ok)
    {
        return true;
    }
    try
    {
        const auto stop = callbacks.checkStop(callbacks.userData);
        if (stop == KernelStopReason::Canceled)
        {
            Fail(KernelStatus::Canceled);
        }
        else if (stop == KernelStopReason::DeadlineExceeded)
        {
            Fail(KernelStatus::DeadlineExceeded);
        }
        else if (stop != KernelStopReason::None)
        {
            Fail(KernelStatus::NativeFailure);
        }
    }
    catch (...)
    {
        Fail(KernelStatus::NativeFailure);
    }
    return status != KernelStatus::Ok;
}

void* KernelInvocation::Allocate(std::size_t numBytes, bool native) noexcept
{
    if (ShouldStop())
    {
        return nullptr;
    }
    void* block = nullptr;
    if (numBytes != 0 && numBytes <= std::numeric_limits<std::size_t>::max() - sizeof(BlockRecord))
    {
        try
        {
            block = callbacks.allocate(callbacks.userData, numBytes + sizeof(BlockRecord), alignof(BlockRecord));
        }
        catch (...)
        {
            Fail(KernelStatus::NativeFailure);
        }
    }
    if (block == nullptr)
    {
        observation.numDeniedAllocations++;
        Fail(KernelStatus::ResourceExhausted);
        return nullptr;
    }
    if (reinterpret_cast<std::uintptr_t>(block) % alignof(BlockRecord) != 0)
    {
        callbacks.free(callbacks.userData, block);
        Fail(KernelStatus::NativeFailure);
        return nullptr;
    }
    auto* const record = new (block) BlockRecord{nullptr, this, callbacks.userData, callbacks.free, native};
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        record->next = firstBlock;
        firstBlock = record;
    }
    observation.numAllocations++;
    if (native)
    {
        observation.numNativeAllocations++;
    }
    return record + 1;
}

void KernelInvocation::RecordFree(bool native) noexcept
{
    observation.numFrees++;
    if (native)
    {
        observation.numNativeFrees++;
    }
}

int KernelInvocation::Transform(KernelTransformDirection direction, int numPoints, double* x, double* y, double* z, int* succeeded) noexcept
{
    if (ShouldStop())
    {
        std::memset(succeeded, 0, sizeof(int) * static_cast<std::size_t>(numPoints));
        return 0;
    }
    observation.numTransformCalls++;
    observation.numTransformedPoints += static_cast<std::uint64_t>(numPoints);
    if (direction == KernelTransformDirection::SourceToTarget)
    {
        observation.numForwardCalls++;
    }
    else
    {
        observation.numInverseCalls++;
    }
    try
    {
        if (callbacks.transform(callbacks.userData, direction, numPoints, x, y, z, succeeded) != 0 && !ShouldStop())
        {
            for (int index = 0; index < numPoints; index++)
            {
                if ((index & 63) == 0 && ShouldStop())
                {
                    std::memset(succeeded, 0, sizeof(int) * static_cast<std::size_t>(numPoints));
                    return 0;
                }
                if (succeeded[index] != 0 && (!std::isfinite(x[index]) || !std::isfinite(y[index]) || !std::isfinite(z[index])))
                {
                    Fail(KernelStatus::TransformFailure);
                    std::memset(succeeded, 0, sizeof(int) * static_cast<std::size_t>(numPoints));
                    return 0;
                }
            }
            return 1;
        }
        Fail(KernelStatus::TransformFailure);
    }
    catch (...)
    {
        Fail(KernelStatus::TransformFailure);
    }
    std::memset(succeeded, 0, sizeof(int) * static_cast<std::size_t>(numPoints));
    return 0;
}

void KernelInvocation::EnterPath(const char* name) noexcept
{
    if (std::strcmp(name, "GWKNearestFloat") == 0)
    {
        observation.numNearestPaths++;
    }
    else if (std::strcmp(name, "GWKRealCase") == 0)
    {
        observation.numBilinearPaths++;
    }
    else
    {
        Fail(KernelStatus::NativeFailure);
    }
}
} // namespace detail
} // namespace mapweaver

extern "C" bool MapWeaverKernelIsActive() noexcept
{
    return currentInvocation != nullptr;
}

extern "C" bool MapWeaverKernelShouldStop() noexcept
{
    return currentInvocation != nullptr && currentInvocation->ShouldStop();
}

extern "C" void* MapWeaverKernelMalloc(std::size_t numBytes) noexcept
{
    return currentInvocation != nullptr ? currentInvocation->Allocate(numBytes, true) : CPLMalloc(numBytes);
}

extern "C" void* MapWeaverKernelCalloc(std::size_t count, std::size_t numBytes) noexcept
{
    if (currentInvocation == nullptr)
    {
        return CPLCalloc(count, numBytes);
    }
    if (count == 0 || numBytes > std::numeric_limits<std::size_t>::max() / count)
    {
        currentInvocation->Fail(KernelStatus::ResourceExhausted);
        return nullptr;
    }
    void* const block = currentInvocation->Allocate(count * numBytes, true);
    if (block != nullptr)
    {
        std::memset(block, 0, count * numBytes);
    }
    return block;
}

extern "C" void MapWeaverKernelFree(void* memory) noexcept
{
    if (memory == nullptr)
    {
        return;
    }
    BlockRecord* record = nullptr;
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        BlockRecord** position = &firstBlock;
        while (*position != nullptr)
        {
            if ((*position) + 1 == memory)
            {
                record = *position;
                *position = record->next;
                break;
            }
            position = &(*position)->next;
        }
    }
    if (record == nullptr)
    {
        CPLFree(memory);
        return;
    }
    const BlockRecord saved = *record;
    record->~BlockRecord();
    saved.free(saved.userData, record);
    if (currentInvocation == saved.owner)
    {
        currentInvocation->RecordFree(saved.native);
    }
}

extern "C" void MapWeaverKernelEnterPath(const char* name) noexcept
{
    if (currentInvocation != nullptr)
    {
        currentInvocation->EnterPath(name);
    }
}

extern "C" void MapWeaverKernelReportError(int errorClass, int errorNumber, const char* format, ...) noexcept
{
    // 不能把未知fatal降级；本候选只能准入已经证明不会触发fatal的选定路径。
    if (currentInvocation != nullptr && errorClass != CE_Fatal)
    {
        if (errorClass >= CE_Failure)
        {
            currentInvocation->Fail(KernelStatus::NativeFailure);
        }
        return;
    }
    va_list arguments;
    va_start(arguments, format);
    CPLErrorV(static_cast<CPLErr>(errorClass), errorNumber, format, arguments);
    va_end(arguments);
}
