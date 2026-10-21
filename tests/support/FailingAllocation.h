#pragma once

namespace mapweaver_test
{
// 单个测试调用线程的下一次分配故障；不向正式API添加测试模式。
void FailAllocationAfter(int numSuccessfulAllocations) noexcept;
void ResetAllocationFailure() noexcept;
} // namespace mapweaver_test
