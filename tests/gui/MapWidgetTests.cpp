#include "HeadlessTestMain.h"
#include "MapWidget.h"
#include "MapController.h"
#include "ServiceBrowserModel.h"
#include "GuiFixture.h"
#include <QCryptographicHash>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QMimeData>
#include <QSignalSpy>
#include <QWheelEvent>
#include <chrono>
#include <cmath>
#include <thread>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

namespace
{
bool WaitFrame(MapController& controller)
{
    return QTest::qWaitFor([&]
                           {
                               const auto frame = controller.GetFrame();
                               return frame && frame->GetMetadata().generation == controller.GetGeneration() && controller.GetWorkState() != MapWorkState::Loading;
                           },
                           10000);
}
void Wheel(MapWidget& widget, const QPointF& position, const int delta)
{
    QWheelEvent event(position, widget.mapToGlobal(position.toPoint()), QPoint(), QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&widget, &event);
}
void Mouse(MapWidget& widget, const QEvent::Type type, const QPointF& position, const Qt::MouseButton button, const Qt::MouseButtons buttons)
{
    QMouseEvent event(type, position, widget.mapToGlobal(position.toPoint()), button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(&widget, &event);
}
QByteArray FrameHash(const FrameSnapshot& frame)
{
    const auto white = frame.GetWhiteBackgroundPixels();
    if (!white.IsSuccess())
    {
        return {};
    }
    return QCryptographicHash::hash(QByteArrayView(static_cast<const char*>(white.GetValue()->data), static_cast<qsizetype>(white.GetValue()->numBytes)), QCryptographicHash::Sha256);
}
QModelIndex CompleteSingleton(ServiceBrowserModel& browser)
{
    const auto connection = browser.index(0, 0, browser.index(0, 0));
    browser.fetchMore(connection);
    const auto group = browser.index(0, 0, connection);
    browser.fetchMore(group);
    return browser.index(0, 0, group);
}
} // namespace

class MapWidgetTests final : public QObject
{
    Q_OBJECT
private slots:
    void ClickToolsCenterWhileMiddleClickAndWheelKeepTheirMeaning()
    {
        GuiFixture fixture;
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(240, 120);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const QPointF click(60.0, 45.0);
        for (const auto tool : {MapNavigationTool::Pan, MapNavigationTool::ZoomIn, MapNavigationTool::ZoomOut})
        {
            widget.SetNavigationTool(tool);
            const auto before = controller.GetTargetView()->grid;
            const auto clickedX = before.transform[0] + click.x() * before.transform[1] + click.y() * before.transform[2];
            const auto clickedY = before.transform[3] + click.x() * before.transform[4] + click.y() * before.transform[5];
            Mouse(widget, QEvent::MouseButtonPress, click, Qt::LeftButton, Qt::LeftButton);
            Mouse(widget, QEvent::MouseButtonRelease, click, Qt::LeftButton, Qt::NoButton);
            const auto after = controller.GetTargetView()->grid;
            const auto centerX = after.transform[0] + (after.numColumns * after.transform[1] + after.numRows * after.transform[2]) / 2.0;
            const auto centerY = after.transform[3] + (after.numColumns * after.transform[4] + after.numRows * after.transform[5]) / 2.0;
            QVERIFY(std::abs(centerX - clickedX) < 1e-9);
            QVERIFY(std::abs(centerY - clickedY) < 1e-9);
            const double factor = tool == MapNavigationTool::ZoomIn ? 0.5 : tool == MapNavigationTool::ZoomOut ? 2.0 : 1.0;
            QVERIFY(std::abs(after.transform[1] - before.transform[1] * factor) < 1e-9);
            QVERIFY(WaitFrame(controller));
            const auto generation = controller.GetGeneration();
            const auto transform = controller.GetTargetView()->grid.transform;
            Mouse(widget, QEvent::MouseButtonPress, click, Qt::MiddleButton, Qt::MiddleButton);
            Mouse(widget, QEvent::MouseButtonRelease, click, Qt::MiddleButton, Qt::NoButton);
            QCOMPARE(controller.GetTargetView()->grid.transform, transform);
            QCOMPARE(controller.GetGeneration(), generation);
        }
        const auto beforeWheel = controller.GetTargetView()->grid.transform;
        const auto anchorX = beforeWheel[0] + click.x() * beforeWheel[1] + click.y() * beforeWheel[2];
        const auto anchorY = beforeWheel[3] + click.x() * beforeWheel[4] + click.y() * beforeWheel[5];
        Wheel(widget, click, 120);
        const auto afterWheel = controller.GetTargetView()->grid.transform;
        QVERIFY(std::abs(afterWheel[0] + click.x() * afterWheel[1] + click.y() * afterWheel[2] - anchorX) < 1e-9);
        QVERIFY(std::abs(afterWheel[3] + click.x() * afterWheel[4] + click.y() * afterWheel[5] - anchorY) < 1e-9);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void GlobalExtentUsesCenteredPixelsAndRejectsMarginWheel()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(240, 240);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QCOMPARE(widget.devicePixelRatioF(), 1.0);
        const auto source = fixture.Discover(QStringLiteral("/scene/global/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto presentation = widget.GetPresentation();
        QVERIFY(presentation.isCurrent);
        QVERIFY(!presentation.isNavigationPreview);
        QCOMPARE(presentation.image.size(), QSize(240, 120));
        QCOMPARE(presentation.imageToPhysical, QTransform::fromTranslate(0.0, 60.0));
        const auto rendered = widget.grab().toImage();
        QCOMPARE(rendered.pixelColor(120, 120), QColor(255, 187, 187, 255));
        QCOMPARE(rendered.pixelColor(120, 220), widget.palette().base().color());
        const auto generation = controller.GetGeneration();
        Wheel(widget, QPointF(120.0, 220.0), 120);
        QVERIFY(!controller.HasPendingNavigation());
        QCOMPARE(controller.GetGeneration(), generation);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/global/map")), 1u);
        Wheel(widget, QPointF(120.0, 120.0), 120);
        QVERIFY(controller.HasPendingNavigation());
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return controller.GetGeneration() > generation && controller.IsFrameCurrent();
                                },
                                5000));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/global/map")), 2u);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void FormalFrameUsesWhitePlaneAndRetainsOwnership()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        auto controller = std::make_unique<MapController>(fixture.runtime, fixture.session);
        auto widget = std::make_unique<MapWidget>(controller.get());
        widget->resize(240, 120);
        widget->show();
        QVERIFY(QTest::qWaitForWindowExposed(widget.get()));
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(*controller));
        auto presentation = widget->GetPresentation();
        QVERIFY(!presentation.image.isNull());
        QVERIFY(presentation.isCurrent);
        QVERIFY(!presentation.isNavigationPreview);
        QCOMPARE(presentation.image.format(), QImage::Format_RGBA8888);
        QCOMPARE(presentation.image.pixelColor(0, 0), QColor(255, 187, 187, 255));
        QCOMPARE(presentation.imageToPhysical.m11(), 1.0);
        QCOMPARE(presentation.imageToPhysical.m22(), 1.0);
        QCOMPARE(presentation.imageToPhysical.dx(), 0.0);
        QCOMPARE(presentation.imageToPhysical.dy(), 0.0);
        const std::weak_ptr<const FrameSnapshot> observedFrame = controller->GetFrame();
        controller->PrepareClose();
        widget.reset();
        controller.reset();
        QVERIFY(fixture.Close());
        QVERIFY(!observedFrame.expired()); // QImage最后副本仍拥有借用像素所需的核心快照。
        QCOMPARE(presentation.image.pixelColor(0, 0), QColor(255, 187, 187, 255));
        presentation.image = QImage();
        QVERIFY(observedFrame.expired());
    }
    void WheelCoalescesLatestAfter75ms()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(240, 120);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QCOMPARE(widget.devicePixelRatioF(), 1.0); // 此例单独锁定测试进程缩放，分数DPR另测。
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto frame = controller.GetFrame();
        const auto originalHash = FrameHash(*frame);
        const auto revision = controller.GetTargetRevision();
        QSignalSpy submissions(&controller, &MapController::SceneChanged);
        QElapsedTimer clock;
        clock.start();
        qint64 admittedAt = -1;
        connect(&controller, &MapController::SceneChanged, this, [&]
                {
                    admittedAt = clock.elapsed();
                });
        Wheel(widget, QPointF(60.0, 30.0), 120);
        QTest::qWait(20);
        const auto lastInputAt = clock.elapsed();
        Wheel(widget, QPointF(60.0, 30.0), 120);
        QVERIFY(controller.GetTargetRevision() > revision);
        QVERIFY(!controller.IsFrameCurrent());
        QCOMPARE(submissions.count(), 0);
        QTest::qWait(50);
        QCOMPARE(submissions.count(), 0);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 1u);
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return submissions.count() == 1;
                                },
                                2000));
        QVERIFY(admittedAt - lastInputAt >= 75);
        QVERIFY(WaitFrame(controller));
        QCOMPARE(submissions.count(), 1);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 2u);
        QVERIFY((controller.GetScene()->view.grid.transform == std::array<double, 6>{{21.25, 0.0625, 0.0, 44.375, 0.0, -0.0625}}));
        QCOMPARE(FrameHash(*frame), originalHash);
        QVERIFY(widget.GetPresentation().isCurrent);
        QVERIFY(!widget.GetPresentation().isNavigationPreview);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void LateFrameDuringDragAndDprChange()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(240, 120);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto original = controller.GetFrame();
        const auto originalHash = FrameHash(*original);
        QVERIFY(controller.Refresh().IsSuccess());
        const auto refreshedGeneration = controller.GetGeneration();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (fixture.session->GetState().numActiveTasks != 0 && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        QCOMPARE(fixture.session->GetState().numActiveTasks, std::uint32_t(0));
        Mouse(widget, QEvent::MouseButtonPress, QPointF(100.0, 60.0), Qt::LeftButton, Qt::LeftButton);
        Mouse(widget, QEvent::MouseMove, QPointF(112.0, 68.0), Qt::NoButton, Qt::LeftButton);
        const auto target = *controller.GetTargetView();
        QVERIFY(widget.GetPresentation().isDragging);
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return controller.GetFrame()->GetMetadata().generation == refreshedGeneration;
                                },
                                5000));
        QVERIFY(widget.GetPresentation().isDragging);
        QVERIFY(widget.GetPresentation().isNavigationPreview);
        QVERIFY(controller.GetTargetView()->grid.transform == target.grid.transform);
        QVERIFY(!controller.IsFrameCurrent());
        QCOMPARE(FrameHash(*original), originalHash);
        const auto preview = widget.GetPresentation();
        QCOMPARE(preview.imageToPhysical.dx(), 12.0);
        QCOMPARE(preview.imageToPhysical.dy(), 8.0);
        // 这里明确模拟控制器收到DPR变化，不冒充原生跨屏输入。
        QVERIFY(controller.SetViewport(QSize(240, 120), 2.0).IsSuccess());
        const auto resized = widget.GetPresentation();
        QVERIFY(!resized.isDragging);
        QVERIFY(!resized.isNavigationPreview);
        QCOMPARE(resized.imageToPhysical.m11(), 1.0);
        QCOMPARE(resized.imageToPhysical.m22(), 1.0);
        Mouse(widget, QEvent::MouseButtonRelease, QPointF(112.0, 68.0), Qt::LeftButton, Qt::NoButton);
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetScene()->view.grid.numColumns, std::uint32_t(480));
        QCOMPARE(controller.GetScene()->view.grid.numRows, std::uint32_t(240));
        QCOMPARE(FrameHash(*original), originalHash);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void RejectedPreviewRestoresAcceptedScene()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(240, 120);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto original = controller.GetScene()->view;
        const auto generation = controller.GetGeneration();
        Wheel(widget, QPointF(120.0, 60.0), -1200);
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return !controller.GetLastStatus().IsSuccess();
                                },
                                2000));
        QCOMPARE(controller.GetLastStatus().GetCode(), StatusCode::OutsideDomain);
        QCOMPARE(controller.GetGeneration(), generation);
        QVERIFY(controller.GetTargetView()->grid.transform == original.grid.transform);
        QVERIFY(!widget.GetPresentation().isNavigationPreview);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 1u);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void CancelRefreshAndOutsideInputDoNotLeakWheelIntent()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(240, 120);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto original = controller.GetScene()->view;
        const auto revision = controller.GetTargetRevision();
        Wheel(widget, QPointF(-1.0, 30.0), 120);
        QCOMPARE(controller.GetTargetRevision(), revision);
        Wheel(widget, QPointF(-0.25, 30.0), 120);
        QCOMPARE(controller.GetTargetRevision(), revision);
        Wheel(widget, QPointF(60.0, 30.0), 120);
        QVERIFY(controller.Cancel().IsSuccess());
        QTest::qWait(120);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 1u);
        QVERIFY(controller.GetTargetView()->grid.transform == original.grid.transform);
        Wheel(widget, QPointF(60.0, 30.0), 120);
        QVERIFY(controller.Refresh().IsSuccess());
        QVERIFY(WaitFrame(controller));
        QTest::qWait(120);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 2u);
        QVERIFY(controller.GetTargetView()->grid.transform == original.grid.transform);
        QVERIFY(controller.SetViewport(QSize(0, 0), 1.0).IsSuccess());
        Wheel(widget, QPointF(60.0, 30.0), 120);
        QTest::qWait(120);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 2u);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void RealMimeDropUsesExactCurrentSelection()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        ServiceBrowserModel browser;
        MapController controller(fixture.runtime, fixture.session, &browser);
        MapWidget widget(&controller, &browser);
        widget.resize(240, 120);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        ConnectionRecord connection;
        connection.id = QUuid::createUuid();
        connection.name = QStringLiteral("拖放来源");
        connection.url = fixture.Url(QStringLiteral("/gui/single/capabilities"));
        controller.UpdateConnections({connection});
        QVERIFY(controller.DiscoverConnection(connection.id).IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return browser.GetSource(connection.id) != nullptr;
                                },
                                5000));
        const auto source = browser.GetSource(connection.id);
        const auto item = CompleteSingleton(browser);
        const std::unique_ptr<QMimeData> mime(browser.mimeData({item}));
        QDragEnterEvent enter(QPointF(80.0, 40.0), Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&widget, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(80.0, 40.0), Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&widget, &drop);
        QVERIFY(drop.isAccepted());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetScene()->layers.size(), std::size_t(1));
        QCOMPARE(controller.GetScene()->layers[0].source->GetWmsSelection()->source, source);
        QCOMPARE(controller.GetScene()->layers[0].source->GetWmsSelection()->layerId, std::uint64_t(2));
        const auto count = fixture.RequestCount(QStringLiteral("/gui/single/map"));
        QVERIFY(browser.BeginDiscovery(connection.id).IsSuccess());
        QDragEnterEvent staleEnter(QPointF(80.0, 40.0), Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&widget, &staleEnter);
        QVERIFY(!staleEnter.isAccepted());
        QDropEvent staleDrop(QPointF(80.0, 40.0), Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&widget, &staleDrop);
        QVERIFY(!staleDrop.isAccepted());
        QCOMPARE(controller.GetScene()->layers.size(), std::size_t(1));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/single/map")), count);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void FormalPixelsAtFractionalDpr()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(241, 123);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto ratio = widget.devicePixelRatioF();
        const auto expectedWidth = static_cast<int>(std::floor(241.0 * ratio + 0.5));
        const auto expectedHeight = static_cast<int>(std::floor(123.0 * ratio + 0.5));
        const auto presentation = widget.GetPresentation();
        QVERIFY(presentation.isCurrent);
        QCOMPARE(presentation.image.size(), QSize(expectedWidth, expectedHeight));
        QCOMPARE(presentation.imageToPhysical.m11(), 1.0);
        QCOMPARE(presentation.imageToPhysical.m22(), 1.0);
        QCOMPARE(std::floor(presentation.imageToPhysical.dx()), presentation.imageToPhysical.dx());
        QCOMPARE(std::floor(presentation.imageToPhysical.dy()), presentation.imageToPhysical.dy());
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void DragReturningToOriginRestoresOriginalTarget()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(240, 120);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto original = controller.GetScene()->view.grid.transform;
        Mouse(widget, QEvent::MouseButtonPress, QPointF(100.0, 60.0), Qt::LeftButton, Qt::LeftButton);
        Mouse(widget, QEvent::MouseMove, QPointF(112.0, 68.0), Qt::NoButton, Qt::LeftButton);
        Mouse(widget, QEvent::MouseMove, QPointF(100.0, 60.0), Qt::NoButton, Qt::LeftButton);
        Mouse(widget, QEvent::MouseButtonRelease, QPointF(100.0, 60.0), Qt::LeftButton, Qt::NoButton);
        QVERIFY(controller.GetTargetView()->grid.transform == original);
        QVERIFY(WaitFrame(controller));
        QVERIFY(controller.GetScene()->view.grid.transform == original);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void RejectedResizeRetainsOnlyAnExplicitOldImage()
    {
        BudgetLimits limits;
        limits.numImageSidePixels = 256;
        GuiFixture fixture(limits);
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(240, 120);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto frame = controller.GetFrame();
        const auto rejected = controller.SetViewport(QSize(32768, 32768), 1.0);
        QCOMPARE(rejected.GetCode(), StatusCode::ResourceExhausted);
        QCOMPARE(controller.GetFrame(), frame);
        QVERIFY(!controller.IsFrameCurrent());
        QVERIFY(controller.GetStatusText().contains(QStringLiteral("旧图")));
        QVERIFY(!widget.GetPresentation().isNavigationPreview);
        QCOMPARE(widget.GetPresentation().imageToPhysical.m11(), 1.0);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY(controller.IsFrameCurrent());
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void CrossCrsAndRemovedSourcesDoNotPreviewOldComposite()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(240, 120);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        const auto otherCrs = fixture.Resolve("EPSG:32650");
        QVERIFY(source && otherCrs);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        Wheel(widget, QPointF(60.0, 30.0), 120);
        QVERIFY(widget.GetPresentation().isNavigationPreview);
        const auto instance = controller.GetScene()->layers[0].source->GetInstanceId();
        QVERIFY(controller.SetLayerVisible(instance, false).IsSuccess());
        const auto view = controller.MakeView(otherCrs, {{500000.0, 3200000.0, 500240.0, 3200120.0}});
        QVERIFY(view.IsSuccess());
        QVERIFY(controller.ApplyView(*view.GetValue()).IsSuccess());
        QVERIFY(!widget.GetPresentation().isNavigationPreview);
        QCOMPARE(widget.GetPresentation().imageToPhysical.m11(), 1.0);
        QVERIFY(WaitFrame(controller));
        QVERIFY(widget.GetPresentation().image.isNull());
        QVERIFY(controller.RemoveLayer(instance).IsSuccess());
        QVERIFY(WaitFrame(controller));
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void CroppedImageDoesNotExtendWheelHitArea()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(240, 120);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        auto view = controller.GetScene()->view;
        view.grid.numColumns = 480;
        view.grid.numRows = 240;
        view.grid.transform = {{10.0, 0.125, 0.0, 50.0, 0.0, -0.125}};
        QVERIFY(controller.ApplyView(view).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto revision = controller.GetTargetRevision();
        Wheel(widget, QPointF(-0.25, 30.0), 120);
        QCOMPARE(controller.GetTargetRevision(), revision);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void PaintUsesEachPhysicalPixelWithoutHiddenScaling()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        widget.resize(8, 8); // 状态文字在此图像外，独立核对实际绘制而非仅检查绘制矩阵。
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const auto source = fixture.Discover(QStringLiteral("/scene/display-pattern/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto rendered = widget.grab().toImage();
        const auto pixels = controller.GetFrame()->GetWhiteBackgroundPixels();
        QVERIFY(pixels.IsSuccess());
        QCOMPARE(rendered.width(), static_cast<int>(pixels.GetValue()->width));
        QCOMPARE(rendered.height(), static_cast<int>(pixels.GetValue()->height));
        QCOMPARE(rendered.pixelColor(0, 0), QColor(17, 29, 0, 255));
        QCOMPARE(rendered.pixelColor(1, 0), QColor(34, 29, 7, 255));
        QCOMPARE(rendered.pixelColor(0, 1), QColor(17, 58, 7, 255));
        QCOMPARE(rendered.pixelColor(1, 1), QColor(34, 58, 14, 255));
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(MapWidgetTests)
#include "MapWidgetTests.moc"
