#pragma once

#include <cstdint>

namespace mapweaver_test
{
// 测试可控OS解析边界；真实生产库没有延迟开关，仍执行其正式resolver线程和收尾路径。
class DnsBarrier
{
public:
    DnsBarrier();
    ~DnsBarrier();
    bool HasEntered() const noexcept;
    void Release();
    std::uint64_t GetMaximumStackBytes() const noexcept;
};
} // namespace mapweaver_test
