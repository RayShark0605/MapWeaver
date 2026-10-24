#pragma once

#include "KernelBridge.h"
#include <cstddef>

namespace mapweaver
{
namespace detail
{
/** @brief 当前线程同步调用域，不拥有回调；无线程池、进程全局allocator或隐式初始化。 */
class KernelInvocation
{
public:
    KernelInvocation(const KernelCallbacks& callbacks, KernelObservation& observation) noexcept;
    ~KernelInvocation();
    KernelInvocation(const KernelInvocation&) = delete;
    KernelInvocation& operator=(const KernelInvocation&) = delete;
    bool ShouldStop() noexcept;
    void Fail(KernelStatus failure) noexcept;
    KernelStatus GetStatus() const noexcept;
    void* Allocate(std::size_t numBytes, bool native) noexcept;
    int Transform(KernelTransformDirection direction, int numPoints, double* x, double* y, double* z, int* succeeded) noexcept;
    void EnterPath(const char* name) noexcept;
    void RecordFree(bool native) noexcept;
    static KernelInvocation* GetCurrent() noexcept;
private:
    const KernelCallbacks& callbacks;
    KernelObservation& observation;
    KernelStatus status = KernelStatus::Ok;
    KernelInvocation* previous = nullptr;
};
} // namespace detail
} // namespace mapweaver

// 仅固定派生核调用的C链接符号；非活动调用退回原CPL实现，不改变同进程Core状态。
extern "C"
{
bool MapWeaverKernelIsActive() noexcept;
bool MapWeaverKernelShouldStop() noexcept;
void* MapWeaverKernelMalloc(std::size_t numBytes) noexcept;
void* MapWeaverKernelCalloc(std::size_t count, std::size_t numBytes) noexcept;
void MapWeaverKernelFree(void* memory) noexcept;
void MapWeaverKernelEnterPath(const char* name) noexcept;
void MapWeaverKernelReportError(int errorClass, int errorNumber, const char* format, ...) noexcept;
}
