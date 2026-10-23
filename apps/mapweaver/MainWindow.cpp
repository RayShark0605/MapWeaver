#include "MainWindow.h"
#include "ConnectionDialog.h"
#include <QAction>
#include <QCloseEvent>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QSplitter>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <algorithm>

namespace mapweaver
{
namespace app
{
MainWindow::MainWindow(std::shared_ptr<Runtime> inputRuntime, std::shared_ptr<MapSession> inputSession, const QString& configPath, QWidget* parent) : QMainWindow(parent), runtime(std::move(inputRuntime)), session(std::move(inputSession))
{
    setWindowTitle(QStringLiteral("MapWeaver"));
    resize(1200, 800);
    const auto toolbar = addToolBar(QStringLiteral("服务目录"));
    const auto create = toolbar->addAction(QStringLiteral("新建连接"));
    const auto edit = toolbar->addAction(QStringLiteral("编辑连接"));
    const auto remove = toolbar->addAction(QStringLiteral("删除连接"));
    const auto save = toolbar->addAction(QStringLiteral("保存目录"));
    create->setObjectName(QStringLiteral("newConnection"));
    edit->setObjectName(QStringLiteral("editConnection"));
    remove->setObjectName(QStringLiteral("removeConnection"));
    save->setObjectName(QStringLiteral("saveConnections"));
    save->setShortcut(QKeySequence::Save);
    const auto fileMenu = menuBar()->addMenu(QStringLiteral("文件"));
    fileMenu->addAction(save);
    fileMenu->addSeparator();
    const auto exit = fileMenu->addAction(QStringLiteral("退出"));
    const auto splitter = new QSplitter(this);
    browser = new QTreeWidget(splitter);
    browser->setObjectName(QStringLiteral("serviceBrowser"));
    browser->setHeaderLabel(QStringLiteral("服务目录"));
    const auto map = new QLabel(QStringLiteral("尚未载入地图\n服务发现与地图导航接线将在下一片实现。"), splitter);
    map->setObjectName(QStringLiteral("mapArea"));
    map->setAlignment(Qt::AlignCenter);
    splitter->addWidget(browser);
    splitter->addWidget(map);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({300, 900});
    setCentralWidget(splitter);
    connect(create, &QAction::triggered, this, [this]
    {
        EditConnection(true);
    });
    connect(edit, &QAction::triggered, this, [this]
    {
        EditConnection(false);
    });
    connect(remove, &QAction::triggered, this, &MainWindow::RemoveConnection);
    connect(save, &QAction::triggered, this, [this]
    {
        SaveConnections();
    });
    connect(exit, &QAction::triggered, this, &QWidget::close);
    const auto loaded = store.Load(configPath);
    RebuildConnections();
    UpdateStoreStatus(loaded);
}
void MainWindow::RebuildConnections()
{
    browser->clear();
    const QStringList roots{QStringLiteral("WMS/WMTS"), QStringLiteral("XYZ"), QStringLiteral("ArcGIS REST")};
    for (const auto& name : roots)
    {
        const auto item = new QTreeWidgetItem(browser, {name});
        item->setExpanded(true);
    }
    for (const auto& record : store.GetConnections())
    {
        const auto item = new QTreeWidgetItem(browser->topLevelItem(GetConnectionRoot(record.protocol)), {record.name});
        item->setData(0, Qt::UserRole, record.id);
        item->setToolTip(0, GetConnectionProtocolName(record.protocol));
    }
}
QUuid MainWindow::GetSelectedConnectionId() const
{
    const auto item = browser->currentItem();
    return item ? item->data(0, Qt::UserRole).toUuid() : QUuid();
}
void MainWindow::EditConnection(const bool create)
{
    ConnectionRecord record;
    if (!create)
    {
        const auto id = GetSelectedConnectionId();
        const auto& records = store.GetConnections();
        const auto found = std::find_if(records.begin(), records.end(), [&](const ConnectionRecord& value)
        {
            return value.id == id;
        });
        if (found == records.end())
        {
            statusBar()->showMessage(QStringLiteral("请先选择一个连接。"));
            return;
        }
        record = *found;
    }
    ConnectionDialog dialog(record, this);
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }
    const auto result = create ? store.AddConnection(dialog.GetConnection()) : store.UpdateConnection(dialog.GetConnection());
    if (result.IsSuccess())
    {
        RebuildConnections();
    }
    UpdateStoreStatus(result);
}
void MainWindow::RemoveConnection()
{
    const auto id = GetSelectedConnectionId();
    if (id.isNull())
    {
        statusBar()->showMessage(QStringLiteral("请先选择一个连接。"));
        return;
    }
    const auto result = store.RemoveConnection(id);
    if (result.IsSuccess())
    {
        RebuildConnections();
    }
    UpdateStoreStatus(result);
}
bool MainWindow::SaveConnections()
{
    const auto result = store.Save();
    UpdateStoreStatus(result);
    return result.IsSuccess() && result.persisted;
}
void MainWindow::UpdateStoreStatus(const StoreResult& result)
{
    setWindowTitle(QStringLiteral("MapWeaver[*]"));
    setWindowModified(store.IsDirty());
    statusBar()->showMessage(!result.IsSuccess() ? result.diagnostic : store.IsDirty() ? QStringLiteral("仅当前会话：连接目录尚未保存。") : result.persisted ? QStringLiteral("连接目录已保存。") : QStringLiteral("连接目录尚未创建；明确保存后才会创建。"));
}
void MainWindow::closeEvent(QCloseEvent* event)
{
    if (closeReady)
    {
        event->accept();
        return;
    }
    event->ignore();
    if (closing)
    {
        return;
    }
    if (store.IsDirty())
    {
        const auto decision = QMessageBox::question(this, QStringLiteral("未保存的连接目录"), QStringLiteral("连接修改仅在当前会话中，退出前是否保存？"), QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (decision == QMessageBox::Cancel || (decision == QMessageBox::Save && !SaveConnections()))
        {
            return;
        }
    }
    closing = true;
    setEnabled(false);
    statusBar()->showMessage(QStringLiteral("正在关闭地图工作并等待后台释放……"));
    closeHandle = runtime->Close();
    const auto timer = new QTimer(this);
    timer->setInterval(10);
    connect(timer, &QTimer::timeout, this, [this, timer]
    {
        if (closeHandle->GetState().IsQuiescent())
        {
            timer->stop();
            closeReady = true;
            close();
        }
    });
    timer->start();
}
} // namespace app
} // namespace mapweaver
