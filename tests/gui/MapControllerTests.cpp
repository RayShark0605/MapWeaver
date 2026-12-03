#include "HeadlessTestMain.h"
#include "ConnectionAccessManager.h"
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
    void CloseReleasesTheAccessManagerOnlyOnce()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        auto accessManager = std::make_unique<ConnectionAccessManager>(QString(), fixture.runtime, fixture.session);
        int cancellations = 0;
        {
            MapController controller(fixture.runtime, fixture.session);
            controller.SetConnectionAccessManager(accessManager.get());
            connect(&controller, &MapController::NavigationCanceled, this, [&]
            {
                cancellations++;
                if (cancellations == 1)
                {
                    controller.PrepareClose();
                }
            });
            controller.PrepareClose();
            QCOMPARE(controller.GetWorkState(), MapWorkState::Closing);
            QCOMPARE(cancellations, 1);
            controller.PrepareClose();
            QCOMPARE(cancellations, 1);
            accessManager.reset(); // 与正式窗口相同：成员先于 QObject 子控制器销毁。
        }
        QCOMPARE(cancellations, 1);
        QVERIFY(fixture.Close());
    }
    void GeographicOnlyExtentWorksForAddAndFit()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto source = fixture.Discover(QStringLiteral("/gui/geographic-only/capabilities"));
        QVERIFY(source);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto instance = controller.GetScene()->layers.front().source->GetInstanceId();
        const auto firstGeneration = controller.GetGeneration();
        QVERIFY(controller.FitLayer(instance).IsSuccess());
        QVERIFY(QTest::qWaitFor([&] { return controller.GetGeneration() > firstGeneration; }, 5000));
        QVERIFY(WaitFrame(controller));
        const auto fittedGeneration = controller.GetGeneration();
        QVERIFY(controller.FitAllLayers().IsSuccess());
        QVERIFY(QTest::qWaitFor([&] { return controller.GetGeneration() > fittedGeneration; }, 5000));
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetWorkState(), MapWorkState::Ready);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void GlobalGeographicExtentFitsViewport_data()
    {
        QTest::addColumn<QSize>("logicalSize");
        QTest::addColumn<double>("ratio");
        QTest::addColumn<QString>("crsIdentifier");
        QTest::newRow("square") << QSize(240, 240) << 1.0 << QStringLiteral("CRS:84");
        QTest::newRow("tall") << QSize(200, 300) << 1.0 << QStringLiteral("CRS:84");
        QTest::newRow("wide") << QSize(360, 90) << 1.0 << QStringLiteral("CRS:84");
        QTest::newRow("odd-axes") << QSize(241, 241) << 1.0 << QStringLiteral("EPSG:4326");
        QTest::newRow("fractional-dpr") << QSize(241, 241) << 1.25 << QStringLiteral("CRS:84");
    }
    void GlobalGeographicExtentFitsViewport()
    {
        QFETCH(QSize, logicalSize);
        QFETCH(double, ratio);
        QFETCH(QString, crsIdentifier);
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto numPreviousRequests = fixture.Requests().size();
        const auto numPreviousMaps = fixture.RequestCount(QStringLiteral("/scene/global/map"));
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(logicalSize, ratio).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/global/capabilities"));
        QVERIFY(source);
        const auto selection = GuiFixture::Select(source, crsIdentifier.toStdString());
        const auto added = controller.AddLayer(selection);
        QVERIFY2(added.IsSuccess(), added.GetDiagnostic().c_str());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetWorkState(), MapWorkState::Ready);
        const auto explicitView = controller.MakeView(SelectedCrs(selection), {{-180.0, -90.0, 180.0, 90.0}});
        QVERIFY(explicitView.IsSuccess());
        QVERIFY(controller.ApplyView(*explicitView.GetValue()).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY(controller.FitLayer(controller.GetScene()->layers[0].source->GetInstanceId()).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY(controller.FitAllLayers().IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY(controller.SetViewport(logicalSize + QSize(61, 43), ratio).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY(controller.SetViewport(logicalSize + QSize(61, 43), ratio * 2.0).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto& grid = controller.GetScene()->view.grid;
        QCOMPARE(grid.transform[0], -180.0);
        QCOMPARE(grid.transform[3], 90.0);
        QCOMPARE(grid.transform[0] + grid.numColumns * grid.transform[1], 180.0);
        QCOMPARE(grid.transform[3] + grid.numRows * grid.transform[5], -90.0);
        QCOMPARE(grid.transform[1], -grid.transform[5]);
        QVERIFY(grid.numColumns <= static_cast<std::uint32_t>(controller.GetPhysicalSize().width()));
        QVERIFY(grid.numRows <= static_cast<std::uint32_t>(controller.GetPhysicalSize().height()));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/global/map")) - numPreviousMaps, 6u);
        const auto requests = fixture.Requests();
        for (auto requestIndex = numPreviousRequests; requestIndex < requests.size(); requestIndex++)
        {
            const auto& request = requests[requestIndex];
            if (request.value(QStringLiteral("route")).toString() == QStringLiteral("/scene/global/map"))
            {
                QCOMPARE(GuiFixture::QueryValue(request, QStringLiteral("BBOX")), crsIdentifier == QStringLiteral("CRS:84") ? QStringLiteral("-180,-90,180,90") : QStringLiteral("-90,-180,90,180"));
                QCOMPARE(GuiFixture::QueryValue(request, QStringLiteral("CRS")), crsIdentifier);
            }
        }
        const auto generation = controller.GetGeneration();
        const auto invalid = controller.MakeView(SelectedCrs(selection), {{-180.0, -91.0, 180.0, 91.0}});
        const auto rejected = invalid.IsSuccess() ? controller.ApplyView(*invalid.GetValue()) : invalid.GetStatus();
        QCOMPARE(rejected.GetCode(), StatusCode::OutsideDomain);
        QCOMPARE(controller.GetGeneration(), generation);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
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
        QCOMPARE(controller.GetScene()->layers[1].source->GetWmsSelection()->crsIdentifier, std::string("EPSG:4326"));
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
    void CrossCrsWarpFitsAndLateBoundsCannotOverrideNavigation()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(80, 60), 1.0).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        const auto target = fixture.Resolve("EPSG:3857");
        QVERIFY(source && target);
        const auto view = controller.MakeView(target, {{1113194.9079327357, 4000000, 1300000, 4200000}});
        QVERIFY(view.IsSuccess());
        QVERIFY(controller.ApplyView(*view.GetValue()).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QVERIFY(controller.AddLayer(GuiFixture::Select(source, "EPSG:4326")).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetWorkState(), MapWorkState::Ready);
        const auto instance = controller.GetScene()->layers[0].source->GetInstanceId();
        const auto generation = controller.GetGeneration();
        QVERIFY(controller.FitLayer(instance).IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
        {
            return controller.GetGeneration() > generation;
        }, 10000));
        QVERIFY(WaitFrame(controller));
        const auto fitted = controller.GetScene()->view;
        QVERIFY(fitted.grid.transform[0] <= 1113194.9079327357);
        QVERIFY(fitted.grid.transform[3] >= 6446275.841017161);
        QVERIFY(controller.FitAllLayers().IsSuccess());
        QVERIFY(controller.ApplyView(*view.GetValue()).IsSuccess());
        const auto newer = controller.GetGeneration();
        QVERIFY(WaitFrame(controller));
        QTest::qWait(150);
        QCOMPARE(controller.GetGeneration(), newer);
        QVERIFY(controller.GetTargetView()->grid.transform == view.GetValue()->grid.transform);
        QVERIFY(controller.Refresh().IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetFrame()->GetMetadata().layers[0].source->GetInstanceId(), instance);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void NavigationSupersedesBoundsWithoutBreakingCancel_data()
    {
        QTest::addColumn<bool>("pollBeforeCancel");
        QTest::newRow("immediate-same-call-stack") << false;
        QTest::newRow("late-bounds-during-network") << true;
    }
    void NavigationSupersedesBoundsWithoutBreakingCancel()
    {
        QFETCH(bool, pollBeforeCancel);
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(80, 60), 1.0).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/slow-layer/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto oldFrame = controller.GetFrame();
        const auto instance = controller.GetScene()->layers[0].source->GetInstanceId();
        auto view = controller.GetScene()->view;
        view.grid.transform[0] += view.grid.transform[1];
        // 前四个控制调用之间不泵事件，确保覆盖旧bounds句柄仍在GUI拥有者内的确定性分支。
        QVERIFY(controller.FitLayer(instance).IsSuccess());
        QVERIFY(controller.PreviewNavigation(view).IsSuccess());
        QVERIFY(controller.CommitNavigation().IsSuccess());
        if (pollBeforeCancel)
        {
            QTest::qWait(100);
            QCOMPARE(controller.GetWorkState(), MapWorkState::Loading);
        }
        QVERIFY(controller.Cancel().IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
        {
            return controller.GetWorkState() == MapWorkState::Canceled;
        }, 3000));
        QTest::qWait(1100);
        QCOMPARE(controller.GetWorkState(), MapWorkState::Canceled);
        QCOMPARE(controller.GetFrame(), oldFrame);
        QVERIFY(!controller.IsFrameCurrent());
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
        auto singular = target;
        singular.grid.transform[1] = 0;
        singular.grid.transform[2] = 0;
        QCOMPARE(controller.ApplyView(singular).GetCode(), StatusCode::InvalidArgument);
        QCOMPARE(controller.GetGeneration(), generation);
        QCOMPARE(controller.GetScene()->layers.size(), std::size_t(1));
        QCOMPARE(controller.GetScene()->layers[0].source->GetInstanceId(), originalInstance);
        QCOMPARE(controller.GetScene()->view.crs, target.crs);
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
        QCOMPARE(instance->GetWmsSelection()->source, first);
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
        QCOMPARE(controller.GetWorkStatus().GetCode(), StatusCode::PartialResult);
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
        QVERIFY(!controller.GetWorkStatus().IsSuccess());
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
    void EmptyRefreshKeepsExplicitOldFrameAndCanRetry()
    {
        GuiFixture fixture;
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/empty-on-refresh/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(controller));
        const auto original = controller.GetFrame();
        QVERIFY(controller.Refresh().IsSuccess());
        QTRY_COMPARE_WITH_TIMEOUT(controller.GetWorkState(), MapWorkState::Failed, 5000);
        QCOMPARE(controller.GetWorkStatus().GetCode(), StatusCode::UnexpectedResponse);
        QVERIFY(controller.GetStatusText().contains(QStringLiteral("空")));
        QVERIFY(controller.GetStatusText().contains(QStringLiteral("刷新")));
        QVERIFY(controller.GetStatusText().contains(QStringLiteral("旧图")));
        QCOMPARE(controller.GetFrame(), original);
        QVERIFY(!controller.IsFrameCurrent());
        QVERIFY(controller.Refresh().IsSuccess());
        QTRY_COMPARE_WITH_TIMEOUT(controller.GetWorkState(), MapWorkState::Failed, 5000);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/empty-on-refresh/map")), 3U);
        controller.PrepareClose();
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
MAPWEAVER_HEADLESS_TEST_MAIN(MapControllerTests)
#include "MapControllerTests.moc"
