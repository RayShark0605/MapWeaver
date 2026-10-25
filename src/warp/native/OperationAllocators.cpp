#include "warp/OperationBridge.h"
#include <cstddef>
#include <cstring>
#include <new>
#include <stdexcept>

// 只适配已具名的MSVC x64异常数据接缝，不定义std类型或替换宿主CRT。
// 类型、布局与当前实际头保持一致；异常/RTTI展开ABI仍由原运行库负责。
static_assert(sizeof(void*) == 8 && sizeof(__std_exception_data) == 16, "Unqualified native exception data layout");
static_assert(offsetof(__std_exception_data, _What) == 0 && offsetof(__std_exception_data, _DoFree) == 8, "Unqualified native exception data fields");

extern "C" void MapWeaverOperationExceptionCopy(const __std_exception_data* source, __std_exception_data* destination) noexcept
{
    if (source == destination)
    {
        return;
    }
    // 原ABI的目标是已初始化的空数据；赋值由原exception先调用destroy。
    destination->_What = nullptr;
    destination->_DoFree = false;
    if (!source->_DoFree || source->_What == nullptr)
    {
        destination->_What = source->_What;
        return;
    }
    constexpr std::size_t numChunkBytes = 256;
    std::size_t numBytes = 0;
    do
    {
        if (numBytes % numChunkBytes == 0 && MapWeaverOperationCheckStop() != mapweaver::detail::OperationStatus::Ok)
        {
            return;
        }
        numBytes++;
    } while (source->_What[numBytes - 1] != '\0');
    auto* const text = static_cast<char*>(MapWeaverOperationMalloc(numBytes));
    if (text == nullptr)
    {
        // 原构造/copy为noexcept，不能在这里抛第二个异常；外层必须读取Scope首失败。
        return;
    }
    std::size_t numCopiedBytes = 0;
    while (numCopiedBytes < numBytes)
    {
        if (MapWeaverOperationCheckStop() != mapweaver::detail::OperationStatus::Ok)
        {
            MapWeaverOperationFree(text);
            return;
        }
        const auto numRemainingBytes = numBytes - numCopiedBytes;
        const auto numCopyBytes = numRemainingBytes < numChunkBytes ? numRemainingBytes : numChunkBytes;
        std::memcpy(text + numCopiedBytes, source->_What + numCopiedBytes, numCopyBytes);
        numCopiedBytes += numCopyBytes;
    }
    if (MapWeaverOperationCheckStop() != mapweaver::detail::OperationStatus::Ok)
    {
        MapWeaverOperationFree(text);
        return;
    }
    destination->_What = text;
    destination->_DoFree = true;
}

extern "C" void MapWeaverOperationExceptionDestroy(__std_exception_data* data) noexcept
{
    if (data->_DoFree)
    {
        MapWeaverOperationFree(const_cast<char*>(data->_What));
    }
    data->_What = nullptr;
    data->_DoFree = false;
}

[[noreturn]] void MapWeaverOperationLengthError(const char* message)
{
    throw std::length_error(message);
}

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
