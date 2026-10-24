#pragma once

#include <cstddef>

namespace mapweaver_kernel_test
{
struct CppAllocationObservation
{
    std::size_t numAllocations = 0;
    std::size_t numBytes = 0;
};
// 仅当前测试线程的具名窗口；不计为完整原生分配覆盖，不进入产品或SDK。
void BeginCppAllocationObservation() noexcept;
CppAllocationObservation EndCppAllocationObservation() noexcept;
// 仅排除已经先计量的测试provider自身控制块；不包围GDAL或桥代码。
bool PauseCppAllocationObservation() noexcept;
void RestoreCppAllocationObservation(bool wasObserving) noexcept;
} // namespace mapweaver_kernel_test
