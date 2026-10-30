#include "HeadlessTestMain.h"
#include "GuiFixture.h"
#include "MainWindow.h"
#include "MapController.h"
#include "MapLayerModel.h"
#include "CrsSelectionDialog.h"
#include "CrsWorkflow.h"
#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

namespace
{
bool WaitFrame(MapController& controller)
{
    return QTest::qWaitFor([&]
    {
        return controller.IsFrameCurrent() && controller.GetWorkState() != MapWorkState::Loading;
    }, 10000);
}
}

class ReprojectionWorkflowTests final : public QObject
{
    Q_OBJECT
private slots:
    void PartialApproximateTilesKeepVisibleQualityNotice()
    {
        GuiFixture fixture(BudgetLimits(), CoordinateOperationPolicy::BestAvailable);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(6, 4), 1.0).IsSuccess());
        const auto target = fixture.Resolve("EPSG:4326");
        QVERIFY(target);
        QVERIFY(controller.RequestCanvasCrs(target).IsSuccess());
        QTRY_COMPARE_WITH_TIMEOUT(controller.GetCanvasCrs(), target, 5000);
        const auto source = fixture.Discover(QStringLiteral("/scene/cgcs2000-limited-fail/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source, "EPSG:4490")).IsSuccess());
        QVERIFY(WaitFrame(controller));
        QCOMPARE(controller.GetWorkState(), MapWorkState::Partial);
        const auto frame = controller.GetFrame();
        QVERIFY(frame->GetMetadata().numContributingLayers > 0);
        const auto& layer = frame->GetMetadata().layers[0];
        QVERIFY(!layer.acquired);
        QVERIFY(!layer.status.IsSuccess());
        QVERIFY(layer.processing && layer.processing->hasCoverage);
        QVERIFY(layer.processing->coverageKind != CoverageKind::NoCoverage);
        QVERIFY(layer.processing->operation.isBallpark);
        QVERIFY(controller.GetStatusText().contains(QStringLiteral("近似重投影")));
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void LoadedCgcs2000SwitchesViaDialogAndKeepsSource()
    {
        GuiFixture fixture(BudgetLimits(), CoordinateOperationPolicy::BestAvailable);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        window.show();
        const auto controller = window.findChild<MapController*>();
        const auto layers = window.findChild<MapLayerModel*>();
        const auto source = fixture.Discover(QStringLiteral("/scene/cgcs2000/capabilities"));
        QVERIFY(source);
        QVERIFY(controller->AddLayer(GuiFixture::Select(source, "EPSG:4490")).IsSuccess());
        QVERIFY(WaitFrame(*controller));
        QCOMPARE(controller->GetCanvasCrs()->GetDefinition().text, std::string("EPSG:4490"));
        QVERIFY(!controller->GetStatusText().contains(QStringLiteral("近似")));
        const auto instance = controller->GetScene()->layers.front().source;
        QVERIFY(mapweaver_test::ChangeCanvasCrs(window, QStringLiteral("EPSG:4326")));
        QVERIFY(WaitFrame(*controller));
        QCOMPARE(controller->GetCanvasCrs()->GetDefinition().text, std::string("EPSG:4326"));
        QCOMPARE(controller->GetScene()->layers.front().source, instance);
        QVERIFY(controller->GetFrame()->GetMetadata().layers[0].processing->operation.isBallpark);
        QVERIFY(controller->GetStatusText().contains(QStringLiteral("近似重投影")));
        QVERIFY(window.findChild<QLabel*>(QStringLiteral("mapStatus"))->text().contains(QStringLiteral("精度未知")));
        const auto information = layers->data(layers->index(0, 0), Qt::UserRole).toString();
        QVERIFY(information.contains(QStringLiteral("近似")));
        QVERIFY(information.contains(QStringLiteral("EPSG:4490")));
        QVERIFY(information.contains(QStringLiteral("EPSG:4326")));
        QVERIFY(controller->Refresh().IsSuccess());
        QVERIFY(WaitFrame(*controller));
        QVERIFY(controller->GetStatusText().contains(QStringLiteral("近似重投影")));
        const auto generation = controller->GetGeneration();
        window.findChild<QAction*>(QStringLiteral("fullExtent"))->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(controller->GetGeneration() > generation && controller->IsFrameCurrent(), 10000);
        QVERIFY(controller->GetStatusText().contains(QStringLiteral("近似重投影")));
        QVERIFY(mapweaver_test::ChangeCanvasCrs(window, QStringLiteral("EPSG:4490")));
        QVERIFY(WaitFrame(*controller));
        QVERIFY(!controller->GetStatusText().contains(QStringLiteral("近似重投影")));
        for (const auto& request : fixture.Requests())
        {
            if (request.value(QStringLiteral("route")).toString() == QStringLiteral("/scene/cgcs2000/map"))
            {
                QCOMPARE(GuiFixture::QueryValue(request, QStringLiteral("SRS")), QStringLiteral("EPSG:4490"));
            }
        }
        QVERIFY(QApplication::activeModalWidget() == nullptr);
        window.close();
        QVERIFY(fixture.Close());
    }
    void PreselectedCanvasAndCanceledRefreshKeepQualityIdentity()
    {
        GuiFixture fixture(BudgetLimits(), CoordinateOperationPolicy::BestAvailable);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        window.show();
        const auto controller = window.findChild<MapController*>();
        QVERIFY(mapweaver_test::ChangeCanvasCrs(window, QStringLiteral("EPSG:4326")));
        QVERIFY(!controller->GetTargetView());
        const auto source = fixture.Discover(QStringLiteral("/scene/cgcs2000/capabilities"));
        QVERIFY(source);
        QVERIFY(controller->AddLayer(GuiFixture::Select(source, "EPSG:4490")).IsSuccess());
        QVERIFY(WaitFrame(*controller));
        QCOMPARE(controller->GetCanvasCrs()->GetDefinition().text, std::string("EPSG:4326"));
        QVERIFY(controller->GetStatusText().contains(QStringLiteral("近似重投影")));
        const auto frame = controller->GetFrame();
        QVERIFY(controller->Refresh().IsSuccess());
        QVERIFY(controller->Cancel().IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->GetWorkState() != MapWorkState::Loading, 5000);
        QCOMPARE(controller->GetFrame(), frame);
        QVERIFY(!controller->IsFrameCurrent());
        QVERIFY(controller->GetStatusText().contains(QStringLiteral("旧图近似重投影")));
        QVERIFY(controller->Refresh().IsSuccess());
        QVERIFY(WaitFrame(*controller));
        QVERIFY(controller->GetStatusText().contains(QStringLiteral("近似重投影")));
        window.close();
        QVERIFY(fixture.Close());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(ReprojectionWorkflowTests)
#include "ReprojectionWorkflowTests.moc"
