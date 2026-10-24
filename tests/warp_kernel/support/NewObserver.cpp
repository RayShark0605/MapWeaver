#include "NewObserver.h"
#include <cstdlib>
#include <new>
#ifdef _WIN32
#include <malloc.h>
#endif

namespace
{
thread_local bool observing = false;
thread_local mapweaver_kernel_test::CppAllocationObservation observation;

void* Allocate(const std::size_t numBytes, const std::size_t alignment)
{
    if (observing)
    {
        observation.numAllocations++;
        observation.numBytes += numBytes;
    }
    void* memory = nullptr;
    if (alignment == 0)
    {
        memory = std::malloc(numBytes == 0 ? 1 : numBytes);
    }
    else
    {
#ifdef _WIN32
        memory = _aligned_malloc(numBytes == 0 ? 1 : numBytes, alignment);
#else
        if (posix_memalign(&memory, alignment, numBytes == 0 ? 1 : numBytes) != 0)
        {
            memory = nullptr;
        }
#endif
    }
    if (memory == nullptr)
    {
        throw std::bad_alloc();
    }
    return memory;
}
void FreeAligned(void* memory) noexcept
{
#ifdef _WIN32
    _aligned_free(memory);
#else
    std::free(memory);
#endif
}
} // namespace

void* operator new(const std::size_t numBytes)
{
    return Allocate(numBytes, 0);
}
void* operator new[](const std::size_t numBytes)
{
    return Allocate(numBytes, 0);
}
void operator delete(void* memory) noexcept
{
    std::free(memory);
}
void operator delete[](void* memory) noexcept
{
    std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept
{
    std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept
{
    std::free(memory);
}
void* operator new(const std::size_t numBytes, const std::align_val_t alignment)
{
    return Allocate(numBytes, static_cast<std::size_t>(alignment));
}
void* operator new[](const std::size_t numBytes, const std::align_val_t alignment)
{
    return Allocate(numBytes, static_cast<std::size_t>(alignment));
}
void operator delete(void* memory, std::align_val_t) noexcept
{
    FreeAligned(memory);
}
void operator delete[](void* memory, std::align_val_t) noexcept
{
    FreeAligned(memory);
}
void operator delete(void* memory, std::size_t, std::align_val_t) noexcept
{
    FreeAligned(memory);
}
void operator delete[](void* memory, std::size_t, std::align_val_t) noexcept
{
    FreeAligned(memory);
}

namespace mapweaver_kernel_test
{
void BeginCppAllocationObservation() noexcept
{
    observation = CppAllocationObservation();
    observing = true;
}
CppAllocationObservation EndCppAllocationObservation() noexcept
{
    observing = false;
    return observation;
}
bool PauseCppAllocationObservation() noexcept
{
    const bool wasObserving = observing;
    observing = false;
    return wasObserving;
}
void RestoreCppAllocationObservation(bool wasObserving) noexcept
{
    observing = wasObserving;
}
} // namespace mapweaver_kernel_test
