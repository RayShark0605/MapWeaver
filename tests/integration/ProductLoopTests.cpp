#include "../gui/ModelIndexes.h"
#include "../gui/HeadlessTestMain.h"
#include "MainWindow.h"
#include "MapController.h"
#include "MapWidget.h"
#include "ServiceBrowserModel.h"
#include "ConnectionDialog.h"
#include "CrsSelectionDialog.h"
#include "CustomCrsDialog.h"
#include "CustomCrsStore.h"
#include "../gui/GuiFixture.h"
#include <QAction>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableView>
#include <QTimer>
#include <QToolButton>
#include <QDir>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTreeView>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

namespace
{
bool WaitCurrent(MapController& controller)
{
    return QTest::qWaitFor([&]
                           {
                               return controller.IsFrameCurrent() && controller.GetWorkState() != MapWorkState::Loading;
                           },
                           10000);
}
QModelIndex SelectParent(QTreeView& tree, ServiceBrowserModel& model, const int row)
{
    const auto connection = model.index(row, 0, model.index(0, 0));
    model.fetchMore(connection);
    tree.expand(mapweaver_test::MapIndexToView(tree, connection));
    const auto group = model.index(0, 0, connection);
    model.fetchMore(group);
    tree.expand(mapweaver_test::MapIndexToView(tree, group));
    const auto parent = model.index(0, 0, group);
    tree.setCurrentIndex(mapweaver_test::MapIndexToView(tree, parent));
    return parent;
}
} // namespace

class ProductLoopTests final : public QObject
{
    Q_OBJECT
private slots:
  void InstalledUsabilityEndToEnd()
  {
      GuiFixture fixture;
      QVERIFY(fixture.session);
      QTemporaryDir configuration;
      const auto path = configuration.filePath(QStringLiteral("connections.json"));
      auto window = std::make_unique<MainWindow>(fixture.runtime, fixture.session, path);
      window->resize(900, 650);
      window->show();
      QVERIFY(QTest::qWaitForWindowExposed(window.get()));
      QUuid connectionId;
      QTimer::singleShot(0, window.get(), [&]
                         {
                             const auto dialog = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
                             if (!dialog)
                             {
                                 return;
                             }
                             dialog->findChild<QLineEdit*>(QStringLiteral("connectionName"))->setText(QStringLiteral("完整产品路径"));
                             dialog->findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->setPlainText(fixture.Url(QStringLiteral("/scene/red/capabilities")));
                             dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                             connectionId = dialog->GetConnection().id;
                         });
      const auto firstConnection = window->findChild<QPushButton*>(QStringLiteral("emptyCreateConnection"));
      QVERIFY(firstConnection && firstConnection->isVisible());
      QTest::mouseClick(firstConnection, Qt::LeftButton);
      QVERIFY(!connectionId.isNull());
      const auto browser = window->findChild<ServiceBrowserModel*>();
      const auto controller = window->findChild<MapController*>();
      QTRY_VERIFY_WITH_TIMEOUT(browser->GetSource(connectionId), 5000);
      QTRY_COMPARE_WITH_TIMEOUT(fixture.RequestCount(QStringLiteral("/scene/red/capabilities"), QStringLiteral("WMS")), 1u, 5000);
      QTRY_COMPARE_WITH_TIMEOUT(fixture.RequestCount(QStringLiteral("/scene/red/capabilities"), QStringLiteral("WMTS")), 1u, 5000);
      QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/capabilities")), 2u);
      QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 0u);
      window->findChild<QLineEdit*>(QStringLiteral("browserFilter"))->setText(QStringLiteral("parent"));
      const auto tree = window->findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
      const auto layerIndex = browser->FindLayerIndex(connectionId, 2);
      QVERIFY(layerIndex.isValid());
      tree->setCurrentIndex(mapweaver_test::MapIndexToView(*tree, layerIndex));
      QTimer::singleShot(0, window.get(), [&]
                         {
                             const auto menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                             if (!menu)
                             {
                                 return;
                             }
                             for (const auto action : menu->actions())
                             {
                                 if (action->text() == QStringLiteral("添加到地图"))
                                 {
                                     action->trigger();
                                     menu->close();
                                     break;
                                 }
                             }
                         });
      QContextMenuEvent context(QContextMenuEvent::Keyboard, {}, tree->viewport()->mapToGlobal(QPoint(20, 20)));
      QApplication::sendEvent(tree, &context);
      QVERIFY(WaitCurrent(*controller));
      QVERIFY(!firstConnection->isVisible());
      const auto instance = controller->GetScene()->layers[0].source;
      const auto originalGeneration = controller->GetGeneration();
      bool accepted = false;
      bool saved = false;
      const auto customName = QStringLiteral("产品路径自定义墨卡托");
      QTimer::singleShot(0, window.get(), [&]
                         {
                             const auto selector = qobject_cast<CrsSelectionDialog*>(QApplication::activeModalWidget());
                             if (!selector)
                             {
                                 return;
                             }
                             connect(selector, &QDialog::finished, window.get(), [&](const int result)
                                     {
                                         accepted = result == QDialog::Accepted;
                                     });
                             const auto poll = new QTimer(selector);
                             poll->setInterval(20);
                             auto phase = std::make_shared<int>(0);
                             connect(poll, &QTimer::timeout, selector, [&, selector, poll, phase]
                                     {
                                         const auto table = selector->findChild<QTableView*>(QStringLiteral("crsTable"));
                                         const auto search = selector->findChild<QLineEdit*>(QStringLiteral("crsSearch"));
                                         const auto buttons = selector->findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
                                         if (*phase == 0 && table->model()->rowCount() > 1000)
                                         {
                                             search->setText(QStringLiteral("EPSG:3857"));
                                             table->setCurrentIndex(table->model()->index(0, 0));
                                             *phase = 1;
                                         }
                                         else if (*phase == 1 && buttons->button(QDialogButtonBox::Apply)->isEnabled())
                                         {
                                             QCOMPARE(controller->GetGeneration(), originalGeneration);
                                             *phase = 2;
                                             QTimer::singleShot(0, selector, [&, selector]
                                                                {
                                                                    const auto manager = qobject_cast<CustomCrsDialog*>(QApplication::activeModalWidget());
                                                                    if (!manager)
                                                                    {
                                                                        return;
                                                                    }
                                                                    manager->findChild<QLineEdit*>(QStringLiteral("customCrsName"))->setText(customName);
                                                                    const auto dialect = manager->findChild<QComboBox*>(QStringLiteral("customCrsDialect"));
                                                                    dialect->setCurrentIndex(dialect->findData(static_cast<int>(CrsDialect::Authority)));
                                                                    manager->findChild<QPlainTextEdit*>(QStringLiteral("customCrsDefinition"))->setPlainText(QStringLiteral("EPSG:3857"));
                                                                    manager->findChild<QPushButton*>(QStringLiteral("customCrsValidate"))->click();
                                                                    const auto validation = new QTimer(manager);
                                                                    validation->setInterval(20);
                                                                    connect(validation, &QTimer::timeout, manager, [&, manager, validation]
                                                                            {
                                                                                const auto save = manager->findChild<QPushButton*>(QStringLiteral("customCrsSave"));
                                                                                if (!save->isEnabled())
                                                                                {
                                                                                    return;
                                                                                }
                                                                                validation->stop();
                                                                                save->click();
                                                                                saved = manager->findChild<QLabel*>(QStringLiteral("customCrsStatus"))->text().contains(QStringLiteral("已保存"));
                                                                                manager->reject();
                                                                            });
                                                                    validation->start();
                                                                    QTimer::singleShot(5000, manager, &QDialog::reject);
                                                                });
                                             selector->findChild<QPushButton*>(QStringLiteral("manageCustomCrs"))->click();
                                             search->setText(customName);
                                             table->setCurrentIndex(table->model()->index(0, 0));
                                             *phase = 3;
                                         }
                                         else if (*phase == 3 && buttons->button(QDialogButtonBox::Ok)->isEnabled())
                                         {
                                             poll->stop();
                                             buttons->button(QDialogButtonBox::Ok)->click();
                                         }
                                     });
                             poll->start();
                             QTimer::singleShot(10000, selector, &QDialog::reject);
                         });
      window->findChild<QToolButton*>(QStringLiteral("currentMapCrs"))->click();
      QVERIFY(accepted && saved);
      QVERIFY(WaitCurrent(*controller));
      const auto target = controller->GetCanvasCrs();
      QCOMPARE(target->GetDefinition().text, std::string("EPSG:3857"));
      QCOMPARE(controller->GetScene()->layers[0].source, instance);
      QCOMPARE(window->findChild<QToolButton*>(QStringLiteral("currentMapCrs"))->text(), customName);
      window->findChild<QAction*>(QStringLiteral("refreshMap"))->trigger();
      QVERIFY(WaitCurrent(*controller));
      const auto retained = controller->GetFrame();
      QCOMPARE(retained->GetMetadata().view.crs, target);
      QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 3u);
      for (const auto& request : fixture.Requests())
      {
          if (request.value(QStringLiteral("route")).toString() == QStringLiteral("/scene/red/map"))
          {
              QCOMPARE(GuiFixture::QueryValue(request, QStringLiteral("CRS")), QStringLiteral("CRS:84"));
          }
      }
      window->close();
      QTRY_VERIFY_WITH_TIMEOUT(!window->isVisible(), 5000);
      QVERIFY(fixture.Close());
      window.reset();
      CustomCrsStore reopened;
      QVERIFY(reopened.Load(path).persisted);
      QCOMPARE(reopened.GetRecords().size(), 1);
      QCOMPARE(reopened.GetRecords()[0].name, customName);
      QVERIFY(retained->GetWhiteBackgroundPixels().IsSuccess());
      GuiFixture restarted;
      MainWindow restored(restarted.runtime, restarted.session, path);
      QCOMPARE(restored.findChild<ServiceBrowserModel*>()->rowCount(restored.findChild<ServiceBrowserModel*>()->index(0, 0)), 1);
      restored.close();
      QVERIFY(restarted.Close());
      const auto receiptPath = qEnvironmentVariable("MAPWEAVER_PRODUCT_RECEIPT");
      if (!receiptPath.isEmpty())
      {
          QSaveFile receipt(receiptPath);
          QVERIFY(receipt.open(QIODevice::WriteOnly));
          const auto bytes = QJsonDocument(QJsonObject{{QStringLiteral("evidenceLevel"), QStringLiteral("installed resources; formal controls; forced offscreen")}, {QStringLiteral("capabilitiesRequests"), 1}, {QStringLiteral("mapRequests"), 3}, {QStringLiteral("sourceRequestCrs"), QStringLiteral("CRS:84")}, {QStringLiteral("finalCanvasCrs"), QStringLiteral("EPSG:3857")}, {QStringLiteral("savedCustomCrsCount"), 1}, {QStringLiteral("restoredConnectionCount"), 1}}).toJson();
          QCOMPARE(receipt.write(bytes), bytes.size());
          QVERIFY(receipt.commit());
      }
  }
    void InstalledProductEndToEnd()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir configuration;
        QVERIFY(configuration.isValid());
        const auto configPath = configuration.filePath(QStringLiteral("连接 目录.json"));
        QVector<ConnectionRecord> records;
        for (const auto& kind : {QStringLiteral("black"), QStringLiteral("red"), QStringLiteral("held")})
        {
            ConnectionRecord record;
            record.id = QUuid::createUuid();
            record.name = QStringLiteral("集成来源 ") + kind;
            record.url = fixture.Url(QStringLiteral("/gui/") + kind + QStringLiteral("/capabilities"));
            records.append(record);
        }
        {
            ConnectionStore store;
            QVERIFY(store.Load(configPath).IsSuccess());
            for (const auto& record : records)
            {
                QVERIFY(store.AddConnection(record).IsSuccess());
            }
            QVERIFY(store.IsDirty());
            QVERIFY(store.Save().IsSuccess());
            QVERIFY(!store.IsDirty());
        }
        QJsonObject evidence;
        std::shared_ptr<const FrameSnapshot> retained;
        {
            MainWindow window(fixture.runtime, fixture.session, configPath);
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            const auto controller = window.findChild<MapController*>(QStringLiteral("mapController"));
            const auto browser = window.findChild<ServiceBrowserModel*>(QStringLiteral("serviceBrowserModel"));
            const auto tree = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
            const auto map = window.findChild<MapWidget*>(QStringLiteral("mapArea"));
            QVERIFY(controller && browser && tree && map);
            QCOMPARE(browser->rowCount(browser->index(0, 0)), 3);
            for (int index = 0; index < records.size(); index++)
            {
                tree->setCurrentIndex(mapweaver_test::MapIndexToView(*tree, browser->index(index, 0, browser->index(0, 0))));
                window.findChild<QAction*>(QStringLiteral("discoverConnection"))->trigger();
                QVERIFY(QTest::qWaitFor([&]
                                        {
                                            return browser->GetSource(records[index].id) != nullptr;
                                        },
                                        5000));
            }
            QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/black/map")), 0u);
            QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/red/map")), 0u);
            for (int index = 0; index < 2; index++)
            {
                QVERIFY(browser->GetSelection(SelectParent(*tree, *browser, index)).IsSuccess());
                window.findChild<QAction*>(QStringLiteral("addLayer"))->trigger();
                QVERIFY(WaitCurrent(*controller));
            }
            retained = controller->GetFrame();
            QCOMPARE(retained->GetMetadata().numVisibleLayers, std::uint32_t(2));
            QCOMPARE(retained->GetMetadata().numSucceededLayers, std::uint32_t(2));
            const auto white = retained->GetWhiteBackgroundPixels();
            QVERIFY(white.IsSuccess());
            const auto bytes = static_cast<const std::uint8_t*>(white.GetValue()->data);
            // 独立预期：黑底上的128/255线性红，编码后为188，不是sRGB域的128。
            QCOMPARE(bytes[0], std::uint8_t(188));
            QCOMPARE(bytes[1], std::uint8_t(0));
            QCOMPARE(bytes[2], std::uint8_t(0));
            QCOMPARE(bytes[3], std::uint8_t(255));
            const auto rendered = map->grab().toImage();
            QCOMPARE(rendered.pixelColor(20, 80), QColor(188, 0, 0, 255));
            QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/black/map")), 2u);
            QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/red/map")), 1u);
            const auto generation = controller->GetGeneration();
            window.findChild<QAction*>(QStringLiteral("refreshMap"))->trigger();
            QVERIFY(WaitCurrent(*controller));
            QVERIFY(controller->GetGeneration() > generation);
            QVERIFY(controller->GetFrame()->GetMetadata().taskId != retained->GetMetadata().taskId);
            QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/black/map")), 3u);
            QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/red/map")), 2u);
            evidence.insert(QStringLiteral("evidenceLevel"), QStringLiteral("production-controls-offscreen; installed resources and runtime; not standalone native input"));
            evidence.insert(QStringLiteral("frameGeneration"), static_cast<qint64>(controller->GetGeneration()));
            evidence.insert(QStringLiteral("frameTask"), static_cast<qint64>(controller->GetFrame()->GetMetadata().taskId));
            evidence.insert(QStringLiteral("physicalWidth"), static_cast<int>(white.GetValue()->width));
            evidence.insert(QStringLiteral("physicalHeight"), static_cast<int>(white.GetValue()->height));
            evidence.insert(QStringLiteral("whitePixel"), QJsonArray{188, 0, 0, 255});
            QVERIFY(browser->GetSelection(SelectParent(*tree, *browser, 2)).IsSuccess());
            window.findChild<QAction*>(QStringLiteral("addLayer"))->trigger();
            QVERIFY(QTest::qWaitFor([&]
                                    {
                                        return fixture.RequestCount(QStringLiteral("/gui/held/map")) == 1;
                                    },
                                    5000));
            window.findChild<QAction*>(QStringLiteral("cancelMap"))->trigger();
            QVERIFY(QTest::qWaitFor([&]
                                    {
                                        return controller->GetWorkState() == MapWorkState::Canceled;
                                    },
                                    5000));
            QVERIFY(!controller->IsFrameCurrent());
            window.close();
            QVERIFY(QTest::qWaitFor([&]
                                    {
                                        return !window.isVisible();
                                    },
                                    5000));
            QVERIFY(fixture.Close());
            QVERIFY(fixture.runtime->Close()->GetState().AreOwnedThreadsStopped());
        }
        ConnectionStore reopened;
        QVERIFY(reopened.Load(configPath).IsSuccess());
        QCOMPARE(reopened.GetConnections().size(), qsizetype(3));
        QCOMPARE(reopened.GetConnections()[1].url, records[1].url);
        QCOMPARE(static_cast<const std::uint8_t*>(retained->GetWhiteBackgroundPixels().GetValue()->data)[0], std::uint8_t(188));
        evidence.insert(QStringLiteral("retainedFrameAfterClose"), true);
        evidence.insert(QStringLiteral("ownedThreadsStopped"), true);
        const auto output = qEnvironmentVariable("MAPWEAVER_PRODUCT_RECEIPT");
        QVERIFY(!output.isEmpty());
        QSaveFile file(output);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto encoded = QJsonDocument(evidence).toJson();
        QCOMPARE(file.write(encoded), static_cast<qint64>(encoded.size()));
        QVERIFY(file.commit());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(ProductLoopTests)
#include "ProductLoopTests.moc"
