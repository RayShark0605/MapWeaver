#pragma once

#include <mapweaver/Notification.h>
#include <mapweaver/NotificationBinding.h>
#include <mapweaver/INotificationContext.h>
#include <mapweaver/TaskHandle.h>

namespace mapweaver
{
namespace detail
{
class RuntimeState;
struct SessionRecord;
} // namespace detail

/** @brief 会话当前意图的一致观察值；这里的工作数量不代替关闭屏障或最终呈现证据。 */
struct SessionState
{
    std::uint64_t sessionId = 0;
    std::uint64_t generation = 0;
    std::uint64_t currentTaskId = 0;
    std::uint32_t numActiveTasks = 0;
    bool isOpen = false;
};

/**
 * @brief 独立地图会话；控制提交在统一入场点线性化，通知在会话内串行。
 * @details 非阻塞重入关闭、取消、查询或新绑定合法；不得在自己的回调中等待自身静止。
 * 最后门面引用析构请求关闭，不join、不停止宿主事件循环；无Qt依赖。
 */
class MapSession
{
public:
    MapSession(const MapSession&) = delete;
    MapSession& operator=(const MapSession&) = delete;
    ~MapSession();
    SessionState GetState() const;
    /** @return 只接纳明确上下文和非空handler，不内联重放旧结果；故障不自动关会话。 */
    Result<std::shared_ptr<NotificationBinding>> BindNotifications(std::shared_ptr<INotificationContext> context, NotificationHandler handler);
    /** @return 尚无已接收场景时NoScene；本基础切片不伪造图像或成功任务。 */
    Result<std::shared_ptr<TaskHandle>> Refresh();
    std::shared_ptr<CloseHandle> Close(); ///< 幂等撤销并返回独立观察句柄。

private:
    friend class detail::RuntimeState;
    MapSession(std::shared_ptr<detail::RuntimeState> runtime, std::shared_ptr<detail::SessionRecord> record);
    std::shared_ptr<detail::RuntimeState> runtime;
    std::shared_ptr<detail::SessionRecord> record;
};
} // namespace mapweaver
