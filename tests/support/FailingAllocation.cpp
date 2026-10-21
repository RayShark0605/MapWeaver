#include "FailingAllocation.h"

#include <cstdlib>
#include <new>

namespace
{
thread_local int allocationCountdown = -1;

void* Allocate(const std::size_t numBytes)
{
    if (allocationCountdown == 0)
    {
        allocationCountdown = -1;
        throw std::bad_alloc();
    }
    if (allocationCountdown > 0)
    {
        allocationCountdown--;
    }
    if (auto* memory = std::malloc(numBytes == 0 ? 1 : numBytes))
    {
        return memory;
    }
    throw std::bad_alloc();
}
} // namespace

void* operator new(const std::size_t numBytes)
{
    return Allocate(numBytes);
}
void* operator new[](const std::size_t numBytes)
{
    return Allocate(numBytes);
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

namespace mapweaver_test
{
void FailAllocationAfter(const int numSuccessfulAllocations) noexcept
{
    allocationCountdown = numSuccessfulAllocations;
}
void ResetAllocationFailure() noexcept
{
    allocationCountdown = -1;
}
} // namespace mapweaver_test
