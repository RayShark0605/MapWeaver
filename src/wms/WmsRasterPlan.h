#pragma once

#include "GetMapRequest.h"
#include "../raster/RasterTilePlan.h"
#include "../budget/BudgetLedger.h"
#include <mapweaver/BudgetLimits.h>

namespace mapweaver
{
namespace detail
{
struct WorkContext;
using WmsRasterTile = RasterRequestTile;
using WmsRasterPlan = RasterRequestPlan;
/** @brief 遵守服务MaxWidth/Height、fixed尺寸和noSubsets；不以资源不足为由降分辨率。 */
Result<std::shared_ptr<const WmsRasterPlan>> PlanWmsRaster(const LayerSource& source, const DirectGridPlan& desired,
    BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
}
}
