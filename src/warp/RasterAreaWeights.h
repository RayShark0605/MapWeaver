#pragma once

#include "../runtime/RuntimeState.h"
#include <array>

namespace mapweaver
{
namespace detail
{
/** @brief 同步真实目标像素到实际源像素映射，不插值坐标；不能保存借用状态。 */
struct RasterAreaMapping
{
    void* userData = nullptr;
    Result<std::array<double, 2>> (*transform)(void*, const std::array<double, 2>&) = nullptr;
};

/** @brief 普通自适应数值积分的有限工作及收敛门，不宣称严格全域数学证书。 */
struct RasterAreaLimits
{
    std::uint32_t numMaxRectangles = 65536;
    std::uint32_t numMaxDepth = 20;
    std::uint32_t numMaxWeights = 65536;
    std::uint64_t numMaxCellVisits = 1000000;
    double maxWeightChange = 1e-7; ///< 连续两层权重L1变化的全像素收敛限额，完整目标分母为1。
};

struct RasterAreaWeight
{
    std::uint32_t sourceColumn = 0;
    std::uint32_t sourceRow = 0;
    double weight = 0;
};

/** @brief 一目标像素的目标面积权重；源外部分不重归一，结果只读并保有原工作租约。 */
struct RasterAreaWeights
{
    RasterAreaWeights() = default;
    RasterAreaWeights(const RasterAreaWeights&) = delete;
    RasterAreaWeights& operator=(const RasterAreaWeights&) = delete;
    AllocationLease lease;
    std::uint32_t numRectangles = 0;
    double estimatedWeightChange = 0; ///< 普通数值收敛估计，不是原严格数学证明。
    std::vector<RasterAreaWeight> weights;
};

/**
 * @brief 将实际映射上的数值目标面积权重交给GDAL核读取/累加真实源样本。
 * @details 内部按真实映射顶点细分/裁剪，独立核对收敛变化；不以源面积平均代替目标面积。
 * 原工作取消/绝对期限和所有限额适用，映射未知/未收敛明确失败，不伪造透明或部分权重。
 * 只声明普通数值算法的收敛检查和受测精度，不提供旧严格RegionCertificate。
 */
Result<std::shared_ptr<const RasterAreaWeights>> BuildRasterAreaWeights(const RasterAreaMapping& mapping, std::uint32_t targetColumn, std::uint32_t targetRow,
    std::uint32_t sourceWidth, std::uint32_t sourceHeight, BudgetLedger ledger, const WorkContext& context, const RasterAreaLimits& limits = {});
}
}
