#pragma once

#include "warp/OperationBridge.h"
#include <cstddef>
#include <algorithm>
#include <limits>
#include <new>

namespace mapweaver_operation_test
{
// 测试拥有者在所有块/Scope退出后才销毁；不进入正式分配器或SDK。
struct MemoryProviderProbe
{
    mapweaver::detail::OperationMemoryProvider original;
    std::size_t numAllocations = 0;
    std::size_t failAt = 0;
    bool offsetResult = false;

    static void* Allocate(void* userData, const std::size_t numBytes, const std::size_t alignment) noexcept
    {
        auto* const probe = static_cast<MemoryProviderProbe*>(userData);
        probe->numAllocations++;
        if (probe->numAllocations == probe->failAt)
        {
            return nullptr;
        }
        if (!probe->offsetResult)
        {
            return probe->original.allocate(probe->original.userData, numBytes, alignment);
        }
        const auto offset = std::max(alignment, sizeof(void*));
        if (numBytes > std::numeric_limits<std::size_t>::max() - offset)
        {
            return nullptr;
        }
        void* const base = probe->original.allocate(probe->original.userData, numBytes + offset, std::max<std::size_t>(alignment, 16));
        if (base == nullptr)
        {
            return nullptr;
        }
        auto* const result = static_cast<unsigned char*>(base) + offset;
        using Pointer = void*;
        new (result - sizeof(Pointer)) Pointer(base);
        return result;
    }
    static void Free(void* userData, void* memory) noexcept
    {
        const auto* const probe = static_cast<const MemoryProviderProbe*>(userData);
        void* const base = probe->offsetResult && memory != nullptr ? *(static_cast<void**>(memory) - 1) : memory;
        probe->original.free(probe->original.userData, base);
    }
    static void Retain(void* userData) noexcept
    {
        const auto* const probe = static_cast<const MemoryProviderProbe*>(userData);
        probe->original.retain(probe->original.userData);
    }
    static void Release(void* userData) noexcept
    {
        const auto* const probe = static_cast<const MemoryProviderProbe*>(userData);
        probe->original.release(probe->original.userData);
    }
    mapweaver::detail::OperationMemoryProvider GetProvider() noexcept
    {
        return {this, Allocate, Free, Retain, Release};
    }
};
}
