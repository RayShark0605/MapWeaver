#pragma once

#include "LinearImage.h"
#include "../crs/DirectGridPlan.h"
#include <mapweaver/PixelBufferView.h>

namespace mapweaver
{
namespace detail
{
struct PixelPlanes
{
    AllocationLease lease;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool colorClipped = false;
    std::vector<std::uint8_t> rgba8;
    std::vector<std::uint8_t> white;
    std::shared_ptr<const LinearImage> linear;
};
/** @brief 只作整数像素置换/反向，调用者同步维护目标网格，不执行重采样。 */
Result<std::shared_ptr<const RgbaImage>> ReorderImage(const RgbaImage& source, std::uint32_t width, std::uint32_t height, const DirectGridPlan& plan, BudgetLedger ledger, const WorkContext& context);
Status CompositeImage(LinearImage& target, const RgbaImage& source, const DirectGridPlan& plan, const WorkContext& context);
/** @brief 同一目标网格的线性预乘source-over，不重复乘alpha或当作编码色插值。 */
Status CompositeLinearImage(LinearImage& target, const LinearImage& source, const WorkContext& context);
/** @brief 从同一工作结果生成输出；exact只用于同解释、无颜色计算的单源无损直通。 */
Result<std::shared_ptr<const PixelPlanes>> BuildPixelPlanes(std::shared_ptr<LinearImage> image, const PixelOutputs& outputs, std::shared_ptr<const RgbaImage> exact, BudgetLedger ledger, const WorkContext& context);
} // namespace detail
} // namespace mapweaver
