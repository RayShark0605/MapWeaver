#pragma once

#include "../crs/DirectGridPlan.h"
#include "../budget/BudgetLedger.h"
#include <vector>

namespace mapweaver
{
namespace detail
{
/** @brief 一片实际图像及其在源拼图中的整数像素偏移；网格使用来源默认显示轴。 */
struct RasterRequestTile
{
    DirectGridPlan grid;
    std::uint32_t columnOffset = 0;
    std::uint32_t rowOffset = 0;
    std::uint32_t matrixIndex = 0; ///< 瓦片源的真实矩阵项，不解释为 WMS 请求参数。
    std::uint32_t column = 0;
    std::uint32_t row = 0;
};
/** @brief 一次视图需求对应的真实源网格与取片列表；空列表可表示自然无覆盖。 */
struct RasterRequestPlan
{
    AllocationLease lease;
    DirectGridPlan mosaic;
    std::vector<RasterRequestTile> tiles;
};
}
}
