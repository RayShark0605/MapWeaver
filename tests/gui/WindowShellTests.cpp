#include "HeadlessTestMain.h"
#include "MainWindow.h"
#include "ConnectionDialog.h"
#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QFile>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTableWidget>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QToolBar>
#include <QLabel>
#include <QStatusBar>
#include <QStatusTipEvent>
#include <QTimer>
#include <QtTest>

using namespace mapweaver;
using namespace mapweaver::app;

class WindowShellTests final : public QObject
{
    Q_OBJECT
private slots:
    void TestEntryIsOffscreenWithoutNativeDialogs()
    {
        QCOMPARE(QGuiApplication::platformName(), QStringLiteral("offscreen"));
        QVERIFY(QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs));
    }
    void MapStatusSurvivesConnectionAndBrowserNotices()
    {
        QTemporaryDir directory;
        RuntimeOptions options;
        options.resourceLocations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
        const auto created = Runtime::Create(options);
        QVERIFY(created.IsSuccess());
        const auto runtime = *created.GetValue();
        const auto opened = runtime->CreateMapSession();
        QVERIFY(opened.IsSuccess());
        MainWindow window(runtime, *opened.GetValue(), directory.filePath(QStringLiteral("connections.json")));
        window.show();
        const auto status = window.findChild<QLabel*>(QStringLiteral("mapStatus"));
        QVERIFY(status);
        QVERIFY(window.statusBar()->currentMessage().isEmpty()); // 配置提示不能占据并遮住地图状态区域。
        QVERIFY(status->isVisible());
        QStatusTipEvent browserTip(QStringLiteral("浏览图层提示"));
        QApplication::sendEvent(&window, &browserTip);
        QVERIFY(window.statusBar()->currentMessage().isEmpty());
        QVERIFY(status->isVisible());
        QVERIFY(status->text().contains(QStringLiteral("尚未载入地图")));
        QVERIFY(status->text().contains(QStringLiteral("浏览图层提示")));
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(runtime->Close()->GetState().IsQuiescent(), 5000);
    }
    void DialogDoesNotTruncateExistingLegalFields()
    {
        ConnectionRecord record;
        record.id = QUuid::createUuid();
        record.name = QString(40000, QLatin1Char('n'));
        record.url = QStringLiteral("https://maps.example.invalid/wms?value=") + QString(40000, QLatin1Char('a'));
        record.crsAliases.push_back({"LOCAL:" + std::string(40000, 'a'), {CrsDialect::Wkt, "fixture"}});
        ConnectionDialog dialog(record);
        const auto name = dialog.findChild<QLineEdit*>(QStringLiteral("connectionName"));
        const auto url = dialog.findChild<QLineEdit*>(QStringLiteral("connectionUrl"));
        QCOMPARE(name->text().size(), record.name.size());
        QCOMPARE(url->text().size(), record.url.size());
        QVERIFY(name->text() == record.name);
        QVERIFY(url->text() == record.url);
        const auto editedName = record.name + QLatin1Char('x');
        name->setText(editedName);
        QCOMPARE(name->text().size(), editedName.size());
        const auto table = dialog.findChild<QTableWidget*>(QStringLiteral("connectionAliases"));
        QVERIFY(table == nullptr); // 简化界面，但必须原样保留已有显式解释。
        dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
        QVERIFY(dialog.GetConnection().name == editedName);
        QVERIFY(dialog.GetConnection().url == record.url);
        QVERIFY(dialog.GetConnection().crsAliases.front().identifier == record.crsAliases.front().identifier);
    }
    void DialogSupportsHttpWithoutTechnicalControls()
    {
        ConnectionRecord record;
        record.name = QStringLiteral("直接HTTP入口");
        record.url = QStringLiteral("http://maps.example.invalid/wms?VERSION=1.1.1&request=GetCapabilities&service=WMS");
        record.allowHttp = false; // 存量目录中的旧开关不再给普通用户增加门槛。
        ConnectionDialog dialog(record);
        QVERIFY(dialog.findChildren<QCheckBox*>().isEmpty());
        QVERIFY(dialog.findChild<QTableWidget*>() == nullptr);
        QCOMPARE(dialog.findChildren<QComboBox*>().size(), 1); // 只保留服务类别，不要求选择协议版本。
        dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
        QVERIFY(dialog.GetConnection().ToWmsConnection().allowHttp);
    }
    void WindowHasDockPanelsAndIconTools()
    {
        QTemporaryDir directory;
        RuntimeOptions options;
        options.resourceLocations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
        const auto created = Runtime::Create(options);
        QVERIFY(created.IsSuccess());
        const auto runtime = *created.GetValue();
        const auto opened = runtime->CreateMapSession();
        QVERIFY(opened.IsSuccess());
        MainWindow window(runtime, *opened.GetValue(), directory.filePath(QStringLiteral("connections.json")));
        QVERIFY(window.findChild<QDockWidget*>(QStringLiteral("browserDock")));
        QVERIFY(window.findChild<QDockWidget*>(QStringLiteral("layersDock")));
        const auto pan = window.findChild<QAction*>(QStringLiteral("panMap"));
        QVERIFY(pan && !pan->icon().isNull() && pan->isCheckable());
        const auto zoomIn = window.findChild<QAction*>(QStringLiteral("zoomIn"));
        QVERIFY(zoomIn && !zoomIn->icon().isNull() && zoomIn->isCheckable());
        for (const auto toolbar : window.findChildren<QToolBar*>())
        {
            QCOMPARE(toolbar->toolButtonStyle(), Qt::ToolButtonIconOnly);
        }
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(runtime->Close()->GetState().IsQuiescent(), 5000);
    }
    void WindowConnectionEditsPersistAndCloseIsAsync()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        RuntimeOptions options;
        options.resourceLocations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
        const auto created = Runtime::Create(options);
        QVERIFY(created.IsSuccess());
        const auto runtime = *created.GetValue();
        const auto createdSession = runtime->CreateMapSession();
        QVERIFY(createdSession.IsSuccess());
        MainWindow window(runtime, *createdSession.GetValue(), path);
        QTest::failOnWarning("QWidget::setWindowModified: The window title does not contain a '[*]' placeholder");
        window.show();
        QVERIFY(!QFile::exists(path));
        bool accepted = false;
        QTimer::singleShot(0, &window, [&]
        {
            const auto dialog = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
            if (dialog == nullptr)
            {
                return;
            }
            dialog->findChild<QLineEdit*>(QStringLiteral("connectionName"))->setText(QStringLiteral("fixture"));
            dialog->findChild<QLineEdit*>(QStringLiteral("connectionUrl"))->setText(QStringLiteral("https://maps.example.invalid/wms"));
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            accepted = dialog->result() == QDialog::Accepted;
        });
        window.findChild<QAction*>(QStringLiteral("newConnection"))->trigger();
        QVERIFY(accepted);
        QVERIFY(!window.isWindowModified());
        QVERIFY(QFile::exists(path)); // 与QGIS连接编辑一致，确认连接即保存，不再要求另找保存目录按钮。
        window.findChild<QAction*>(QStringLiteral("saveConnections"))->trigger();
        QVERIFY(QFile::exists(path));
        QVERIFY(!window.isWindowModified());
        window.close();
        const auto close = runtime->Close();
        QTRY_VERIFY_WITH_TIMEOUT(close->GetState().IsQuiescent(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 5000);
    }
};

MAPWEAVER_HEADLESS_TEST_MAIN(WindowShellTests)
#include "WindowShellTests.moc"
