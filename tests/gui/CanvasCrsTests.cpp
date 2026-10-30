#include "HeadlessTestMain.h"
#include "MapController.h"
#include "MapWidget.h"
#include "GuiFixture.h"
#include <thread>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;
namespace
{
bool WaitCanvasFrame(MapController& controller)
{
    return QTest::qWaitFor([&]
                           {
                               return controller.IsFrameCurrent() && controller.GetWorkState() != MapWorkState::Loading;
                           },
                           5000);
}
}
class CanvasCrsTests final : public QObject
{
    Q_OBJECT
  private slots:
    void EmptyCanvasCrsNeedsNoExtentAndFirstLayerKeepsIt()
    {
        GuiFixture fixture;
        const auto mercator = fixture.Resolve("EPSG:3857");
        QVERIFY(mercator);
        MapController controller(fixture.runtime, fixture.session);
        controller.SetViewport(QSize(80, 60), 1.0);
        bool completed = false;
        connect(&controller, &MapController::CanvasCrsChangeFinished, this, [&](std::uint64_t, const Status& status)
                {
                    completed = status.IsSuccess();
                });
        const auto requested = controller.RequestCanvasCrs(mercator);
        QVERIFY(requested.IsSuccess());
        QVERIFY(!completed);
        QTRY_VERIFY_WITH_TIMEOUT(completed, 5000);
        QCOMPARE(controller.GetCanvasCrs(), mercator);
        QVERIFY(!controller.GetScene());
        QCOMPARE(controller.GetGeneration(), 0u);
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitCanvasFrame(controller));
        QCOMPARE(controller.GetScene()->view.crs, mercator);
        QCOMPARE(controller.GetFrame()->GetMetadata().view.crs, mercator);
        QCOMPARE(controller.GetWorkState(), MapWorkState::Ready);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void CanvasCrsChangePreservesViewAndSourceRequests()
    {
        GuiFixture fixture;
        MapController controller(fixture.runtime, fixture.session);
        controller.SetViewport(QSize(80, 60), 1.0);
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        const auto mercator = fixture.Resolve("EPSG:3857");
        QVERIFY(source && mercator);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitCanvasFrame(controller));
        const auto focused = controller.MakeView(controller.GetCanvasCrs(), {{12, 42, 14, 44}});
        QVERIFY(focused.IsSuccess());
        QVERIFY(controller.ApplyView(*focused.GetValue()).IsSuccess());
        QVERIFY(WaitCanvasFrame(controller));
        const auto instance = controller.GetScene()->layers.front().source;
        bool completed = false;
        connect(&controller, &MapController::CanvasCrsChangeFinished, this, [&](std::uint64_t, const Status& status)
                {
                    completed = status.IsSuccess();
                });
        QVERIFY(controller.RequestCanvasCrs(mercator).IsSuccess());
        QVERIFY(!completed);
        QTRY_VERIFY_WITH_TIMEOUT(completed, 5000);
        QCOMPARE(controller.GetScene()->layers.front().source, instance);
        QVERIFY(WaitCanvasFrame(controller));
        const auto& grid = controller.GetScene()->view.grid;
        QVERIFY(grid.transform[0] > 1000000.0);
        QVERIFY(grid.transform[0] + grid.numColumns * grid.transform[1] < 1800000.0);
        const auto generation = controller.GetGeneration();
        completed = false;
        QVERIFY(controller.RequestCanvasCrs(mercator).IsSuccess());
        QVERIFY(!completed);
        QTRY_VERIFY_WITH_TIMEOUT(completed, 5000);
        QCOMPARE(controller.GetGeneration(), generation);
        for (const auto& request : fixture.Requests())
        {
            if (request.value(QStringLiteral("route")).toString() == QStringLiteral("/scene/red/map"))
            {
                QCOMPARE(GuiFixture::QueryValue(request, QStringLiteral("CRS")), QStringLiteral("CRS:84"));
            }
        }
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void LateCrsBoundsCannotOverrideNavigationResizeOrCancel()
    {
        GuiFixture fixture;
        MapController controller(fixture.runtime, fixture.session);
        controller.SetViewport(QSize(80, 60), 1.0);
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        const auto mercator = fixture.Resolve("EPSG:3857");
        QVERIFY(source && mercator);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitCanvasFrame(controller));
        const auto original = controller.GetCanvasCrs();
        for (int scenario = 0; scenario < 3; scenario++)
        {
            bool finished = false;
            Status result = Status::Ok();
            const auto connection = connect(&controller, &MapController::CanvasCrsChangeFinished, this, [&](std::uint64_t, const Status& status)
                                            {
                                                result = status;
                                                finished = true;
                                            });
            const auto requested = controller.RequestCanvasCrs(mercator);
            QVERIFY(requested.IsSuccess());
            if (scenario == 1)
            {
                // 核心可先完成，但GUI事件尚未派发；仍须服从新的尺寸意图。
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                QVERIFY(controller.SetViewport(QSize(82, 62), 1.0).IsSuccess());
            }
            else if (scenario == 0)
            {
                auto view = *controller.GetTargetView();
                view.grid.transform[0] += 0.25;
                QVERIFY(controller.PreviewNavigation(view).IsSuccess());
                QVERIFY(controller.CommitNavigation().IsSuccess());
            }
            else
            {
                QVERIFY(controller.CancelCanvasCrsChange(*requested.GetValue()).IsSuccess());
            }
            QTRY_VERIFY_WITH_TIMEOUT(finished, 5000);
            QVERIFY(!result.IsSuccess());
            QCOMPARE(controller.GetCanvasCrs(), original);
            disconnect(connection);
            QVERIFY(WaitCanvasFrame(controller));
        }
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void CrossCrsOldFrameCannotMasqueradeAsCurrent()
    {
        GuiFixture fixture;
        MapController controller(fixture.runtime, fixture.session);
        MapWidget widget(&controller);
        controller.SetViewport(QSize(80, 60), 1.0);
        const auto source = fixture.Discover(QStringLiteral("/scene/slow-layer/capabilities"));
        const auto mercator = fixture.Resolve("EPSG:3857");
        QVERIFY(source && mercator);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitCanvasFrame(controller));
        const auto oldFrame = controller.GetFrame();
        QVERIFY(controller.RequestCanvasCrs(mercator).IsSuccess());
        QTRY_COMPARE_WITH_TIMEOUT(controller.GetCanvasCrs(), mercator, 5000);
        QCOMPARE(controller.GetFrame(), oldFrame);
        QVERIFY(!controller.IsFrameCurrent());
        QVERIFY(!controller.CanPreviewFrame());
        QVERIFY(widget.GetPresentation().image.isNull());
        QVERIFY(WaitCanvasFrame(controller));
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(CanvasCrsTests)
#include "CanvasCrsTests.moc"
