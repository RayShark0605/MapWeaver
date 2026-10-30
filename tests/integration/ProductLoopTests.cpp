#include "../gui/HeadlessTestMain.h"
#include "MainWindow.h"
#include "MapController.h"
#include "MapWidget.h"
#include "ServiceBrowserModel.h"
#include "../gui/GuiFixture.h"
#include <QAction>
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
    tree.expand(connection);
    const auto group = model.index(0, 0, connection);
    model.fetchMore(group);
    tree.expand(group);
    const auto parent = model.index(0, 0, group);
    tree.setCurrentIndex(parent);
    return parent;
}
} // namespace

class ProductLoopTests final : public QObject
{
    Q_OBJECT
private slots:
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
                tree->setCurrentIndex(browser->index(index, 0, browser->index(0, 0)));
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
