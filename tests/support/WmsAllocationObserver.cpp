#include "WmsAllocationObserver.h"
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <new>

namespace
{
std::atomic<std::uint64_t> generation{1};
std::atomic<bool> observing{false};
std::atomic<std::uint64_t> currentBytes{0};
std::atomic<std::uint64_t> peakBytes{0};
struct alignas(std::max_align_t) AllocationHeader
{
    std::uint64_t generation;
    std::size_t numBytes;
};
void* Allocate(const std::size_t numBytes)
{
    if (numBytes > std::numeric_limits<std::size_t>::max() - sizeof(AllocationHeader))
    {
        throw std::bad_alloc();
    }
    auto* const header = static_cast<AllocationHeader*>(std::malloc(sizeof(AllocationHeader) + numBytes));
    if (!header)
    {
        throw std::bad_alloc();
    }
    const auto epoch = observing.load() ? generation.load() : 0;
    new (header) AllocationHeader{epoch, numBytes};
    if (epoch != 0)
    {
        const auto total = currentBytes.fetch_add(numBytes) + numBytes;
        auto peak = peakBytes.load();
        while (peak < total && !peakBytes.compare_exchange_weak(peak, total))
        {
        }
    }
    return header + 1;
}
void Free(void* memory) noexcept
{
    if (!memory)
    {
        return;
    }
    auto* const header = static_cast<AllocationHeader*>(memory) - 1;
    if (header->generation == generation.load())
    {
        currentBytes.fetch_sub(header->numBytes);
    }
    std::free(header);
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
    Free(memory);
}
void operator delete[](void* memory) noexcept
{
    Free(memory);
}
void operator delete(void* memory, std::size_t) noexcept
{
    Free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept
{
    Free(memory);
}
namespace mapweaver_test
{
void BeginWmsAllocationObservation() noexcept
{
    generation.fetch_add(1);
    currentBytes.store(0);
    peakBytes.store(0);
    observing.store(true);
}
std::uint64_t EndWmsAllocationObservation() noexcept
{
    observing.store(false);
    return peakBytes.load();
}
} // namespace mapweaver_test
