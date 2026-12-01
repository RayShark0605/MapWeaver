#include "ModelIndexes.h"
#include "HeadlessTestMain.h"
#include "MainWindow.h"
#include "MapController.h"
#include "MapLayerModel.h"
#include "MapWidget.h"
#include "MapViewDialog.h"
#include "CrsSelectionDialog.h"
#include <QPlainTextEdit>
#include "ServiceBrowserModel.h"
#include "GuiFixture.h"
#include <QAction>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QDialogButtonBox>
#include <QMimeData>
#include <QMenu>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QTemporaryDir>
#include <QTreeView>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

namespace
{
ConnectionRecord SaveConnection(const GuiFixture& fixture, const QString& configPath, const QString& route, std::vector<CrsAliasBinding> aliases = {})
{
    ConnectionRecord connection;
    connection.id = QUuid::createUuid();
    connection.name = QStringLiteral("正式窗口夹具");
    connection.url = fixture.Url(route);
    connection.crsAliases = std::move(aliases);
    ConnectionStore store;
    if (!store.Load(configPath).IsSuccess() || !store.AddConnection(connection).IsSuccess() || !store.Save().IsSuccess())
    {
        return {};
    }
    return connection;
}
bool WaitFrame(MapController& controller)
{
    return QTest::qWaitFor([&]
                           {
                               const auto frame = controller.GetFrame();
                               return frame && frame->GetMetadata().generation == controller.GetGeneration() && controller.GetWorkState() != MapWorkState::Loading;
                           },
                           10000);
}
QModelIndex ExpandToParent(QTreeView& view, ServiceBrowserModel& model)
{
    const auto root = model.index(0, 0);
    view.expand(mapweaver_test::MapIndexToView(view, root));
    const auto connection = model.index(0, 0, root);
    if (model.canFetchMore(connection))
    {
        model.fetchMore(connection);
    }
    view.expand(mapweaver_test::MapIndexToView(view, connection));
    const auto group = model.index(0, 0, connection);
    if (model.canFetchMore(group))
    {
        model.fetchMore(group);
    }
    view.expand(mapweaver_test::MapIndexToView(view, group));
    const auto parent = model.index(0, 0, group);
    view.scrollTo(mapweaver_test::MapIndexToView(view, parent));
    view.doItemsLayout();
    return parent;
}
} // namespace

class WindowMapTests final : public QObject
{
    Q_OBJECT
private slots:
    void NavigationToolsUseClickZoomAndMiddlePan()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto source = fixture.Discover(QStringLiteral("/gui/single/capabilities"));
        QVERIFY(source);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        window.show();
        const auto controller = window.findChild<MapController*>(QStringLiteral("mapController"));
        const auto map = window.findChild<MapWidget*>(QStringLiteral("mapArea"));
        QVERIFY(controller && map);
        QVERIFY(controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(*controller));
        const auto generation = controller->GetGeneration();
        const auto zoom = window.findChild<QAction*>(QStringLiteral("zoomIn"));
        QVERIFY(zoom && zoom->isEnabled());
        zoom->trigger();
        QCOMPARE(controller->GetGeneration(), generation); // QGIS放大工具先切换模式，不立即缩放中心。
        const auto center = map->rect().center();
        QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, center);
        QVERIFY(controller->GetGeneration() > generation);
        QVERIFY(WaitFrame(*controller));
        const auto original = controller->GetTargetView()->grid.transform;
        QTest::mousePress(map, Qt::MiddleButton, Qt::NoModifier, center);
        QTest::mouseMove(map, center + QPoint(30, 20));
        QTest::mouseRelease(map, Qt::MiddleButton, Qt::NoModifier, center + QPoint(30, 20));
        QVERIFY(controller->GetTargetView()->grid.transform != original);
        QVERIFY(WaitFrame(*controller));
        const auto coordinates = window.findChild<QLabel*>(QStringLiteral("mapCoordinates"));
        QVERIFY(coordinates);
        QTest::mouseMove(map, center + QPoint(2, 2));
        QVERIFY(coordinates->text().contains(QLatin1Char(',')));
        window.close();
        QVERIFY(fixture.Close());
    }
    void LayerDragReordersSceneInsteadOfDuplicatingSources()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto source = fixture.Discover(QStringLiteral("/gui/single/capabilities"));
        QVERIFY(source);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        window.show();
        const auto controller = window.findChild<MapController*>(QStringLiteral("mapController"));
        const auto layers = window.findChild<MapLayerModel*>(QStringLiteral("mapLayerModel"));
        QVERIFY(controller && layers);
        QVERIFY(controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(*controller));
        QVERIFY(controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(*controller));
        const auto topInstance = layers->GetInstanceId(layers->index(0, 0));
        const std::unique_ptr<QMimeData> mime(layers->mimeData({layers->index(0, 0)}));
        QVERIFY(mime);
        QVERIFY(layers->dropMimeData(mime.get(), Qt::MoveAction, 2, 0, {}));
        QCOMPARE(layers->rowCount(), 2);
        QCOMPARE(layers->GetInstanceId(layers->index(1, 0)), topInstance);
        QVERIFY(WaitFrame(*controller));
        window.close();
        QVERIFY(fixture.Close());
    }
    void ParameterDialogAddsExplicitCrsWithoutFormatTree()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const auto connection = SaveConnection(fixture, path, QStringLiteral("/scene/plain/capabilities"));
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        const auto browser = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const auto model = window.findChild<ServiceBrowserModel*>(QStringLiteral("serviceBrowserModel"));
        const auto controller = window.findChild<MapController*>(QStringLiteral("mapController"));
        QVERIFY(browser && model && controller);
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, model->index(0, 0, model->index(0, 0))));
        window.findChild<QAction*>(QStringLiteral("discoverConnection"))->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(model->GetSource(connection.id) != nullptr, 10000);
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, ExpandToParent(*browser, *model)));
        const auto options = window.findChild<QAction*>(QStringLiteral("layerOptions"));
        QVERIFY(options && options->isEnabled());
        bool accepted = false;
        QTimer::singleShot(0, &window, [&]
        {
            const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog)
            {
                return;
            }
            const auto format = dialog->findChild<QComboBox*>(QStringLiteral("layerFormat"));
            const auto crs = dialog->findChild<QComboBox*>(QStringLiteral("layerRequestCrs"));
            if (format && crs && format->currentData().toString() == QStringLiteral("image/png"))
            {
                crs->setCurrentIndex(crs->findData(QStringLiteral("EPSG:4326")));
                dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                accepted = dialog->result() == QDialog::Accepted;
            }
            else
            {
                dialog->reject();
            }
        });
        options->trigger();
        QVERIFY(accepted);
        QVERIFY(WaitFrame(*controller));
        QCOMPARE(controller->GetScene()->layers.front().source->GetWmsSelection()->crsIdentifier, std::string("EPSG:4326"));
        QCOMPARE(controller->GetScene()->layers.front().source->GetWmsSelection()->format, std::string("image/png"));
        window.close();
        QVERIFY(fixture.Close());
    }
    void AllAddPathsUseExactSelection()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const auto connection = SaveConnection(fixture, path, QStringLiteral("/gui/single/capabilities"));
        QVERIFY(!connection.id.isNull());
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>(QStringLiteral("mapController"));
        QVERIFY(controller);
        const auto browser = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const auto model = window.findChild<ServiceBrowserModel*>(QStringLiteral("serviceBrowserModel"));
        const auto map = window.findChild<MapWidget*>(QStringLiteral("mapArea"));
        QVERIFY(browser && model && map);
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, model->index(0, 0, model->index(0, 0))));
        const auto discover = window.findChild<QAction*>(QStringLiteral("discoverConnection"));
        QVERIFY(discover && discover->isEnabled());
        discover->trigger();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return model->GetSource(connection.id) != nullptr;
                                },
                                5000));
        const auto parent = ExpandToParent(*browser, *model);
        QVERIFY(model->GetSelection(parent).IsSuccess());
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, parent));
        const auto row = browser->visualRect(mapweaver_test::MapIndexToView(*browser, parent));
        QVERIFY(row.isValid());
        QTest::mouseClick(browser->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(row.left() - browser->indentation() / 2, row.center().y()));
        QVERIFY(browser->isExpanded(mapweaver_test::MapIndexToView(*browser, parent)));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/single/map")), 0u);
        const auto add = window.findChild<QAction*>(QStringLiteral("addLayer"));
        QVERIFY(add && add->isEnabled());
        add->trigger();
        QVERIFY(WaitFrame(*controller));
        QCOMPARE(controller->GetScene()->layers.size(), std::size_t(1));
        const auto doubleClickPoint = browser->visualRect(mapweaver_test::MapIndexToView(*browser, parent)).center();
        QVERIFY(browser->indexAt(doubleClickPoint) == mapweaver_test::MapIndexToView(*browser, parent));
        QSignalSpy doubleClicks(browser, &QTreeView::doubleClicked);
        QTest::mouseClick(browser->viewport(), Qt::LeftButton, Qt::NoModifier, doubleClickPoint);
        QCOMPARE(controller->GetScene()->layers.size(), std::size_t(1)); // 普通选择不加入。
        QTest::mouseDClick(browser->viewport(), Qt::LeftButton, Qt::NoModifier, doubleClickPoint);
        QTest::mouseRelease(browser->viewport(), Qt::LeftButton, Qt::NoModifier, doubleClickPoint);
        QCOMPARE(doubleClicks.count(), 1);
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return controller->GetScene()->layers.size() == 2;
                                },
                                3000));
        QVERIFY(WaitFrame(*controller));
        const std::unique_ptr<QMimeData> mime(model->mimeData({parent}));
        const auto dropPoint = QPointF(map->rect().center());
        QDragEnterEvent enter(dropPoint, Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(map, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(dropPoint, Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(map, &drop);
        QVERIFY(drop.isAccepted());
        QVERIFY(WaitFrame(*controller));
        QCOMPARE(controller->GetScene()->layers.size(), std::size_t(3));
        const auto firstId = controller->GetScene()->layers[0].source->GetInstanceId();
        const auto secondId = controller->GetScene()->layers[1].source->GetInstanceId();
        const auto thirdId = controller->GetScene()->layers[2].source->GetInstanceId();
        QVERIFY(firstId != secondId && firstId != thirdId && secondId != thirdId);
        for (const auto& layer : controller->GetScene()->layers)
        {
            const auto& selection = *layer.source->GetWmsSelection();
            QCOMPARE(selection.source, model->GetSource(connection.id));
            QCOMPARE(selection.layerId, std::uint64_t(2));
            QCOMPARE(selection.styleKind, WmsStyleKind::ServiceDefault);
            QVERIFY(selection.styleName.empty());
            QCOMPARE(selection.format, std::string("image/png"));
            QCOMPARE(selection.crsIdentifier, std::string("CRS:84"));
        }
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/single/map")), 6u);
        const auto generation = controller->GetGeneration();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QTest::keyClick(&window, Qt::Key_F5);
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return controller->GetGeneration() > generation;
                                },
                                3000));
        QVERIFY(WaitFrame(*controller));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/single/map")), 9u);
        const auto zoom = window.findChild<QAction*>(QStringLiteral("zoomIn"));
        QVERIFY(zoom && zoom->isEnabled());
        const auto mapMenu = window.findChild<QMenu*>(QStringLiteral("mapMenu"));
        QVERIFY(mapMenu && mapMenu->actions().contains(zoom));
        mapMenu->popup(window.mapToGlobal(QPoint(150, 40)));
        mapMenu->setActiveAction(zoom);
        QTest::keyClick(mapMenu, Qt::Key_Return);
        QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, map->rect().center());
        QVERIFY(WaitFrame(*controller));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/single/map")), 12u);
        const auto layerView = window.findChild<QTreeView*>(QStringLiteral("mapLayers"));
        const auto layerModel = window.findChild<MapLayerModel*>(QStringLiteral("mapLayerModel"));
        QVERIFY(layerView && layerModel);
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        layerView->setCurrentIndex(mapweaver_test::MapIndexToView(*layerView, layerModel->index(0, 0)));
        layerView->setFocus();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return QApplication::focusWidget() == layerView;
                                },
                                2000));
        const auto removeAction = window.findChild<QAction*>(QStringLiteral("removeMapLayer"));
        QVERIFY(removeAction && removeAction->isEnabled());
        QSignalSpy removals(removeAction, &QAction::triggered);
        QTest::keyClick(layerView, Qt::Key_Delete);
        QCOMPARE(removals.count(), 1);
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return controller->GetScene()->layers.size() == 2;
                                },
                                3000));
        QVERIFY(WaitFrame(*controller));
        QVERIFY(!window.isWindowModified());
        window.close();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return !window.isVisible();
                                },
                                5000));
        QVERIFY(fixture.Close());
    }
    void FormalWindowKeepsDispatcherUntilRealClose()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const auto connection = SaveConnection(fixture, path, QStringLiteral("/gui/held/capabilities"));
        QVERIFY(!connection.id.isNull());
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>(QStringLiteral("mapController"));
        const auto browser = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const auto model = window.findChild<ServiceBrowserModel*>(QStringLiteral("serviceBrowserModel"));
        QVERIFY(controller && browser && model);
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, model->index(0, 0, model->index(0, 0))));
        window.findChild<QAction*>(QStringLiteral("discoverConnection"))->trigger();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return model->GetSource(connection.id) != nullptr;
                                },
                                5000));
        const auto parent = ExpandToParent(*browser, *model);
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, parent));
        window.findChild<QAction*>(QStringLiteral("addLayer"))->trigger();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return fixture.RequestCount(QStringLiteral("/gui/held/map")) == 1;
                                },
                                5000));
        QCOMPARE(controller->GetWorkState(), MapWorkState::Loading);
        window.close();
        QCOMPARE(controller->GetWorkState(), MapWorkState::Closing);
        const auto close = fixture.runtime->Close();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return close->GetState().IsQuiescent();
                                },
                                5000));
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return !window.isVisible();
                                },
                                5000));
        QVERIFY(close->GetState().AreOwnedThreadsStopped());
    }
    void UnchangedEngineeringTargetKeepsItsExplicitReference()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const CrsDefinition engineering{CrsDialect::Wkt, R"(ENGCRS["Fixture local plane",EDATUM["Fixture local frame"],CS[Cartesian,2],AXIS["first",east,ORDER[1]],AXIS["second",north,ORDER[2]],LENGTHUNIT["metre",1]])"};
        const auto connection = SaveConnection(fixture, path, QStringLiteral("/gui/engineering/capabilities"), {{"LOCAL:fixture", engineering}});
        QVERIFY(!connection.id.isNull());
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>(QStringLiteral("mapController"));
        const auto browser = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const auto model = window.findChild<ServiceBrowserModel*>(QStringLiteral("serviceBrowserModel"));
        QVERIFY(controller && browser && model);
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, model->index(0, 0, model->index(0, 0))));
        window.findChild<QAction*>(QStringLiteral("discoverConnection"))->trigger();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return model->GetSource(connection.id) != nullptr;
                                },
                                5000));
        const auto parent = ExpandToParent(*browser, *model);
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, parent));
        window.findChild<QAction*>(QStringLiteral("addLayer"))->trigger();
        QVERIFY(WaitFrame(*controller));
        const auto originalCrs = controller->GetScene()->view.crs;
        QCOMPARE(originalCrs->GetKind(), CrsKind::Engineering);
        QCOMPARE(controller->GetScene()->layers[0].source->GetWmsSelection()->crsIdentifier, std::string("LOCAL:fixture"));
        bool confirmed = false;
        QTimer::singleShot(0, &window, [&]
                           {
                               const auto dialog = qobject_cast<CrsSelectionDialog*>(QApplication::activeModalWidget());
                               if (!dialog)
                               {
                                   return;
                               }
                               connect(dialog, &QDialog::finished, dialog, [&](const int result)
                                       {
                                           confirmed = result == QDialog::Accepted;
                                       });
                               const auto poll = new QTimer(dialog);
                               poll->setInterval(10);
                               connect(poll, &QTimer::timeout, dialog, [&, dialog, poll]
                                       {
                                           const auto apply = dialog->findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"))->button(QDialogButtonBox::Ok);
                                           if (apply->isEnabled())
                                           {
                                               poll->stop();
                                               apply->click();
                                               confirmed = dialog->result() == QDialog::Accepted;
                                           }
                                       });
                               poll->start();
                               QTimer::singleShot(5000, dialog, &QDialog::reject);
                           });
        window.findChild<QAction*>(QStringLiteral("mapCrs"))->trigger();
        QVERIFY(confirmed);
        QVERIFY2(controller->GetLastStatus().IsSuccess(), controller->GetLastStatus().GetDiagnostic().c_str());
        QCOMPARE(controller->GetScene()->view.crs, originalCrs);
        QVERIFY(WaitFrame(*controller));
        window.close();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return !window.isVisible();
                                },
                                5000));
        QVERIFY(fixture.Close());
    }
    void PreselectedCanvasCrsKeepsMissingExtentPrompt()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const auto connection = SaveConnection(fixture, path, QStringLiteral("/gui/noextent/capabilities"));
        QVERIFY(!connection.id.isNull());
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto browser = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const auto model = window.findChild<ServiceBrowserModel*>();
        const auto mercator = fixture.Resolve("EPSG:3857");
        QVERIFY(mercator);
        QVERIFY(controller->RequestCanvasCrs(mercator).IsSuccess());
        QTRY_COMPARE_WITH_TIMEOUT(controller->GetCanvasCrs(), mercator, 5000);
        bool advancedKeptTarget = false;
        QTimer::singleShot(0, &window, [&]
                           {
                               const auto dialog = qobject_cast<MapViewDialog*>(QApplication::activeModalWidget());
                               if (dialog)
                               {
                                   advancedKeptTarget = dialog->findChild<QPlainTextEdit*>(QStringLiteral("targetCrsDefinition"))->toPlainText() == QStringLiteral("EPSG:3857");
                                   dialog->reject();
                               }
                           });
        window.findChild<QAction*>(QStringLiteral("advancedMapView"))->trigger();
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, model->index(0, 0, model->index(0, 0))));
        window.findChild<QAction*>(QStringLiteral("discoverConnection"))->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(model->GetSource(connection.id), 5000);
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, ExpandToParent(*browser, *model)));
        bool asked = false;
        bool accepted = false;
        QTimer::singleShot(0, &window, [&]
                           {
                               const auto dialog = qobject_cast<MapViewDialog*>(QApplication::activeModalWidget());
                               if (!dialog)
                               {
                                   return;
                               }
                               asked = true;
                               dialog->findChild<QLineEdit*>(QStringLiteral("viewMinX"))->setText(QStringLiteral("1113194.9079327357"));
                               dialog->findChild<QLineEdit*>(QStringLiteral("viewMinY"))->setText(QStringLiteral("2000000"));
                               dialog->findChild<QLineEdit*>(QStringLiteral("viewMaxX"))->setText(QStringLiteral("1300000"));
                               dialog->findChild<QLineEdit*>(QStringLiteral("viewMaxY"))->setText(QStringLiteral("2200000"));
                               dialog->findChild<QDialogButtonBox*>(QStringLiteral("viewButtons"))->button(QDialogButtonBox::Ok)->click();
                               accepted = dialog->result() == QDialog::Accepted;
                               if (!accepted)
                               {
                                   dialog->reject();
                               }
                           });
        window.findChild<QAction*>(QStringLiteral("addLayer"))->trigger();
        QVERIFY(asked);
        QVERIFY(accepted);
        QVERIFY(advancedKeptTarget);
        QVERIFY(WaitFrame(*controller));
        QCOMPARE(controller->GetCanvasCrs(), mercator);
        QCOMPARE(controller->GetWorkState(), MapWorkState::Ready);
        QCOMPARE(controller->GetScene()->layers.size(), std::size_t(1));
        QCOMPARE(controller->GetScene()->layers[0].source->GetWmsSelection()->crsIdentifier, std::string("CRS:84"));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/noextent/map")), 1u);
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 5000);
        QVERIFY(fixture.Close());
    }
    void MissingExtentUsesExplicitDialogWithoutGuessing()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const auto connection = SaveConnection(fixture, path, QStringLiteral("/gui/noextent/capabilities"));
        QVERIFY(!connection.id.isNull());
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>(QStringLiteral("mapController"));
        const auto browser = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const auto model = window.findChild<ServiceBrowserModel*>(QStringLiteral("serviceBrowserModel"));
        QVERIFY(controller && browser && model);
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, model->index(0, 0, model->index(0, 0))));
        window.findChild<QAction*>(QStringLiteral("discoverConnection"))->trigger();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return model->GetSource(connection.id) != nullptr;
                                },
                                5000));
        browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, ExpandToParent(*browser, *model)));
        bool asked = false;
        QTimer::singleShot(0, &window, [&]
                           {
                               const auto dialog = qobject_cast<MapViewDialog*>(QApplication::activeModalWidget());
                               if (dialog)
                               {
                                   asked = true;
                                   dialog->reject();
                               }
                           });
        window.findChild<QAction*>(QStringLiteral("addLayer"))->trigger();
        QVERIFY(asked);
        QVERIFY(!controller->GetScene());
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/noextent/map")), 0u);
        bool confirmed = false;
        QTimer::singleShot(0, &window, [&]
                           {
                               const auto dialog = qobject_cast<MapViewDialog*>(QApplication::activeModalWidget());
                               if (dialog)
                               {
                                   dialog->findChild<QLineEdit*>(QStringLiteral("viewMinX"))->setText(QStringLiteral("10"));
                                   dialog->findChild<QLineEdit*>(QStringLiteral("viewMinY"))->setText(QStringLiteral("20"));
                                   dialog->findChild<QLineEdit*>(QStringLiteral("viewMaxX"))->setText(QStringLiteral("70"));
                                   dialog->findChild<QLineEdit*>(QStringLiteral("viewMaxY"))->setText(QStringLiteral("50"));
                                   dialog->findChild<QDialogButtonBox*>(QStringLiteral("viewButtons"))->button(QDialogButtonBox::Ok)->click();
                                   confirmed = dialog->result() == QDialog::Accepted;
                               }
                           });
        window.findChild<QAction*>(QStringLiteral("addLayer"))->trigger();
        QVERIFY(confirmed);
        QVERIFY(WaitFrame(*controller));
        QCOMPARE(controller->GetScene()->layers.size(), std::size_t(1));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/noextent/map")), 1u);
        QVERIFY(!window.isWindowModified());
        window.close();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return !window.isVisible();
                                },
                                5000));
        QVERIFY(fixture.Close());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(WindowMapTests)
#include "WindowMapTests.moc"
