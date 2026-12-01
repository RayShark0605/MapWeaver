#pragma once

#include <mapweaver/CrsSnapshot.h>
#include <mapweaver/PixelGrid.h>

namespace mapweaver
{
/**
 * @brief 调用者明确提交的目标CRS、物理网格及显示映射，不改写任何源请求CRS。
 * @details grid的两坐标采用displayMapping对应的原轴单位；需持有合法快照。
 * 整个值由场景提交复制并验证；失败不能半更新已接收场景。
 */
struct ViewSpec
{
    std::shared_ptr<const CrsSnapshot> crs;
    PixelGrid grid;
    DisplayAxisMapping displayMapping;
    double displayPixelRatio = 1.0; ///< 一个逻辑显示像素对应的物理像素数；用于明确配置逻辑分辨率的 XYZ 网格选级，不改变物理网格、其他服务的 LOD 或请求 DPI。
};
} // namespace mapweaver
