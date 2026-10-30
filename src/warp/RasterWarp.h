#pragma once

#include "../crs/ProjectionOperation.h"
#include "../crs/DirectGridPlan.h"
#include "../image/LinearImage.h"
#include "KernelBridge.h"
#include <mapweaver/SamplingPolicy.h>

namespace mapweaver
{
namespace detail
{
/**
 * @brief 实际源请求网格与同一PROJ操作，供一次影像任务串行使用。
 * @details 不保存工作或期限；request按源默认显示轴/原单位，target按显式目标显示映射。
 * 建议网格经过实际中心/邻域复核，不宣称严格数学区域证书或三方逐块资源准入。
 */
struct RasterWarpPlan
{
    AllocationLease lease;
    std::shared_ptr<ProjectionOperation> operation;
    ViewSpec target;
    DisplayAxisMapping sourceMapping;
    DirectGridPlan request;
};

/** @brief 本次实际执行的像素算法数量；只在完整成功后写出，不由策略名称猜测。 */
struct RasterWarpSummary
{
    std::uint64_t numNearestPixels = 0;
    std::uint64_t numBilinearPixels = 0;
    std::uint64_t numAreaPixels = 0;
    std::uint64_t numAreaRectangles = 0;
    std::uint64_t numCoveredPixels = 0;
    std::uint64_t numFullCoveragePixels = 0;
};

/** @brief 按实际目标网格规划源请求；超限不降低分辨率，失败不返回部分计划。 */
Result<std::shared_ptr<RasterWarpPlan>> PlanRasterWarp(const CrsSnapshot& source, const ViewSpec& target,
    const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, CoordinateOperationPolicy policy = CoordinateOperationPolicy::Strict);

/**
 * @brief 完整像素边界坐标映射，targetToSource为true使用同一原操作逆向。
 * @details 正反均含显示轴、实际仿射及原轴/单位；不将协议BBOX轴序转置编码像素。
 * 同步借用计划和当前工作，失败不返回虚假坐标或借另一个逆操作。
 */
Result<std::array<double, 2>> TransformRasterPoint(const RasterWarpPlan& plan, bool targetToSource,
    const std::array<double, 2>& point, const WorkContext& context);

/**
 * @brief 将实际源RGBA8解码为线性预乘RGBA并经GDAL核采样到目标网格。
 * @details 只接受实际请求尺寸，输出独立工作图像；面积模式须给已绑定网格的权重接缝。
 * 取消/期限和分配失败不返回部分图，源样本由真实GDAL核读取，不能预制最终RGBA。
 */
Result<std::shared_ptr<LinearImage>> WarpRasterImage(const RgbaImage& source, const RasterWarpPlan& plan, KernelSampling sampling,
    BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, const KernelAreaProvider* areaProvider = nullptr);

/** @brief 产品策略分派；Automatic逐像素区分局部缩小，面积权重仍交真实GDAL核读样本。 */
Result<std::shared_ptr<LinearImage>> WarpRasterImage(const RgbaImage& source, const RasterWarpPlan& plan, SamplingPolicy policy,
    BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, RasterWarpSummary* summaryOut = nullptr);
}
}
