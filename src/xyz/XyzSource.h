#pragma once

#include "../raster/RasterTilePlan.h"
#include "../http/HttpRequest.h"
#include <mapweaver/LayerSource.h>

namespace mapweaver
{
namespace detail
{
/** @brief 不联网的配置预检，用于正式连接编辑器；运行时仍独立校验实际 CRS 快照与预算。 */
Status ValidateXyzConfiguration(const XyzSourceSpec& spec, const CrsDefinition& definition, const BudgetLimits& limits);
/** @brief 用已选矩阵的真实标识及高度展开 XYZ，不探测级别或对失败请求改换行号。 */
Result<HttpRequest> BuildXyzRequest(const LayerSource& source, const RasterRequestTile& tile, std::shared_ptr<const HttpTrustStore> trust, BudgetLedger ledger, const BudgetLimits& limits);
}
}
