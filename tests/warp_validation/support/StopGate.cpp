#include "StopGate.h"
#include <algorithm>
#include <chrono>

namespace warp_validation
{
StopGate::StopGate(const WarpCheckpoint checkpoint) : checkpoint(checkpoint)
{
}
StopGate::~StopGate()
{
    Release();
}
void StopGate::Callback(void* userData, const WarpCheckpoint checkpoint)
{
    static_cast<StopGate*>(userData)->Arrive(checkpoint);
}
void StopGate::Arrive(const WarpCheckpoint currentCheckpoint)
{
    std::unique_lock<std::mutex> lock(mutex);
    const auto thread = std::this_thread::get_id();
    const auto end = threads.begin() + std::min<size_t>(numThreads, threads.size());
    if (std::find(threads.begin(), end, thread) == end && numThreads < threads.size())
    {
        threads[numThreads] = thread;
        numThreads++;
    }
    numArrivals++;
    if (currentCheckpoint != checkpoint)
    {
        return;
    }
    arrived = true;
    condition.notify_all();
    condition.wait(lock, [this]
    {
        return released;
    });
}
bool StopGate::WaitForArrival()
{
    std::unique_lock<std::mutex> lock(mutex);
    return condition.wait_for(lock, std::chrono::seconds(3), [this]
    {
        return arrived;
    });
}
void StopGate::Release()
{
    const std::lock_guard<std::mutex> lock(mutex);
    released = true;
    condition.notify_all();
}
std::uint64_t StopGate::GetNumArrivals() const
{
    const std::lock_guard<std::mutex> lock(mutex);
    return numArrivals;
}
std::uint32_t StopGate::GetNumObservedThreads() const
{
    const std::lock_guard<std::mutex> lock(mutex);
    return numThreads;
}
} // namespace warp_validation
