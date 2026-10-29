#pragma once

#include <mapweaver/LayerSource.h>
#include <mapweaver/SamplingPolicy.h>

namespace mapweaver
{
/** @brief 一个独立来源实例及显隐；同组合重复加入须创建不同LayerSource实例。 */
struct SceneLayer
{
    std::shared_ptr<const LayerSource> source; ///< 必须来自同一仍可用Runtime，不借用裸ID。
    bool isVisible = true; ///< 隐藏实例不发GetMap，仍保留完整来源选择。
    SamplingPolicy samplingPolicy = SamplingPolicy::Automatic; ///< 追加缺省字段，旧聚合初始化保持有效。
};
} // namespace mapweaver
