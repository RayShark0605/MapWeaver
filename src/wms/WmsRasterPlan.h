#pragma once

#include "GetMapRequest.h"
#include "../budget/BudgetLedger.h"
#include <mapweaver/BudgetLimits.h>

namespace mapweaver
{
namespace detail
{
struct WorkContext;
struct WmsRasterTile
{
    DirectGridPlan grid;
    std::uint32_t columnOffset = 0;
    std::uint32_t rowOffset = 0;
};
/** @brief 一次完整源需求的实际网格与唯一像素归属；没有URL或隐式重取。 */
struct WmsRasterPlan
{
    AllocationLease lease;
    DirectGridPlan mosaic;
    std::vector<WmsRasterTile> tiles;
};
/** @brief 遵守服务MaxWidth/Height、fixed尺寸和noSubsets；不以资源不足为由降分辨率。 */
Result<std::shared_ptr<const WmsRasterPlan>> PlanWmsRaster(const LayerSource& source, const DirectGridPlan& desired,
    BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
}
}
