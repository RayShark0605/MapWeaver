#include "MainWindow.h"
#include "ConnectionDialog.h"
#include "MapController.h"
#include "MapLayerModel.h"
#include "MapViewDialog.h"
#include "MapWidget.h"
#include "ServiceBrowserModel.h"
#include <QAction>
#include <QCloseEvent>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QShortcut>
#include <QSplitter>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QTreeView>
#include <QVBoxLayout>
#include <algorithm>

namespace mapweaver
{
namespace app
{
MainWindow::MainWindow(std::shared_ptr<Runtime> inputRuntime, std::shared_ptr<MapSession> inputSession, const QString& configPath, QWidget* parent)
    : QMainWindow(parent), runtime(std::move(inputRuntime)), session(std::move(inputSession))
{
    setWindowTitle(QStringLiteral("MapWeaver[*]"));
    resize(1200, 800);
    browserModel = new ServiceBrowserModel(this);
    browserModel->setObjectName(QStringLiteral("serviceBrowserModel"));
    controller = new MapController(runtime, session, browserModel, this);
    controller->setObjectName(QStringLiteral("mapController"));
    layerModel = new MapLayerModel(controller, this);
    layerModel->setObjectName(QStringLiteral("mapLayerModel"));
    const auto toolbar = addToolBar(QStringLiteral("服务目录"));
    const auto create = toolbar->addAction(QStringLiteral("新建连接"));
    const auto edit = toolbar->addAction(QStringLiteral("编辑连接"));
    const auto remove = toolbar->addAction(QStringLiteral("删除连接"));
    const auto save = toolbar->addAction(QStringLiteral("保存目录"));
    toolbar->addSeparator();
    discoverAction = toolbar->addAction(QStringLiteral("发现/刷新能力"));
    addLayerAction = toolbar->addAction(QStringLiteral("加入地图"));
    discoverAction->setObjectName(QStringLiteral("discoverConnection"));
    addLayerAction->setObjectName(QStringLiteral("addLayer"));
    create->setObjectName(QStringLiteral("newConnection"));
    edit->setObjectName(QStringLiteral("editConnection"));
    remove->setObjectName(QStringLiteral("removeConnection"));
    save->setObjectName(QStringLiteral("saveConnections"));
    save->setShortcut(QKeySequence::Save);
    const auto fileMenu = menuBar()->addMenu(QStringLiteral("文件"));
    fileMenu->addAction(save);
    fileMenu->addSeparator();
    const auto exit = fileMenu->addAction(QStringLiteral("退出"));
    exit->setShortcut(QKeySequence::Quit);
    const auto serviceMenu = menuBar()->addMenu(QStringLiteral("服务"));
    serviceMenu->setObjectName(QStringLiteral("serviceMenu"));
    for (const auto action : {create, edit, remove, discoverAction, addLayerAction})
    {
        serviceMenu->addAction(action);
    }
    const auto mapMenu = menuBar()->addMenu(QStringLiteral("地图"));
    mapMenu->setObjectName(QStringLiteral("mapMenu"));
    const auto mapToolbar = addToolBar(QStringLiteral("地图导航"));
    const auto pan = mapToolbar->addAction(QStringLiteral("平移"));
    pan->setObjectName(QStringLiteral("panMap"));
    zoomInAction = mapToolbar->addAction(QStringLiteral("放大"));
    zoomOutAction = mapToolbar->addAction(QStringLiteral("缩小"));
    fullExtentAction = mapToolbar->addAction(QStringLiteral("全图范围"));
    refreshAction = mapToolbar->addAction(QStringLiteral("刷新地图"));
    cancelAction = mapToolbar->addAction(QStringLiteral("取消"));
    const auto targetCrs = mapToolbar->addAction(QStringLiteral("目标CRS/范围"));
    zoomInAction->setObjectName(QStringLiteral("zoomIn"));
    zoomOutAction->setObjectName(QStringLiteral("zoomOut"));
    fullExtentAction->setObjectName(QStringLiteral("fullExtent"));
    refreshAction->setObjectName(QStringLiteral("refreshMap"));
    cancelAction->setObjectName(QStringLiteral("cancelMap"));
    targetCrs->setObjectName(QStringLiteral("mapCrs"));
    fullExtentAction->setToolTip(QStringLiteral("包含全部已加入图层，包括隐藏项；范围无法可靠解释时明确报告，不跳过该项。"));
    refreshAction->setShortcut(QKeySequence(Qt::Key_F5));
    cancelAction->setShortcut(QKeySequence(Qt::Key_Escape));
    zoomInAction->setShortcuts({QKeySequence(Qt::Key_Plus), QKeySequence(Qt::Key_Equal)});
    zoomOutAction->setShortcut(QKeySequence(Qt::Key_Minus));
    for (const auto action : {pan, zoomInAction, zoomOutAction, fullExtentAction, refreshAction, cancelAction, targetCrs})
    {
        mapMenu->addAction(action);
    }
    const auto splitter = new QSplitter(this);
    const auto sidePanels = new QSplitter(Qt::Vertical, splitter);
    const auto servicesPanel = new QWidget(sidePanels);
    const auto servicesLayout = new QVBoxLayout(servicesPanel);
    servicesLayout->setContentsMargins(0, 0, 0, 0);
    browser = new QTreeView(servicesPanel);
    browser->setObjectName(QStringLiteral("serviceBrowser"));
    browser->setModel(browserModel);
    browser->setUniformRowHeights(true);
    browser->setExpandsOnDoubleClick(false);
    browser->setDragEnabled(true);
    browser->setDragDropMode(QAbstractItemView::DragOnly);
    browser->setSelectionMode(QAbstractItemView::SingleSelection);
    browser->setContextMenuPolicy(Qt::ActionsContextMenu);
    browser->addActions({create, edit, remove, discoverAction, addLayerAction});
    servicesLayout->addWidget(browser, 1);
    selectionDetails = new QPlainTextEdit(servicesPanel);
    selectionDetails->setObjectName(QStringLiteral("selectionDetails"));
    selectionDetails->setReadOnly(true);
    selectionDetails->setMaximumHeight(130);
    selectionDetails->setPlaceholderText(QStringLiteral("选择参数项查看完整组合、缺项和不可用原因。"));
    servicesLayout->addWidget(selectionDetails);
    layerView = new QTreeView(sidePanels);
    layerView->setObjectName(QStringLiteral("mapLayers"));
    layerView->setModel(layerModel);
    layerView->setRootIsDecorated(false);
    layerView->setUniformRowHeights(true);
    layerView->setSelectionMode(QAbstractItemView::SingleSelection);
    layerView->setContextMenuPolicy(Qt::ActionsContextMenu);
    const auto layerMenu = menuBar()->addMenu(QStringLiteral("图层"));
    layerMenu->setObjectName(QStringLiteral("layerMenu"));
    layerExtentAction = layerMenu->addAction(QStringLiteral("所选图层范围"));
    moveUpAction = layerMenu->addAction(QStringLiteral("上移图层"));
    moveDownAction = layerMenu->addAction(QStringLiteral("下移图层"));
    removeLayerAction = layerMenu->addAction(QStringLiteral("移除图层"));
    layerExtentAction->setObjectName(QStringLiteral("layerExtent"));
    moveUpAction->setObjectName(QStringLiteral("moveLayerUp"));
    moveDownAction->setObjectName(QStringLiteral("moveLayerDown"));
    removeLayerAction->setObjectName(QStringLiteral("removeMapLayer"));
    removeLayerAction->setShortcut(QKeySequence(Qt::Key_Delete));
    removeLayerAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    layerView->addActions({layerExtentAction, moveUpAction, moveDownAction, removeLayerAction});
    sidePanels->addWidget(servicesPanel);
    sidePanels->addWidget(layerView);
    sidePanels->setSizes({490, 210});
    map = new MapWidget(controller, browserModel, splitter);
    map->SetAddHandler([this](const WmsLayerSelection& selection)
                       {
                           return AddSelection(selection);
                       });
    splitter->addWidget(sidePanels);
    splitter->addWidget(map);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({340, 860});
    setCentralWidget(splitter);
    mapStatus = new QLabel(this);
    mapStatus->setObjectName(QStringLiteral("mapStatus"));
    mapStatus->setTextFormat(Qt::PlainText);
    mapStatus->setMinimumWidth(0);
    mapStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    statusBar()->addPermanentWidget(mapStatus, 1);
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
    connect(discoverAction, &QAction::triggered, this, [this]
            {
                controller->DiscoverConnection(GetSelectedConnectionId());
                UpdateBrowserSelection();
            });
    connect(addLayerAction, &QAction::triggered, this, &MainWindow::AddCurrentSelection);
    connect(browser->selectionModel(), &QItemSelectionModel::currentChanged, this, &MainWindow::UpdateBrowserSelection);
    connect(browserModel, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex& first, const QModelIndex&)
            {
                if (browser->currentIndex() == first)
                {
                    const auto connection = browserModel->GetConnection(first);
                    if (connection && browserModel->GetSource(connection->id))
                    {
                        browser->expand(first);
                    }
                }
                UpdateBrowserSelection();
            });
    connect(browser, &QTreeView::doubleClicked, this, [this](const QModelIndex& index)
            {
                if (browserModel->GetSelection(index).IsSuccess())
                {
                    AddCurrentSelection();
                }
                else if (browserModel->hasChildren(index))
                {
                    browser->setExpanded(index, !browser->isExpanded(index));
                }
            });
    const auto addShortcut = new QShortcut(QKeySequence(Qt::Key_Return), browser);
    addShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(addShortcut, &QShortcut::activated, this, &MainWindow::AddCurrentSelection);
    connect(controller, &MapController::StateChanged, this, &MainWindow::UpdateMapActions);
    connect(layerView->selectionModel(), &QItemSelectionModel::currentChanged, this, &MainWindow::UpdateMapActions);
    connect(layerModel, &QAbstractItemModel::modelAboutToBeReset, this, [this]
            {
                selectedLayerId = layerModel->GetInstanceId(layerView->currentIndex());
            });
    connect(layerModel, &QAbstractItemModel::modelReset, this, &MainWindow::RestoreLayerSelection);
    connect(refreshAction, &QAction::triggered, this, [this]
            {
                controller->Refresh();
            });
    connect(cancelAction, &QAction::triggered, this, [this]
            {
                controller->Cancel();
            });
    connect(zoomInAction, &QAction::triggered, this, [this]
            {
                map->Zoom(0.5);
            });
    connect(zoomOutAction, &QAction::triggered, this, [this]
            {
                map->Zoom(2.0);
            });
    connect(fullExtentAction, &QAction::triggered, this, [this]
            {
                controller->FitAllLayers();
            });
    connect(layerExtentAction, &QAction::triggered, this, [this]
            {
                controller->FitLayer(layerModel->GetInstanceId(layerView->currentIndex()));
            });
    connect(moveUpAction, &QAction::triggered, this, [this]
            {
                MoveSelectedLayer(1);
            });
    connect(moveDownAction, &QAction::triggered, this, [this]
            {
                MoveSelectedLayer(-1);
            });
    connect(removeLayerAction, &QAction::triggered, this, &MainWindow::RemoveSelectedLayer);
    connect(targetCrs, &QAction::triggered, this, &MainWindow::EditMapView);
    connect(pan, &QAction::triggered, map, [this]
            {
                map->setFocus();
            });
    const auto loaded = store.Load(configPath);
    RebuildConnections();
    UpdateStoreStatus(loaded);
    UpdateMapActions();
}
MainWindow::~MainWindow()
{
    controller->PrepareClose();
    runtime->Close();
}
void MainWindow::RebuildConnections(const QUuid& preferredConnection)
{
    const auto selected = preferredConnection.isNull() ? GetSelectedConnectionId() : preferredConnection;
    controller->UpdateConnections(store.GetConnections());
    for (int rootRow = 0; rootRow < browserModel->rowCount(); rootRow++)
    {
        const auto root = browserModel->index(rootRow, 0);
        browser->expand(root);
        for (int row = 0; row < browserModel->rowCount(root); row++)
        {
            const auto index = browserModel->index(row, 0, root);
            const auto connection = browserModel->GetConnection(index);
            if (connection && connection->id == selected)
            {
                browser->setCurrentIndex(index);
            }
        }
    }
    UpdateBrowserSelection();
}
QUuid MainWindow::GetSelectedConnectionId() const
{
    const auto connection = browserModel->GetConnection(browser->currentIndex());
    return connection ? connection->id : QUuid();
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
        RebuildConnections(dialog.GetConnection().id);
    }
    UpdateStoreStatus(result);
    if (result.IsSuccess() && controller->GetScene() && !controller->GetScene()->layers.empty())
    {
        statusBar()->showMessage(QStringLiteral("目录修改不改变已加入地图的来源；停止旧配置的访问须移除对应图层或重新加入。"));
    }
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
    if (result.IsSuccess() && controller->GetScene() && !controller->GetScene()->layers.empty())
    {
        statusBar()->showMessage(QStringLiteral("已从目录删除；已加入地图的独立来源继续使用原配置，停止访问须移除相应地图图层。"));
    }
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
    statusBar()->showMessage(!result.IsSuccess() ? result.diagnostic : store.IsDirty() ? QStringLiteral("仅当前会话：连接目录尚未保存。")
                                                                   : result.persisted  ? QStringLiteral("连接目录已保存。")
                                                                                       : QStringLiteral("连接目录尚未创建；明确保存后才会创建。"));
}
void MainWindow::UpdateBrowserSelection()
{
    const auto index = browser->currentIndex();
    const auto connection = browserModel->GetConnection(index);
    discoverAction->setEnabled(!closing && connection && connection->protocol == ConnectionProtocol::Wms);
    addLayerAction->setEnabled(!closing && browserModel->GetSelection(index).IsSuccess());
    selectionDetails->setPlainText(browserModel->GetSummary(index));
}
void MainWindow::UpdateMapActions()
{
    const auto scene = controller->GetScene();
    const auto selected = layerModel->GetInstanceId(layerView->currentIndex());
    const bool active = !closing && controller->GetWorkState() != MapWorkState::Closing;
    zoomInAction->setEnabled(active && controller->CanNavigate());
    zoomOutAction->setEnabled(active && controller->CanNavigate());
    refreshAction->setEnabled(active && scene && !controller->GetPhysicalSize().isEmpty());
    cancelAction->setEnabled(active && (controller->GetWorkState() == MapWorkState::Loading || controller->HasPendingNavigation()));
    fullExtentAction->setEnabled(active && scene && !scene->layers.empty());
    layerExtentAction->setEnabled(active && selected);
    removeLayerAction->setEnabled(active && selected);
    moveUpAction->setEnabled(active && selected && layerView->currentIndex().row() > 0);
    moveDownAction->setEnabled(active && selected && layerView->currentIndex().row() + 1 < layerModel->rowCount());
    mapStatus->setText(controller->GetStatusText());
    mapStatus->setToolTip(QStringLiteral("<qt>") + controller->GetStatusText().toHtmlEscaped() + QStringLiteral("</qt>"));
}
void MainWindow::RestoreLayerSelection()
{
    for (int row = 0; row < layerModel->rowCount(); row++)
    {
        const auto index = layerModel->index(row, 0);
        if (layerModel->GetInstanceId(index) == selectedLayerId)
        {
            layerView->setCurrentIndex(index);
            break;
        }
    }
    UpdateMapActions();
}
void MainWindow::AddCurrentSelection()
{
    const auto selection = browserModel->GetSelection(browser->currentIndex());
    if (selection.IsSuccess())
    {
        AddSelection(*selection.GetValue());
    }
    else
    {
        selectionDetails->setPlainText(browserModel->GetSummary(browser->currentIndex()));
    }
}
Status MainWindow::AddSelection(const WmsLayerSelection& selection)
{
    const auto result = controller->AddLayer(selection);
    if (result.GetCode() != StatusCode::NotReady || controller->GetScene() || controller->GetPhysicalSize().isEmpty() || !selection.source)
    {
        return result;
    }
    const auto& candidates = selection.source->GetCrsCandidates();
    const auto found = std::find_if(candidates.begin(), candidates.end(), [&](const WmsCrsCandidate& candidate)
                                    {
                                        return candidate.identifier == selection.crsIdentifier;
                                    });
    if (found == candidates.end() || !found->crs)
    {
        return result;
    }
    MapViewDialog dialog(controller, session, found->crs, nullptr, this);
    if (dialog.exec() != QDialog::Accepted)
    {
        return result;
    }
    const auto view = dialog.GetView();
    if (!view.IsSuccess())
    {
        return view.GetStatus();
    }
    const auto accepted = controller->ApplyView(*view.GetValue());
    return accepted.IsSuccess() ? controller->AddLayer(selection) : accepted;
}
void MainWindow::EditMapView()
{
    const auto current = controller->GetTargetView();
    std::array<double, 4> extent{};
    bool hasExtent = false;
    if (current && current->grid.transform[2] == 0.0 && current->grid.transform[4] == 0.0 && current->grid.transform[1] > 0.0 && current->grid.transform[5] < 0.0)
    {
        const auto& grid = current->grid;
        extent = {{grid.transform[0], grid.transform[3] + grid.numRows * grid.transform[5], grid.transform[0] + grid.numColumns * grid.transform[1], grid.transform[3]}};
        hasExtent = true;
    }
    MapViewDialog dialog(controller, session, current ? current->crs : nullptr, hasExtent ? &extent : nullptr, this);
    if (dialog.exec() == QDialog::Accepted)
    {
        const auto view = dialog.GetView();
        if (view.IsSuccess())
        {
            controller->ApplyView(*view.GetValue());
        }
    }
}
void MainWindow::MoveSelectedLayer(const int bottomToTopOffset)
{
    const auto index = layerView->currentIndex();
    const auto instance = layerModel->GetInstanceId(index);
    const auto destination = layerModel->rowCount() - index.row() - 1 + bottomToTopOffset;
    if (instance && destination >= 0 && destination < layerModel->rowCount())
    {
        controller->MoveLayer(instance, static_cast<std::size_t>(destination));
    }
}
void MainWindow::RemoveSelectedLayer()
{
    const auto instance = layerModel->GetInstanceId(layerView->currentIndex());
    if (instance)
    {
        controller->RemoveLayer(instance);
    }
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
    controller->PrepareClose();
    setEnabled(false);
    UpdateMapActions();
    UpdateBrowserSelection();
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
