#pragma once

#include <mapweaver/SceneSpec.h>
#include <mapweaver/LayerProcessingSnapshot.h>

namespace mapweaver
{
/** @brief 完整性不由alpha推断；正常全透明仍为Complete。 */
enum class FrameCompleteness
{
    Complete, ///< 全部可见实例成功，透明像素不是缺口。
    Partial, ///< 有合法新内容及独立实例失败，失败区域不使用旧图填补。
    Empty ///< 没有可见实例；不是服务返回空白或任务失败。
};
/** @brief 每个场景实例的来源及真实获取结果；隐藏项acquired为false。 */
struct FrameLayerResult
{
    std::shared_ptr<const LayerSource> source;
    bool isVisible = false;
    bool acquired = false; ///< 成功获取/解释该次新图像，不是网络字节完成标志。
    bool assumedSrgb = false; ///< 无颜色标记的普通图像明确按sRGB解释。
    std::uint32_t encodedWidth = 0; ///< 重排前协议实际编码尺寸。
    std::uint32_t encodedHeight = 0;
    Status status = Status::Ok(); ///< 失败诊断有界且不含原地址/正文；隐藏项不是成功读取。
    std::shared_ptr<const LayerProcessingSnapshot> processing; ///< 隐藏且未处理时为空，成功/部分及请求失败按实际记录。
    bool containsStaticPreview = false; ///< 本层有多图内容的规定静态预览进入当前帧处理；即使其余原片失败而形成部分结果，也应提示。
};
/**
 * @brief 与像素同一不可变快照的身份、目标网格和来源结果。
 * @details 身份不授予当前呈现资格；任务终态、通知和宿主最终显示分别判断。
 * A首批revision为1，仅交付完整场景终态；局部失败由layers及completeness解释。
 */
struct FrameMetadata
{
    std::uint64_t sessionId = 0;
    std::uint64_t taskId = 0;
    std::uint64_t generation = 0;
    std::uint64_t revision = 1;
    ViewSpec view;
    FrameCompleteness completeness = FrameCompleteness::Empty;
    std::uint32_t numVisibleLayers = 0;
    std::uint32_t numSucceededLayers = 0;
    bool colorClipped = false; ///< 只标记呈现输出的实际域裁切，不改Float32工作值。
    std::vector<FrameLayerResult> layers; ///< 完整场景的底到顶实例；有效性与alpha分开。
    std::uint32_t numContributingLayers = 0; ///< 有合法本代几何覆盖的实例数，全透明合法片仍计入。
};
} // namespace mapweaver
