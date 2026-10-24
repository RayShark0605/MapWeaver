#pragma once

#include "ExactArithmetic.h"
#include <mapweaver/Result.h>
#include <array>
#include <cstdint>

namespace mapweaver
{
namespace detail
{
/** @brief 已证明为仿射的目标边界坐标到源像元边界坐标映射；不拟合非线性操作。 */
struct AffinePixelMap
{
    // sourceX=c[0]+c[1]*targetX+c[2]*targetY，sourceY=c[3]+c[4]*targetX+c[5]*targetY。
    std::array<double, 6> coefficients{{0, 1, 0, 0, 0, 1}};
};

/** @brief 有限、正面积的目标边界坐标区域；不把中心坐标当像元边界。 */
struct PixelRegion
{
    double left = 0;
    double top = 0;
    double right = 1;
    double bottom = 1;
};

struct SourceGridShape
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct AffineAreaLimits
{
    AffineAreaLimits()
    {
        // 面积域还拥有候选权重数组；不能误用只适合limb的64KiB默认值拒绝已准入的普通网格。
        // 此上限不代替原账本、8192位、总操作数及候选数限制。
        arithmetic.numMaxAllocationBytes = 1024 * 1024;
    }
    std::uint64_t numMaxSourceCandidates = 4096;
    ExactArithmeticLimits arithmetic;
};

/** @brief 几何贡献权重，不借alpha编码覆盖，也不在此删除无效源样本。 */
struct AreaWeight
{
    std::uint32_t sourceColumn;
    std::uint32_t sourceRow;
    ExactRational fraction;
};

/**
 * @brief 完整目标分母下的精确权重；只移动、不复制，原物理块到实际析构才退原账本。
 * @details 可在任意合法线程只读/最后释放；源有效性/颜色不是其输入，未覆盖份额不重归一。
 * 权重的和可以小于1。空权重是已知自然无覆盖，不是失败或未证。
 */
class AreaWeights
{
public:
    AreaWeights(AreaWeights&& other) noexcept;
    AreaWeights& operator=(AreaWeights&& other) noexcept;
    ~AreaWeights() noexcept;
    AreaWeights(const AreaWeights&) = delete;
    AreaWeights& operator=(const AreaWeights&) = delete;
    const AreaWeight* GetWeights() const noexcept;
    std::uint64_t GetNumWeights() const noexcept;
    /** @return 完整目标区域映到源像元坐标的面积；仿射Jacobian常量使其比值等于目标测度比值。 */
    const ExactRational& GetFullSourceArea() const noexcept;
private:
    AreaWeights() = default;
    void Reset() noexcept;
    friend Result<AreaWeights> BuildAffineAreaWeights(const AffinePixelMap&, const PixelRegion&, const SourceGridShape&, BudgetLedger, const WorkContext&, const AffineAreaLimits&, const ExactAllocatorCallbacks&);
    friend Result<AreaWeights> BuildAffineAreaWeightsInScope(const AffinePixelMap&, const PixelRegion&, const SourceGridShape&, std::uint64_t);
    AreaWeight* weights = nullptr;
    std::uint64_t numWeights = 0;
    ExactRational fullSourceArea = 1;
};

/**
 * @brief 精确半平面裁剪/构造/面积，不epsilon吸附、不近似奇异映射；失败不返回部分权重。
 * @param ledger 权重、工作limb及元数据的原共享账本，字节在各物理块真实释放后退还。
 * @param context 原StopRecord与绝对deadline，不重启期限。
 * @param callbacks 可选的计量故障/原生接缝；非默认接缝必须一直保留到结果/工作块真实释放。
 * @return 退化或精度未证暂以私有调用层的UnsupportedInput返回，后续公开状态任务再明确映射；
 * 预算/位数/候选/操作上限为ResourceExhausted，取消/期限保持原语义。不发起后台任务。
 */
Result<AreaWeights> BuildAffineAreaWeights(const AffinePixelMap& mapping, const PixelRegion& targetPixel, const SourceGridShape& source, BudgetLedger ledger, const WorkContext& context, const AffineAreaLimits& limits = {}, const ExactAllocatorCallbacks& callbacks = {});
/** @brief 同一操作已有计量域时复用其Scope和总操作配额；不新建期限/工作域，结果仍持原块。 */
Result<AreaWeights> BuildAffineAreaWeightsInScope(const AffinePixelMap& mapping, const PixelRegion& targetPixel, const SourceGridShape& source, std::uint64_t numMaxSourceCandidates);
} // namespace detail
} // namespace mapweaver
