#include "MapController.h"
#include "MapLayerModel.h"
#include "ServiceBrowserModel.h"
#include "GuiFixture.h"
#include <chrono>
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
std::shared_ptr<const CrsSnapshot> SelectedCrs(const WmsLayerSelection& selection)
{
    for (const auto& candidate : selection.source->GetCrsCandidates())
    {
        if (candidate.identifier == selection.crsIdentifier)
        {
            return candidate.crs;
        }
    }
    return {};
}
} // namespace

class MapControllerTests final : public QObject
{
    Q_OBJECT
private slots:
    void FirstLayerSetsTargetOnlyWhenEmpty()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        const auto first = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        const auto second = fixture.Discover(QStringLiteral("/scene/blue/capabilities"));
        QVERIFY(first && second);
        const auto selected = GuiFixture::Select(first);
        const auto added = controller.AddLayer(selected);
        QVERIFY2(added.IsSuccess(), added.GetDiagnostic().c_str());
        QVERIFY(controller.GetScene());
        QCOMPARE(controller.GetScene()->view.crs, SelectedCrs(selected));
        QVERIFY((controller.GetScene()->view.grid.transform == std::array<double, 6>{{10.0, 0.25, 0.0, 50.0, 0.0, -0.25}}));
        QVERIFY(WaitFrame(controller));
        const auto white = controller.GetFrame()->GetWhiteBackgroundPixels();
        QVERIFY(white.IsSuccess());
        const auto pixels = static_cast<const std::uint8_t*>(white.GetValue()->data);
        QCOMPARE(pixels[0], std::uint8_t(255));
        QCOMPARE(pixels[1], std::uint8_t(187));
        QCOMPARE(pixels[2], std::uint8_t(187));
        QCOMPARE(pixels[3], std::uint8_t(255));
        const auto target = controller.GetScene()->view.crs;
        const auto secondAdded = controller.AddLayer(GuiFixture::Select(second, "EPSG:4326"));
        QVERIFY2(secondAdded.IsSuccess(), secondAdded.GetDiagnostic().c_str());
        QCOMPARE(controller.GetScene()->view.crs, target);
        QCOMPARE(controller.GetScene()->layers[1].source->GetSelection().crsIdentifier, std::string("EPSG:4326"));
        QVERIFY(WaitFrame(controller));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 2u);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/blue/map")), 1u);
        for (const auto& request : fixture.Requests())
        {
            if (request.value(QStringLiteral("route")).toString() == QStringLiteral("/scene/blue/map"))
            {
                QCOMPARE(GuiFixture::QueryValue(request, QStringLiteral("BBOX")), QStringLiteral("20,10,50,70"));
            }
        }
        const auto firstInstance = controller.GetScene()->layers[0].source->GetInstanceId();
        QVERIFY(controller.AddLayer(selected).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY(controller.GetScene()->layers[2].source->GetInstanceId() != firstInstance);
        QCOMPARE(controller.GetScene()->view.crs, target);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void UnknownExtentNeedsExplicitInput()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        const auto selection = GuiFixture::Select(source, "EPSG:32650");
        const auto rejected = controller.AddLayer(selection);
        QCOMPARE(rejected.GetCode(), StatusCode::NotReady);
        QVERIFY(!controller.GetScene());
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 0u);
        const auto view = controller.MakeView(SelectedCrs(selection), {{500000.0, 3200000.0, 500240.0, 3200120.0}});
        QVERIFY(view.IsSuccess());
        QVERIFY(controller.ApplyView(*view.GetValue()).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetWorkState(), MapWorkState::Empty);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 0u);
        QVERIFY(controller.AddLayer(selection).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 1u);
        QCOMPARE(GuiFixture::QueryValue(fixture.Requests().back(), QStringLiteral("CRS")), QStringLiteral("EPSG:32650"));
        QCOMPARE(GuiFixture::QueryValue(fixture.Requests().back(), QStringLiteral("BBOX")), QStringLiteral("500000,3200000,500240,3200120"));
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void RejectedSceneKeepsInstancesAndTarget()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto generation = controller.GetGeneration();
        const auto target = controller.GetScene()->view;
        const auto frame = controller.GetFrame();
        const auto originalInstance = controller.GetScene()->layers[0].source->GetInstanceId();
        const auto rejected = controller.AddLayer(GuiFixture::Select(source, "EPSG:32650"));
        QCOMPARE(rejected.GetCode(), StatusCode::RequiresClientWarp);
        QCOMPARE(controller.GetGeneration(), generation);
        QCOMPARE(controller.GetScene()->layers.size(), std::size_t(1));
        QCOMPARE(controller.GetScene()->layers[0].source->GetInstanceId(), originalInstance);
        QCOMPARE(controller.GetScene()->view.crs, target.crs);
        const auto different = controller.MakeView(SelectedCrs(GuiFixture::Select(source, "EPSG:32650")), {{500000.0, 3200000.0, 500240.0, 3200120.0}});
        QVERIFY(different.IsSuccess());
        QCOMPARE(controller.ApplyView(*different.GetValue()).GetCode(), StatusCode::RequiresClientWarp);
        QCOMPARE(controller.GetTargetView()->crs, target.crs);
        QVERIFY(controller.GetTargetView()->grid.transform == target.grid.transform);
        QCOMPARE(controller.GetFrame(), frame);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 1u);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void LayerOperationsAndFullExtentIncludeHidden()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapLayerModel layers(&controller);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source, "CRS:84", 3)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto childInstance = controller.GetScene()->layers[0].source->GetInstanceId();
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto parentInstance = controller.GetScene()->layers[1].source->GetInstanceId();
        QCOMPARE(layers.rowCount(), 2);
        QCOMPARE(layers.GetInstanceId(layers.index(0, 0)), parentInstance);
        QVERIFY(layers.setData(layers.index(0, 0), Qt::Unchecked, Qt::CheckStateRole));
        QVERIFY(WaitFrame(controller));
        QVERIFY(!controller.GetScene()->layers[1].isVisible);
        QVERIFY(controller.FitLayer(childInstance).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY((controller.GetScene()->view.grid.transform == std::array<double, 6>{{12.0, 0.2, 0.0, 45.0, 0.0, -0.2}}));
        const auto before = fixture.RequestCount(QStringLiteral("/scene/red/map"));
        QVERIFY(controller.FitAllLayers().IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY((controller.GetScene()->view.grid.transform == std::array<double, 6>{{10.0, 0.25, 0.0, 50.0, 0.0, -0.25}}));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), before + 1);
        QCOMPARE(GuiFixture::QueryValue(fixture.Requests().back(), QStringLiteral("LAYERS")), QStringLiteral("child"));
        QVERIFY(controller.MoveLayer(childInstance, 1).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(layers.GetInstanceId(layers.index(0, 0)), childInstance);
        QVERIFY(controller.RemoveLayer(childInstance).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetWorkState(), MapWorkState::Empty);
        QCOMPARE(controller.GetFrame()->GetMetadata().completeness, FrameCompleteness::Empty);
        QVERIFY(controller.RemoveLayer(parentInstance).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(layers.rowCount(), 0);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void RefreshFetchesNewReadAndCancelCannotPublish()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/refresh/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return fixture.RequestCount(QStringLiteral("/scene/refresh/map")) == 1;
                                },
                                5000));
        const auto oldGeneration = controller.GetGeneration();
        QVERIFY(controller.Refresh().IsSuccess());
        QVERIFY(controller.GetGeneration() > oldGeneration);
        QVERIFY(WaitFrame(controller));
        const auto frame = controller.GetFrame();
        const auto pixels = frame->GetWhiteBackgroundPixels();
        QVERIFY(pixels.IsSuccess());
        const auto values = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
        QCOMPARE(values[0], std::uint8_t(0));
        QCOMPARE(values[2], std::uint8_t(255));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/refresh/map")), 2u);
        const auto held = fixture.Discover(QStringLiteral("/scene/held/capabilities"));
        QVERIFY(held);
        QVERIFY(controller.AddLayer(GuiFixture::Select(held)).IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return fixture.RequestCount(QStringLiteral("/scene/held/map")) == 1;
                                },
                                5000));
        QVERIFY(controller.Cancel().IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return controller.GetWorkState() == MapWorkState::Canceled;
                                },
                                5000));
        QCOMPARE(controller.GetFrame(), frame);
        QVERIFY(!controller.IsFrameCurrent());
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void FullExtentNeverSilentlyOmitsUnlocatedHiddenLayer()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        const auto located = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        const auto unlocated = fixture.Discover(QStringLiteral("/scene/noextent/capabilities"));
        QVERIFY(located && unlocated);
        QVERIFY(controller.AddLayer(GuiFixture::Select(located)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY(controller.AddLayer(GuiFixture::Select(unlocated)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY(controller.SetLayerVisible(controller.GetScene()->layers.back().source->GetInstanceId(), false).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto generation = controller.GetGeneration();
        QCOMPARE(controller.FitAllLayers().GetCode(), StatusCode::NotReady);
        QCOMPARE(controller.GetGeneration(), generation);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void DiscoveryUpdatesNeverReplaceLoadedInstances()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        ServiceBrowserModel browser;
        MapController controller(fixture.runtime, fixture.session, &browser);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        ConnectionRecord connection;
        connection.id = QUuid::createUuid();
        connection.name = QStringLiteral("可编辑连接");
        connection.url = fixture.Url(QStringLiteral("/scene/red/capabilities"));
        controller.UpdateConnections({connection});
        QVERIFY(controller.DiscoverConnection(connection.id).IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return browser.GetSource(connection.id) != nullptr;
                                },
                                5000));
        const auto first = browser.GetSource(connection.id);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 0u);
        QVERIFY(controller.AddLayer(GuiFixture::Select(first)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto instance = controller.GetScene()->layers[0].source;
        connection.url = fixture.Url(QStringLiteral("/scene/blue/capabilities"));
        controller.UpdateConnections({connection});
        QVERIFY(controller.DiscoverConnection(connection.id).IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return browser.GetSource(connection.id) != nullptr;
                                },
                                5000));
        QVERIFY(browser.GetSource(connection.id) != first);
        QCOMPARE(controller.GetScene()->layers[0].source, instance);
        QCOMPARE(instance->GetSelection().source, first);
        controller.UpdateConnections({});
        QCOMPARE(controller.GetScene()->layers[0].source, instance);
        QVERIFY(controller.Refresh().IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 2u);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/blue/map")), 0u);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void ViewportUsesPhysicalGridAndZeroSizeNeverRequests()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(160, 80), 1.25).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetScene()->view.grid.numColumns, std::uint32_t(200));
        QCOMPARE(controller.GetScene()->view.grid.numRows, std::uint32_t(100));
        const auto generation = controller.GetGeneration();
        QVERIFY(controller.SetViewport(QSize(0, 0), 1.25).IsSuccess());
        QCOMPARE(controller.Refresh().GetCode(), StatusCode::NotReady);
        QCOMPARE(controller.GetGeneration(), generation);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 1u);
        QVERIFY(controller.SetViewport(QSize(80, 40), 2.0).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetScene()->view.grid.numColumns, std::uint32_t(160));
        QCOMPARE(controller.GetScene()->view.grid.numRows, std::uint32_t(80));
        QVERIFY((controller.GetScene()->view.grid.transform == std::array<double, 6>{{25.0, 0.1875, 0.0, 42.5, 0.0, -0.1875}}));
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void PartialAndFailedFramesKeepTheirRealStatus()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        MapLayerModel layers(&controller);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        const auto good = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        const auto bad = fixture.Discover(QStringLiteral("/scene/bad/capabilities"));
        QVERIFY(good && bad);
        QVERIFY(controller.AddLayer(GuiFixture::Select(good)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto goodInstance = controller.GetScene()->layers[0].source->GetInstanceId();
        QVERIFY(controller.AddLayer(GuiFixture::Select(bad)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetWorkState(), MapWorkState::Partial);
        QVERIFY(controller.IsFrameCurrent());
        const auto partial = controller.GetFrame();
        QVERIFY(layers.data(layers.index(0, 0), Qt::ToolTipRole).toString().contains(QStringLiteral("失败")));
        QVERIFY(layers.data(layers.index(0, 0), Qt::ToolTipRole).toString().contains(QString::fromStdString(partial->GetMetadata().layers[1].status.GetDiagnostic()).toHtmlEscaped()));
        QVERIFY(controller.SetLayerVisible(goodInstance, false).IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return controller.GetWorkState() == MapWorkState::Failed;
                                },
                                5000));
        QCOMPARE(controller.GetFrame(), partial);
        QVERIFY(!controller.IsFrameCurrent());
        QVERIFY(controller.GetStatusText().contains(QStringLiteral("失败")));
        QVERIFY(controller.GetStatusText().contains(QStringLiteral("旧图")));
        QVERIFY(controller.RemoveLayer(controller.GetScene()->layers[1].source->GetInstanceId()).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetWorkState(), MapWorkState::Empty);
        controller.PrepareClose();
        QCOMPARE(controller.Refresh().GetCode(), StatusCode::Closed);
        QVERIFY(fixture.Close());
    }
    void CompletedButUndeliveredFrameCanStillBeCanceled()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto original = controller.GetFrame();
        QVERIFY(controller.Refresh().IsSuccess());
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (fixture.session->GetState().numActiveTasks != 0 && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1)); // 刻意不运行GUI事件。
        }
        QCOMPARE(fixture.session->GetState().numActiveTasks, std::uint32_t(0));
        QCOMPARE(controller.GetWorkState(), MapWorkState::Loading);
        QVERIFY(controller.Cancel().IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return controller.GetWorkState() != MapWorkState::Loading;
                                },
                                5000));
        QCOMPARE(controller.GetWorkState(), MapWorkState::Canceled);
        QCOMPARE(controller.GetFrame(), original);
        QVERIFY(!controller.IsFrameCurrent());
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void RejectedDiscoveryDoesNotCancelPendingNavigation()
    {
        BudgetLimits limits;
        limits.numTasks = 1;
        limits.numSessionTasks = 1;
        GuiFixture fixture(limits);
        QVERIFY(fixture.session);
        ServiceBrowserModel browser;
        MapController controller(fixture.runtime, fixture.session, &browser);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return fixture.session->GetState().numActiveTasks == 0;
                                },
                                5000));
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return fixture.session->GetState().numActiveTasks == 0;
                                },
                                5000));
        ConnectionRecord first;
        first.id = QUuid::createUuid();
        first.name = QStringLiteral("慢能力");
        first.url = fixture.Url(QStringLiteral("/wms/slow-capabilities"));
        auto second = first;
        second.id = QUuid::createUuid();
        second.name = QStringLiteral("另一能力");
        second.url = fixture.Url(QStringLiteral("/scene/blue/capabilities"));
        controller.UpdateConnections({first, second});
        QVERIFY(controller.DiscoverConnection(first.id).IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return fixture.RequestCount(QStringLiteral("/wms/slow-capabilities")) == 1;
                                },
                                5000));
        auto preview = *controller.GetTargetView();
        preview.grid.transform[0] += 1.0;
        QVERIFY(controller.PreviewNavigation(preview).IsSuccess());
        QCOMPARE(controller.DiscoverConnection(second.id).GetCode(), StatusCode::QueueFull);
        QVERIFY(controller.HasPendingNavigation());
        QVERIFY(controller.GetTargetView()->grid.transform == preview.grid.transform);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/blue/capabilities")), 0u);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 1u);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
};
QTEST_MAIN(MapControllerTests)
#include "MapControllerTests.moc"
