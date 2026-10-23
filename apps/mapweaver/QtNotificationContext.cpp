#include "QtNotificationContext.h"
#include <mapweaver/NotificationTicket.h>
#include <QMetaObject>
#include <QObject>
#include <QThread>

namespace mapweaver
{
namespace app
{
QtNotificationContext::QtNotificationContext(QObject* inputDispatcher)
{
    if (inputDispatcher && inputDispatcher->thread() == QThread::currentThread())
    {
        dispatcher = inputDispatcher;
    }
}
PostResult QtNotificationContext::TryPost(std::shared_ptr<NotificationTicket> ticket) noexcept
{
    if (!ticket)
    {
        return PostResult::Rejected;
    }
    try
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (!dispatcher)
        {
            return PostResult::Inactive;
        }
        // 队列只拥有票据；接收者的弱状态由票据进入门之后的GUI handler取得。
        const auto accepted = QMetaObject::invokeMethod(dispatcher, [ticket = std::move(ticket)]
                                                        {
                                                            ticket->Execute();
                                                        },
                                                        Qt::QueuedConnection);
        return accepted ? PostResult::Accepted : PostResult::Rejected;
    }
    catch (...)
    {
        return PostResult::Rejected;
    }
}
void QtNotificationContext::Deactivate() noexcept
{
    const std::lock_guard<std::mutex> lock(mutex);
    dispatcher = nullptr;
}
} // namespace app
} // namespace mapweaver
