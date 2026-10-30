#include "MainWindow.h"
#include "ConnectionDialog.h"
#include "MapController.h"
#include "MapLayerModel.h"
#include "MapViewDialog.h"
#include "MapWidget.h"
#include "ProxySettingsDialog.h"
#include "ServiceBrowserModel.h"
#include "WmsLayerDialog.h"
#include "UiIcons.h"
#include <QAction>
#include <QActionGroup>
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
#include <QDockWidget>
#include <QToolButton>
#include <QProgressBar>
#include <QStatusTipEvent>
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
    setWindowIcon(GetUiIcon(UiIcon::Crs));
    setDockNestingEnabled(true);
    setIconSize(QSize(24, 24));
    setToolButtonStyle(Qt::ToolButtonIconOnly);
    browserModel = new ServiceBrowserModel(this);
    browserModel->setObjectName(QStringLiteral("serviceBrowserModel"));
    controller = new MapController(runtime, session, browserModel, this);
    controller->setObjectName(QStringLiteral("mapController"));
    layerModel = new MapLayerModel(controller, this);
    layerModel->setObjectName(QStringLiteral("mapLayerModel"));
    const auto toolbar = addToolBar(QStringLiteral("数据源"));
    toolbar->setObjectName(QStringLiteral("connectionToolbar"));
    toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    const auto create = toolbar->addAction(QStringLiteral("新建连接"));
    const auto edit = toolbar->addAction(QStringLiteral("编辑连接"));
    const auto remove = toolbar->addAction(QStringLiteral("删除连接"));
    const auto save = new QAction(QStringLiteral("保存连接"), this);
    toolbar->addSeparator();
    discoverAction = toolbar->addAction(QStringLiteral("连接 / 刷新"));
    addLayerAction = toolbar->addAction(QStringLiteral("添加所选图层"));
    layerOptionsAction = new QAction(QStringLiteral("选择参数并添加…"), this);
    layerOptionsAction->setObjectName(QStringLiteral("layerOptions"));
    layerOptionsAction->setIcon(GetUiIcon(UiIcon::Options));
    create->setIcon(GetUiIcon(UiIcon::Connection));
    edit->setIcon(GetUiIcon(UiIcon::Edit));
    remove->setIcon(GetUiIcon(UiIcon::Remove));
    save->setIcon(GetUiIcon(UiIcon::Save));
    discoverAction->setIcon(GetUiIcon(UiIcon::Refresh));
    addLayerAction->setIcon(GetUiIcon(UiIcon::AddLayer));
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
    const auto mapMenu = menuBar()->addMenu(QStringLiteral("视图"));
    mapMenu->setObjectName(QStringLiteral("mapMenu"));
    const auto layerMenu = menuBar()->addMenu(QStringLiteral("图层"));
    layerMenu->setObjectName(QStringLiteral("layerMenu"));
    const auto serviceMenu = layerMenu->addMenu(QStringLiteral("数据源"));
    serviceMenu->setObjectName(QStringLiteral("serviceMenu"));
    for (const auto action : {create, edit, remove, discoverAction, addLayerAction})
    {
        serviceMenu->addAction(action);
    }
    layerMenu->addActions({addLayerAction, layerOptionsAction});
    layerMenu->addSeparator();
    const auto settingsMenu = menuBar()->addMenu(QStringLiteral("设置"));
    settingsMenu->setObjectName(QStringLiteral("settingsMenu"));
    proxySettingsAction = settingsMenu->addAction(QStringLiteral("代理设置…"));
    proxySettingsAction->setObjectName(QStringLiteral("proxySettings"));
    connect(proxySettingsAction, &QAction::triggered, this, &MainWindow::EditProxySettings);
    const auto mapToolbar = addToolBar(QStringLiteral("地图导航"));
    mapToolbar->setObjectName(QStringLiteral("navigationToolbar"));
    mapToolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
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
    pan->setIcon(GetUiIcon(UiIcon::Pan));
    zoomInAction->setIcon(GetUiIcon(UiIcon::ZoomIn));
    zoomOutAction->setIcon(GetUiIcon(UiIcon::ZoomOut));
    fullExtentAction->setIcon(GetUiIcon(UiIcon::FullExtent));
    refreshAction->setIcon(GetUiIcon(UiIcon::Refresh));
    cancelAction->setIcon(GetUiIcon(UiIcon::Cancel));
    targetCrs->setIcon(GetUiIcon(UiIcon::Crs));
    const auto navigationTools = new QActionGroup(this);
    navigationTools->setExclusive(true);
    for (const auto action : {pan, zoomInAction, zoomOutAction})
    {
        action->setCheckable(true);
        navigationTools->addAction(action);
    }
    pan->setChecked(true);
    fullExtentAction->setToolTip(QStringLiteral("包含全部已加入图层，包括隐藏项；范围无法可靠解释时明确报告，不跳过该项。"));
    refreshAction->setShortcut(QKeySequence(Qt::Key_F5));
    cancelAction->setShortcut(QKeySequence(Qt::Key_Escape));
    zoomInAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt++")));
    zoomOutAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+-")));
    for (const auto action : {pan, zoomInAction, zoomOutAction, fullExtentAction, refreshAction, cancelAction, targetCrs})
    {
        mapMenu->addAction(action);
    }
    const auto browserDock = new QDockWidget(QStringLiteral("浏览器"), this);
    browserDock->setObjectName(QStringLiteral("browserDock"));
    const auto servicesPanel = new QWidget(browserDock);
    const auto servicesLayout = new QVBoxLayout(servicesPanel);
    servicesLayout->setContentsMargins(0, 0, 0, 0);
    servicesLayout->setSpacing(0);
    const auto browserToolbar = new QToolBar(servicesPanel);
    browserToolbar->setObjectName(QStringLiteral("browserToolbar"));
    browserToolbar->setMovable(false);
    browserToolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    browserToolbar->setIconSize(QSize(18, 18));
    browserToolbar->addActions({create, discoverAction, addLayerAction, layerOptionsAction});
    servicesLayout->addWidget(browserToolbar);
    browser = new QTreeView(servicesPanel);
    browser->setObjectName(QStringLiteral("serviceBrowser"));
    browser->setModel(browserModel);
    browser->setUniformRowHeights(true);
    browser->setHeaderHidden(true);
    browser->setIndentation(18);
    browser->setIconSize(QSize(18, 18));
    browser->setFrameShape(QFrame::NoFrame);
    browser->setExpandsOnDoubleClick(false);
    browser->setDragEnabled(true);
    browser->setDragDropMode(QAbstractItemView::DragOnly);
    browser->setSelectionMode(QAbstractItemView::SingleSelection);
    browser->setContextMenuPolicy(Qt::ActionsContextMenu);
    browser->addActions({create, edit, remove, discoverAction, addLayerAction, layerOptionsAction});
    servicesLayout->addWidget(browser, 1);
    browserDock->setWidget(servicesPanel);
    addDockWidget(Qt::LeftDockWidgetArea, browserDock);
    const auto detailsDock = new QDockWidget(QStringLiteral("信息"), this);
    detailsDock->setObjectName(QStringLiteral("detailsDock"));
    selectionDetails = new QPlainTextEdit(detailsDock);
    selectionDetails->setObjectName(QStringLiteral("selectionDetails"));
    selectionDetails->setReadOnly(true);
    selectionDetails->setPlaceholderText(QStringLiteral("选择图层查看来源信息。"));
    detailsDock->setWidget(selectionDetails);
    addDockWidget(Qt::RightDockWidgetArea, detailsDock);
    detailsDock->hide();
    const auto layersDock = new QDockWidget(QStringLiteral("图层"), this);
    layersDock->setObjectName(QStringLiteral("layersDock"));
    const auto layersPanel = new QWidget(layersDock);
    const auto layersLayout = new QVBoxLayout(layersPanel);
    layersLayout->setContentsMargins(0, 0, 0, 0);
    layersLayout->setSpacing(0);
    const auto layersToolbar = new QToolBar(layersPanel);
    layersToolbar->setObjectName(QStringLiteral("layersToolbar"));
    layersToolbar->setMovable(false);
    layersToolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    layersToolbar->setIconSize(QSize(18, 18));
    layersLayout->addWidget(layersToolbar);
    layerView = new QTreeView(layersPanel);
    layerView->setObjectName(QStringLiteral("mapLayers"));
    layerView->setModel(layerModel);
    layerView->setRootIsDecorated(false);
    layerView->setHeaderHidden(true);
    layerView->setFrameShape(QFrame::NoFrame);
    layerView->setIconSize(QSize(18, 18));
    layerView->setDragDropMode(QAbstractItemView::InternalMove);
    layerView->setDefaultDropAction(Qt::MoveAction);
    layerView->setDropIndicatorShown(true);
    layerView->setUniformRowHeights(true);
    layerView->setSelectionMode(QAbstractItemView::SingleSelection);
    layerView->setContextMenuPolicy(Qt::ActionsContextMenu);
    layerExtentAction = layerMenu->addAction(QStringLiteral("所选图层范围"));
    moveUpAction = layerMenu->addAction(QStringLiteral("上移图层"));
    moveDownAction = layerMenu->addAction(QStringLiteral("下移图层"));
    removeLayerAction = layerMenu->addAction(QStringLiteral("移除图层"));
    layerExtentAction->setObjectName(QStringLiteral("layerExtent"));
    moveUpAction->setObjectName(QStringLiteral("moveLayerUp"));
    moveDownAction->setObjectName(QStringLiteral("moveLayerDown"));
    removeLayerAction->setObjectName(QStringLiteral("removeMapLayer"));
    layerExtentAction->setIcon(GetUiIcon(UiIcon::FullExtent));
    moveUpAction->setIcon(GetUiIcon(UiIcon::Up));
    moveDownAction->setIcon(GetUiIcon(UiIcon::Down));
    removeLayerAction->setIcon(GetUiIcon(UiIcon::Remove));
    removeLayerAction->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(QStringLiteral("Ctrl+D"))});
    removeLayerAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    layerView->addActions({layerExtentAction, moveUpAction, moveDownAction, removeLayerAction});
    layersToolbar->addActions({layerExtentAction, moveUpAction, moveDownAction, removeLayerAction});
    layersLayout->addWidget(layerView);
    layersDock->setWidget(layersPanel);
    addDockWidget(Qt::LeftDockWidgetArea, layersDock);
    splitDockWidget(browserDock, layersDock, Qt::Vertical);
    resizeDocks({browserDock, layersDock}, {470, 250}, Qt::Vertical);
    resizeDocks({browserDock}, {285}, Qt::Horizontal);
    map = new MapWidget(controller, browserModel, this);
    map->SetAddHandler([this](const WmsLayerSelection& selection)
                       {
                           return AddSelection(selection);
                       });
    setCentralWidget(map);
    mapMenu->addSeparator();
    const auto panels = mapMenu->addMenu(QStringLiteral("面板"));
    panels->addActions({browserDock->toggleViewAction(), layersDock->toggleViewAction(), detailsDock->toggleViewAction()});
    const auto toolbars = mapMenu->addMenu(QStringLiteral("工具栏"));
    toolbars->addActions({toolbar->toggleViewAction(), mapToolbar->toggleViewAction()});
    mapStatus = new QLabel(this);
    mapStatus->setObjectName(QStringLiteral("mapStatus"));
    mapStatus->setTextFormat(Qt::PlainText);
    mapStatus->setMinimumWidth(0);
    mapStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    statusBar()->addPermanentWidget(mapStatus, 1);
    mapProgress = new QProgressBar(this);
    mapProgress->setRange(0, 0);
    mapProgress->setMaximumWidth(90);
    mapProgress->setMaximumHeight(14);
    mapProgress->setTextVisible(false);
    statusBar()->addPermanentWidget(mapProgress);
    mapProgress->hide();
    mapCoordinates = new QLabel(QStringLiteral("坐标：—"), this);
    mapCoordinates->setObjectName(QStringLiteral("mapCoordinates"));
    mapCoordinates->setMinimumWidth(175);
    statusBar()->addPermanentWidget(mapCoordinates);
    mapCrs = new QToolButton(this);
    mapCrs->setObjectName(QStringLiteral("currentMapCrs"));
    mapCrs->setIcon(GetUiIcon(UiIcon::Crs));
    mapCrs->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    mapCrs->setAutoRaise(true);
    mapCrs->setToolTip(QStringLiteral("设置地图坐标系与范围"));
    statusBar()->addPermanentWidget(mapCrs);
    connect(mapCrs, &QToolButton::clicked, this, &MainWindow::EditMapView);
    connect(map, &MapWidget::PointerPositionChanged, this, [this](const QPointF& point, const bool valid)
    {
        const auto view = controller->GetTargetView();
        const int places = view && view->crs->GetKind() == CrsKind::Geographic ? 6 : 2;
        mapCoordinates->setText(valid ? QStringLiteral("%1, %2").arg(point.x(), 0, 'f', places).arg(point.y(), 0, 'f', places) : QStringLiteral("坐标：—"));
    });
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
    connect(layerOptionsAction, &QAction::triggered, this, &MainWindow::AddWithOptions);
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
                else if (const auto connection = browserModel->GetConnection(index); connection && connection->protocol == ConnectionProtocol::Wms && !browserModel->GetSource(connection->id))
                {
                    controller->DiscoverConnection(connection->id);
                }
                else if (browserModel->hasChildren(index))
                {
                    browser->setExpanded(index, !browser->isExpanded(index));
                }
            });
    const auto addShortcut = new QShortcut(QKeySequence(Qt::Key_Return), browser);
    addShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(addShortcut, &QShortcut::activated, this, &MainWindow::AddCurrentSelection);
    connect(controller, &MapController::StateChanged, this, [this]
    {
        statusNotice.clear();
        UpdateMapActions();
    });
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
                map->SetNavigationTool(MapNavigationTool::ZoomIn);
            });
    connect(zoomOutAction, &QAction::triggered, this, [this]
            {
                map->SetNavigationTool(MapNavigationTool::ZoomOut);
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
                map->SetNavigationTool(MapNavigationTool::Pan);
                map->setFocus();
            });
    for (const auto& entry : {std::make_pair(QKeySequence(Qt::Key_Plus), 0.5), std::make_pair(QKeySequence(Qt::Key_Equal), 0.5), std::make_pair(QKeySequence(Qt::Key_Minus), 2.0)})
    {
        const auto shortcut = new QShortcut(entry.first, this);
        connect(shortcut, &QShortcut::activated, map, [this, factor = entry.second]
        {
            map->Zoom(factor);
        });
    }
    for (const auto action : findChildren<QAction*>())
    {
        action->setStatusTip(action->text());
    }
    const auto loaded = store.Load(configPath);
    const auto proxyLoaded = proxyStore.Load(configPath);
    RebuildConnections();
    UpdateStoreStatus(loaded);
    if (!proxyLoaded.IsSuccess())
    {
        ShowNotice((loaded.IsSuccess() ? QString() : loaded.diagnostic + QStringLiteral(" · ")) + proxyLoaded.diagnostic);
    }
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
            ShowNotice(QStringLiteral("请先选择一个连接。"));
            return;
        }
        record = *found;
    }
    ConnectionDialog dialog(record, this);
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }
    auto result = create ? store.AddConnection(dialog.GetConnection()) : store.UpdateConnection(dialog.GetConnection());
    if (result.IsSuccess())
    {
        RebuildConnections(dialog.GetConnection().id);
        result = store.Save();
    }
    UpdateStoreStatus(result);
    if (result.IsSuccess() && controller->GetScene() && !controller->GetScene()->layers.empty())
    {
        ShowNotice(QStringLiteral("连接已更新；已加入图层继续使用原来源，重新加入可使用新配置。"));
    }
}
void MainWindow::RemoveConnection()
{
    const auto id = GetSelectedConnectionId();
    if (id.isNull())
    {
        ShowNotice(QStringLiteral("请先选择一个连接。"));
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
        ShowNotice(QStringLiteral("连接已移除；已加入地图的图层保持不变。"));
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
    ShowNotice(!result.IsSuccess() ? result.diagnostic : store.IsDirty() ? QStringLiteral("仅当前会话：连接目录尚未保存。")
                                                                   : result.persisted  ? QStringLiteral("连接目录已保存。")
                                                                                       : QStringLiteral("连接目录尚未创建；明确保存后才会创建。"));
}
void MainWindow::ShowNotice(const QString& message)
{
    statusNotice = message;
    UpdateMapActions();
}
bool MainWindow::event(QEvent* event)
{
    if (event->type() == QEvent::StatusTip)
    {
        statusHint = static_cast<QStatusTipEvent*>(event)->tip().section(QLatin1Char('\n'), 0, 0).left(240);
        if (mapStatus && mapCrs)
        {
            UpdateMapActions();
        }
        return true;
    }
    return QMainWindow::event(event);
}
void MainWindow::UpdateBrowserSelection()
{
    const auto index = browser->currentIndex();
    const auto connection = browserModel->GetConnection(index);
    discoverAction->setEnabled(!closing && connection && connection->protocol == ConnectionProtocol::Wms);
    addLayerAction->setEnabled(!closing && browserModel->GetSelection(index).IsSuccess());
    layerOptionsAction->setEnabled(addLayerAction->isEnabled());
    selectionDetails->setPlainText(browserModel->GetSummary(index));
}
void MainWindow::UpdateMapActions()
{
    const auto scene = controller->GetScene();
    const auto selected = layerModel->GetInstanceId(layerView->currentIndex());
    const bool active = !closing && controller->GetWorkState() != MapWorkState::Closing;
    proxySettingsAction->setEnabled(active);
    const auto view = controller->GetTargetView();
    browserModel->SetPreferredCrs(view ? view->crs : nullptr);
    mapCrs->setText(view ? view->crs->GetDefinition().dialect == CrsDialect::Authority ? QString::fromStdString(view->crs->GetDefinition().text) : QStringLiteral("自定义 CRS") : QStringLiteral("CRS：—"));
    mapProgress->setVisible(active && controller->GetWorkState() == MapWorkState::Loading);
    zoomInAction->setEnabled(active && controller->CanNavigate());
    zoomOutAction->setEnabled(active && controller->CanNavigate());
    refreshAction->setEnabled(active && scene && !controller->GetPhysicalSize().isEmpty());
    cancelAction->setEnabled(active && (controller->GetWorkState() == MapWorkState::Loading || controller->HasPendingNavigation()));
    fullExtentAction->setEnabled(active && scene && !scene->layers.empty());
    layerExtentAction->setEnabled(active && selected);
    removeLayerAction->setEnabled(active && selected);
    moveUpAction->setEnabled(active && selected && layerView->currentIndex().row() > 0);
    moveDownAction->setEnabled(active && selected && layerView->currentIndex().row() + 1 < layerModel->rowCount());
    const auto notice = statusHint.isEmpty() ? statusNotice : statusHint;
    mapStatus->setText(controller->GetStatusText() + (notice.isEmpty() ? QString() : QStringLiteral(" · ") + notice));
    mapStatus->setToolTip(QStringLiteral("<qt>") + mapStatus->text().toHtmlEscaped() + QStringLiteral("</qt>"));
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
void MainWindow::AddWithOptions()
{
    const auto selected = browserModel->GetSelection(browser->currentIndex());
    if (!selected.IsSuccess())
    {
        return;
    }
    WmsLayerDialog dialog(*selected.GetValue(), this);
    if (dialog.exec() == QDialog::Accepted)
    {
        const auto added = AddSelection(dialog.GetSelection());
        if (!added.IsSuccess())
        {
            ShowNotice(QString::fromStdString(added.GetDiagnostic()));
        }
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
void MainWindow::EditProxySettings()
{
    if (closing)
    {
        return;
    }
    ProxySettingsDialog dialog(runtime->GetProxyOptions(), this);
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }
    const auto options = dialog.GetProxyOptions();
    const auto applied = runtime->SetProxyOptions(options);
    if (!applied.IsSuccess())
    {
        ShowNotice(QStringLiteral("代理设置未应用：") + QString::fromStdString(applied.GetDiagnostic()));
        return;
    }
    const auto saved = proxyStore.Save(options);
    ShowNotice(saved.IsSuccess() && saved.persisted ? QStringLiteral("代理设置已应用；普通参数已保存，密码仅当前会话使用。当前地图和在途请求保持不变。") : QStringLiteral("代理设置已应用但未保存；后续新请求使用当前会话设置。") + saved.diagnostic);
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
    ShowNotice(QStringLiteral("正在关闭地图工作并等待后台释放……"));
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
