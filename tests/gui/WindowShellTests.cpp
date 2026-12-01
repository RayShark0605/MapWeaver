#include "ModelIndexes.h"
#include "HeadlessTestMain.h"
#include "MainWindow.h"
#include "ConnectionDialog.h"
#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QFile>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextLayout>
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
#include <QTreeView>
#include <QtTest>

using namespace mapweaver;
using namespace mapweaver::app;

class WindowShellTests final : public QObject
{
    Q_OBJECT
private slots:
  void RootCreationLocksAllThreeGroups()
  {
      const std::array<ConnectionProtocol, 3> protocols{{ConnectionProtocol::Wms, ConnectionProtocol::Xyz, ConnectionProtocol::ArcGisRest}};
      const QStringList labels{QStringLiteral("WMS/WMTS"), QStringLiteral("XYZ"), QStringLiteral("ArcGIS REST")};
      for (std::size_t index = 0; index < protocols.size(); index++)
      {
          ConnectionRecord record;
          record.protocol = protocols[index];
          record.name = QStringLiteral("根内连接");
          record.url = record.protocol == ConnectionProtocol::Xyz ? QStringLiteral("https://maps.example.invalid/{z}/{x}/{y}.png") : QStringLiteral("https://maps.example.invalid/service");
          ConnectionDialog dialog(record, ConnectionDialogMode::RootCreate);
          QVERIFY(dialog.findChild<QComboBox*>(QStringLiteral("connectionProtocol")) == nullptr);
          const auto protocol = dialog.findChild<QLabel*>(QStringLiteral("connectionProtocol"));
          QVERIFY(protocol);
          QCOMPARE(protocol->text(), labels[static_cast<qsizetype>(index)]);
          dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
          QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
          QCOMPARE(dialog.GetConnection().protocol, protocols[index]);
      }
  }
  void GlobalCreationRemainsSelectableAfterBrowserSelection()
  {
      QTemporaryDir directory;
      RuntimeOptions options;
      options.resourceLocations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
      const auto created = Runtime::Create(options);
      QVERIFY(created.IsSuccess());
      const auto runtime = *created.GetValue();
      const auto opened = runtime->CreateMapSession();
      QVERIFY(opened.IsSuccess());
      const auto path = directory.filePath(QStringLiteral("connections.json"));
      MainWindow window(runtime, *opened.GetValue(), path);
      const auto browser = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
      browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, browser->model()->index(2, 0)));
      bool checked = false;
      QTimer::singleShot(0, &window, [&]
                         {
                             const auto dialog = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
                             QVERIFY(dialog);
                             const auto protocol = dialog->findChild<QComboBox*>(QStringLiteral("connectionProtocol"));
                             QVERIFY(protocol && protocol->isEnabled());
                             QCOMPARE(protocol->count(), 3);
                             protocol->setCurrentIndex(protocol->findData(static_cast<int>(ConnectionProtocol::Xyz)));
                             QCOMPARE(protocol->currentData().toInt(), static_cast<int>(ConnectionProtocol::Xyz));
                             checked = true;
                             dialog->reject();
                         });
      window.findChild<QAction*>(QStringLiteral("newConnection"))->trigger();
      QVERIFY(checked);
      QVERIFY(!QFile::exists(path));
      window.close();
      QTRY_VERIFY_WITH_TIMEOUT(runtime->Close()->GetState().IsQuiescent(), 5000);
  }
  void TypeSwitchPreservesDraftAndEditKeepsProtocol()
  {
      ConnectionRecord record;
      record.name = QStringLiteral("保持输入");
      record.url = QStringLiteral("https://maps.example.invalid/{z}/{x}/{y}.png?value=%2F");
      ConnectionDialog dialog(record, ConnectionDialogMode::GlobalCreate);
      const auto protocol = dialog.findChild<QComboBox*>(QStringLiteral("connectionProtocol"));
      QVERIFY(protocol);
      protocol->setCurrentIndex(protocol->findData(static_cast<int>(ConnectionProtocol::Xyz)));
      QCOMPARE(dialog.findChild<QLineEdit*>(QStringLiteral("connectionName"))->text(), record.name);
      QCOMPARE(dialog.findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->toPlainText(), record.url);
      dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
      QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
      QCOMPARE(dialog.GetConnection().protocol, ConnectionProtocol::Xyz);
      record.id = QUuid::createUuid();
      record.protocol = ConnectionProtocol::Wmts;
      ConnectionDialog edit(record, ConnectionDialogMode::Edit);
      QVERIFY(edit.findChild<QComboBox*>(QStringLiteral("connectionProtocol")) == nullptr);
      QCOMPARE(edit.findChild<QLabel*>(QStringLiteral("connectionProtocol"))->text(), QStringLiteral("WMS/WMTS"));
      edit.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
      QCOMPARE(edit.GetConnection().protocol, ConnectionProtocol::Wmts);
  }
  void ExistingConnectionTypeCannotBeChanged()
  {
      ConnectionRecord record;
      record.id = QUuid::createUuid();
      record.protocol = ConnectionProtocol::Xyz;
      record.name = QStringLiteral("瓦片");
      record.url = QStringLiteral("https://maps.example.invalid/{z}/{x}/{y}.png");
      ConnectionDialog dialog(record);
      QVERIFY(dialog.findChild<QComboBox*>(QStringLiteral("connectionProtocol")) == nullptr);
      dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
      QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
      QCOMPARE(dialog.GetConnection().protocol, ConnectionProtocol::Xyz);
  }
  void MultilineUrlWrapPreservesEncodedUtf8AndRejectsHardBreaks()
  {
      ConnectionRecord record;
      record.name = QStringLiteral("长地址");
      record.url = QStringLiteral("https://maps.example.invalid/wms?value=%2F%26%3D&name=地图&long=") + QString(2000, QLatin1Char('a'));
      ConnectionDialog dialog(record);
      const auto url = dialog.findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"));
      QVERIFY(url);
      QCOMPARE(url->wordWrapMode(), QTextOption::WrapAnywhere);
      QCOMPARE(url->toPlainText(), record.url);
      QVERIFY(url->tabChangesFocus());
      dialog.show();
      QTest::qWait(20);
      QVERIFY(url->document()->begin().layout()->lineCount() > 1);
      dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
      QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
      QCOMPARE(dialog.GetConnection().url, record.url);
      ConnectionDialog invalid(record);
      invalid.findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->setPlainText(QStringLiteral("https://maps.example.invalid/\nwms"));
      invalid.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
      QCOMPARE(invalid.result(), 0);
      QVERIFY(!invalid.findChild<QLabel*>(QStringLiteral("connectionValidationStatus"))->text().isEmpty());
      QVERIFY(QApplication::activeModalWidget() == nullptr);
  }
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
        const auto url = dialog.findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"));
        QCOMPARE(name->text().size(), record.name.size());
        QCOMPARE(url->toPlainText().size(), record.url.size());
        QVERIFY(name->text() == record.name);
        QVERIFY(url->toPlainText() == record.url);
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
            const auto protocol = dialog->findChild<QComboBox*>(QStringLiteral("connectionProtocol"));
            protocol->setCurrentIndex(protocol->findData(static_cast<int>(ConnectionProtocol::Xyz))); // 此用例只验证目录保存，不发外网能力请求。
            dialog->findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->setPlainText(QStringLiteral("https://maps.example.invalid/{z}/{x}/{y}.png"));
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
