#pragma once

#include "RasterTilePlan.h"
#include <mapweaver/BudgetLimits.h>

namespace mapweaver
{
namespace detail
{
struct WorkContext;
/** @brief 已转到来源默认显示轴的单级矩阵；分辨率为每个编码像元的地面单位数。 */
struct TileMatrix
{
    std::string identifier;
    double left = 0;
    double top = 0;
    double resolution = 0;
    std::uint32_t tileWidth = 0;
    std::uint32_t tileHeight = 0;
    std::uint32_t matrixWidth = 0;
    std::uint32_t matrixHeight = 0;
    std::uint32_t minColumn = 0;
    std::uint32_t maxColumn = 0;
    std::uint32_t minRow = 0;
    std::uint32_t maxRow = 0;
    double logicalResolution = 0; ///< 非零时以此逻辑分辨率选级；resolution 始终是实际编码像元的地面大小。
    std::uint32_t xyzZoom = 0; ///< 仅 XYZ 使用，不推断 WMTS 名称或 ArcGIS 的 LOD。
    std::uint32_t logicalTileWidth = 0, logicalTileHeight = 0; ///< XYZ 以逻辑格网决定片界，避免由分数倍率的编码采样间距反推覆盖。
};
/** @brief 按地面尺度选择实际矩阵，裁剪至该层允许的索引；预算不足不改选粗糙网格。 */
Result<std::shared_ptr<const RasterRequestPlan>> PlanMatrixTiles(const std::vector<TileMatrix>& levels, const DirectGridPlan& desired, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, double displayPixelRatio = 1.0);
}
}
