#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>

namespace mapweaver_test
{
// 只在测试中推进纯时间判据；真实运行时始终使用steady_clock。
class ControlledClock
{
public:
    using TimePoint = std::chrono::steady_clock::time_point;
    TimePoint Now() const noexcept
    {
        return now;
    }
    void Advance(const std::chrono::milliseconds elapsed) noexcept
    {
        now += elapsed;
    }

private:
    TimePoint now{};
};

class Gate
{
public:
    void Open()
    {
        const std::lock_guard<std::mutex> lock(mutex);
        isOpen = true;
        changed.notify_all();
    }
    bool Wait()
    {
        std::unique_lock<std::mutex> lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(5), [this]
                                {
                                    return isOpen;
                                });
    }

private:
    std::mutex mutex;
    std::condition_variable changed;
    bool isOpen = false;
};

// 关闭API是查询式的：短周期有界观察只用于等待结果，不编排竞争次序。
inline bool WaitFor(const std::function<bool()>& predicate)
{
    std::mutex mutex;
    std::condition_variable changed;
    std::unique_lock<std::mutex> lock(mutex);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!predicate())
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        changed.wait_for(lock, std::chrono::milliseconds(1));
    }
    return true;
}

}
