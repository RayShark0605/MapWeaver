#pragma once

#include <mapweaver/INotificationContext.h>
#include <mutex>

class QObject;

namespace mapweaver
{
namespace app
{
/**
 * @brief 将核心可撤销票据非内联投递到显式Qt dispatcher，不拥有GUI对象。
 * @details dispatcher由GUI拥有者在GUI线程创建；正常关闭须保留到绑定/Runtime投递、
 * 进入和捕获清理屏障完成，再在GUI线程Deactivate并销毁。异常提前销毁同样必须先
 * Deactivate；其互斥门覆盖TryPost内的QObject使用，不能仅凭QPointer非空作跨线程pin。
 * 本对象不是QObject，最后引用可由核心清理线程释放；析构不删除或访问dispatcher。
 */
class QtNotificationContext final : public INotificationContext
{
public:
    /** @param dispatcher 当前线程创建并由调用者保持寿命的投递对象；空值形成失活上下文。 */
    explicit QtNotificationContext(QObject* dispatcher);
    PostResult TryPost(std::shared_ptr<NotificationTicket> ticket) noexcept override;
    /** @brief 停止后续投递；在GUI线程、销毁dispatcher之前调用，不等待核心任务/事件队列。 */
    void Deactivate() noexcept;

private:
    std::mutex mutex;
    QObject* dispatcher = nullptr;
};
} // namespace app
} // namespace mapweaver
