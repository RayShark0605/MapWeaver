#include "ModelIndexes.h"
#include "HeadlessTestMain.h"
#include "GuiFixture.h"
#include "MainWindow.h"
#include "MapController.h"
#include "MapLayerModel.h"
#include "ServiceBrowserModel.h"
#include "BrowserInteraction.h"
#include <QAction>
#include <QContextMenuEvent>
#include <QComboBox>
#include <algorithm>
#include <QDialogButtonBox>
#include <QDialog>
#include <QLineEdit>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeView>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

namespace
{
ConnectionRecord SaveConnection(const QString& path, const QString& url, const QString& name)
{
    ConnectionStore store;
    store.Load(path);
    ConnectionRecord record;
    record.id = QUuid::createUuid();
    record.name = name;
    record.url = url;
    if (!store.AddConnection(record).IsSuccess() || !store.Save().IsSuccess())
    {
        return {};
    }
    return record;
}
void InspectMenu(QTreeView& view, const QModelIndex& index, const std::function<void(QMenu*)>& inspect)
{
    if (index.isValid())
    {
        view.scrollTo(mapweaver_test::MapIndexToView(view, index));
        view.doItemsLayout();
    }
    const auto position = index.isValid() ? view.visualRect(mapweaver_test::MapIndexToView(view, index)).center() : QPoint(8, view.viewport()->height() - 3);
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &view, [&]
                     {
                         const auto menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                         inspect(menu);
                         if (menu)
                         {
                             menu->close();
                         }
                     });
    timer.start(0);
    QContextMenuEvent event(QContextMenuEvent::Mouse, position, view.viewport()->mapToGlobal(position));
    QApplication::sendEvent(view.viewport(), &event);
    QCoreApplication::processEvents();
}
QAction* FindAction(QMenu* menu, const QString& text)
{
    if (menu)
    {
        for (const auto action : menu->actions())
        {
            if (action->text().contains(text))
            {
                return action;
            }
        }
    }
    return nullptr;
}
}

class BrowserInteractionTests final : public QObject
{
    Q_OBJECT
  private slots:
    void LayerInformationTracksViewedInstanceAndState()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        window.resize(900, 650);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto model = window.findChild<MapLayerModel*>();
        const auto layers = window.findChild<QTreeView*>(QStringLiteral("mapLayers"));
        const auto information = window.findChild<QPlainTextEdit*>(QStringLiteral("selectionDetails"));
        const auto source = fixture.Discover(QStringLiteral("/gui/info-refresh/capabilities"));
        QVERIFY(source);
        QVERIFY(controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 5000);
        const auto viewedId = controller->GetScene()->layers[0].source->GetInstanceId();
        layers->setCurrentIndex(model->index(0, 0));
        layers->setFocus();
        QTRY_VERIFY_WITH_TIMEOUT(layers->hasFocus(), 5000);
        QTest::keyClick(layers, Qt::Key_Return);
        QVERIFY(information->toPlainText().startsWith(QStringLiteral("地图图层实例 #%1").arg(viewedId)));
        QVERIFY(information->toPlainText().contains(QStringLiteral("已成功获取")));
        bool userRoleChanged = false;
        connect(model, &QAbstractItemModel::dataChanged, &window, [&](const QModelIndex&, const QModelIndex&, const QList<int>& roles)
                {
                    userRoleChanged = userRoleChanged || roles.contains(Qt::UserRole);
                });
        QVERIFY(controller->Refresh().IsSuccess());
        QTRY_COMPARE_WITH_TIMEOUT(controller->GetWorkState(), MapWorkState::Failed, 5000);
        QVERIFY(information->toPlainText().contains(QStringLiteral("失败")));
        QVERIFY(userRoleChanged);
        const auto other = fixture.Discover(QStringLiteral("/gui/blue/capabilities"));
        QVERIFY(other);
        QVERIFY(controller->AddLayer(GuiFixture::Select(other)).IsSuccess());
        QTRY_COMPARE_WITH_TIMEOUT(controller->GetWorkState(), MapWorkState::Partial, 5000);
        QVERIFY(information->toPlainText().startsWith(QStringLiteral("地图图层实例 #%1").arg(viewedId)));
        QVERIFY(information->toPlainText().contains(QStringLiteral("失败")));
        const auto otherId = controller->GetScene()->layers.back().source->GetInstanceId();
        QVERIFY(controller->SetLayerVisible(otherId, false).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->GetWorkState() != MapWorkState::Loading, 5000);
        QVERIFY(information->toPlainText().startsWith(QStringLiteral("地图图层实例 #%1").arg(viewedId)));
        QVERIFY(controller->RemoveLayer(viewedId).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->GetWorkState() != MapWorkState::Loading, 5000);
        QVERIFY(information->toPlainText().contains(QStringLiteral("已移除")));
        QVERIFY(!information->toPlainText().contains(QStringLiteral("请求Name")));
        const auto removedText = information->toPlainText();
        QVERIFY(controller->SetLayerVisible(otherId, true).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent(), 5000);
        QCOMPARE(information->toPlainText(), removedText);
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 5000);
        QVERIFY(fixture.Close());
    }
    void NodeKindsAndConnectionStatesExposeOnlyRelevantCommands()
    {
        for (const auto kind : {BrowserNodeKind::Invalid, BrowserNodeKind::Root, BrowserNodeKind::Connection, BrowserNodeKind::Group, BrowserNodeKind::Layer, BrowserNodeKind::UnavailableLayer, BrowserNodeKind::Failure, BrowserNodeKind::Loading, BrowserNodeKind::Diagnostics, BrowserNodeKind::Diagnostic})
        {
            BrowserItemContext context;
            context.kind = kind;
            context.backendSupported = true;
            const auto actions = GetBrowserActions(context);
            const auto has = [&](const BrowserCommand command)
            {
                return std::any_of(actions.begin(), actions.end(), [command](const BrowserAction& action)
                                   {
                                       return action.command == command;
                                   });
            };
            QCOMPARE(has(BrowserCommand::NewConnection), kind == BrowserNodeKind::Root);
            QCOMPARE(has(BrowserCommand::EditConnection), kind == BrowserNodeKind::Connection);
            QCOMPARE(has(BrowserCommand::RemoveConnection), kind == BrowserNodeKind::Connection);
            QCOMPARE(has(BrowserCommand::AddLayer), kind == BrowserNodeKind::Layer);
            QCOMPARE(has(BrowserCommand::AddWithOptions), kind == BrowserNodeKind::Layer);
        }
        BrowserItemContext context;
        context.kind = BrowserNodeKind::Connection;
        context.backendSupported = true;
        context.isLoading = true;
        auto actions = GetBrowserActions(context);
        QCOMPARE(actions.front().command, BrowserCommand::Stop);
        context.isLoading = false;
        context.hasSource = true;
        actions = GetBrowserActions(context);
        QCOMPARE(actions.front().text, QStringLiteral("刷新连接"));
        context.hasSource = false;
        context.status = Status::Error(StatusCode::Canceled, OperationStage::Processing, "stopped");
        QCOMPARE(GetBrowserActions(context).front().text, QStringLiteral("重新连接"));
        context.status = Status::Error(StatusCode::HttpError, OperationStage::Processing, "failed");
        QCOMPARE(GetBrowserActions(context).front().text, QStringLiteral("重试连接"));
        context.backendSupported = false;
        actions = GetBrowserActions(context);
        QVERIFY(std::none_of(actions.begin(), actions.end(), [](const BrowserAction& action)
                             {
                                 return action.command == BrowserCommand::Connect || action.command == BrowserCommand::Stop;
                             }));
    }
    void RootContextCreationLocksActualDialogForEachGroup()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        window.show();
        const auto view = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const QStringList labels{QStringLiteral("WMS/WMTS"), QStringLiteral("XYZ"), QStringLiteral("ArcGIS REST")};
        for (int row = 0; row < 3; row++)
        {
            QString label;
            bool editable = true;
            InspectMenu(*view, view->model()->index(row, 0), [&](QMenu* menu)
                        {
                            const auto create = FindAction(menu, QStringLiteral("新建"));
                            QVERIFY(create);
                            QTimer::singleShot(0, &window, [&]
                                               {
                                                   const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                                                   if (dialog)
                                                   {
                                                       const auto type = dialog->findChild<QLabel*>(QStringLiteral("connectionProtocol"));
                                                       editable = dialog->findChild<QComboBox*>(QStringLiteral("connectionProtocol")) != nullptr;
                                                       label = type ? type->text() : QString();
                                                       dialog->reject();
                                                   }
                                               });
                            create->trigger();
                        });
            QVERIFY(!editable);
            QCOMPARE(label, labels[row]);
        }
        window.close();
        QVERIFY(fixture.Close());
    }
    void InvalidatedMenuTargetCannotEditReplacement()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        SaveConnection(path, fixture.Url(QStringLiteral("/gui/single/capabilities")), QStringLiteral("连接A"));
        const auto second = SaveConnection(path, fixture.Url(QStringLiteral("/gui/single/capabilities")), QStringLiteral("连接B"));
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        const auto view = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const auto model = window.findChild<ServiceBrowserModel*>();
        bool openedWrongDialog = false;
        InspectMenu(*view, model->index(0, 0, model->index(0, 0)), [&](QMenu* menu)
                    {
                        const auto edit = FindAction(menu, QStringLiteral("编辑连接"));
                        QVERIFY(edit);
                        model->SetConnections({second});
                        view->setCurrentIndex(mapweaver_test::MapIndexToView(*view, model->index(0, 0, model->index(0, 0))));
                        QTimer::singleShot(0, &window, [&]
                                           {
                                               const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                                               if (dialog)
                                               {
                                                   openedWrongDialog = true;
                                                   dialog->reject();
                                               }
                                           });
                        edit->trigger();
                    });
        QVERIFY(!openedWrongDialog);
        window.close();
        QVERIFY(fixture.Close());
    }
    void OnlyServiceRootsOfferContextCreation()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const auto record = SaveConnection(path, fixture.Url(QStringLiteral("/gui/single/capabilities")), QStringLiteral("连接A"));
        QVERIFY(!record.id.isNull());
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        const auto view = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const auto model = window.findChild<ServiceBrowserModel*>();
        for (int row = 0; row < 3; row++)
        {
            bool offersCreation = false;
            InspectMenu(*view, model->index(row, 0), [&](QMenu* menu)
                        {
                            offersCreation = FindAction(menu, QStringLiteral("新建")) != nullptr;
                            QVERIFY(FindAction(menu, QStringLiteral("编辑连接")) == nullptr);
                        });
            QVERIFY(offersCreation);
        }
        const auto connection = model->index(0, 0, model->index(0, 0));
        bool offersCreation = false;
        InspectMenu(*view, connection, [&](QMenu* menu)
                    {
                        offersCreation = FindAction(menu, QStringLiteral("新建")) != nullptr;
                    });
        QVERIFY(!offersCreation);
        InspectMenu(*view, {}, [&](QMenu* menu)
                    {
                        QVERIFY(menu == nullptr);
                    });
        window.close();
        QVERIFY(fixture.Close());
    }
    void KeyboardMenuUsesFocusedCurrentItem()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        SaveConnection(path, fixture.Url(QStringLiteral("/gui/single/capabilities")), QStringLiteral("键盘连接"));
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        const auto view = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        view->setCurrentIndex(mapweaver_test::MapIndexToView(*view, view->model()->index(0, 0, view->model()->index(0, 0))));
        view->setFocus();
        bool checked = false;
        QTimer::singleShot(0, &window, [&]
                           {
                               const auto menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                               if (menu)
                               {
                                   checked = FindAction(menu, QStringLiteral("编辑连接")) && !FindAction(menu, QStringLiteral("新建"));
                                   menu->close();
                               }
                           });
        QContextMenuEvent event(QContextMenuEvent::Keyboard, QPoint(-1, -1), view->viewport()->mapToGlobal(QPoint(2, 2)));
        QApplication::sendEvent(view->viewport(), &event);
        QCoreApplication::processEvents();
        QVERIFY(checked);
        window.close();
        QVERIFY(fixture.Close());
    }
    void MenuTargetDoesNotFollowCurrentRowOrOtherPanel()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        SaveConnection(path, fixture.Url(QStringLiteral("/gui/single/capabilities")), QStringLiteral("连接A"));
        SaveConnection(path, fixture.Url(QStringLiteral("/gui/single/capabilities")), QStringLiteral("连接B"));
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        const auto view = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
        const auto model = window.findChild<ServiceBrowserModel*>();
        const auto first = model->index(0, 0, model->index(0, 0));
        const auto second = model->index(1, 0, model->index(0, 0));
        QString editedName;
        InspectMenu(*view, first, [&](QMenu* menu)
                    {
                        const auto edit = FindAction(menu, QStringLiteral("编辑连接"));
                        QVERIFY(edit);
                        view->setCurrentIndex(mapweaver_test::MapIndexToView(*view, second));
                        QTimer::singleShot(0, &window, [&]
                                           {
                                               const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                                               QVERIFY(dialog);
                                               editedName = dialog->findChild<QLineEdit*>(QStringLiteral("connectionName"))->text();
                                               dialog->reject();
                                           });
                        edit->trigger();
                    });
        QCOMPARE(editedName, QStringLiteral("连接A"));
        window.close();
        QVERIFY(fixture.Close());
    }
    void TextEditingCannotRemoveMapLayer()
    {
        GuiFixture fixture;
        const auto source = fixture.Discover(QStringLiteral("/gui/single/capabilities"));
        QVERIFY(source);
        QTemporaryDir directory;
        MainWindow window(fixture.runtime, fixture.session, directory.filePath(QStringLiteral("connections.json")));
        window.show();
        const auto controller = window.findChild<MapController*>();
        QVERIFY(controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        const auto layers = window.findChild<QTreeView*>(QStringLiteral("mapLayers"));
        layers->setCurrentIndex(mapweaver_test::MapIndexToView(*layers, layers->model()->index(0, 0)));
        QLineEdit editor(&window);
        editor.setText(QStringLiteral("text"));
        editor.show();
        editor.setFocus();
        editor.selectAll();
        QTest::keyClick(&editor, Qt::Key_Delete);
        QVERIFY(editor.text().isEmpty());
        QCOMPARE(controller->GetScene()->layers.size(), std::size_t(1));
        window.close();
        QVERIFY(fixture.Close());
    }
    void LayerRemovalKeepsConnection()
    {
        GuiFixture fixture;
        const auto source = fixture.Discover(QStringLiteral("/gui/single/capabilities"));
        QVERIFY(source);
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const auto record = SaveConnection(path, fixture.Url(QStringLiteral("/gui/single/capabilities")), QStringLiteral("保持连接"));
        MainWindow window(fixture.runtime, fixture.session, path);
        window.show();
        const auto controller = window.findChild<MapController*>();
        QVERIFY(controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        const auto layers = window.findChild<QTreeView*>(QStringLiteral("mapLayers"));
        layers->setCurrentIndex(mapweaver_test::MapIndexToView(*layers, layers->model()->index(0, 0)));
        window.findChild<QAction*>(QStringLiteral("removeMapLayer"))->trigger();
        QVERIFY(controller->GetScene()->layers.empty());
        QVERIFY(window.findChild<ServiceBrowserModel*>()->FindConnection(record.id));
        InspectMenu(*layers, {}, [&](QMenu* menu)
                    {
                        QVERIFY(menu == nullptr);
                    });
        window.close();
        QVERIFY(fixture.Close());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(BrowserInteractionTests)
#include "BrowserInteractionTests.moc"
