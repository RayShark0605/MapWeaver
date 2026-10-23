#pragma once

#include <mapweaver/PixelGrid.h>

namespace mapweaver
{
namespace app
{
namespace detail
{
/** @brief 在GUI构造意图时选择可由有限端点/整数尺寸重建的步长，不修改核心已接收网格。 */
inline double GetExpressibleStep(const double origin, double step, const std::uint32_t count)
{
    if (!count)
    {
        return step;
    }
    for (int attempt = 0; attempt < 4; attempt++)
    {
        const auto reconstructed = ((origin + step * count) - origin) / count;
        if (reconstructed == step)
        {
            break;
        }
        step = reconstructed;
    }
    return step;
}
/** @brief 只为GUI即将提交的无斜切网格整理有限数值表示；核心仍独立作精确直通准入。 */
inline void MakeGridExpressible(PixelGrid& grid)
{
    if (grid.transform[2] == 0.0 && grid.transform[4] == 0.0)
    {
        grid.transform[1] = GetExpressibleStep(grid.transform[0], grid.transform[1], grid.numColumns);
        grid.transform[5] = GetExpressibleStep(grid.transform[3], grid.transform[5], grid.numRows);
    }
    else if (grid.transform[1] == 0.0 && grid.transform[5] == 0.0)
    {
        grid.transform[2] = GetExpressibleStep(grid.transform[0], grid.transform[2], grid.numRows);
        grid.transform[4] = GetExpressibleStep(grid.transform[3], grid.transform[4], grid.numColumns);
    }
}
} // namespace detail
} // namespace app
} // namespace mapweaver
