#include "HeadlessTestMain.h"
#include "QtNotificationContext.h"
#include "GuiFixture.h"
#include <QPointer>
#include <QThread>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

namespace
{
template <class Predicate>
bool WaitWithoutEvents(Predicate predicate)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!predicate())
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}
/** @brief 只在测试包装投递调用完成屏障，实际排队仍由生产Qt适配器执行。 */
class PostBarrier final : public INotificationContext
{
public:
    PostBarrier(std::shared_ptr<QtNotificationContext> target, const bool hold)
        : target(std::move(target)), released(!hold)
    {
    }
    PostResult TryPost(std::shared_ptr<NotificationTicket> ticket) noexcept override
    {
        const auto result = target->TryPost(std::move(ticket));
        posted.store(true);
        std::unique_lock<std::mutex> lock(mutex);
        condition.wait(lock, [&]
                       {
                           return released;
                       });
        return result;
    }
    void Release()
    {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            released = true;
        }
        condition.notify_all();
    }
    std::shared_ptr<QtNotificationContext> target;
    std::atomic<bool> posted{false};
    std::mutex mutex;
    std::condition_variable condition;
    bool released;
};
struct ReleaseBarrier
{
    ~ReleaseBarrier()
    {
        if (const auto retained = barrier.lock())
        {
            retained->Release();
        }
    }
    std::weak_ptr<PostBarrier> barrier;
};
} // namespace

class QtNotificationTests final : public QObject
{
    Q_OBJECT
private slots:
    void DeliveryStaysQueuedAndThreadAffine()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QObject dispatcher;
        const auto context = std::make_shared<QtNotificationContext>(&dispatcher);
        const auto barrier = std::make_shared<PostBarrier>(context, false);
        std::atomic<unsigned> numDelivered{0};
        bool onGuiThread = false;
        const auto bound = fixture.session->BindNotifications(barrier, [&](const Notification&)
                                                              {
                                                                  onGuiThread = QThread::currentThread() == dispatcher.thread();
                                                                  numDelivered.fetch_add(1);
                                                              });
        QVERIFY(bound.IsSuccess());
        const auto binding = *bound.GetValue();
        QVERIFY(fixture.session->ResolveCrs({CrsDialect::Authority, "EPSG:4326"}).IsSuccess());
        QVERIFY(WaitWithoutEvents([&]
                                  {
                                      return barrier->posted.load();
                                  }));
        QCOMPARE(numDelivered.load(), 0u); // GUI未泵事件，生产TryPost不能内联调用handler。
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return numDelivered.load() == 1;
                                },
                                5000));
        QVERIFY(onGuiThread);
        const auto closed = binding->Close();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return closed->GetState().IsUserAccessClosed();
                                },
                                5000));
        QVERIFY(fixture.Close());
        context->Deactivate();
    }
    void DispatcherLivesThroughClose()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        auto dispatcher = std::make_unique<QObject>();
        const QPointer<QObject> observedDispatcher(dispatcher.get());
        auto context = std::make_shared<QtNotificationContext>(dispatcher.get());
        auto barrier = std::make_shared<PostBarrier>(context, true);
        const ReleaseBarrier alwaysRelease{barrier};
        std::atomic<unsigned> numDelivered{0};
        const auto bound = fixture.session->BindNotifications(barrier, [&](const Notification&)
                                                              {
                                                                  numDelivered.fetch_add(1);
                                                              });
        QVERIFY(bound.IsSuccess());
        QVERIFY(fixture.session->ResolveCrs({CrsDialect::Authority, "EPSG:4326"}).IsSuccess());
        QVERIFY(WaitWithoutEvents([&]
                                  {
                                      return barrier->posted.load();
                                  }));
        const auto close = fixture.runtime->Close();
        QVERIFY(!close->GetState().IsUserAccessClosed());
        QVERIFY(!close->GetState().IsQuiescent());
        QVERIFY(observedDispatcher);
        context->Deactivate();
        barrier->Release();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return close->GetState().IsQuiescent();
                                },
                                5000));
        QCOMPARE(numDelivered.load(), 0u); // 已排队票据关闭后失去访问资格。
        QVERIFY(observedDispatcher);
        dispatcher.reset();
        QVERIFY(!observedDispatcher);
        context.reset();
        std::thread releaseOnWorker([barrier = std::move(barrier)]() mutable
                                    {
                                        barrier.reset();
                                    });
        releaseOnWorker.join();
        QCOMPARE(numDelivered.load(), 0u);
    }
    void InactiveDispatcherLeavesTaskQueryable()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QObject dispatcher;
        const auto context = std::make_shared<QtNotificationContext>(&dispatcher);
        context->Deactivate();
        std::atomic<unsigned> numDelivered{0};
        const auto bound = fixture.session->BindNotifications(context, [&](const Notification&)
                                                              {
                                                                  numDelivered.fetch_add(1);
                                                              });
        QVERIFY(bound.IsSuccess());
        const auto binding = *bound.GetValue();
        const auto started = fixture.session->ResolveCrs({CrsDialect::Authority, "EPSG:4326"});
        QVERIFY(started.IsSuccess());
        const auto task = *started.GetValue();
        QVERIFY(WaitWithoutEvents([&]
                                  {
                                      return !binding->GetStatus().IsSuccess();
                                  }));
        QCOMPARE(binding->GetStatus().GetCode(), StatusCode::NotificationContextInactive);
        QVERIFY(task->GetOutcome().IsSuccess());
        const auto crs = task->GetOutcome().GetValue()->GetCrs();
        QVERIFY2(crs.IsSuccess(), crs.GetStatus().GetDiagnostic().c_str());
        QCOMPARE(numDelivered.load(), 0u);
        QVERIFY(fixture.Close());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(QtNotificationTests)
#include "QtNotificationTests.moc"
