#include "HeadlessTestMain.h"
#include "GuiFixture.h"
#include "ConnectionDialog.h"
#include "MainWindow.h"
#include "MapController.h"
#include "ServiceBrowserModel.h"
#include <QAbstractProxyModel>
#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QLabel>
#include <QFileInfo>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeView>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;
namespace
{
ConnectionRecord SaveConnection(const QString& path, const QString& url)
{
    ConnectionStore store;
    store.Load(path);
    ConnectionRecord record;
    record.id = QUuid::createUuid();
    record.name = QStringLiteral("预置连接");
    record.url = url;
    if (!store.AddConnection(record).IsSuccess() || !store.Save().IsSuccess())
    {
        return {};
    }
    return record;
}
QModelIndex ViewIndex(QTreeView& view, const QModelIndex& source)
{
    const auto proxy = qobject_cast<QAbstractProxyModel*>(view.model());
    return proxy ? proxy->mapFromSource(source) : source;
}
QModelIndex ConnectionIndex(ServiceBrowserModel& model, const QUuid& id)
{
    const auto root = model.index(0, 0);
    for (int row = 0; row < model.rowCount(root); row++)
    {
        const auto index = model.index(row, 0, root);
        const auto record = model.GetConnection(index);
        if (record && record->id == id)
        {
            return index;
        }
    }
    return {};
}
QUuid CreateConnection(MainWindow& window, const QString& url, const QString& name)
{
    QUuid id;
    QTimer::singleShot(0, &window, [&]
                       {
                           const auto dialog = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
                           if (!dialog)
                           {
                               return;
                           }
                           dialog->findChild<QComboBox*>()->setCurrentIndex(0);
                           dialog->findChild<QLineEdit*>(QStringLiteral("connectionName"))->setText(name);
                           dialog->findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->setPlainText(url);
                           dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                           id = dialog->GetConnection().id;
                       });
    window.findChild<QAction*>(QStringLiteral("newConnection"))->trigger();
    return id;
}
void EditConnection(MainWindow& window, const QString& name, const QString& url)
{
    QTimer::singleShot(0, &window, [&]
                       {
                           const auto dialog = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
                           if (dialog)
                           {
                               dialog->findChild<QLineEdit*>(QStringLiteral("connectionName"))->setText(name);
                               dialog->findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->setPlainText(url);
                               dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                           }
                       });
    window.findChild<QAction*>(QStringLiteral("editConnection"))->trigger();
}
}
class BrowserWorkflowTests final : public QObject
{
    Q_OBJECT
  private slots:
    void CreateDiscoversOnceWithoutAddingLayer()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        window.show();
        const auto route = QStringLiteral("/gui/single/capabilities");
        const auto id = CreateConnection(window, fixture.Url(route), QStringLiteral("自动读取"));
        const auto model = window.findChild<ServiceBrowserModel*>();
        QTRY_VERIFY_WITH_TIMEOUT(model->GetSource(id), 5000);
        QCOMPARE(fixture.RequestCount(route), 1U);
        QVERIFY(window.findChild<MapController*>()->GetScene() == nullptr);
        const auto view = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        QVERIFY(view->isExpanded(ViewIndex(*view, ConnectionIndex(*model, id))));
        const auto fixtureDirectory = QFileInfo(qEnvironmentVariable("MAPWEAVER_HTTP_FIXTURE")).absoluteDir();
        QVERIFY(window.grab().save(fixtureDirectory.absoluteFilePath(QStringLiteral("../browser-created-%1.png").arg(fixtureDirectory.dirName()))));
        window.close();
        QVERIFY(fixture.Close());
    }
    void RenameKeepsCapabilitiesButUrlChangeRediscovers()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        window.show();
        const auto route = QStringLiteral("/gui/single/capabilities");
        const auto url = fixture.Url(route);
        const auto id = CreateConnection(window, url, QStringLiteral("初始名称"));
        const auto model = window.findChild<ServiceBrowserModel*>();
        QTRY_VERIFY_WITH_TIMEOUT(model->GetSource(id), 5000);
        const auto original = model->GetSource(id);
        EditConnection(window, QStringLiteral("仅改名称"), url);
        QCOMPARE(model->GetSource(id), original);
        QCOMPARE(fixture.RequestCount(route), 1U);
        EditConnection(window, QStringLiteral("改变地址"), url + QStringLiteral("?revision=2"));
        QTRY_VERIFY_WITH_TIMEOUT(model->GetSource(id) && model->GetSource(id) != original, 5000);
        QCOMPARE(fixture.RequestCount(route), 2U);
        window.close();
        QVERIFY(fixture.Close());
    }
    void StopAndLateResultStayConnectionLocal()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        window.show();
        const auto controller = window.findChild<MapController*>();
        const auto slow = CreateConnection(window, fixture.Url(QStringLiteral("/wms/slow-capabilities")), QStringLiteral("慢连接"));
        if (!controller->IsDiscovering(slow))
        {
            QVERIFY(controller->DiscoverConnection(slow).IsSuccess());
        }
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsDiscovering(slow), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(fixture.RequestCount(QStringLiteral("/wms/slow-capabilities")), 1U, 5000);
        QVERIFY(controller->CancelDiscovery(slow).IsSuccess());
        const auto model = window.findChild<ServiceBrowserModel*>();
        QCOMPARE(model->GetDiscoveryStatus(slow).GetCode(), StatusCode::Canceled);
        QVERIFY(!model->data(ConnectionIndex(*model, slow)).toString().contains(QStringLiteral("失败")));
        const auto fast = CreateConnection(window, fixture.Url(QStringLiteral("/gui/single/capabilities")), QStringLiteral("独立快连接"));
        QTRY_VERIFY_WITH_TIMEOUT(model->GetSource(fast), 5000);
        QTest::qWait(3200);
        QVERIFY(!model->GetSource(slow));
        QCOMPARE(model->GetDiscoveryStatus(slow).GetCode(), StatusCode::Canceled);
        QVERIFY(controller->GetScene() == nullptr);
        window.close();
        QVERIFY(fixture.Close());
    }
    void DeleteConfirmsAndPersistsWithoutChangingMap()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        const auto id = CreateConnection(window, fixture.Url(QStringLiteral("/gui/single/capabilities")), QStringLiteral("待删除连接"));
        const auto model = window.findChild<ServiceBrowserModel*>();
        const auto controller = window.findChild<MapController*>();
        if (!controller->IsDiscovering(id) && !model->GetSource(id))
        {
            QVERIFY(controller->DiscoverConnection(id).IsSuccess());
        }
        QTRY_VERIFY_WITH_TIMEOUT(model->GetSource(id), 5000);
        QVERIFY(controller->AddLayer(GuiFixture::Select(model->GetSource(id))).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 5000);
        const auto generation = controller->GetGeneration();
        const auto sourceInstance = controller->GetScene()->layers.front().source;
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto originalBytes = file.readAll();
        file.close();
        bool asked = false;
        QTimer::singleShot(0, &window, [&]
                           {
                               const auto box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                               if (box)
                               {
                                   asked = true;
                                   box->button(QMessageBox::No)->click();
                               }
                           });
        window.findChild<QAction*>(QStringLiteral("removeConnection"))->trigger();
        QCoreApplication::processEvents();
        QVERIFY(asked);
        QVERIFY(model->FindConnection(id));
        QTimer::singleShot(0, &window, [&]
                           {
                               const auto box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                               if (box)
                               {
                                   box->button(QMessageBox::Yes)->click();
                               }
                           });
        window.findChild<QAction*>(QStringLiteral("removeConnection"))->trigger();
        QVERIFY(!model->FindConnection(id));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto saved = file.readAll();
        QVERIFY(saved != originalBytes);
        QVERIFY(!saved.contains(id.toString(QUuid::WithoutBraces).toUtf8()));
        QCOMPARE(controller->GetGeneration(), generation);
        QCOMPARE(controller->GetScene()->layers.front().source, sourceInstance);
        window.close();
        QVERIFY(fixture.Close());
    }
    void SearchFindsUnexpandedDescendantsWithoutNetwork()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const auto route = QStringLiteral("/gui/single/capabilities");
        const auto source = fixture.Discover(route);
        QVERIFY(source);
        const auto record = SaveConnection(path, fixture.Url(route));
        const auto id = record.id;
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        const auto model = window.findChild<ServiceBrowserModel*>();
        const auto filter = window.findChild<QLineEdit*>(QStringLiteral("browserFilter"));
        QVERIFY(filter);
        const auto view = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        view->collapse(ViewIndex(*view, ConnectionIndex(*model, id)));
        const auto requests = fixture.Requests().size();
        filter->setText(QStringLiteral("distinct node"));
        QCOMPARE(view->model()->rowCount(), 0);
        const auto revision = model->BeginDiscovery(id);
        QVERIFY(revision.IsSuccess());
        QVERIFY(model->SetSource(id, *revision.GetValue(), source));
        QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(), 1, 5000);
        QVERIFY(!window.findChild<QLabel*>(QStringLiteral("browserSearchStatus"))->isVisible());
        filter->setText(QStringLiteral("not-present-in-any-title"));
        QCoreApplication::processEvents();
        QCOMPARE(view->model()->rowCount(), 0);
        QCOMPARE(fixture.Requests().size(), requests);
        window.close();
        QVERIFY(fixture.Close());
    }
    void CreationRevealsFilteredOutRecord()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        window.show();
        const auto filter = window.findChild<QLineEdit*>(QStringLiteral("browserFilter"));
        QVERIFY(filter);
        filter->setText(QStringLiteral("hidden"));
        const auto id = CreateConnection(window, fixture.Url(QStringLiteral("/gui/single/capabilities")), QStringLiteral("新连接"));
        const auto model = window.findChild<ServiceBrowserModel*>();
        QTRY_VERIFY_WITH_TIMEOUT(model->GetSource(id), 5000);
        QVERIFY(filter->text().isEmpty());
        const auto view = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        QCOMPARE(view->currentIndex().data().toString(), QStringLiteral("新连接"));
        window.close();
        QVERIFY(fixture.Close());
    }
    void UnchangedBranchesKeepExpansionAndSelection()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const auto route = QStringLiteral("/gui/single/capabilities");
        const auto source = fixture.Discover(route);
        QVERIFY(source);
        const auto record = SaveConnection(path, fixture.Url(route));
        const auto id = record.id;
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        const auto model = window.findChild<ServiceBrowserModel*>();
        const auto revision = model->BeginDiscovery(id);
        QVERIFY(revision.IsSuccess());
        QVERIFY(model->SetSource(id, *revision.GetValue(), source));
        const auto connection = ConnectionIndex(*model, id);
        model->fetchMore(connection);
        const auto group = model->index(0, 0, connection);
        model->fetchMore(group);
        const auto parent = model->index(0, 0, group);
        const auto view = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        view->expand(ViewIndex(*view, group));
        view->expand(ViewIndex(*view, parent));
        view->setCurrentIndex(ViewIndex(*view, parent));
        auto other = *model->FindConnection(id);
        other.id = QUuid::createUuid();
        other.name = QStringLiteral("其它连接");
        window.findChild<MapController*>()->UpdateConnections({*model->FindConnection(id), other});
        QCOMPARE(view->currentIndex().data().toString(), QStringLiteral("Named parent"));
        QVERIFY(view->isExpanded(view->currentIndex()));
        window.close();
        QVERIFY(fixture.Close());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(BrowserWorkflowTests)
#include "BrowserWorkflowTests.moc"
