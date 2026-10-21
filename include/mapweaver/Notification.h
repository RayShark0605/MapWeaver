#pragma once

#include <mapweaver/TaskOutcome.h>

#include <functional>

namespace mapweaver
{
/**
 * @brief 已完整初始化的不可变终态通知描述；回调以const引用借用，长期保存应复制。
 * @details M01-A只发终态；有界合并允许中间任务事件消失，终态查询不依赖通知必达。
 * 身份属于本Runtime/会话，GUI最终呈现仍须核对当前目标，不以通知等同显示成功。
 */
struct Notification
{
    std::uint64_t sessionId = 0; ///< 所属会话，非图层名称或裸地址。
    std::uint64_t taskId = 0; ///< 本Runtime内不复用的任务身份。
    std::uint64_t generation = 0; ///< 地图意图代；非地图任务不推进当前地图代。
    std::uint64_t revision = 0; ///< 本任务终态修订，后续渐进扩展不得回退。
    TaskState taskState = TaskState::Queued; ///< 工作终态，不代表资源静止。
    TaskOutcome outcome; ///< 独立类型化结果记录，不持有用户handler。
};

/** @brief 用户通知函数；不得抛出析构异常，借用状态须存活到绑定的访问/清理屏障。 */
using NotificationHandler = std::function<void(const Notification&)>;
} // namespace mapweaver
