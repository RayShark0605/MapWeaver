#pragma once

#include <mapweaver/CloseHandle.h>
#include <mapweaver/Status.h>

namespace mapweaver
{
namespace detail
{
class RuntimeState;
struct BindingRecord;
} // namespace detail

/**
 * @brief 一个独立通知绑定；析构或Close先撤销，再由核心清理域异步销毁捕获。
 * @details 不关闭会话或宿主上下文；借用接收状态须保留到CloseHandle屏障。
 * 已进入的回调允许结束，解除返回不等于捕获已经销毁。不隐式替换其他合法绑定。
 */
class NotificationBinding
{
public:
    NotificationBinding(const NotificationBinding&) = delete;
    NotificationBinding& operator=(const NotificationBinding&) = delete;
    ~NotificationBinding();
    std::shared_ptr<CloseHandle> Close(); ///< 幂等返回同一预创建观察句柄，不等待宿主队列。
    Status GetStatus() const; ///< 查询通知故障；不会调用故障handler或改变已有工作终态。

private:
    friend class detail::RuntimeState;
    NotificationBinding(std::shared_ptr<detail::RuntimeState> runtime, std::shared_ptr<detail::BindingRecord> record);
    std::shared_ptr<detail::RuntimeState> runtime;
    std::shared_ptr<detail::BindingRecord> record;
};
} // namespace mapweaver
