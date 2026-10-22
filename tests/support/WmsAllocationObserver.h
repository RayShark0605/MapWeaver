#pragma once

#include <cstdint>

namespace mapweaver_test
{
// 仅链接进WMS测试进程；观察开启后的C++堆峰值，不计调用者预先准备的输入。
void BeginWmsAllocationObservation() noexcept;
std::uint64_t EndWmsAllocationObservation() noexcept;
} // namespace mapweaver_test
