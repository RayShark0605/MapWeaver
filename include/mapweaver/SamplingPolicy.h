#pragma once

namespace mapweaver
{
/** @brief 图层采样意图；真正无损直通优先，不以采样设置破坏旧A像素结果。 */
enum class SamplingPolicy
{
    Automatic, ///< 按实际目标到源像素映射选择双线性或局部缩小面积采样。
    NearestNeighbor ///< 重采样时明确选择半开像元最近邻，不夹紧边界或借邻填洞。
};
}
