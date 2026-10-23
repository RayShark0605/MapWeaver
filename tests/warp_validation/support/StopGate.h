#pragma once

#include "../bridge/WarpValidation.h"
#include <array>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace warp_validation
{
/** @brief 测试侧确定性屏障；超时只表示未抵达，绝不等价于静止。 */
class StopGate
{
public:
    explicit StopGate(WarpCheckpoint checkpoint);
    ~StopGate();
    static void Callback(void* userData, WarpCheckpoint checkpoint);
    bool WaitForArrival();
    void Release();
    std::uint64_t GetNumArrivals() const;
    std::uint32_t GetNumObservedThreads() const;
private:
    void Arrive(WarpCheckpoint checkpoint);
    const WarpCheckpoint checkpoint;
    mutable std::mutex mutex;
    std::condition_variable condition;
    bool arrived = false;
    bool released = false;
    std::uint64_t numArrivals = 0;
    std::array<std::thread::id, 4> threads{};
    std::uint32_t numThreads = 0;
};
} // namespace warp_validation
