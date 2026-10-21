#pragma once

#include <memory>

namespace mapweaver
{
class NotificationTicket;
/** @brief 仅Accepted转移执行/丢弃责任；Rejected和Inactive不得保留或执行票据。 */
enum class PostResult
{
    Accepted,
    Rejected,
    Inactive
};

/**
 * @brief 调用者指定的通知投递上下文，不要求Qt或隐藏事件循环。
 * @details TryPost不得在自己的调用栈内Execute；另一线程在返回前执行是合法的。
 * 接受后必须执行或丢弃，最后引用释放等同丢弃。不得抛出、拒绝后执行或留下归属不明。
 * 上下文和handler捕获必须允许在核心清理域安全、非抛出地销毁；GUI亲和对象由宿主管理。
 */
class INotificationContext
{
public:
    virtual ~INotificationContext() = default;
    /** @param ticket 已完整初始化的可撤销描述；只转移排队责任，不证明最终执行/呈现。 */
    virtual PostResult TryPost(std::shared_ptr<NotificationTicket> ticket) noexcept = 0;
};
} // namespace mapweaver
