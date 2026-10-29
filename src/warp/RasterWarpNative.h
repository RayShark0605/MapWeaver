#pragma once

#include "KernelBridge.h"

namespace mapweaver
{
namespace detail
{
/** @brief GDAL建议的源显示平面网格，不是严格区域证书；实际中心需求仍须核对。 */
struct RasterSuggestedGrid
{
    double transform[6]{};
    double bounds[4]{};
    std::uint32_t numColumns = 0;
    std::uint32_t numRows = 0;
};

/**
 * @brief 用成熟GDAL输出网格算法估计目标像素到源显示坐标的网格。
 * @details 正向callback为目标像素到源显示，反向为源显示到目标像素；同步借用当前停止。
 * 三方C++17仅在私有目标内，失败不写gridOut，不调用默认投影器或重新选择操作。
 */
KernelStatus MapWeaverSuggestRasterGrid(std::uint32_t numColumns, std::uint32_t numRows, const KernelCallbacks* callbacks, RasterSuggestedGrid* gridOut) noexcept;
}
}
