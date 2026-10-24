#pragma once

#include "AffineArea.h"
#include "KernelBridge.h"

namespace mapweaver
{
namespace detail
{
/**
 * @brief 私有同步面积消费者状态；调用者在真实核运行前创建并持续保留，独占使用，不重入。
 * @details 只接明确仿射映射及实际源网格；不从若干变换样本拟合仿射，不签发区域证书。
 * 每个像元的权重/累加limb都通过当前原生核分配接缝计量，retire真实释放；
 * 整次调用共享原StopRecord、deadline及总操作配额。没有源图像指针，不能桥外预算RGBA。
 */
class AffineAreaKernel
{
public:
    AffineAreaKernel(const AffinePixelMap& mapping, const SourceGridShape& source, BudgetLedger ledger, const WorkContext& context, double numMaxAbsoluteError = 1e-6, const AffineAreaLimits& limits = {});
    KernelAreaProvider GetProvider() noexcept;
    AffineAreaKernel(const AffineAreaKernel&) = delete;
    AffineAreaKernel& operator=(const AffineAreaKernel&) = delete;
private:
    static KernelStatus Begin(void* argument, std::uint32_t column, std::uint32_t row, std::uint64_t* numWeights) noexcept;
    static KernelStatus Source(void* argument, std::uint64_t index, std::uint32_t* column, std::uint32_t* row) noexcept;
    static KernelStatus Add(void* argument, std::uint64_t index, const float* rgba) noexcept;
    static KernelStatus Finish(void* argument, float* rgba, int* covered) noexcept;
    static void Retire(void* argument) noexcept;
    const AffinePixelMap mapping;
    const SourceGridShape source;
    const double numMaxAbsoluteError;
    const AffineAreaLimits limits;
    ExactArithmeticDomain domain;
    Result<AreaWeights> weights;
    std::array<ExactRational, 4> sums;
    bool covered = false;
};
} // namespace detail
} // namespace mapweaver
