#pragma once

namespace mapweaver
{
/** @brief 创建Runtime时固定的坐标操作策略；不改变来源CRS或补造必要坐标分量。 */
enum class CoordinateOperationPolicy
{
    Strict, ///< 保持原SDK行为：排除ballpark，首选操作不可用时准确失败。
    BestAvailable ///< 优先采用可执行的有定义操作，必要时使用可解释的近似并记录质量。
};
}
