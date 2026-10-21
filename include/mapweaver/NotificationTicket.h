#pragma once

#include <memory>

namespace mapweaver
{
namespace detail
{
class RuntimeState;
struct TicketState;
} // namespace detail
/** @brief 一次票据消费结果；Deferred表示同会话正有回调，候选留待串行交付而非同步等待。 */
enum class TicketResult
{
    Executed,
    Discarded,
    Invalidated,
    AlreadyConsumed,
    InlineRejected,
    HandlerFailed,
    Deferred
};

/**
 * @brief 核心提供的可撤销通知票据；不直接捕获handler或用户裸状态。
 * @details Execute/Discard/最后引用释放恰一次消费；关闭后的失效票据可由宿主继续保留。
 * 失效不表示物理额度已退还，真正释放前继续计量。Execute调用用户代码前再次取得进入租约。
 * 这些边界捕获普通回调异常；不保证恢复访问违规、违约析构或上下文的noexcept违约。
 */
class NotificationTicket
{
public:
    NotificationTicket(const NotificationTicket&) = delete;
    NotificationTicket& operator=(const NotificationTicket&) = delete;
    ~NotificationTicket() noexcept;
    TicketResult Execute() noexcept;
    TicketResult Discard() noexcept;

private:
    friend class detail::RuntimeState;
    explicit NotificationTicket(std::shared_ptr<detail::TicketState> state);
    std::shared_ptr<detail::TicketState> state;
};
} // namespace mapweaver
