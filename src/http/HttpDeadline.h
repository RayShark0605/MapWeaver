#pragma once

#include <chrono>
#include <cstdint>

namespace mapweaver
{
namespace detail
{
// 原生HTTP只接受整毫秒，转换不能使其期限早于原任务的绝对期限。
inline std::int64_t GetHttpTimeoutMilliseconds(const std::chrono::steady_clock::duration remaining)
{
    if (remaining <= std::chrono::steady_clock::duration::zero())
    {
        return 0;
    }
    const auto rounded = std::chrono::duration_cast<std::chrono::milliseconds>(remaining);
    return rounded.count() + (rounded < remaining ? 1 : 0);
}
} // namespace detail
} // namespace mapweaver
