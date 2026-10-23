#pragma once

#include <mapweaver/SceneLayer.h>
#include <mapweaver/ViewSpec.h>
#include <mapweaver/PixelBufferView.h>
#include <vector>

namespace mapweaver
{
/**
 * @brief 一次完整地图意图；layers从底到顶合成，view采用物理像素外边界网格。
 * @details 成功入场复制持有来源/CRS及配置；拒绝不半更新视图、图层或代。
 * A仅允许各可见来源可证明的无重采样直通；空可见列表产生明确空帧以清旧图。
 */
struct SceneSpec
{
    ViewSpec view;
    std::vector<SceneLayer> layers;
    PixelOutputs outputs;
};
} // namespace mapweaver
