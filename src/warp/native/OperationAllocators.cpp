#include "warp/OperationBridge.h"
#include <cstddef>
#include <new>

// 仅私有对象的符号重定位目标，不定义或替换宿主operator new/delete。
// throwing new使用C++链接保留异常协议，不让/EHc把它误判成不抛异常的C调用；
// 异常须在私有POD业务入口内封闭，实际装饰名由逐对象映射表绑定。
void* MapWeaverOperationCppNew(const std::size_t numBytes)
{
    void* const memory = MapWeaverOperationMalloc(numBytes);
    if (memory == nullptr)
    {
        throw std::bad_alloc();
    }
    return memory;
}

void* MapWeaverOperationCppNewArray(const std::size_t numBytes)
{
    return MapWeaverOperationCppNew(numBytes);
}

void* MapWeaverOperationCppNewNothrow(const std::size_t numBytes, const std::nothrow_t&) noexcept
{
    return MapWeaverOperationMalloc(numBytes);
}

void* MapWeaverOperationCppNewArrayNothrow(const std::size_t numBytes, const std::nothrow_t&) noexcept
{
    return MapWeaverOperationMalloc(numBytes);
}

void MapWeaverOperationCppDelete(void* memory) noexcept
{
    MapWeaverOperationFree(memory);
}

void MapWeaverOperationCppDeleteArray(void* memory) noexcept
{
    MapWeaverOperationFree(memory);
}

void MapWeaverOperationCppDeleteSized(void* memory, std::size_t) noexcept
{
    MapWeaverOperationFree(memory);
}

void MapWeaverOperationCppDeleteArraySized(void* memory, std::size_t) noexcept
{
    MapWeaverOperationFree(memory);
}

void MapWeaverOperationCppDeleteNothrow(void* memory, const std::nothrow_t&) noexcept
{
    MapWeaverOperationFree(memory);
}

void MapWeaverOperationCppDeleteArrayNothrow(void* memory, const std::nothrow_t&) noexcept
{
    MapWeaverOperationFree(memory);
}

void* MapWeaverOperationCppNewAligned(const std::size_t numBytes, const std::align_val_t alignment)
{
    void* const memory = MapWeaverOperationAlignedMalloc(numBytes, static_cast<std::size_t>(alignment));
    if (memory == nullptr)
    {
        throw std::bad_alloc();
    }
    return memory;
}

void* MapWeaverOperationCppNewArrayAligned(const std::size_t numBytes, const std::align_val_t alignment)
{
    return MapWeaverOperationCppNewAligned(numBytes, alignment);
}

void* MapWeaverOperationCppNewAlignedNothrow(const std::size_t numBytes, const std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return MapWeaverOperationAlignedMalloc(numBytes, static_cast<std::size_t>(alignment));
}

void* MapWeaverOperationCppNewArrayAlignedNothrow(const std::size_t numBytes, const std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return MapWeaverOperationAlignedMalloc(numBytes, static_cast<std::size_t>(alignment));
}

void MapWeaverOperationCppDeleteAligned(void* memory, std::align_val_t) noexcept
{
    MapWeaverOperationFree(memory);
}

void MapWeaverOperationCppDeleteArrayAligned(void* memory, std::align_val_t) noexcept
{
    MapWeaverOperationFree(memory);
}

void MapWeaverOperationCppDeleteSizedAligned(void* memory, std::size_t, std::align_val_t) noexcept
{
    MapWeaverOperationFree(memory);
}

void MapWeaverOperationCppDeleteArraySizedAligned(void* memory, std::size_t, std::align_val_t) noexcept
{
    MapWeaverOperationFree(memory);
}

void MapWeaverOperationCppDeleteAlignedNothrow(void* memory, std::align_val_t, const std::nothrow_t&) noexcept
{
    MapWeaverOperationFree(memory);
}

void MapWeaverOperationCppDeleteArrayAlignedNothrow(void* memory, std::align_val_t, const std::nothrow_t&) noexcept
{
    MapWeaverOperationFree(memory);
}

// __imp_调用点需要函数地址槽而非代码地址，和直接call分开映射。
extern "C"
{
extern void* (*const MapWeaverOperationMallocImport)(std::size_t) noexcept = MapWeaverOperationMalloc;
extern void* (*const MapWeaverOperationCallocImport)(std::size_t, std::size_t) noexcept = MapWeaverOperationCalloc;
extern void* (*const MapWeaverOperationReallocImport)(void*, std::size_t) noexcept = MapWeaverOperationRealloc;
extern void (*const MapWeaverOperationFreeImport)(void*) noexcept = MapWeaverOperationFree;
}
