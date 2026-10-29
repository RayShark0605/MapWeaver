#pragma once

#include <mapweaver/SceneLayer.h>
#include <mapweaver/ViewSpec.h>

namespace mapweaver
{
/** @brief 范围辅助任务的完整输入；包括隐藏来源，不改变其请求CRS或当前地图代。 */
struct LayerBoundsSpec
{
    std::vector<std::shared_ptr<const LayerSource>> sources;
    std::shared_ptr<const CrsSnapshot> targetCrs;
    DisplayAxisMapping displayMapping;
};
}
