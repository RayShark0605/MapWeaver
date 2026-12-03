#include "ConnectionDialog.h"
#include "ConnectionAccessManager.h"
#include "CrsSelectionDialog.h"
#include "CustomCrsDialog.h"
#include "CustomCrsLibrary.h"
#include "MapViewDialog.h"
#include "ProxySettingsDialog.h"
#include "WmsLayerDialog.h"
#include "GuiFixture.h"
#include "HeadlessTestMain.h"
#include "MainWindow.h"
#include "MapController.h"
#include "MapLayerModel.h"
#include "MapWidget.h"
#include "ServiceBrowserModel.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QTableWidget>
#include <QTabWidget>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMenu>
#include <QTreeView>
#include <QLineEdit>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QJsonDocument>
#include <QDialogButtonBox>
#include <QDateTime>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QLabel>
#include <QTableView>
#include <QScopeGuard>
#include <QPushButton>
#include <QTemporaryDir>
#include <QSpinBox>
#include "ModelIndexes.h"
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <cstdlib>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

namespace
{
/** 真实窗口的关闭需要 GUI 事件循环；断言提前返回也必须等撤销通知和运行时静止再销毁宿主。 */
class WindowCleanup final
{
public:
    WindowCleanup(MainWindow& window, GuiFixture& fixture) : window(window), fixture(fixture)
    {
    }
    ~WindowCleanup()
    {
        if (window.isVisible())
        {
            window.close();
        }
        fixture.Close();
        QTest::qWaitFor([this]
        {
            return !window.isVisible();
        }, 1500);
    }

private:
    MainWindow& window;
    GuiFixture& fixture;
};
}

class WorkbenchTests final : public QObject
{
    Q_OBJECT
private:
    void CheckArcLoginRenewal(const bool saveAccount, const QString& canceledIntent = {})
    {
#ifndef _WIN32
        QSKIP("This acceptance case exercises the Windows current-user protected store");
#endif
        QTemporaryDir directory;
        const auto filename = directory.filePath(QStringLiteral("arc-auth.json"));
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MainWindow window(fixture.runtime, fixture.session, filename);
        const WindowCleanup cleanup(window, fixture);
        window.resize(900, 630);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto browser = window.findChild<ServiceBrowserModel*>();
        const auto service = fixture.Url(QStringLiteral("/arcgis/rest/services/City/MapServer"));
        const auto issuerRoute = QStringLiteral("/token-fixture/short/generateToken");
        bool activated = false;
        QTimer::singleShot(0, &window, [&]
        {
            const auto editor = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
            if (!editor) { return; }
            const auto protocol = editor->findChild<QComboBox*>(QStringLiteral("connectionProtocol"));
            protocol->setCurrentIndex(protocol->findData(static_cast<int>(ConnectionProtocol::ArcGisRest)));
            editor->findChild<QLineEdit*>(QStringLiteral("connectionName"))->setText(QStringLiteral("签发地图"));
            editor->findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->setPlainText(service);
            QTimer::singleShot(0, editor, [&]
            {
                const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dialog || dialog->objectName() != QStringLiteral("arcGisIdentityDialog")) { return; }
                dialog->findChild<QComboBox*>(QStringLiteral("arcLoginType"))->setCurrentIndex(1);
                dialog->findChild<QLineEdit*>(QStringLiteral("arcResourceRoot"))->setText(fixture.Url(QStringLiteral("/arcgis")));
                dialog->findChild<QLineEdit*>(QStringLiteral("arcIssuer"))->setText(fixture.Url(issuerRoute));
                dialog->findChild<QLineEdit*>(QStringLiteral("arcLoginUser"))->setText(QStringLiteral("测试员"));
                dialog->findChild<QLineEdit*>(QStringLiteral("arcLoginSecret"))->setText(QStringLiteral("sample +/&="));
                dialog->findChild<QComboBox*>(QStringLiteral("arcCarrier"))->setCurrentIndex(1);
                dialog->findChild<QComboBox*>(QStringLiteral("arcClientBinding"))->setCurrentIndex(1);
                dialog->findChild<QLineEdit*>(QStringLiteral("arcBindingValue"))->setText(QStringLiteral("https://app.example.invalid/map"));
                dialog->findChild<QSpinBox*>(QStringLiteral("arcLifetimeMinutes"))->setValue(37);
                dialog->findChild<QCheckBox*>(QStringLiteral("arcRememberToken"))->setChecked(true);
                const auto extra = dialog->findChild<QCheckBox*>(QStringLiteral("arcRememberIssuerPassword"));
                if (!extra || extra->isChecked()) { dialog->reject(); return; }
                extra->setChecked(saveAccount);
                QTimer::singleShot(9000, dialog, [dialog] { dialog->reject(); });
                dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            });
            editor->findChild<QPushButton*>(QStringLiteral("connectionArcGisLogin"))->click();
            activated = editor->HasAuthChange();
            if (activated) { editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click(); }
            if (editor->isVisible()) { editor->reject(); }
        });
        window.findChild<QAction*>(QStringLiteral("newConnection"))->trigger();
        QVERIFY(activated);
        const auto root = browser->index(0, 0, browser->index(2, 0));
        const auto id = browser->DescribeItem(root).connectionId;
        QVERIFY(!id.isNull());
        QTRY_VERIFY_WITH_TIMEOUT(browser->GetArcSource(id, service), 9000);
        const auto catalog = browser->GetArcSource(id, service);
        const auto original = catalog->GetConnectionSpec().authentication;
        QVERIFY(original && original->GetArcGisTokenInfo());
        ArcGisLayerSelection chosen;
        chosen.source = catalog;
        chosen.layerIds = {19};
        QVERIFY(controller->AddLayer(chosen).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 9000);
        QVERIFY(controller->GetFrame()->GetMetadata().completeness == FrameCompleteness::Complete);
        const auto firstTask = controller->GetFrame()->GetMetadata().taskId;
        QFile config(filename);
        QVERIFY(config.open(QIODevice::ReadOnly));
        const auto json = config.readAll();
        QVERIFY(!json.contains("sample +/"));
        QVERIFY(!json.contains(QStringLiteral("测试员").toUtf8()));
        QVERIFY(!json.contains("short-lived-fixture"));
        QCOMPARE(QDir(filename + QStringLiteral(".credentials")).entryList({QStringLiteral("*.bin")}, QDir::Files).size(), saveAccount ? 2 : 1);
        QTRY_VERIFY_WITH_TIMEOUT(original->IsExpired(), 8000);
        if (!canceledIntent.isEmpty())
        {
            const auto refresh = window.findChild<QAction*>(QStringLiteral("refreshMap"));
            const auto cancel = window.findChild<QAction*>(QStringLiteral("cancelMap"));
            const auto discover = window.findChild<QAction*>(QStringLiteral("discoverConnection"));
            const auto tree = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
            tree->setCurrentIndex(mapweaver_test::MapIndexToView(*tree, root));
            const auto catalogReads = fixture.RequestCount(QStringLiteral("/arcgis/rest/services/City/MapServer"));
            QVERIFY(discover->isEnabled() && refresh->isEnabled());
            discover->trigger();
            refresh->trigger();
            if (canceledIntent == QStringLiteral("map"))
            {
                QVERIFY(cancel->isVisible() && cancel->isEnabled());
                cancel->trigger();
                QVERIFY(!cancel->isVisible());
                QTRY_VERIFY_WITH_TIMEOUT(browser->GetArcSource(id, service) && browser->GetArcSource(id, service) != catalog, 8000);
                QCOMPARE(controller->GetFrame()->GetMetadata().taskId, firstTask);
                QCOMPARE(fixture.RequestCount(QStringLiteral("/arcgis/rest/services/City/MapServer/export")), 1u);
            }
            else
            {
                QVERIFY(discover->text().contains(QStringLiteral("停止")));
                discover->trigger();
                QVERIFY(!discover->text().contains(QStringLiteral("停止")));
                QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent() && controller->GetFrame()->GetMetadata().taskId != firstTask, 8000);
                QCOMPARE(browser->GetArcSource(id, service), catalog);
                QCOMPARE(fixture.RequestCount(QStringLiteral("/arcgis/rest/services/City/MapServer")), catalogReads);
            }
            QCOMPARE(fixture.RequestCount(issuerRoute), 2u);
            return;
        }
        if (saveAccount)
        {
            QVERIFY(controller->Refresh().IsSuccess());
            QVERIFY(controller->Refresh().IsSuccess());
            QTRY_VERIFY_WITH_TIMEOUT(!original->IsExpired() && controller->IsFrameCurrent() && controller->GetFrame()->GetMetadata().taskId != firstTask, 10000);
            QVERIFY(controller->GetFrame()->GetMetadata().completeness == FrameCompleteness::Complete);
            QCOMPARE(fixture.RequestCount(issuerRoute), 2u);
            QCOMPARE(fixture.RequestCount(QStringLiteral("/arcgis/rest/services/City/MapServer/export")), 2u);
        }
        else
        {
            QCOMPARE(controller->Refresh().GetCode(), StatusCode::CredentialExpired);
            QCOMPARE(fixture.RequestCount(issuerRoute), 1u);
            QCOMPARE(fixture.RequestCount(QStringLiteral("/arcgis/rest/services/City/MapServer/export")), 1u);
        }
    }
    void CheckConnectionIdentityEditor(const ResourceAuthMethod method)
    {
        const bool basic = method == ResourceAuthMethod::Basic;
        const bool query = method == ResourceAuthMethod::ApiKeyQuery;
        const auto route = basic ? QStringLiteral("/auth/basic-legacy") : query ? QStringLiteral("/auth/query") : QStringLiteral("/auth/service");
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto file = directory.filePath(QStringLiteral("protected.json"));
        QUuid id;
        for (int pass = 0; pass < 2; pass++)
        {
            GuiFixture fixture;
            QVERIFY(fixture.session);
            MainWindow window(fixture.runtime, fixture.session, file);
            const WindowCleanup cleanup(window, fixture);
            window.resize(870, 620);
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            const auto controller = window.findChild<MapController*>();
            const auto browser = window.findChild<ServiceBrowserModel*>();
            const auto tree = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
            QVERIFY(controller && browser && tree);
            if (pass == 0)
            {
                bool applied = false;
                QTimer::singleShot(0, &window, [&]
                {
                    const auto editor = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
                    if (!editor)
                    {
                        return;
                    }
                    editor->findChild<QLineEdit*>(QStringLiteral("connectionName"))->setText(QStringLiteral("受保护地图"));
                    editor->findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->setPlainText(fixture.Url(route + QStringLiteral("/capabilities?SERVICE=WMS")));
                    QTimer::singleShot(0, editor, [&]
                    {
                        const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                        if (!dialog || dialog->objectName() != QStringLiteral("connectionAuthDialog"))
                        {
                            return;
                        }
                        dialog->findChild<QComboBox*>(QStringLiteral("resourceAuthMode"))->setCurrentIndex(basic ? 3 : query ? 4 : 1);
                        dialog->findChild<QLineEdit*>(QStringLiteral("resourceSecret"))->setText(basic ? QStringLiteral("été:7") : query ? QStringLiteral("map +/=中&夏") : QStringLiteral("fixture.blue"));
                        if (basic)
                        {
                            dialog->findChild<QLineEdit*>(QStringLiteral("resourceBasicUsername"))->setText(QStringLiteral("café"));
                            dialog->findChild<QLineEdit*>(QStringLiteral("resourceBasicRealm"))->setText(QStringLiteral("maps, east"));
                            dialog->findChild<QComboBox*>(QStringLiteral("resourceBasicCharset"))->setCurrentIndex(1);
                        }
                        if (query)
                        {
                            dialog->findChild<QComboBox*>(QStringLiteral("resourceKeyQuery"))->setCurrentText(QStringLiteral("tk"));
                        }
                        const auto remember = dialog->findChild<QCheckBox*>(QStringLiteral("rememberResourceSecret"));
                        remember->setChecked(remember->isEnabled());
                        const auto table = dialog->findChild<QTableWidget*>(QStringLiteral("resourceAuthScopes"));
                        for (int row = 0; row < 3; row++)
                        {
                            if (row != 0)
                            {
                                dialog->findChild<QPushButton*>(QStringLiteral("addResourceScope"))->click();
                            }
                            qobject_cast<QComboBox*>(table->cellWidget(row, 0))->setCurrentIndex(row == 2 ? static_cast<int>(ServiceRequestRole::Identify) : row);
                            table->item(row, 1)->setText(fixture.Url(route));
                            table->item(row, 2)->setCheckState(Qt::Checked);
                        }
                        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                        applied = !dialog->isVisible();
                        if (!applied)
                        {
                            dialog->reject();
                        }
                    });
                    editor->findChild<QPushButton*>(QStringLiteral("connectionIdentity"))->click();
                    if (applied)
                    {
                        editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                    }
                    if (editor->isVisible())
                    {
                        editor->reject();
                    }
                });
                window.findChild<QAction*>(QStringLiteral("newConnection"))->trigger();
                QVERIFY(applied);
                const auto child = browser->index(0, 0, browser->index(0, 0));
                id = browser->DescribeItem(child).connectionId;
                QVERIFY(!id.isNull());
                QFile catalog(file);
                QVERIFY(catalog.open(QIODevice::ReadOnly));
                const auto bytes = catalog.readAll();
                QVERIFY(bytes.contains("serviceAccess"));
                QVERIFY(!bytes.contains("fixture.blue"));
                QVERIFY(!bytes.contains(QStringLiteral("café").toUtf8()));
                QVERIFY(!bytes.contains(QStringLiteral("été:7").toUtf8()));
                QVERIFY(!bytes.contains(QStringLiteral("map +/=中&夏").toUtf8()));
            }
            else
            {
#ifdef _WIN32
                QVERIFY(controller->DiscoverConnection(id).IsSuccess());
#else
                QVERIFY(!controller->DiscoverConnection(id).IsSuccess());
                return;
#endif
            }
            QTRY_VERIFY_WITH_TIMEOUT(browser->GetSource(id), 12000);
            const auto visible = mapweaver_test::MapIndexToView(*tree, browser->FindLayerIndex(id, 2));
            QVERIFY(visible.isValid());
            tree->setCurrentIndex(visible);
            window.findChild<QAction*>(QStringLiteral("addLayer"))->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 15000);
            const auto pixels = controller->GetFrame()->GetPixels(PixelFormat::Rgba8Srgb);
            QVERIFY(pixels.IsSuccess());
            const auto& grid = controller->GetFrame()->GetMetadata().view.grid;
            const auto* middle = static_cast<const std::uint8_t*>(pixels.GetValue()->data) + (grid.numRows / 2) * pixels.GetValue()->rowStride + (grid.numColumns / 2) * 4;
            QCOMPARE(middle[0], basic ? 63 : query ? 70 : 36);
            QCOMPARE(middle[1], basic ? 94 : query ? 100 : 120);
            QCOMPARE(middle[2], basic ? 125 : query ? 200 : 170);
            QCOMPARE(fixture.RequestCount(route + QStringLiteral("/map")), static_cast<unsigned>((basic ? 2 : 1) * (pass + 1)));
        }
    }
private slots:
  void RegionalXyzEditorShowsVisibleAttributionOnlyInLowerRight_data()
  {
      QTest::addColumn<QString>("tileName");
      QTest::addColumn<double>("serviceRatio");
      QTest::newRow("integer-retina") << QStringLiteral("hi") << 2.0;
      QTest::newRow("fractional-retina") << QStringLiteral("fractional") << 1.5;
  }
  void RegionalXyzEditorShowsVisibleAttributionOnlyInLowerRight()
  {
      QFETCH(QString, tileName);
      QFETCH(double, serviceRatio);
      QTemporaryDir directory;
      GuiFixture fixture;
      QVERIFY(fixture.session);
      const auto config = directory.filePath(QStringLiteral("regional.json"));
      MainWindow window(fixture.runtime, fixture.session, config);
      const WindowCleanup cleanup(window, fixture);
      window.resize(940, 630);
      window.show();
      QVERIFY(QTest::qWaitForWindowExposed(&window));
      const auto browser = window.findChild<ServiceBrowserModel*>();
      const auto controller = window.findChild<MapController*>();
      const auto map = window.findChild<MapWidget*>();
      const auto tree = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
      const auto label = map->findChild<QLabel*>(QStringLiteral("mapAttribution"));
      QVERIFY(browser && controller && tree && label);
      QVERIFY(label->isHidden());
      const auto credit = QStringLiteral("© 区域地图 <档案>");
      bool configured = false;
      QTimer::singleShot(0, &window, [&]
                         {
                             const auto editor = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
                             if (!editor)
                             {
                                 return;
                             }
                             const auto protocol = editor->findChild<QComboBox*>(QStringLiteral("connectionProtocol"));
                             protocol->setCurrentIndex(protocol->findData(static_cast<int>(ConnectionProtocol::Xyz)));
                             editor->findChild<QLineEdit*>(QStringLiteral("connectionName"))->setText(QStringLiteral("区域底图"));
                             editor->findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->setPlainText(fixture.Url(QStringLiteral("/xyz-regional/%1/{z}/{x}/{-y}.png").arg(tileName)));
                             QTimer::singleShot(0, editor, [&]
                                                {
                                                    const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                                                    if (!dialog || dialog->objectName() != QStringLiteral("xyzProfileDialog"))
                                                    {
                                                        return;
                                                    }
                                                    dialog->findChild<QComboBox*>("xyzGridKind")->setCurrentIndex(1);
                                                    dialog->findChild<QPlainTextEdit*>("xyzCrsText")->setPlainText(QStringLiteral("EPSG:32650"));
                                                    dialog->findChild<QLineEdit*>("xyzOriginX")->setText("500000");
                                                    dialog->findChild<QLineEdit*>("xyzOriginY")->setText("4200000");
                                                    dialog->findChild<QLineEdit*>("xyzTileHeight")->setText("128");
                                                    dialog->findChild<QLineEdit*>("xyzPixelRatio")->setText(QString::number(serviceRatio));
                                                    dialog->findChild<QLineEdit*>("xyzDisplayBounds")->setText("500000,4198720,502560,4200000");
                                                    dialog->findChild<QPushButton*>("xyzLevelsAdd")->click();
                                                    const auto levels = dialog->findChild<QTableWidget*>("xyzLevels");
                                                    if (auto editing = levels->findChild<QLineEdit*>())
                                                    {
                                                        QTest::keyClick(editing, Qt::Key_Escape);
                                                    }
                                                    const QStringList values{"3", "10", "3", "2", "0", "0", "0", "0"};
                                                    for (int column = 0; column < values.size(); column++)
                                                    {
                                                        levels->item(0, column)->setText(values[column]);
                                                    }
                                                    dialog->findChild<QTabWidget*>("xyzProfileTabs")->setCurrentIndex(1);
                                                    dialog->findChild<QLineEdit*>("xyzAttribution")->setText(credit);
                                                    dialog->findChild<QLineEdit*>("xyzTermsUrl")->setText("https://maps.example.invalid/terms");
                                                    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                                                    configured = !dialog->isVisible();
                                                    if (dialog->isVisible())
                                                    {
                                                        dialog->reject();
                                                    }
                                                });
                             editor->findChild<QPushButton*>("xyzAdvanced")->click();
                             if (configured)
                             {
                                 editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                             }
                             if (editor->isVisible())
                             {
                                 editor->reject();
                             }
                         });
      window.findChild<QAction*>(QStringLiteral("newConnection"))->trigger();
      QVERIFY(configured);
      const auto connection = browser->index(0, 0, browser->index(1, 0));
      QVERIFY(connection.isValid());
      const auto id = browser->DescribeItem(connection).connectionId;
      const auto stored = browser->FindConnection(id);
      QVERIFY(stored && stored->xyzProfile);
      QCOMPARE(stored->xyzProfile->crs.text, std::string("EPSG:32650"));
      const auto tilePath = QStringLiteral("/xyz-regional/%1/3/0/1.png").arg(tileName);
      QCOMPARE(fixture.RequestCount(tilePath), 0u);
      QFile file(config);
      QVERIFY(file.open(QIODevice::ReadOnly));
      const auto persisted = QJsonDocument::fromJson(file.readAll()).object().value("connections").toArray().first().toObject().value("xyzProfile").toObject();
      QCOMPARE(persisted.value("attribution").toString(), credit);
      QCOMPARE(persisted.value("pixelRatio").toDouble(), serviceRatio);
      const auto item = mapweaver_test::MapIndexToView(*tree, connection);
      tree->setCurrentIndex(item);
      const auto add = window.findChild<QAction*>(QStringLiteral("addLayer"));
      add->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent() && controller->GetFrame()->GetMetadata().completeness == FrameCompleteness::Complete, 17000);
      QTRY_VERIFY(!label->isHidden());
      QCOMPARE(label->textFormat(), Qt::PlainText);
      QCOMPARE(label->text(), credit);
      QCOMPARE(label->accessibleName(), QStringLiteral("地图来源署名：%1").arg(credit));
      QVERIFY(label->testAttribute(Qt::WA_TransparentForMouseEvents));
      QCOMPARE(map->width() - label->geometry().right() - 1, 6);
      QCOMPARE(map->height() - label->geometry().bottom() - 1, 6);
      const auto frame = controller->GetFrame();
      const auto& tileRequests = frame->GetMetadata().layers.front().processing->requests;
      QCOMPARE(tileRequests.size(), std::size_t(1));
      QCOMPARE(tileRequests.front().encodedWidth, static_cast<std::uint32_t>(256 * serviceRatio));
      QCOMPARE(tileRequests.front().encodedHeight, static_cast<std::uint32_t>(128 * serviceRatio));
      QVERIFY(fixture.RequestCount(tilePath) > 0);
      const auto& source = frame->GetMetadata().layers.front().source;
      QCOMPARE(source->GetCrs()->GetDefinition().text, std::string("EPSG:32650"));
      const auto layerModel = window.findChild<MapLayerModel*>();
      QVERIFY(layerModel);
      const auto browserSummary = browser->GetSummary(connection);
      const auto layerSummary = layerModel->index(0, 0).data(Qt::UserRole).toString();
      QVERIFY2(browserSummary.contains(QStringLiteral("EPSG:32650")), qPrintable(browserSummary));
      QVERIFY2(browserSummary.contains(QStringLiteral("逻辑瓦片 256 × 128")), qPrintable(browserSummary));
      QVERIFY2(browserSummary.contains(QStringLiteral("服务像素比 %1").arg(serviceRatio)), qPrintable(browserSummary));
      QVERIFY2(layerSummary.contains(QStringLiteral("自动识别")), qPrintable(layerSummary));
      const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
      QVERIFY(pixels.IsSuccess());
      const auto pixelBytes = QByteArray(static_cast<const char*>(pixels.GetValue()->data), static_cast<qsizetype>(pixels.GetValue()->numBytes));
      const auto withOverlay = map->grab().toImage();
      label->hide();
      const auto withoutOverlay = map->grab().toImage();
      label->show();
      QVERIFY(withOverlay != withoutOverlay);
      QCOMPARE(withOverlay.copy(0, 0, 100, 100), withoutOverlay.copy(0, 0, 100, 100));
      const auto retained = frame->GetPixels(PixelFormat::Rgba8Srgb);
      QCOMPARE(QByteArray::fromRawData(static_cast<const char*>(retained.GetValue()->data), static_cast<qsizetype>(retained.GetValue()->numBytes)), pixelBytes);
      add->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent() && controller->GetScene()->layers.size() == 2, 12000);
      QCOMPARE(label->text(), credit);
      const auto second = controller->GetScene()->layers.back().source->GetInstanceId();
      QVERIFY(controller->SetLayerVisible(source->GetInstanceId(), false).IsSuccess());
      QVERIFY(!label->isHidden());
      QVERIFY(controller->SetLayerVisible(second, false).IsSuccess());
      QVERIFY(label->isHidden());
      QVERIFY(controller->SetLayerVisible(second, true).IsSuccess());
      QVERIFY(!label->isHidden());
      QVERIFY(controller->RemoveLayer(second).IsSuccess());
      QVERIFY(label->isHidden());
  }
    void ArcGisDesktopExpiresWithoutStoredPassword()
    {
        CheckArcLoginRenewal(false);
    }
    void RenewingMapIntentFinishesAtItsOwnBoundary_data()
    {
        QTest::addColumn<bool>("firstLayer");
        QTest::addColumn<QString>("ending");
        for (const auto firstLayer : {true, false})
        {
            for (const auto& ending : {QStringLiteral("cancel"), QStringLiteral("failure"), QStringLiteral("success")})
            {
                QTest::newRow(qPrintable((firstLayer ? QStringLiteral("first-xyz-") : QStringLiteral("canvas-crs-")) + ending)) << firstLayer << ending;
            }
        }
    }
    void RenewingMapIntentFinishesAtItsOwnBoundary()
    {
#ifndef _WIN32
        QSKIP("This fixture exercises the Windows protected issuer account");
#endif
        QFETCH(bool, firstLayer);
        QFETCH(QString, ending);
        GuiFixture fixture;
        QTemporaryDir directory;
        QVERIFY(fixture.session && directory.isValid());
        ServiceBrowserModel browser;
        ConnectionAccessManager access(directory.filePath(QStringLiteral("connections.json")), fixture.runtime, fixture.session);
        MapController controller(fixture.runtime, fixture.session, &browser);
        const auto cleanup = qScopeGuard([&] { controller.PrepareClose(); fixture.Close(); });
        controller.SetConnectionAccessManager(&access);
        QVERIFY(controller.SetViewport(QSize(64, 64), 1.0).IsSuccess());
        ConnectionRecord record;
        record.id = QUuid::createUuid();
        record.protocol = ConnectionProtocol::Xyz;
        record.name = QStringLiteral("续期瓦片");
        record.url = fixture.Url(QStringLiteral("/tiles/{z}/{x}/{y}.png"));
        record.xyzMaxZoom = 0;
        ConnectionAuthProfile profile;
        profile.revision = QUuid::createUuid();
        profile.remembered = true;
        profile.spec.method = ResourceAuthMethod::ArcGisToken;
        const auto issuerPath = ending == QStringLiteral("failure") ? QStringLiteral("/token-fixture/unavailable/generateToken") : QStringLiteral("/token-fixture/slow/generateToken");
        auto& issuer = profile.arcGis;
        issuer.mode = DesktopArcGisLogin::Server;
        issuer.issuerUrl = fixture.Url(issuerPath);
        issuer.resourceRoot = fixture.Url(QStringLiteral("/tiles"));
        issuer.placement = ArcGisTokenPlacement::EsriAuthorization;
        issuer.binding = ArcGisClientBinding::Referer;
        issuer.bindingValue = QStringLiteral("https://app.example.invalid/map");
        issuer.expirationMinutes = 37;
        issuer.rememberIssuerPassword = true;
        profile.spec.scopes.push_back({issuer.resourceRoot.toStdString(), ServiceRequestRole::Tile, true, false});
        record.authProfile = profile;
        controller.UpdateConnections({record});
        ArcGisTokenInfo info;
        info.issuerUrl = issuer.issuerUrl.toStdString();
        info.resourceRoot = issuer.resourceRoot.toStdString();
        info.placement = issuer.placement;
        info.binding = issuer.binding;
        info.bindingValue = issuer.bindingValue.toStdString();
        info.httpsOnly = true;
        const auto target = fixture.Resolve("EPSG:4326");
        const auto source = fixture.Resolve("EPSG:3857");
        QVERIFY(source && target);
        info.expiresUtcMilliseconds = QDateTime::currentMSecsSinceEpoch() + (firstLayer ? 600 : 3500);
        const auto identity = fixture.runtime->ImportArcGisToken(info, profile.spec.scopes, "fixture-initial");
        QVERIFY(identity.IsSuccess());
        QVERIFY(access.ActivateArcGis(record, *identity.GetValue(), QStringLiteral("测试员").toUtf8() + QByteArray(1, '\0') + QByteArrayLiteral("sample +/&=")).IsSuccess());
        if (!firstLayer)
        {
            const auto view = controller.MakeView(source, {{-1000000, -1000000, 1000000, 1000000}});
            QVERIFY(view.IsSuccess() && controller.ApplyView(*view.GetValue()).IsSuccess());
            QVERIFY(controller.AddLayer(record).IsSuccess());
            QTRY_VERIFY_WITH_TIMEOUT(controller.IsFrameCurrent() && controller.GetFrame()->GetMetadata().completeness == FrameCompleteness::Complete, 10000);
        }
        const auto previous = controller.GetFrame();
        QTRY_VERIFY_WITH_TIMEOUT((*identity.GetValue())->IsExpired(), 8000);
        const auto tilePath = QStringLiteral("/tiles/0/0/0.png");
        const auto tilesBefore = fixture.RequestCount(tilePath);
        bool observedWait = false;
        int completions = 0;
        std::uint64_t completedRevision = 0;
        Status completion = Status::Ok();
        connect(&controller, &MapController::AccessWaitChanged, this, [&]
        {
            observedWait = observedWait || controller.IsMapWaitingForAccess();
        });
        connect(&controller, &MapController::CanvasCrsChangeFinished, this, [&](const std::uint64_t revision, const Status& result)
        {
            completedRevision = revision;
            completion = result;
            completions++;
            // 以信号发出的这个事件轮次为准，不能用稍后成功建立的新场景补证提前报出的成功。
            if (result.IsSuccess()) { QVERIFY(controller.GetCanvasCrs() == target && controller.GetScene() && controller.GetScene()->view.crs == target); }
        });
        std::uint64_t requestedRevision = 0;
        if (firstLayer)
        {
            QVERIFY(controller.AddLayer(record).IsSuccess());
        }
        else
        {
            const auto request = controller.RequestCanvasCrs(target);
            QVERIFY(request.IsSuccess());
            requestedRevision = *request.GetValue();
        }
        QTRY_VERIFY_WITH_TIMEOUT(observedWait, 5000);
        if (ending == QStringLiteral("cancel"))
        {
            QCOMPARE(completions, 0);
            QVERIFY(controller.IsMapWaitingForAccess());
            QVERIFY(firstLayer ? controller.Cancel().IsSuccess() : controller.CancelCanvasCrsChange(requestedRevision).IsSuccess());
        }
        QTRY_VERIFY_WITH_TIMEOUT(!controller.IsMapWaitingForAccess(), 8000);
        if (!firstLayer)
        {
            QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 4000);
            QCOMPARE(completedRevision, requestedRevision);
            QCOMPARE(completion.IsSuccess(), ending == QStringLiteral("success"));
            if (ending == QStringLiteral("cancel")) { QCOMPARE(completion.GetCode(), StatusCode::Canceled); }
            QVERIFY(controller.GetCanvasCrs() == (completion.IsSuccess() ? target : source));
        }
        if (ending == QStringLiteral("success"))
        {
            QTRY_VERIFY_WITH_TIMEOUT(controller.IsFrameCurrent() && controller.GetFrame() != previous && controller.GetFrame()->GetMetadata().completeness == FrameCompleteness::Complete, 10000);
            QVERIFY(fixture.RequestCount(tilePath) > tilesBefore);
        }
        else
        {
            QVERIFY(controller.GetFrame() == previous);
            QCOMPARE(controller.GetWorkState(), !firstLayer ? MapWorkState::Ready : ending == QStringLiteral("cancel") ? MapWorkState::Canceled : MapWorkState::Failed);
            QCOMPARE(fixture.RequestCount(tilePath), tilesBefore);
        }
    }
    void ArcGisDesktopCoalescesExplicitlyRememberedIssuerRenewal()
    {
        CheckArcLoginRenewal(true);
    }
    void StartupConfigurationDiagnosticsRemainAvailable_data()
    {
        QTest::addColumn<bool>("allBroken");
        QTest::newRow("custom-crs-only") << false;
        QTest::newRow("connection-crs-and-proxy") << true;
    }
    void StartupConfigurationDiagnosticsRemainAvailable()
    {
        QFETCH(bool, allBroken);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto config = directory.filePath(QStringLiteral("connections.json"));
        QStringList brokenFiles{CustomCrsStore::GetPathForConnectionConfig(config)};
        if (allBroken) { brokenFiles << config << ProxySettingsStore::GetPathForConnectionConfig(config); }
        const QByteArray broken("not a settings document");
        for (const auto& path : brokenFiles)
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(broken), broken.size());
        }
        for (int pass = 0; pass < 2; pass++)
        {
            GuiFixture fixture;
            QVERIFY(fixture.session);
            MainWindow window(fixture.runtime, fixture.session, config);
            const WindowCleanup cleanup(window, fixture);
            const auto initialStatus = window.findChild<QLabel*>(QStringLiteral("mapStatus"));
            QVERIFY(initialStatus);
            QCOMPARE(initialStatus->text().contains(QStringLiteral("坐标系库损坏")), pass == 0);
            QCOMPARE(initialStatus->text().contains(QStringLiteral("连接目录损坏")), pass == 0 && allBroken);
            QCOMPARE(initialStatus->text().contains(QStringLiteral("代理设置文件损坏")), pass == 0 && allBroken);
            window.resize(880, 590);
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            const auto indicator = window.findChild<QLabel*>(QStringLiteral("connectionStoreStatus"));
            QVERIFY(indicator);
            QCOMPARE(indicator->isVisible(), pass == 0);
            if (pass != 0) { QVERIFY(indicator->toolTip().isEmpty()); continue; }
            const auto diagnostic = indicator->toolTip();
            QVERIFY(diagnostic.contains(QStringLiteral("坐标系库损坏")));
            QCOMPARE(diagnostic.contains(QStringLiteral("连接目录损坏")), allBroken);
            QCOMPARE(diagnostic.contains(QStringLiteral("代理设置文件损坏")), allBroken);
            if (!allBroken)
            {
                window.findChild<QAction*>(QStringLiteral("saveConnections"))->trigger();
                QVERIFY(indicator->isVisible() && indicator->toolTip().contains(QStringLiteral("坐标系库损坏")));
            }
            window.close();
            QVERIFY(fixture.Close());
            QTRY_VERIFY(!window.isVisible());
            for (const auto& path : brokenFiles)
            {
                QFile file(path);
                QVERIFY(file.open(QIODevice::ReadOnly));
                QCOMPARE(file.readAll(), broken);
                file.close();
                QVERIFY(file.remove()); // 仅移除本用例生成的损坏输入，下一次全新窗口不应误报。
            }
        }
    }
    void ConnectionIdentityEditorFeedsProtectedWmsAndReopensOnlyWhenRemembered()
    {
        CheckConnectionIdentityEditor(ResourceAuthMethod::Bearer);
    }
    void BasicConnectionEditorAndProtectedReopenPreserveLegacyCharset()
    {
        CheckConnectionIdentityEditor(ResourceAuthMethod::Basic);
    }
    void QueryKeyConnectionEditorAndReopenKeepKeyOutOfPlainCatalog()
    {
        CheckConnectionIdentityEditor(ResourceAuthMethod::ApiKeyQuery);
    }
    void WmsMissingDimensionsPromptBeforeAnyMapRead()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("dimensions.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(820, 590);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto browser = window.findChild<ServiceBrowserModel*>();
        const auto tree = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const auto add = window.findChild<QAction*>(QStringLiteral("addLayer"));
        QVERIFY(controller && browser && tree && add);
        ConnectionRecord connection;
        connection.id = QUuid::createUuid();
        connection.name = QStringLiteral("时次与场景");
        connection.url = fixture.Url(QStringLiteral("/scene/identify-dimensions/capabilities?SERVICE=WMS"));
        controller->UpdateConnections({connection});
        QVERIFY(controller->DiscoverConnection(connection.id).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(browser->GetSource(connection.id), 10000);
        const auto target = mapweaver_test::MapIndexToView(*tree, browser->FindLayerIndex(connection.id, 2));
        QVERIFY(target.isValid());
        tree->setCurrentIndex(target);
        QVERIFY(add->isEnabled());
        bool canceled = false;
        QTimer::singleShot(0, &window, [&]()
        {
            if (const auto dialog = window.findChild<QDialog*>(QStringLiteral("wmsLayerDialog")))
            {
                canceled = true;
                dialog->reject();
            }
        });
        add->trigger();
        QVERIFY(canceled);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/identify-dimensions/map")), 0u);
        bool checked = false;
        QTimer::singleShot(0, &window, [&]()
        {
            const auto dialog = window.findChild<QDialog*>(QStringLiteral("wmsLayerDialog"));
            if (!dialog)
            {
                return;
            }
            const auto buttons = dialog->findChild<QDialogButtonBox*>();
            const auto time = dialog->findChild<QComboBox*>(QStringLiteral("wmsDimension_time"));
            const auto height = dialog->findChild<QComboBox*>(QStringLiteral("wmsDimension_Elevation"));
            const auto scenario = dialog->findChild<QComboBox*>(QStringLiteral("wmsDimension_Scenario"));
            if (!buttons || !time || !height || !scenario || buttons->button(QDialogButtonBox::Ok)->isEnabled() || !scenario->currentText().isEmpty())
            {
                dialog->reject();
                return;
            }
            const auto ok = buttons->button(QDialogButtonBox::Ok);
            scenario->setCurrentText(QStringLiteral("Run + A"));
            time->setEditText(QStringLiteral("2026-01-05"));
            ok->click();
            if (!dialog->isVisible() || fixture.RequestCount(QStringLiteral("/scene/identify-dimensions/map")) != 0u || !height->currentText().isEmpty())
            {
                dialog->reject();
                return;
            }
            time->setEditText(QStringLiteral("2026-01-02"));
            checked = true;
            ok->click();
            if (dialog->isVisible())
            {
                dialog->reject();
            }
        });
        add->trigger();
        QVERIFY(checked);
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent() && controller->GetFrame()->GetMetadata().completeness == FrameCompleteness::Complete, 15000);
        const auto frame = controller->GetFrame();
        const auto selection = frame->GetMetadata().layers.front().source->GetWmsSelection();
        QVERIFY(selection);
        QCOMPARE(selection->dimensions.size(), std::size_t{2});
        const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
        QVERIFY(pixels.IsSuccess());
        const auto grid = frame->GetMetadata().view.grid;
        const auto* middle = static_cast<const std::uint8_t*>(pixels.GetValue()->data) + (grid.numRows / 2) * pixels.GetValue()->rowStride + (grid.numColumns / 2) * 4;
        QCOMPARE(middle[0], 80);
        QCOMPARE(middle[1], 100);
        QCOMPARE(middle[2], 210);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/identify-dimensions/map")), 1u);
    }
    void ImageServerQualityRequiresEligibleFormatAndKeepsZero()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        QVERIFY(fixture.session && directory.isValid());
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("quality.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(850, 620);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto browser = window.findChild<ServiceBrowserModel*>();
        const auto controller = window.findChild<MapController*>();
        const auto tree = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        ConnectionRecord record;
        record.id = QUuid::createUuid();
        record.protocol = ConnectionProtocol::ArcGisRest;
        record.name = QStringLiteral("渲染影像质量");
        record.url = fixture.Url("/arcgis/rest/services/Raster/Study/ImageServer?case=quality");
        controller->UpdateConnections({record});
        QVERIFY(controller->DiscoverConnection(record.id).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(browser->GetArcSource(record.id, record.url), 8500);
        const auto root = browser->FindLayerIndex(record.id, 0);
        browser->fetchMore(root);
        const auto whole = mapweaver_test::MapIndexToView(*tree, browser->index(0, 0, root));
        tree->expand(whole.parent().parent());
        tree->expand(whole.parent());
        tree->setCurrentIndex(whole);
        bool checked = false;
        QTimer::singleShot(0, &window, [&]
        {
            const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog)
            {
                return;
            }
            const auto quality = dialog->findChild<QSpinBox*>("arcGisCompressionQuality");
            const auto mode = dialog->findChild<QComboBox*>("arcGisRenderMode");
            const auto formats = dialog->findChild<QComboBox*>("arcGisFormat");
            const auto submit = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            if (!quality || quality->isVisible() || quality->value() != -1)
            {
                dialog->reject();
                return;
            }
            mode->setCurrentIndex(mode->findData(static_cast<int>(ArcGisRenderMode::DynamicExport)));
            formats->setCurrentIndex(formats->findText("jpg", Qt::MatchFixedString));
            if (!quality->isVisible() || !submit->isEnabled())
            {
                dialog->reject();
                return;
            }
            quality->setValue(0);
            formats->setCurrentIndex(formats->findText("png", Qt::MatchFixedString));
            if (submit->isEnabled() || !quality->isVisible() || quality->value() != 0)
            {
                dialog->reject();
                return;
            }
            formats->setCurrentIndex(formats->findText("jpg", Qt::MatchFixedString));
            checked = submit->isEnabled() && quality->value() == 0;
            if (checked)
            {
                submit->click();
            }
            else
            {
                dialog->reject();
            }
        });
        window.findChild<QAction*>("layerOptions")->trigger();
        QVERIFY(checked);
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 12000);
        const auto frame = controller->GetFrame();
        QVERIFY(frame && frame->GetMetadata().completeness == FrameCompleteness::Complete);
        QCOMPARE(frame->GetMetadata().layers.front().source->GetArcGisSelection()->compressionQuality, 0);
        const auto plane = frame->GetPixels(PixelFormat::Rgba8Srgb);
        QVERIFY(plane.IsSuccess());
        const auto& pixels = *plane.GetValue();
        const auto color = static_cast<const std::uint8_t*>(pixels.data) + (pixels.height / 2) * pixels.rowStride + (pixels.width * 3 / 4) * 4;
        QVERIFY(std::abs(color[1] - 174) <= 5 && std::abs(color[2] - 128) <= 5 && color[3] == 255);
        QCOMPARE(fixture.RequestCount("/arcgis-output/quality/0.jpg"), 1u);
    }
    void ArcGisTimeEditorKeepsExplicitOffsetAndDoesNotSwitchCache()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("arc-time.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(820, 590);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto browser = window.findChild<ServiceBrowserModel*>();
        const auto controller = window.findChild<MapController*>();
        const auto tree = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        ConnectionRecord record;
        record.id = QUuid::createUuid();
        record.protocol = ConnectionProtocol::ArcGisRest;
        record.name = QStringLiteral("分时影像");
        record.url = fixture.Url(QStringLiteral("/arcgis/rest/services/Raster/Study/ImageServer?case=temporal"));
        controller->UpdateConnections({record});
        QVERIFY(controller->DiscoverConnection(record.id).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(browser->GetArcSource(record.id, record.url), 10000);
        const auto connection = browser->FindLayerIndex(record.id, 0);
        const auto whole = browser->index(0, 0, connection);
        QVERIFY(whole.isValid());
        const auto inView = mapweaver_test::MapIndexToView(*tree, whole);
        tree->expand(inView.parent().parent());
        tree->expand(inView.parent());
        tree->setCurrentIndex(inView);
        bool guarded = false;
        QTimer::singleShot(0, &window, [&]
        {
            const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog)
            {
                return;
            }
            const auto mode = dialog->findChild<QComboBox*>(QStringLiteral("arcGisRenderMode"));
            const auto time = dialog->findChild<QLineEdit*>(QStringLiteral("arcGisTimeInstant"));
            const auto buttons = dialog->findChild<QDialogButtonBox*>();
            if (!mode || !time || !buttons)
            {
                dialog->reject();
                return;
            }
            const auto confirm = buttons->button(QDialogButtonBox::Ok);
            const auto dynamicIndex = mode->findData(static_cast<int>(ArcGisRenderMode::DynamicExport));
            const auto cachedIndex = mode->findData(static_cast<int>(ArcGisRenderMode::CachedTiles));
            const bool initiallyCached = !time->isEnabled() && time->text().isEmpty();
            mode->setCurrentIndex(dynamicIndex);
            time->setText(QStringLiteral("2020-01-02T08:00:00"));
            const bool rejectedLocal = !confirm->isEnabled();
            time->setText(QStringLiteral("2020-01-02T08:00:00+08:00"));
            mode->setCurrentIndex(cachedIndex);
            const bool rejectedCache = !confirm->isEnabled() && !time->text().isEmpty();
            mode->setCurrentIndex(dynamicIndex);
            guarded = initiallyCached && rejectedLocal && rejectedCache && confirm->isEnabled();
            if (guarded)
            {
                confirm->click();
            }
            else
            {
                dialog->reject();
            }
        });
        window.findChild<QAction*>(QStringLiteral("layerOptions"))->trigger();
        QVERIFY(guarded);
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent() && controller->GetFrame()->GetMetadata().completeness == FrameCompleteness::Complete, 14000);
        const auto frame = controller->GetFrame();
        const auto selected = frame->GetMetadata().layers.front().source->GetArcGisSelection();
        QVERIFY(selected && selected->hasTimeInstant);
        QCOMPARE(selected->timeUtcMilliseconds, std::int64_t{1577923200000LL});
        QCOMPARE(selected->mode, ArcGisRenderMode::DynamicExport);
        const auto plane = frame->GetPixels(PixelFormat::Rgba8Srgb);
        QVERIFY(plane.IsSuccess());
        const auto& pixelGrid = frame->GetMetadata().view.grid;
        const auto* center = static_cast<const std::uint8_t*>(plane.GetValue()->data) + (pixelGrid.numRows / 2) * plane.GetValue()->rowStride + (pixelGrid.numColumns / 2) * 4;
        QCOMPARE(center[1], std::uint8_t{95});
        QCOMPARE(fixture.RequestCount(QStringLiteral("/arcgis/rest/services/Raster/Study/ImageServer/exportImage")), 1u);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/arcgis/rest/services/Raster/Study/ImageServer/tile/7/0/0")), 0u);
    }
    void ArcGisFolderWholeMapAndSingleLayerUseDistinctRequests()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("arcgis.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(820, 590);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto browser = window.findChild<ServiceBrowserModel*>();
        const auto controller = window.findChild<MapController*>();
        const auto tree = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        QVERIFY(browser && controller && tree);
        QTimer::singleShot(0, &window, [&]
        {
            const auto dialog = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
            if (!dialog)
            {
                return;
            }
            const auto kind = dialog->findChild<QComboBox*>(QStringLiteral("connectionProtocol"));
            kind->setCurrentIndex(kind->findData(static_cast<int>(ConnectionProtocol::ArcGisRest)));
            dialog->findChild<QLineEdit*>(QStringLiteral("connectionName"))->setText(QStringLiteral("城市目录"));
            dialog->findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->setPlainText(fixture.Url(QStringLiteral("/arcgis/rest/services")));
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        window.findChild<QAction*>(QStringLiteral("newConnection"))->trigger();
        const auto root = browser->index(0, 0, browser->index(2, 0));
        QVERIFY(root.isValid());
        QTRY_COMPARE_WITH_TIMEOUT(browser->rowCount(root), 3, 10000);
        const auto id = browser->DescribeItem(root).connectionId;
        const auto subfolder = browser->index(0, 0, root), city = browser->index(1, 0, root);
        QVERIFY(!controller->GetScene());
        QCOMPARE(fixture.RequestCount(QStringLiteral("/arcgis/rest/services/Raster")), 0u);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/arcgis/rest/services/City/MapServer")), 0u);
        const auto viewIndex = [&](const QModelIndex& index) { return mapweaver_test::MapIndexToView(*tree, index); };
        tree->expand(viewIndex(root));
        tree->expand(viewIndex(city));
        QVERIFY2(QTest::qWaitFor([&] { return browser->GetArcSource(id, browser->DescribeItem(city).arcUrl) != nullptr; }, 6000), qPrintable(browser->GetSummary(city)));
        const auto all = browser->index(0, 0, city), transport = browser->index(1, 0, city);
        QCOMPARE(all.data().toString(), QStringLiteral("整张地图"));
        QVERIFY(browser->DescribeItem(all).kind == BrowserNodeKind::Layer);
        QVERIFY(browser->GetLayerInput(all).IsSuccess());
        const auto add = [&](const QModelIndex& index)
        {
            const auto visible = viewIndex(index);
            QVERIFY(visible.isValid());
            tree->expand(visible.parent());
            tree->scrollTo(visible);
            const auto hit = tree->visualRect(visible).center();
            QCOMPARE(tree->indexAt(hit), visible);
            QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, hit);
            QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, hit);
        };
        add(all);
        QVERIFY2(QTest::qWaitFor([&] { return controller->IsFrameCurrent(); }, 8000), qPrintable(controller->GetStatusText() + QString::fromStdString(controller->GetLastStatus().GetDiagnostic() + controller->GetWorkStatus().GetDiagnostic())));
        const auto first = controller->GetFrame()->GetMetadata().layers[0].source;
        QCOMPARE(first->GetArcGisSelection()->mode, ArcGisRenderMode::CachedTiles);
        tree->expand(viewIndex(transport));
        browser->fetchMore(transport);
        const auto road = browser->index(0, 0, transport);
        QCOMPARE(road.data().toString(), QStringLiteral("道路"));
        add(road);
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent() && controller->GetFrame()->GetMetadata().layers.size() == 2, 20000);
        const auto& dynamic = *controller->GetFrame()->GetMetadata().layers[1].source->GetArcGisSelection();
        QCOMPARE(dynamic.mode, ArcGisRenderMode::DynamicExport);
        QVERIFY(dynamic.layerIds == std::vector<std::int32_t>{19});
        QCOMPARE(fixture.RequestCount(QStringLiteral("/arcgis/rest/services/City/MapServer/export")), 1u);
        tree->expand(viewIndex(subfolder));
        QTRY_COMPARE_WITH_TIMEOUT(browser->rowCount(subfolder), 1, 8000);
        QCOMPARE(browser->index(0, 0, subfolder).data().toString(), QStringLiteral("Study"));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/arcgis/rest/services/Raster/Study/ImageServer")), 0u);
    }
    void BrowserRetainsLoadedProtocolPaths_data()
    {
        QTest::addColumn<QString>("protocol");
        QTest::addColumn<bool>("filter");
        QTest::newRow("mixed-search-wms") << QStringLiteral("WMS") << true;
        QTest::newRow("mixed-search-wmts-identifier") << QStringLiteral("WMTS") << true;
        QTest::newRow("arcgis-search-nested-layer") << QStringLiteral("ArcGIS") << true;
        QTest::newRow("mixed-keep-wmts-after-deletion") << QStringLiteral("WMTS") << false;
        QTest::newRow("arcgis-keep-layer-after-deletion") << QStringLiteral("ArcGIS") << false;
    }
    void StopMapWhileRenewingKeepsCatalog()
    {
        CheckArcLoginRenewal(true, QStringLiteral("map"));
    }
    void StopCatalogWhileRenewingKeepsMap()
    {
        CheckArcLoginRenewal(true, QStringLiteral("catalog"));
    }
    void BrowserRetainsLoadedProtocolPaths()
    {
        QFETCH(QString, protocol);
        QFETCH(bool, filter);
        GuiFixture fixture;
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("browser.json")));
        const WindowCleanup cleanup(window, fixture);
        window.show();
        const auto controller = window.findChild<MapController*>();
        const auto browser = window.findChild<ServiceBrowserModel*>();
        const auto tree = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const bool arc = protocol == QStringLiteral("ArcGIS");
        ConnectionRecord record;
        record.id = QUuid::createUuid();
        record.name = QStringLiteral("地图来源");
        record.protocol = arc ? ConnectionProtocol::ArcGisRest : ConnectionProtocol::Wms;
        record.url = fixture.Url(arc ? QStringLiteral("/arcgis/rest/services") : QStringLiteral("/combined/service"));
        auto other = record;
        other.id = QUuid::createUuid();
        other.name = QStringLiteral("另一个连接");
        controller->UpdateConnections({other, record});
        QVERIFY(controller->DiscoverConnection(record.id).IsSuccess());
        const auto connection = browser->FindLayerIndex(record.id, 0);
        QModelIndex leaf;
        QString lookup;
        if (arc)
        {
            QTRY_COMPARE_WITH_TIMEOUT(browser->rowCount(connection), 3, 6000);
            const auto city = browser->index(1, 0, connection);
            const auto url = browser->DescribeItem(city).arcUrl;
            QVERIFY(controller->DiscoverArcResource(record.id, url).IsSuccess());
            QTRY_VERIFY_WITH_TIMEOUT(browser->GetArcSource(record.id, url), 6000);
            const auto group = browser->index(1, 0, city);
            browser->fetchMore(group);
            leaf = browser->index(0, 0, group);
            lookup = QStringLiteral("道路");
            QCOMPARE(leaf.data().toString(), lookup);
        }
        else
        {
            QTRY_VERIFY_WITH_TIMEOUT(browser->GetSource(record.id) && browser->GetWmtsSource(record.id), 6000);
            if (protocol == QStringLiteral("WMS"))
            {
                leaf = browser->FindLayerIndex(record.id, 2);
                lookup = leaf.data().toString();
            }
            else
            {
                const auto group = browser->index(1, 0, connection);
                browser->fetchMore(group);
                leaf = browser->index(0, 0, group);
                lookup = QString::fromStdString(browser->GetWmtsSource(record.id)->GetLayers().front().identifier);
                QVERIFY(!leaf.data().toString().contains(lookup, Qt::CaseInsensitive));
            }
        }
        QVERIFY(leaf.isValid() && !lookup.isEmpty());
        const auto label = leaf.data().toString();
        const auto requests = fixture.Requests().size();
        if (filter)
        {
            window.findChild<QLineEdit*>(QStringLiteral("browserFilter"))->setText(lookup);
            QVERIFY(mapweaver_test::MapIndexToView(*tree, leaf).isValid());
            if (!arc)
            {
                const auto otherGroup = browser->index(protocol == QStringLiteral("WMS") ? 1 : 0, 0, connection);
                QVERIFY(!mapweaver_test::MapIndexToView(*tree, otherGroup).isValid());
            }
        }
        else
        {
            tree->expandToDepth(0);
            QVector<QModelIndex> ancestors;
            for (auto parent = leaf.parent(); parent.isValid(); parent = parent.parent())
            {
                ancestors.prepend(parent);
            }
            for (const auto& parent : ancestors)
            {
                tree->expand(mapweaver_test::MapIndexToView(*tree, parent));
            }
            tree->setCurrentIndex(mapweaver_test::MapIndexToView(*tree, leaf));
            const std::unique_ptr<QMimeData> oldDrag(browser->mimeData({leaf}));
            controller->UpdateConnections({record});
            QCOMPARE(tree->currentIndex().data().toString(), label);
            for (auto parent = tree->currentIndex().parent(); parent.isValid(); parent = parent.parent())
            {
                QVERIFY(tree->isExpanded(parent));
            }
            QVERIFY(!browser->DecodeLayerInput(oldDrag.get()).IsSuccess());
            record.url += QStringLiteral("?changed=1");
            controller->UpdateConnections({record});
            QVERIFY(!tree->currentIndex().isValid());
        }
        QCOMPARE(fixture.Requests().size(), requests);
    }
    void DualProtocolConnectionKeepsBothCatalogsAndAddsWmts()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(820, 590);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto browser = window.findChild<ServiceBrowserModel*>();
        const auto tree = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        ConnectionRecord record;
        record.id = QUuid::createUuid();
        record.name = QStringLiteral("双协议服务");
        record.url = fixture.Url(QStringLiteral("/combined/service"));
        controller->UpdateConnections({record});
        QVERIFY(controller->DiscoverConnection(record.id).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(browser->GetSource(record.id) && browser->GetWmtsSource(record.id), 10000);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/combined/service")), 2u);
        const auto connection = browser->FindLayerIndex(record.id, 0);
        QCOMPARE(browser->rowCount(connection), 2);
        const auto wms = browser->index(0, 0, connection);
        const auto wmts = browser->index(1, 0, connection);
        QCOMPARE(wms.data().toString(), QStringLiteral("WMS"));
        QCOMPARE(wmts.data().toString(), QStringLiteral("WMTS"));
        QVERIFY(browser->FindLayerIndex(record.id, 2).isValid());
        browser->fetchMore(wmts);
        const auto layer = browser->index(0, 0, wmts);
        QCOMPARE(layer.data().toString(), QStringLiteral("格网地图"));
        const auto viewLayer = mapweaver_test::MapIndexToView(*tree, layer);
        for (const auto& ancestor : {connection.parent(), connection, wmts})
        {
            tree->expand(mapweaver_test::MapIndexToView(*tree, ancestor));
        }
        tree->scrollTo(viewLayer);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(viewLayer).center());
        QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(viewLayer).center());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 15000);
        const auto& current = controller->GetFrame()->GetMetadata();
        QCOMPARE(current.layers.size(), std::size_t(1));
        QCOMPARE(current.layers.front().source->GetKind(), LayerSourceKind::Wmts);
        QCOMPARE(current.layers.front().source->GetWmtsSelection()->matrixSet, std::string("geographic"));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/wmts/tile")), 4u);
    }
    void XyzConnectionAddsFromBrowserAndDragsWithoutDiscovery()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        const auto config = directory.filePath(QStringLiteral("connections.json"));
        MainWindow window(fixture.runtime, fixture.session, config);
        const WindowCleanup cleanup(window, fixture);
        window.resize(820, 580);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTimer::singleShot(0, &window, [&]
        {
            const auto dialog = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
            if (!dialog)
            {
                return;
            }
            const auto protocol = dialog->findChild<QComboBox*>(QStringLiteral("connectionProtocol"));
            protocol->setCurrentIndex(protocol->findData(static_cast<int>(ConnectionProtocol::Xyz)));
            dialog->findChild<QLineEdit*>(QStringLiteral("connectionName"))->setText(QStringLiteral("四片地图"));
            dialog->findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->setPlainText(fixture.Url(QStringLiteral("/tiles/{z}/{x}/{y}.png")));
            dialog->findChild<QSpinBox*>(QStringLiteral("xyzMinZoom"))->setValue(1);
            dialog->findChild<QSpinBox*>(QStringLiteral("xyzMaxZoom"))->setValue(1);
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        window.findChild<QAction*>(QStringLiteral("newConnection"))->trigger();
        const auto controller = window.findChild<MapController*>();
        const auto browser = window.findChild<ServiceBrowserModel*>();
        const auto tree = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const auto layers = window.findChild<MapLayerModel*>();
        QVERIFY(browser && tree && layers && controller);
        const auto connection = browser->index(0, 0, browser->index(1, 0));
        QVERIFY(connection.isValid());
        QCOMPARE(connection.data().toString(), QStringLiteral("四片地图"));
        const auto summary = browser->GetSummary(connection);
        QVERIFY2(summary.contains(QStringLiteral("EPSG:3857")) && summary.contains(QStringLiteral("逻辑瓦片 256 × 256")) && summary.contains(QStringLiteral("服务像素比 1")), qPrintable(summary));
        QVERIFY(!browser->hasChildren(connection));
        QCOMPARE(layers->rowCount(), 0);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/tiles/1/0/0.png")), 0u);
        const auto index = mapweaver_test::MapIndexToView(*tree, connection);
        tree->expand(index.parent());
        tree->scrollTo(index);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(index).center());
        QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(index).center());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 15000);
        QCOMPARE(layers->rowCount(), 1);
        QCOMPARE(layers->index(0, 0).data().toString(), QStringLiteral("四片地图"));
        const auto first = controller->GetFrame()->GetMetadata().layers.front().source;
        QVERIFY(first->GetXyzSpec() && first->GetXyzSpec()->minZoom == 1 && first->GetXyzSpec()->maxZoom == 1);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/tiles/1/0/0.png")), 1u);
        const std::unique_ptr<QMimeData> mime(browser->mimeData({connection}));
        QVERIFY(layers->dropMimeData(mime.get(), Qt::CopyAction, 0, 0, {}));
        QTRY_COMPARE_WITH_TIMEOUT(layers->rowCount(), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 15000);
        QVERIFY(controller->GetFrame()->GetMetadata().layers.back().source->GetInstanceId() != first->GetInstanceId());
    }
    void IdentifyClicksCurrentMapAndChoosesWithoutRepeating()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(960, 650);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto map = window.findChild<MapWidget*>();
        const auto source = fixture.Discover(QStringLiteral("/scene/identify/capabilities"));
        QVERIFY(source && controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 8000);
        const auto panel = window.findChild<QDockWidget*>(QStringLiteral("identifyDock"));
        const auto tree = window.findChild<QTreeView*>(QStringLiteral("identifyTree"));
        const auto modes = window.findChild<QComboBox*>(QStringLiteral("identifyMode"));
        const auto action = window.findChild<QAction*>(QStringLiteral("identifyFeatures"));
        QVERIFY(panel && tree && modes && action);
        QVERIFY(!panel->isVisible());
        QCOMPARE(modes->count(), 4);
        action->trigger();
        const auto click = [&]
        {
            const auto shown = map->GetPresentation();
            const auto original = QPointF(shown.image.width() * 0.31, shown.image.height() * 0.58);
            const auto point = (shown.imageToPhysical.map(original) / map->devicePixelRatioF()).toPoint();
            const auto physical = shown.imageToPhysical.inverted().map(QPointF(point) * map->devicePixelRatioF());
            QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, point);
            return QStringLiteral("%1:%2").arg(static_cast<int>(std::floor(physical.x()))).arg(static_cast<int>(std::floor(physical.y())));
        };
        const auto expected = click();
        QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible() && tree->model()->rowCount() == 1, 5000);
        const auto layer = tree->model()->index(0, 0);
        const auto feature = tree->model()->index(0, 0, layer);
        QCOMPARE(feature.data().toString(), expected);
        QCOMPARE(tree->model()->rowCount(feature), 5);
        const auto nameField = tree->model()->index(3, 0, feature);
        QCOMPARE(nameField.data().toString(), QStringLiteral("name"));
        QVERIFY(tree->visualRect(nameField).width() >= tree->fontMetrics().horizontalAdvance(QStringLiteral("missingValue")));
        tree->setCurrentIndex(nameField);
        QCOMPARE(window.findChild<QPlainTextEdit*>(QStringLiteral("identifyValue"))->toPlainText(), QStringLiteral("name\n中文"));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/identify/info")), 1u);
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 8000);
        QVERIFY(controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 8000);
        modes->setCurrentIndex(1);
        click();
        QTRY_COMPARE_WITH_TIMEOUT(tree->model()->rowCount(), 1, 5000);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/identify/info")), 2u);
        modes->setCurrentIndex(2);
        click();
        QTRY_COMPARE_WITH_TIMEOUT(tree->model()->rowCount(), 2, 5000);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/identify/info")), 4u);
        modes->setCurrentIndex(3);
        click();
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QMenu*>(QStringLiteral("identifyCandidates")), 5000);
        const auto menu = window.findChild<QMenu*>(QStringLiteral("identifyCandidates"));
        QVERIFY(menu->actions().size() >= 2);
        menu->actions()[1]->trigger();
        menu->close();
        QCOMPARE(tree->model()->rowCount(), 1);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/identify/info")), 6u);
    }
    void IdentifyRejectsMarginsPreviewAndClearsEmptyResult()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(960, 650);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto map = window.findChild<MapWidget*>();
        const auto status = window.findChild<QLabel*>(QStringLiteral("mapStatus"));
        const auto panel = window.findChild<QDockWidget*>(QStringLiteral("identifyDock"));
        const auto tree = window.findChild<QTreeView*>(QStringLiteral("identifyTree"));
        const auto slow = fixture.Discover(QStringLiteral("/scene/identify-slow/capabilities"));
        QVERIFY(slow && controller->AddLayer(GuiFixture::Select(slow)).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 8000);
        auto view = controller->GetFrame()->GetMetadata().view;
        view.grid.numColumns = 64;
        view.grid.numRows = 48;
        QVERIFY(controller->ApplyView(view).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 8000);
        window.findChild<QAction*>(QStringLiteral("identifyFeatures"))->trigger();
        QSignalSpy events(map, &MapWidget::IdentifyClicked);
        QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, QPoint(2, 2));
        QCOMPARE(events.size(), 1);
        QCOMPARE(events.last()[0].toInt(), -1);
        QVERIFY(status->text().contains(QStringLiteral("留白")));
        auto shifted = view;
        shifted.grid.transform[0] += shifted.grid.transform[1];
        QVERIFY(controller->PreviewNavigation(shifted).IsSuccess());
        QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, map->rect().center());
        QCOMPARE(events.last()[0].toInt(), -1);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/identify-slow/info")), 0u);
        controller->CancelNavigationPreview();
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 5000);
        QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, map->rect().center());
        QTRY_COMPARE_WITH_TIMEOUT(fixture.RequestCount(QStringLiteral("/scene/identify-slow/info")), 1u, 5000);
        const auto originalLayer = controller->GetFrame()->GetMetadata().layers.front().source->GetInstanceId();
        QVERIFY(controller->RemoveLayer(originalLayer).IsSuccess());
        const auto empty = fixture.Discover(QStringLiteral("/scene/identify-empty/capabilities"));
        QVERIFY(empty && controller->AddLayer(GuiFixture::Select(empty)).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 8000);
        QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, map->rect().center());
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("此位置未找到要素")), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(fixture.RequestCount(QStringLiteral("/scene/identify-slow/answered")), 1u, 5000);
        QVERIFY(!panel->isVisible());
        QCOMPARE(tree->model()->rowCount(), 0);
    }
    void EmptyCanvasCreatesConnection()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto create = window.findChild<QPushButton*>(QStringLiteral("emptyCreateConnection"));
        QVERIFY2(create && create->isVisible(), "First-use canvas must provide an actual connection button");
        bool hintOnOneLine = false;
        for (const auto label : create->parentWidget()->findChildren<QLabel*>())
        {
            if (label->text().contains(QStringLiteral("双击图层")))
            {
                hintOnOneLine = label->width() >= label->fontMetrics().horizontalAdvance(label->text());
            }
        }
        QVERIFY2(hintOnOneLine, "A normal-width canvas should not wrap the short first-use hint in the middle");
        window.activateWindow();
        for (int step = 0; step < 55 && !create->hasFocus(); step++)
        {
            QTest::keyClick(QApplication::focusWidget() ? QApplication::focusWidget() : &window, Qt::Key_Tab);
        }
        QVERIFY(create->hasFocus());
        bool globalDialog = false;
        QTimer::singleShot(0, &window, [&]
        {
            const auto dialog = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
            if (dialog)
            {
                const auto protocols = dialog->findChild<QComboBox*>(QStringLiteral("connectionProtocol"));
                globalDialog = protocols && protocols->isEnabled() && protocols->count() == 3;
                dialog->reject();
            }
        });
        QTest::keyClick(create, Qt::Key_Space);
        QVERIFY(globalDialog);
        QVERIFY(create->isVisible());
    }

    void ToolbarMatchesWorkbenchTasks()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.show();
        const auto bars = window.findChildren<QToolBar*>(QString(), Qt::FindDirectChildrenOnly);
        QCOMPARE(bars.size(), 1);
        const auto toolbar = bars.front();
        const auto getAction = [&window](const char* name)
        {
            return window.findChild<QAction*>(QLatin1String(name));
        };
        const auto create = getAction("newConnection");
        const auto full = getAction("fullExtent");
        const auto crs = getAction("mapCrs");
        QVERIFY(create && full && crs && toolbar->actions().contains(full));
        const auto button = qobject_cast<QToolButton*>(toolbar->widgetForAction(create));
        QVERIFY(button && button->toolButtonStyle() == Qt::ToolButtonTextBesideIcon);
        for (const auto name : {"editConnection", "removeConnection", "discoverConnection", "addLayer", "mapCrs"})
        {
            const auto action = getAction(name);
            QVERIFY(action && !toolbar->actions().contains(action));
        }
        QVERIFY(full->icon().pixmap(24).toImage() != crs->icon().pixmap(24).toImage());
        const auto browser = window.findChild<QDockWidget*>(QStringLiteral("browserDock"));
        QVERIFY(browser && browser->isVisible());
        browser->toggleViewAction()->trigger();
        QVERIFY(!browser->isVisible());
        browser->toggleViewAction()->trigger();
        QVERIFY(browser->isVisible());
    }

    void LoadedTransparentAndHiddenLayersAreNotFirstUse()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto source = fixture.Discover(QStringLiteral("/scene/transparent/capabilities"));
        QVERIFY(source);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(700, 500);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto button = window.findChild<QPushButton*>(QStringLiteral("emptyCreateConnection"));
        QVERIFY(button && button->isVisible() && controller);
        QVERIFY(controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(!button->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 10000);
        QCOMPARE(controller->GetWorkState(), MapWorkState::Ready);
        QVERIFY(!button->isVisible());
        const auto instance = controller->GetScene()->layers.front().source->GetInstanceId();
        QVERIFY(controller->SetLayerVisible(instance, false).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->GetWorkState() == MapWorkState::Empty, 10000);
        QVERIFY(!button->isVisible());
        QVERIFY(controller->RemoveLayer(instance).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(button->isVisible(), 10000);
    }

    void BrowserDropInsertsAtVisibleGap()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto black = fixture.Discover(QStringLiteral("/scene/black/capabilities"));
        const auto red = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(black && red);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(720, 500);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto browser = window.findChild<ServiceBrowserModel*>();
        const auto layers = window.findChild<MapLayerModel*>();
        const auto view = window.findChild<QTreeView*>(QStringLiteral("mapLayers"));
        QVERIFY(controller && browser && layers && view);
        ConnectionRecord record;
        record.id = QUuid::createUuid();
        record.name = QStringLiteral("蓝色覆盖测试");
        record.url = fixture.Url(QStringLiteral("/scene/blue/capabilities"));
        controller->UpdateConnections({record});
        QVERIFY(controller->DiscoverConnection(record.id).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(browser->GetSource(record.id), 8000);
        const auto browserIndex = browser->FindLayerIndex(record.id, 2);
        QVERIFY(browserIndex.isValid());
        const std::unique_ptr<QMimeData> mime(browser->mimeData({browserIndex}));
        QVERIFY(browser->DecodeMimeData(mime.get()).IsSuccess());
        QVERIFY(controller->AddLayer(GuiFixture::Select(black)).IsSuccess());
        QVERIFY(controller->AddLayer(GuiFixture::Select(red)).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 10000);
        const auto top = layers->GetInstanceId(layers->index(0, 0));
        const auto bottom = layers->GetInstanceId(layers->index(1, 0));
        const auto generation = controller->GetGeneration();
        const auto slotRect = view->visualRect(layers->index(1, 0));
        QVERIFY(!slotRect.isEmpty());
        const QPoint gap(slotRect.center().x(), slotRect.top() + 1);
        QDragEnterEvent enter(QPointF(gap), Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(view->viewport(), &enter);
        QVERIFY2(enter.isAccepted(), "A browser selection must be accepted by the map layer list");
        QDragMoveEvent move(QPointF(gap), Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(view->viewport(), &move);
        QVERIFY(move.isAccepted());
        QDropEvent drop(gap, Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(view->viewport(), &drop);
        QVERIFY(drop.isAccepted());
        QCOMPARE(layers->rowCount(), 3);
        QCOMPARE(layers->GetInstanceId(layers->index(0, 0)), top);
        QCOMPARE(layers->GetInstanceId(layers->index(2, 0)), bottom);
        QCOMPARE(controller->GetGeneration(), generation + 1);
        const auto& accepted = controller->GetScene()->layers;
        QCOMPARE(accepted[1].source->GetWmsSelection()->source.get(), browser->GetSource(record.id).get());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 10000);
        const auto image = window.findChild<MapWidget*>()->GetPresentation().image;
        QVERIFY(!image.isNull());
        const auto pixel = image.pixelColor(image.width() / 2, image.height() / 2);
        QVERIFY(std::abs(pixel.red() - 188) <= 1 && pixel.green() == 0 && std::abs(pixel.blue() - 187) <= 1);
        QVERIFY(layers->dropMimeData(mime.get(), Qt::CopyAction, 0, 0, {}));
        QCOMPARE(controller->GetScene()->layers.back().source->GetWmsSelection()->source.get(), browser->GetSource(record.id).get());
        QVERIFY(layers->dropMimeData(mime.get(), Qt::CopyAction, layers->rowCount(), 0, {}));
        QCOMPARE(controller->GetScene()->layers.front().source->GetWmsSelection()->source.get(), browser->GetSource(record.id).get());
        QVERIFY(controller->GetScene()->layers.front().source->GetInstanceId() != controller->GetScene()->layers.back().source->GetInstanceId());
        controller->UpdateConnections({});
        const auto beforeRejected = controller->GetGeneration();
        QVERIFY(!layers->dropMimeData(mime.get(), Qt::CopyAction, 0, 0, {}));
        QCOMPARE(controller->GetGeneration(), beforeRejected);
    }

    void HistoryRecordsOnlyAcceptedUserViews()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(690, 500);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto back = window.findChild<QAction*>(QStringLiteral("previousView"));
        const auto next = window.findChild<QAction*>(QStringLiteral("nextView"));
        QVERIFY2(back && next, "Map navigation needs previous and next accepted extents");
        const auto crs = fixture.Resolve("EPSG:3857");
        QVERIFY(crs);
        const auto applyAt = [&](const double center)
        {
            const auto view = controller->MakeView(crs, {center - 25.0, -15.0, center + 25.0, 15.0});
            return view.IsSuccess() && controller->ApplyView(*view.GetValue()).IsSuccess();
        };
        const auto xCenter = [&]
        {
            const auto& grid = controller->GetScene()->view.grid;
            return grid.transform[0] + (grid.numColumns * grid.transform[1] + grid.numRows * grid.transform[2]) * 0.5;
        };
        QVERIFY(applyAt(100.0));
        QVERIFY(!back->isEnabled() && !next->isEnabled());
        QVERIFY(applyAt(250.0));
        QVERIFY(back->isEnabled() && !next->isEnabled());
        QVERIFY(controller->Refresh().IsSuccess());
        auto rejected = controller->GetScene()->view;
        rejected.grid.numColumns = 0;
        QVERIFY(!controller->ApplyView(rejected).IsSuccess());
        window.resize(790, 515);
        QApplication::processEvents();
        back->trigger();
        QVERIFY(std::abs(xCenter() - 100.0) < 1e-6);
        QVERIFY(!back->isEnabled() && next->isEnabled());
        next->trigger();
        QVERIFY(std::abs(xCenter() - 250.0) < 1e-6);
        back->trigger();
        QVERIFY(applyAt(310.0));
        QVERIFY(!next->isEnabled());
        for (int step = 0; step < 33; step++)
        {
            QVERIFY(applyAt(400.0 + step));
            QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 4000);
        }
        int visits = 0;
        while (back->isEnabled() && visits < 35)
        {
            back->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 4000);
            visits++;
        }
        QCOMPARE(visits, 31);
        QVERIFY(std::abs(xCenter() - 401.0) < 1e-6);
        const auto other = fixture.Resolve("EPSG:4326");
        const auto newView = controller->MakeView(other, {10.0, 20.0, 11.0, 21.0});
        QVERIFY(newView.IsSuccess() && controller->ApplyView(*newView.GetValue()).IsSuccess());
        QVERIFY(!back->isEnabled() && !next->isEnabled());
    }

    void SpacePanRestoresToolAndRespectsTextFocus()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(740, 520);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto map = window.findChild<MapWidget*>();
        const auto view = controller->MakeView(fixture.Resolve("EPSG:3857"), {1000, 1000, 1450, 1350});
        QVERIFY(view.IsSuccess() && controller->ApplyView(*view.GetValue()).IsSuccess());
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source && controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 5000);
        QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("emptyCreateConnection"))->isVisible());
        window.findChild<QAction*>(QStringLiteral("zoomIn"))->trigger();
        const auto center = map->rect().center();
        QSignalSpy pointerEvents(map, &MapWidget::PointerPositionChanged);
        QTest::mouseMove(map, center);
        QTRY_VERIFY_WITH_TIMEOUT(!pointerEvents.isEmpty() && pointerEvents.last().at(1).toBool(), 1000);
        const auto before = controller->GetScene()->view.grid;
        QTest::keyPress(map, Qt::Key_Space);
        QVERIFY(map->GetPresentation().isDragging);
        QTest::mouseMove(map, center + QPoint(28, 11));
        QVERIFY2(controller->HasPendingNavigation(), "Space with pointer movement should preview a pan without a mouse button");
        QTest::keyRelease(map, Qt::Key_Space);
        QVERIFY(!controller->HasPendingNavigation());
        const auto after = controller->GetScene()->view.grid;
        QCOMPARE(after.transform[1], before.transform[1]);
        QVERIFY(after.transform[0] < before.transform[0]);
        QCOMPARE(map->cursor().shape(), Qt::CrossCursor);
        QTest::mouseClick(map, Qt::BackButton, Qt::NoModifier, center);
        QVERIFY(std::abs(controller->GetScene()->view.grid.transform[0] - before.transform[0]) < 1e-7);
        QTest::mouseClick(map, Qt::ForwardButton, Qt::NoModifier, center);
        QVERIFY(std::abs(controller->GetScene()->view.grid.transform[0] - after.transform[0]) < 1e-7);
        const auto generation = controller->GetGeneration();
        QTest::mouseMove(map, center);
        QTest::keyPress(map, Qt::Key_Space);
        QTest::mouseMove(map, center + QPoint(-12, 8));
        QVERIFY(controller->HasPendingNavigation());
        const auto search = window.findChild<QLineEdit*>(QStringLiteral("browserFilter"));
        search->setFocus();
        QTRY_VERIFY(!controller->HasPendingNavigation());
        QTest::keyClicks(search, "a - b");
        QCOMPARE(search->text(), QStringLiteral("a - b"));
        QCOMPARE(controller->GetGeneration(), generation);
        QCOMPARE(map->cursor().shape(), Qt::CrossCursor);
    }

    void PanelLayoutRestoresWithoutTouchingConnections()
    {
        QTemporaryDir directory;
        const auto config = directory.filePath(QStringLiteral("catalog.json"));
        const auto layoutPath = config + QStringLiteral(".layout.json");
        const auto exercise = [&](const QString& path, const bool initiallyVisible, const bool hide, const bool reset)
        {
            GuiFixture fixture;
            QVERIFY(fixture.session);
            MainWindow window(fixture.runtime, fixture.session, path);
            const WindowCleanup cleanup(window, fixture);
            window.resize(760, 560);
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            const auto dock = window.findChild<QDockWidget*>(QStringLiteral("browserDock"));
            QCOMPARE(dock->isVisible(), initiallyVisible);
            if (hide)
            {
                dock->toggleViewAction()->trigger();
                QVERIFY(!dock->isVisible());
            }
            if (reset)
            {
                const auto restore = window.findChild<QAction*>(QStringLiteral("restoreWorkspaceLayout"));
                QVERIFY(restore);
                restore->trigger();
                QVERIFY(dock->isVisible());
            }
            window.close();
            QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 5000);
        };
        exercise(config, true, false, false);
        QVERIFY(!QFileInfo::exists(layoutPath));
        exercise(config, true, true, false);
        QVERIFY2(QFileInfo::exists(layoutPath), "Explicit panel changes should be saved independently of connections");
        QVERIFY(!QFileInfo::exists(config));
        exercise(directory.filePath(QStringLiteral("other.json")), true, false, false);
        exercise(config, false, false, true);
        exercise(config, true, false, false);
        const QByteArray future = R"({"schemaVersion":99,"state":"opaque"})";
        QFile file(layoutPath);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(future), future.size());
        file.close();
        exercise(config, true, true, false);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), future);
        file.close();
        QFile malformed(layoutPath);
        QVERIFY(malformed.open(QIODevice::WriteOnly | QIODevice::Truncate));
        malformed.write("{");
        malformed.close();
        exercise(config, true, true, false);
        QVERIFY(malformed.open(QIODevice::ReadOnly));
        QCOMPARE(malformed.readAll(), QByteArray("{"));
    }

    void DialogActionsStayReachableInCompactWindow()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MapController controller(fixture.runtime, fixture.session);
        CustomCrsLibrary library(fixture.session);
        QVERIFY(library.Load(directory.filePath(QStringLiteral("catalog.json"))).IsSuccess());
        ConnectionDialog connection(ConnectionRecord{}, ConnectionDialogMode::GlobalCreate);
        ProxySettingsDialog proxy(ProxyOptions{});
        MapViewDialog extent(&controller, fixture.session, fixture.Resolve("EPSG:3857"));
        CustomCrsDialog custom(&library);
        CrsSelectionDialog selector(&controller, fixture.session, &library);
        const auto source = fixture.Discover(QStringLiteral("/scene/plain/capabilities"));
        QVERIFY(source);
        WmsLayerDialog parameters(GuiFixture::Select(source));
        const auto cleanup = qScopeGuard([&]
        {
            selector.reject();
            controller.PrepareClose();
            fixture.Close();
        });
        for (QDialog* dialog : std::initializer_list<QDialog*>{&connection, &parameters, &proxy, &extent, &custom, &selector})
        {
            auto font = dialog->font();
            font.setPointSize(14);
            dialog->setFont(font);
            dialog->resize(520, 360);
            dialog->show();
            QVERIFY(QTest::qWaitForWindowExposed(dialog));
            const auto footer = dialog->findChild<QWidget*>(QStringLiteral("dialogActionFooter"));
            const auto body = dialog->findChild<QScrollArea*>(QStringLiteral("dialogScrollableBody"));
            QVERIFY2(footer && body, qPrintable(dialog->windowTitle() + QStringLiteral("：正文可滚动，操作区不能跟出屏幕")));
            QVERIFY(dialog->width() <= 520 && dialog->height() <= 360);
            const auto buttons = footer->findChild<QDialogButtonBox*>();
            QVERIFY(buttons && !body->isAncestorOf(buttons));
            for (const auto button : buttons->buttons())
            {
                if (button->isVisible())
                {
                    const auto area = QRect(button->mapTo(dialog, QPoint()), button->size());
                    QVERIFY2(dialog->rect().contains(area), qPrintable(dialog->windowTitle()));
                }
            }
            dialog->hide();
        }
    }

    void FailedMapOffersDetailsAndRealRetry()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(700, 500);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto source = fixture.Discover(QStringLiteral("/scene/bad/capabilities"));
        QVERIFY(source && controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->GetWorkState() == MapWorkState::Failed, 10000);
        const auto retry = window.findChild<QToolButton*>(QStringLiteral("mapRetry"));
        const auto detail = window.findChild<QToolButton*>(QStringLiteral("mapStatusDetails"));
        QVERIFY2(retry && retry->isVisible() && detail && detail->isVisible(), "A failed map needs a nearby retry and readable cause");
        detail->click();
        const auto text = window.findChild<QPlainTextEdit*>(QStringLiteral("mapReportText"));
        QVERIFY(text && text->isVisible() && text->isReadOnly());
        QVERIFY(!controller->GetWorkStatus().IsSuccess());
        QVERIFY(text->toPlainText().contains(QString::fromStdString(controller->GetWorkStatus().GetDiagnostic())));
        const auto frame = controller->GetFrame();
        if (frame && controller->IsFrameCurrent() && !frame->GetMetadata().layers.empty())
        {
            const auto& layer = frame->GetMetadata().layers.front();
            QVERIFY(!layer.status.IsSuccess());
            QVERIFY(text->toPlainText().contains(QString::fromStdString(layer.status.GetDiagnostic())));
            QVERIFY(text->toPlainText().contains(QStringLiteral("Named parent")));
        }
        const auto generation = controller->GetGeneration();
        const auto requests = fixture.RequestCount(QStringLiteral("/scene/bad/map"));
        retry->click();
        QVERIFY(controller->GetGeneration() > generation);
        QTRY_VERIFY_WITH_TIMEOUT(controller->GetWorkState() == MapWorkState::Failed, 10000);
        QVERIFY(fixture.RequestCount(QStringLiteral("/scene/bad/map")) > requests);
        QVERIFY(retry->isVisible() && !window.findChild<QPushButton*>(QStringLiteral("emptyCreateConnection"))->isVisible());
        const auto good = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(good && controller->AddLayer(GuiFixture::Select(good)).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->GetWorkState() == MapWorkState::Partial && controller->IsFrameCurrent(), 10000);
        const auto& failed = controller->GetFrame()->GetMetadata().layers.front();
        QVERIFY(!failed.status.IsSuccess());
        QVERIFY(text->toPlainText().contains(QString::fromStdString(failed.status.GetDiagnostic())));
        QVERIFY(text->toPlainText().contains(QStringLiteral("Named parent")));
    }

    void EscapeInSearchLeavesLoadingMapAlone()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto source = fixture.Discover(QStringLiteral("/scene/slow-layer/capabilities"));
        QVERIFY(source);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(710, 510);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        QVERIFY(controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        const auto generation = controller->GetGeneration();
        const auto filter = window.findChild<QLineEdit*>(QStringLiteral("browserFilter"));
        filter->setFocus();
        QTest::keyClicks(filter, "red");
        QVERIFY(window.findChild<QAction*>(QStringLiteral("cancelMap"))->isEnabled());
        QTest::keyClick(filter, Qt::Key_Escape);
        QVERIFY(filter->text().isEmpty());
        QCOMPARE(controller->GetGeneration(), generation);
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent() && controller->GetWorkState() == MapWorkState::Ready, 10000);
    }

    void RepeatedFirstDropDoesNotWithdrawPendingBounds()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.resize(720, 510);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto browser = window.findChild<ServiceBrowserModel*>();
        const auto layers = window.findChild<MapLayerModel*>();
        const auto target = fixture.Resolve("EPSG:3857");
        QVERIFY(controller->RequestCanvasCrs(target).IsSuccess());
        QTRY_COMPARE_WITH_TIMEOUT(controller->GetCanvasCrs(), target, 5000);
        ConnectionRecord record;
        record.id = QUuid::createUuid();
        record.name = QStringLiteral("首层范围");
        record.url = fixture.Url(QStringLiteral("/scene/red/capabilities"));
        controller->UpdateConnections({record});
        QVERIFY(controller->DiscoverConnection(record.id).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(browser->GetSource(record.id), 8000);
        const std::unique_ptr<QMimeData> mime(browser->mimeData({browser->FindLayerIndex(record.id, 2)}));
        QVERIFY(layers->dropMimeData(mime.get(), Qt::CopyAction, 0, 0, {}));
        QVERIFY(!controller->GetScene() && controller->GetWorkState() == MapWorkState::Loading);
        bool prompted = false;
        QTimer::singleShot(0, &window, [&]
        {
            if (const auto advanced = qobject_cast<MapViewDialog*>(QApplication::activeModalWidget()))
            {
                prompted = true;
                advanced->reject();
            }
        });
        QVERIFY(!layers->dropMimeData(mime.get(), Qt::CopyAction, 0, 0, {}));
        QVERIFY2(!prompted, "A pending first layer is not a missing user-supplied extent");
        const auto map = window.findChild<MapWidget*>();
        QVERIFY(map);
        const auto originalSize = map->size();
        window.resize(850, 550);
        QVERIFY(map->size() != originalSize);
        QCOMPARE(controller->GetWorkState(), MapWorkState::Loading);
        QVERIFY(controller->SetViewport(map->size(), 1.5).IsSuccess());
        QCOMPARE(controller->GetWorkState(), MapWorkState::Loading);
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent() && controller->GetWorkState() == MapWorkState::Ready, 10000);
        const auto& view = controller->GetFrame()->GetMetadata().view;
        QCOMPARE(view.crs, target);
        QCOMPARE(view.displayPixelRatio, 1.5);
        QCOMPARE(view.grid.numColumns, static_cast<std::uint32_t>(controller->GetPhysicalSize().width()));
        QCOMPARE(view.grid.numRows, static_cast<std::uint32_t>(controller->GetPhysicalSize().height()));
        QCOMPARE(layers->rowCount(), 1);
        QCOMPARE(fixture.RequestCount(QStringLiteral("/scene/red/map")), 1u);
    }

    void EmptyLayerHintIsADropPosition()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        const WindowCleanup cleanup(window, fixture);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto hint = window.findChild<QLabel*>(QStringLiteral("emptyLayersHint"));
        const auto tree = window.findChild<QTreeView*>(QStringLiteral("mapLayers"));
        QVERIFY(hint && hint->isVisible() && tree);
        const auto point = tree->viewport()->mapFromGlobal(hint->mapToGlobal(hint->rect().center()));
        QVERIFY2(tree->viewport()->rect().contains(point), "The empty label must not make an external no-drop strip");
        QVERIFY(hint->testAttribute(Qt::WA_TransparentForMouseEvents));
        const auto controller = window.findChild<MapController*>();
        const auto browser = window.findChild<ServiceBrowserModel*>();
        ConnectionRecord record;
        record.id = QUuid::createUuid();
        record.name = QStringLiteral("首层拖入");
        record.url = fixture.Url(QStringLiteral("/scene/black/capabilities"));
        controller->UpdateConnections({record});
        QVERIFY(controller->DiscoverConnection(record.id).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(browser->GetSource(record.id), 8000);
        const std::unique_ptr<QMimeData> mime(browser->mimeData({browser->FindLayerIndex(record.id, 2)}));
        QDragEnterEvent enter(QPointF(point), Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(tree->viewport(), &enter);
        QVERIFY(enter.isAccepted());
        QDragMoveEvent move(QPointF(point), Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(tree->viewport(), &move);
        QDropEvent drop(point, Qt::CopyAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(tree->viewport(), &drop);
        QVERIFY(drop.isAccepted());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 8000);
        QCOMPARE(tree->model()->rowCount(), 1);
        QVERIFY(!hint->isVisible());
    }

    void LongCrsNameLeavesNarrowStatusUsable()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const auto name = QStringLiteral("地区工程试验坐标系").repeated(10);
        {
            CustomCrsStore store;
            QVERIFY(store.Load(path).IsSuccess());
            CustomCrsRecord record;
            record.id = QUuid::createUuid();
            record.revision = QUuid::createUuid();
            record.name = name;
            record.definition = {CrsDialect::Authority, "EPSG:3857"};
            QVERIFY(store.Save({record}).IsSuccess());
        }
        MainWindow window(fixture.runtime, fixture.session, path);
        const WindowCleanup cleanup(window, fixture);
        window.resize(780, 560);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto crsButton = window.findChild<QToolButton*>(QStringLiteral("currentMapCrs"));
        bool applied = false;
        QTimer::singleShot(0, &window, [&]
        {
            const auto selector = qobject_cast<CrsSelectionDialog*>(QApplication::activeModalWidget());
            if (!selector)
            {
                return;
            }
            QTimer::singleShot(9000, selector, &QDialog::reject);
            connect(selector, &QDialog::accepted, &window, [&]
            {
                applied = true;
            });
            const auto search = selector->findChild<QLineEdit*>(QStringLiteral("crsSearch"));
            const auto table = selector->findChild<QTableView*>(QStringLiteral("crsTable"));
            search->setText(name);
            QTRY_VERIFY_WITH_TIMEOUT(table->model()->rowCount() == 1, 5000);
            table->setCurrentIndex(table->model()->index(0, 0));
            const auto ok = selector->findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"))->button(QDialogButtonBox::Ok);
            QTRY_VERIFY_WITH_TIMEOUT(ok->isEnabled(), 5000);
            ok->click();
        });
        crsButton->click();
        QVERIFY(applied);
        QCoreApplication::processEvents();
        QVERIFY2(window.width() <= 780 && crsButton->width() <= 230, "A valid long custom name must not stretch the workbench");
        QVERIFY(crsButton->toolTip().contains(name) && crsButton->accessibleName().contains(name));
    }
};

MAPWEAVER_HEADLESS_TEST_MAIN(WorkbenchTests)
#include "WorkbenchTests.moc"
