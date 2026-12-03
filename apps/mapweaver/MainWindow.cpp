#include "MainWindow.h"
#include "ConnectionDialog.h"
#include "ConnectionAccessManager.h"
#include "ContextTreeView.h"
#include "MapController.h"
#include "MapLayerModel.h"
#include "MapViewDialog.h"
#include "CrsSelectionDialog.h"
#include "MapWidget.h"
#include "IdentifyPanel.h"
#include "ProxySettingsDialog.h"
#include "CustomCrsDialog.h"
#include "ServiceBrowserModel.h"
#include "ServiceBrowserFilterModel.h"
#include <QLineEdit>
#include <QScrollBar>
#include "WmsLayerDialog.h"
#include "WmtsLayerDialog.h"
#include "ArcGisLayerDialog.h"
#include "UiIcons.h"
#include "WorkbenchChrome.h"
#include <QHBoxLayout>
#include <QKeyEvent>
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
#include <QDialogButtonBox>
#include <QPushButton>
#include <QToolButton>
#include <QProgressBar>
#include <QStatusTipEvent>
#include <QGuiApplication>
#include <QScreen>
#include <QShowEvent>
#include <algorithm>

namespace mapweaver
{
namespace app
{
MainWindow::MainWindow(std::shared_ptr<Runtime> inputRuntime, std::shared_ptr<MapSession> inputSession, const QString& configPath, QWidget* parent)
    : QMainWindow(parent), runtime(std::move(inputRuntime)), session(std::move(inputSession)), workspaceConfigPath(configPath)
{
    setWindowTitle(QStringLiteral("MapWeaver[*]"));
    resize(1280, 800);
    setWindowIcon(GetUiIcon(UiIcon::Workbench));
    setDockNestingEnabled(true);
    setIconSize(QSize(21, 21));
    setToolButtonStyle(Qt::ToolButtonIconOnly);
    browserModel = new ServiceBrowserModel(this);
    browserModel->setObjectName(QStringLiteral("serviceBrowserModel"));
    controller = new MapController(runtime, session, browserModel, this);
    accessManager = std::make_unique<ConnectionAccessManager>(configPath, runtime, session);
    controller->SetConnectionAccessManager(accessManager.get());
    customLibrary = std::make_unique<CustomCrsLibrary>(session);
    controller->setObjectName(QStringLiteral("mapController"));
    layerModel = new MapLayerModel(controller, this);
    layerModel->setObjectName(QStringLiteral("mapLayerModel"));
    layerModel->SetSourceDropHandler(browserModel, [this](const BrowserLayerInput& selection, const std::optional<std::uint64_t> insertBelow)
    {
        return AddSelection(selection, insertBelow);
    });
    const auto mapToolbar = addToolBar(QStringLiteral("地图工具"));
    mapToolbar->setObjectName(QStringLiteral("navigationToolbar"));
    mapToolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    mapToolbar->setContentsMargins(5, 3, 5, 3);
    const auto create = mapToolbar->addAction(QStringLiteral("新建连接…"));
    const auto edit = new QAction(QStringLiteral("编辑连接…"), this);
    editConnectionAction = edit;
    const auto remove = new QAction(QStringLiteral("删除连接…"), this);
    removeConnectionAction = remove;
    const auto save = new QAction(QStringLiteral("保存连接"), this);
    mapToolbar->addSeparator();
    discoverAction = new QAction(QStringLiteral("读取服务目录"), this);
    addLayerAction = new QAction(QStringLiteral("添加所选图层"), this);
    layerOptionsAction = new QAction(QStringLiteral("选择参数并添加…"), this);
    layerOptionsAction->setObjectName(QStringLiteral("layerOptions"));
    layerOptionsAction->setIcon(GetUiIcon(UiIcon::Options));
    create->setIcon(GetUiIcon(UiIcon::Connection));
    const auto createButton = qobject_cast<QToolButton*>(mapToolbar->widgetForAction(create));
    createButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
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
    customCrsAction = settingsMenu->addAction(QStringLiteral("自定义坐标系…"));
    customCrsAction->setObjectName(QStringLiteral("customCrsSettings"));
    connect(customCrsAction, &QAction::triggered, this, &MainWindow::EditCustomCrs);
    const auto pan = mapToolbar->addAction(QStringLiteral("平移"));
    pan->setObjectName(QStringLiteral("panMap"));
    zoomInAction = mapToolbar->addAction(QStringLiteral("放大"));
    zoomOutAction = mapToolbar->addAction(QStringLiteral("缩小"));
    fullExtentAction = mapToolbar->addAction(QStringLiteral("全图范围"));
    mapToolbar->addSeparator();
    previousViewAction = mapToolbar->addAction(GetUiIcon(UiIcon::PreviousView), QStringLiteral("上一视野"));
    previousViewAction->setObjectName(QStringLiteral("previousView"));
    nextViewAction = mapToolbar->addAction(GetUiIcon(UiIcon::NextView), QStringLiteral("下一视野"));
    nextViewAction->setObjectName(QStringLiteral("nextView"));
    mapToolbar->addSeparator();
    refreshAction = mapToolbar->addAction(QStringLiteral("刷新地图"));
    cancelAction = mapToolbar->addAction(QStringLiteral("取消"));
    const auto targetCrs = new QAction(QStringLiteral("画布坐标系…"), this);
    zoomInAction->setObjectName(QStringLiteral("zoomIn"));
    zoomOutAction->setObjectName(QStringLiteral("zoomOut"));
    fullExtentAction->setObjectName(QStringLiteral("fullExtent"));
    refreshAction->setObjectName(QStringLiteral("refreshMap"));
    cancelAction->setObjectName(QStringLiteral("cancelMap"));
    targetCrs->setObjectName(QStringLiteral("mapCrs"));
    const auto advancedView = settingsMenu->addAction(QStringLiteral("高级显示范围…"));
    advancedView->setObjectName(QStringLiteral("advancedMapView"));
    connect(advancedView, &QAction::triggered, this, &MainWindow::EditAdvancedView);
    pan->setIcon(GetUiIcon(UiIcon::Pan));
    zoomInAction->setIcon(GetUiIcon(UiIcon::ZoomIn));
    zoomOutAction->setIcon(GetUiIcon(UiIcon::ZoomOut));
    fullExtentAction->setIcon(GetUiIcon(UiIcon::FullExtent));
    refreshAction->setIcon(GetUiIcon(UiIcon::Refresh));
    cancelAction->setIcon(GetUiIcon(UiIcon::Cancel));
    targetCrs->setIcon(GetUiIcon(UiIcon::Crs));
    const auto identifyAction = mapToolbar->addAction(GetUiIcon(UiIcon::Information), QStringLiteral("识别要素"));
    identifyAction->setObjectName(QStringLiteral("identifyFeatures"));
    identifyAction->setToolTip(QStringLiteral("识别要素：点击地图查询属性，Shift+点击从命中结果中选择"));
    const auto navigationTools = new QActionGroup(this);
    navigationTools->setExclusive(true);
    for (const auto action : {pan, zoomInAction, zoomOutAction, identifyAction})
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
    for (const auto action : {pan, zoomInAction, zoomOutAction, fullExtentAction, previousViewAction, nextViewAction, refreshAction, cancelAction, identifyAction, targetCrs})
    {
        mapMenu->addAction(action);
    }
    const auto browserDock = new QDockWidget(QStringLiteral("浏览器"), this);
    browserDock->setObjectName(QStringLiteral("browserDock"));
    const auto servicesPanel = new QWidget(browserDock);
    const auto servicesLayout = new QVBoxLayout(servicesPanel);
    servicesLayout->setContentsMargins(0, 0, 0, 0);
    servicesLayout->setSpacing(0);
    const auto browserCommands = new QMenu(browserDock);
    browserCommands->addActions({create, edit, remove, discoverAction});
    browserCommands->addSeparator();
    browserCommands->addActions({addLayerAction, layerOptionsAction});
    const auto collapse = new QAction(GetUiIcon(UiIcon::Collapse), QStringLiteral("折叠所有服务"), browserDock);
    InstallPanelHeader(browserDock, browserCommands, collapse);
    browserFilter = new QLineEdit(servicesPanel);
    browserFilter->setObjectName(QStringLiteral("browserFilter"));
    browserFilter->setPlaceholderText(QStringLiteral("筛选连接或图层"));
    browserFilter->setAccessibleName(QStringLiteral("筛选连接或已读取的图层"));
    browserFilter->addAction(GetUiIcon(UiIcon::Search), QLineEdit::LeadingPosition);
    browserFilter->setClearButtonEnabled(true);
    browserFilter->installEventFilter(this);
    const auto filterRow = new QHBoxLayout;
    filterRow->setContentsMargins(8, 7, 8, 5);
    filterRow->addWidget(browserFilter);
    servicesLayout->addLayout(filterRow);
    const auto browserTree = new ContextTreeView(servicesPanel);
    browser = browserTree;
    browserTree->SetContextMenuHandler([this](const QModelIndex& index, const QPoint& position)
                                       {
                                           ShowBrowserMenu(index, position);
                                       });
    browser->setObjectName(QStringLiteral("serviceBrowser"));
    connect(browserModel, &QAbstractItemModel::modelAboutToBeReset, this, &MainWindow::CaptureBrowserState);
    browserProxy = new ServiceBrowserFilterModel(browserModel, this);
    browser->setModel(browserProxy);
    connect(browserModel, &QAbstractItemModel::modelReset, this, &MainWindow::RestoreBrowserState);
    SetWorkbenchTreeMetrics(browser);
    connect(collapse, &QAction::triggered, browser, &QTreeView::collapseAll);
    browser->setHeaderHidden(true);
    browser->setIndentation(18);
    browser->setFrameShape(QFrame::NoFrame);
    browser->setExpandsOnDoubleClick(false);
    browser->setDragEnabled(true);
    browser->setDragDropMode(QAbstractItemView::DragOnly);
    browser->setSelectionMode(QAbstractItemView::SingleSelection);
    browser->setContextMenuPolicy(Qt::DefaultContextMenu);
    servicesLayout->addWidget(browser, 1);
    const auto searchStatus = new QLabel(servicesPanel);
    searchStatus->setObjectName(QStringLiteral("browserSearchStatus"));
    searchStatus->setWordWrap(true);
    searchStatus->hide();
    servicesLayout->addWidget(searchStatus);
    const auto updateSearchStatus = [this, searchStatus]
    {
        searchStatus->setVisible(!browserFilter->text().isEmpty() && browserProxy->rowCount() == 0);
    };
    connect(browserProxy, &QAbstractItemModel::rowsInserted, this, updateSearchStatus);
    connect(browserProxy, &QAbstractItemModel::rowsRemoved, this, updateSearchStatus);
    connect(browserProxy, &QAbstractItemModel::modelReset, this, updateSearchStatus);
    connect(browserProxy, &QAbstractItemModel::layoutChanged, this, updateSearchStatus);
    connect(browserFilter, &QLineEdit::textChanged, this, [this, searchStatus](const QString& text)
            {
                browserProxy->SetFilterText(text);
                searchStatus->setText(QStringLiteral("没有匹配项；仅搜索已读取的图层。"));
                searchStatus->setVisible(!text.isEmpty() && browserProxy->rowCount() == 0);
                UpdateBrowserSelection();
            });
    connect(browser, &QTreeView::expanded, this, &MainWindow::EnsureConnectionDiscovered);
    browserDock->setWidget(servicesPanel);
    addDockWidget(Qt::LeftDockWidgetArea, browserDock);
    const auto detailsDock = new QDockWidget(QStringLiteral("信息"), this);
    detailsDock->setObjectName(QStringLiteral("detailsDock"));
    InstallPanelHeader(detailsDock, nullptr);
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
    const auto layerCommands = new QMenu(layersDock);
    InstallPanelHeader(layersDock, layerCommands);
    const auto layerTree = new ContextTreeView(layersPanel);
    layerView = layerTree;
    layerTree->SetContextMenuHandler([this](const QModelIndex& index, const QPoint& position)
                                     {
                                         ShowLayerMenu(index, position);
                                     });
    layerView->setObjectName(QStringLiteral("mapLayers"));
    layerView->setModel(layerModel);
    layerView->setRootIsDecorated(false);
    layerView->setHeaderHidden(true);
    layerView->setFrameShape(QFrame::NoFrame);
    SetWorkbenchTreeMetrics(layerView);
    emptyLayersHint = new QLabel(QStringLiteral("尚未加入图层"), layerView->viewport());
    emptyLayersHint->setObjectName(QStringLiteral("emptyLayersHint"));
    emptyLayersHint->setAttribute(Qt::WA_TransparentForMouseEvents);
    const auto emptyLayout = new QVBoxLayout(layerView->viewport());
    emptyLayout->setContentsMargins(11, 9, 7, 2);
    emptyLayout->addWidget(emptyLayersHint, 0, Qt::AlignTop | Qt::AlignLeft);
    emptyLayout->addStretch();
    layerView->setDragDropMode(QAbstractItemView::DragDrop);
    layerView->setDefaultDropAction(Qt::MoveAction);
    layerView->setDropIndicatorShown(true);
    layerView->setUniformRowHeights(true);
    layerView->setSelectionMode(QAbstractItemView::SingleSelection);
    layerView->setContextMenuPolicy(Qt::DefaultContextMenu);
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
    layerCommands->addActions({layerExtentAction, moveUpAction, moveDownAction, removeLayerAction});
    layersLayout->addWidget(layerView);
    layersDock->setWidget(layersPanel);
    addDockWidget(Qt::LeftDockWidgetArea, layersDock);
    splitDockWidget(browserDock, layersDock, Qt::Vertical);
    resizeDocks({browserDock, layersDock}, {365, 298}, Qt::Vertical);
    resizeDocks({browserDock}, {254}, Qt::Horizontal);
    map = new MapWidget(controller, browserModel, this);
    map->SetAddHandler([this](const BrowserLayerInput& selection)
                       {
                           return AddSelection(selection);
                       });
    setCentralWidget(map);
    identifyPanel = new IdentifyPanel(session, controller, [this] { return layerModel->GetInstanceId(layerView->currentIndex()); }, this);
    addDockWidget(Qt::RightDockWidgetArea, identifyPanel);
    identifyPanel->hide();
    connect(identifyAction, &QAction::triggered, this, [this] { map->SetNavigationTool(MapNavigationTool::Identify); });
    connect(map, &MapWidget::IdentifyClicked, identifyPanel, &IdentifyPanel::Query);
    connect(identifyPanel, &IdentifyPanel::Notice, this, &MainWindow::ShowNotice);
    connect(controller, &MapController::StateChanged, identifyPanel, &IdentifyPanel::CheckContext);
    connect(layerView->selectionModel(), &QItemSelectionModel::currentChanged, identifyPanel, &IdentifyPanel::CheckContext);
    const auto identifyModes = mapMenu->addMenu(QStringLiteral("识别模式"));
    const std::array<QString, 4> modeTitles{{QStringLiteral("当前图层"), QStringLiteral("自上而下，首个命中即停"), QStringLiteral("自上而下，全部"), QStringLiteral("从命中结果中选择")}};
    for (std::size_t index = 0; index < modeTitles.size(); index++)
    {
        const auto action = identifyModes->addAction(modeTitles[index]);
        connect(action, &QAction::triggered, this, [this, index, identifyAction]
        {
            identifyPanel->SetMode(static_cast<IdentifyMode>(index));
            identifyAction->trigger();
        });
    }
    zoomInAction->setShortcutContext(Qt::WidgetShortcut);
    zoomOutAction->setShortcutContext(Qt::WidgetShortcut);
    map->addActions({zoomInAction, zoomOutAction});
    canvasWelcome = CreateCanvasWelcome(map, create);
    mapMenu->addSeparator();
    const auto panels = mapMenu->addMenu(QStringLiteral("面板"));
    panels->addActions({browserDock->toggleViewAction(), layersDock->toggleViewAction(), detailsDock->toggleViewAction(), identifyPanel->toggleViewAction()});
    const auto toolbars = mapMenu->addMenu(QStringLiteral("工具栏"));
    toolbars->addAction(mapToolbar->toggleViewAction());
    const auto report = mapMenu->addAction(QStringLiteral("地图状态详情…"));
    connect(report, &QAction::triggered, this, &MainWindow::ShowMapReport);
    const auto restoreLayout = mapMenu->addAction(QStringLiteral("恢复默认布局"));
    restoreLayout->setObjectName(QStringLiteral("restoreWorkspaceLayout"));
    connect(restoreLayout, &QAction::triggered, this, [this]
    {
        if (layoutInitialized && restoreState(defaultLayout, 1))
        {
            KeepFloatingToolsOnScreen();
        }
    });
    mapStatus = new QLabel(this);
    mapStatus->setObjectName(QStringLiteral("mapStatus"));
    mapStatus->setTextFormat(Qt::PlainText);
    mapStatus->setMinimumWidth(0);
    mapStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    statusBar()->addPermanentWidget(mapStatus, 1);
    mapStatusDetails = new QToolButton(this);
    mapStatusDetails->setObjectName(QStringLiteral("mapStatusDetails"));
    mapStatusDetails->setAutoRaise(true);
    mapStatusDetails->setAccessibleName(QStringLiteral("查看地图状态详情"));
    mapStatusDetails->setFocusPolicy(Qt::StrongFocus);
    connect(mapStatusDetails, &QToolButton::clicked, this, &MainWindow::ShowMapReport);
    statusBar()->addPermanentWidget(mapStatusDetails);
    mapRetry = new QToolButton(this);
    mapRetry->setObjectName(QStringLiteral("mapRetry"));
    mapRetry->setText(QStringLiteral("重试地图"));
    mapRetry->setIcon(GetUiIcon(UiIcon::Refresh));
    mapRetry->setIconSize(QSize(15, 15));
    mapRetry->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    mapRetry->setAutoRaise(true);
    mapRetry->setFocusPolicy(Qt::StrongFocus);
    connect(mapRetry, &QToolButton::clicked, refreshAction, &QAction::trigger);
    statusBar()->addPermanentWidget(mapRetry);
    connectionStoreStatus = new QLabel(this);
    connectionStoreStatus->setObjectName(QStringLiteral("connectionStoreStatus"));
    connectionStoreStatus->setTextFormat(Qt::PlainText);
    statusBar()->addPermanentWidget(connectionStoreStatus);
    connectionStoreStatus->hide();
    mapProgress = new QProgressBar(this);
    mapProgress->setRange(0, 0);
    mapProgress->setMaximumWidth(90);
    mapProgress->setMaximumHeight(14);
    mapProgress->setTextVisible(false);
    statusBar()->addPermanentWidget(mapProgress);
    mapProgress->hide();
    mapCoordinates = new QLabel(QStringLiteral("坐标：—"), this);
    mapCoordinates->setObjectName(QStringLiteral("mapCoordinates"));
    mapCoordinates->setMinimumWidth(mapCoordinates->fontMetrics().horizontalAdvance(QStringLiteral("坐标：—")));
    statusBar()->addPermanentWidget(mapCoordinates);
    mapCrs = new QToolButton(this);
    mapCrs->setObjectName(QStringLiteral("currentMapCrs"));
    mapCrs->setIcon(GetUiIcon(UiIcon::Crs));
    mapCrs->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    mapCrs->setAutoRaise(true);
    mapCrs->setToolTip(QStringLiteral("设置画布当前坐标系；保留当前区域，不改变图层服务请求CRS"));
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
                CreateConnection();
            });
    connect(edit, &QAction::triggered, this, [this]
            {
                const auto context = browserModel->DescribeItem(BrowserSourceIndex(browser->currentIndex()));
                ExecuteBrowserCommand(BrowserCommand::EditConnection, context);
            });
    connect(remove, &QAction::triggered, this, [this]
            {
                ExecuteBrowserCommand(BrowserCommand::RemoveConnection, browserModel->DescribeItem(BrowserSourceIndex(browser->currentIndex())));
            });
    connect(save, &QAction::triggered, this, [this]
            {
                SaveConnections();
            });
    connect(exit, &QAction::triggered, this, &QWidget::close);
    connect(discoverAction, &QAction::triggered, this, [this]
            {
                const auto context = BrowserActionContext(BrowserSourceIndex(browser->currentIndex()));
                ExecuteBrowserCommand(context.isLoading ? BrowserCommand::Stop : BrowserCommand::Connect, context);
                UpdateBrowserSelection();
            });
    connect(addLayerAction, &QAction::triggered, this, &MainWindow::AddCurrentSelection);
    connect(layerOptionsAction, &QAction::triggered, this, &MainWindow::AddWithOptions);
    connect(browser->selectionModel(), &QItemSelectionModel::currentChanged, this, [this]
            {
                showingLayerInformation = false;
                UpdateBrowserSelection();
            });
    connect(browserModel, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex& first, const QModelIndex&)
            {
                if (BrowserSourceIndex(browser->currentIndex()) == first)
                {
                    const auto context = browserModel->DescribeItem(first);
                    if ((context.kind == BrowserNodeKind::Connection || context.isArcResource) && (context.hasSource || context.isLoading))
                    {
                        browser->expand(BrowserViewIndex(first));
                    }
                }
                UpdateBrowserSelection();
            });
    connect(browser, &QTreeView::doubleClicked, this, &MainWindow::ActivateBrowserItem);
    const auto addShortcut = new QShortcut(QKeySequence(Qt::Key_Return), browser);
    addShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(addShortcut, &QShortcut::activated, this, [this]
            {
                ActivateBrowserItem(browser->currentIndex());
            });
    connect(layerView, &QTreeView::doubleClicked, this, [this](const QModelIndex& index)
            {
                ShowLayerInformation(layerModel->GetInstanceId(index));
            });
    const auto layerInfoShortcut = new QShortcut(QKeySequence(Qt::Key_Return), layerView);
    layerInfoShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(layerInfoShortcut, &QShortcut::activated, this, [this]
            {
                ShowLayerInformation(layerModel->GetInstanceId(layerView->currentIndex()));
            });
    connect(controller, &MapController::AccessWaitChanged, this, &MainWindow::UpdateBrowserSelection);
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
    connect(layerModel, &QAbstractItemModel::modelReset, this, &MainWindow::RefreshLayerInformation);
    connect(layerModel, &QAbstractItemModel::dataChanged, this, &MainWindow::RefreshLayerInformation);
    connect(refreshAction, &QAction::triggered, this, [this]
            {
                controller->Refresh();
            });
    connect(previousViewAction, &QAction::triggered, this, [this]
    {
        controller->VisitExtent(-1);
    });
    connect(nextViewAction, &QAction::triggered, this, [this]
    {
        controller->VisitExtent(1);
    });
    connect(cancelAction, &QAction::triggered, this, [this]
            {
                if (!map->CancelGesture())
                {
                    controller->Cancel();
                }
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
        const auto shortcut = new QShortcut(entry.first, map);
        shortcut->setContext(Qt::WidgetShortcut);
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
    const auto customLoaded = customLibrary->Load(configPath);
    const auto proxyLoaded = proxyStore.Load(configPath);
    QStringList readErrors;
    if (!customLoaded.IsSuccess()) { readErrors << customLoaded.diagnostic; }
    if (!proxyLoaded.IsSuccess()) { readErrors << proxyLoaded.diagnostic; }
    settingsReadDiagnostic = readErrors.join(QLatin1Char('\n'));
    RebuildConnections();
    UpdateStoreStatus(loaded);
    if (!readErrors.isEmpty())
    {
        // 既在打开窗口时直接说明原因，也用常驻指示保留诊断，供后续地图消息出现后查阅。
        if (!loaded.IsSuccess()) { readErrors.prepend(loaded.diagnostic); }
        ShowNotice(readErrors.join(QStringLiteral(" · ")));
    }
    UpdateMapActions();
}
MainWindow::~MainWindow()
{
    for (const auto& record : unpersistedCredentialFiles)
    {
        accessManager->Forget(record);
    }
    identifyPanel->Stop();
    controller->PrepareClose();
    runtime->Close();
}
void MainWindow::showEvent(QShowEvent* event)
{
    QMainWindow::showEvent(event);
    if (layoutInitialized)
    {
        return;
    }
    layoutInitialized = true;
    defaultLayout = saveState(1);
    const auto loaded = layoutStore.Load(workspaceConfigPath);
    if (!loaded.IsSuccess())
    {
        ShowNotice(loaded.diagnostic);
    }
    else if (!layoutStore.GetLayout().isEmpty() && !restoreState(layoutStore.GetLayout(), 1))
    {
        layoutStore.ProtectInvalidState();
        restoreState(defaultLayout, 1);
        ShowNotice(QStringLiteral("已使用默认工作台布局，原布局文件保持不变"));
    }
    KeepFloatingToolsOnScreen();
    initialLayout = saveState(1);
}
void MainWindow::KeepFloatingToolsOnScreen()
{
    const auto screens = QGuiApplication::screens();
    const auto home = screen();
    if (!home || screens.isEmpty())
    {
        return;
    }
    const auto keepVisible = [&](QWidget* tool)
    {
        const auto frame = tool->frameGeometry();
        const QRect title(frame.x(), frame.y(), frame.width(), std::min(frame.height(), 30));
        for (const auto display : screens)
        {
            const auto visible = display->availableGeometry().intersected(title);
            if (visible.width() >= std::min(40, title.width()) && visible.height() >= std::min(12, title.height()))
            {
                return;
            }
        }
        const auto available = home->availableGeometry();
        tool->resize(tool->size().boundedTo(available.size()));
        tool->move(available.topLeft());
    };
    for (const auto dock : findChildren<QDockWidget*>(QString(), Qt::FindDirectChildrenOnly))
    {
        if (dock->isFloating())
        {
            keepVisible(dock);
        }
    }
    for (const auto toolbar : findChildren<QToolBar*>(QString(), Qt::FindDirectChildrenOnly))
    {
        if (toolbar->isFloating())
        {
            keepVisible(toolbar);
        }
    }
}
QModelIndex MainWindow::BrowserSourceIndex(const QModelIndex& index) const
{
    return index.model() == browserModel ? index : browserProxy->mapToSource(index);
}
QModelIndex MainWindow::BrowserViewIndex(const QModelIndex& index) const
{
    return index.model() == browserProxy ? index : browserProxy->mapFromSource(index);
}
void MainWindow::CaptureBrowserState()
{
    browserExpanded.clear();
    const auto selected = BrowserSourceIndex(browser->currentIndex());
    browserSelected = browserModel->DescribeItem(selected);
    browserScroll = browser->verticalScrollBar()->value();
    const auto capture = [&](const auto& self, const QModelIndex& parent) -> void
    {
        for (int row = 0; row < browserModel->rowCount(parent); row++)
        {
            const auto index = browserModel->index(row, 0, parent);
            if (browser->isExpanded(BrowserViewIndex(index)))
            {
                const auto context = browserModel->DescribeItem(index);
                browserExpanded.push_back(context);
            }
            self(self, index);
        }
    };
    capture(capture, {});
}
BrowserItemContext MainWindow::BrowserActionContext(const QModelIndex& sourceIndex) const
{
    auto context = browserModel->DescribeItem(sourceIndex);
    if (!context.isLoading && (context.kind == BrowserNodeKind::Connection || context.isArcResource || context.kind == BrowserNodeKind::Failure))
    {
        context.isLoading = controller->IsCatalogWaitingForAccess(context.connectionId, context.arcUrl);
    }
    return context;
}
void MainWindow::RestoreBrowserState()
{
    restoringBrowser = true;
    if (!browserInitialized)
    {
        for (int row = 0; row < browserModel->rowCount(); row++)
        {
            browser->expand(BrowserViewIndex(browserModel->index(row, 0)));
        }
        browserInitialized = true;
    }
    for (const auto& entry : browserExpanded)
    {
        const auto source = browserModel->RestorePosition(entry);
        if (source.isValid())
        {
            browser->expand(BrowserViewIndex(source));
        }
    }
    const auto selected = browserModel->RestorePosition(browserSelected);
    browser->setCurrentIndex(BrowserViewIndex(selected));
    browser->verticalScrollBar()->setValue(browserScroll);
    browserExpanded.clear();
    restoringBrowser = false;
    UpdateBrowserSelection();
}
void MainWindow::EnsureConnectionDiscovered(const QModelIndex& index)
{
    if (restoringBrowser || closing)
    {
        return;
    }
    const auto context = BrowserActionContext(BrowserSourceIndex(index));
    if (context.isArcResource && context.backendSupported && !context.hasSource && !context.isLoading && context.status.GetCode() == StatusCode::NotReady)
    {
        controller->DiscoverArcResource(context.connectionId, context.arcUrl);
    }
    else if (context.kind == BrowserNodeKind::Connection && context.backendSupported && !context.hasSource && !context.isLoading && context.status.GetCode() == StatusCode::NotReady)
    {
        controller->DiscoverConnection(context.connectionId);
    }
}
void MainWindow::RebuildConnections(const QUuid& preferredConnection)
{
    controller->UpdateConnections(store.GetConnections());
    if (!preferredConnection.isNull())
    {
        const auto source = browserModel->FindLayerIndex(preferredConnection, 0);
        if (source.isValid() && !browserModel->MatchesFilter(source, browserFilter->text().trimmed()))
        {
            browserFilter->clear();
        }
        const auto index = BrowserViewIndex(source);
        if (index.isValid())
        {
            browser->expand(index.parent());
            browser->setCurrentIndex(index);
            browser->scrollTo(index);
        }
    }
    UpdateBrowserSelection();
}
QUuid MainWindow::GetSelectedConnectionId() const
{
    const auto connection = browserModel->GetConnection(BrowserSourceIndex(browser->currentIndex()));
    return connection ? connection->id : QUuid();
}
void MainWindow::EditConnection(const QUuid& connectionId)
{
    const auto& records = store.GetConnections();
    const auto found = std::find_if(records.begin(), records.end(), [&](const ConnectionRecord& value)
                                    {
                                        return value.id == connectionId;
                                    });
    if (closing || found == records.end())
    {
        ShowNotice(QStringLiteral("连接已失效，请重新选择。"));
        return;
    }
    const auto record = *found;
    ConnectionDialog dialog(record, this);
    dialog.SetIdentityContext(runtime, session);
    dialog.SetConnectionStore(store);
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }
    if (!ActivateDraftAccess(dialog))
    {
        return;
    }
    auto result = store.UpdateConnection(dialog.GetConnection());
    const bool updated = result.IsSuccess();
    if (dialog.HasAuthChange())
    {
        if (updated)
        {
            RetireAccess(record);
        }
        else
        {
            accessManager->Forget(dialog.GetConnection());
        }
    }
    if (result.IsSuccess())
    {
        RebuildConnections(dialog.GetConnection().id);
        result = PersistConnections();
    }
    UpdateStoreStatus(result);
    if (updated && (record.url != dialog.GetConnection().url || dialog.HasAuthChange()) && record.protocol != ConnectionProtocol::Xyz)
    {
        controller->DiscoverConnection(dialog.GetConnection().id);
    }
    if (!dialog.HasAuthChange() && result.IsSuccess() && controller->GetScene() && !controller->GetScene()->layers.empty())
    {
        ShowNotice(QStringLiteral("连接已更新；已加入图层继续使用原来源，重新加入可使用新配置。"));
    }
}
void MainWindow::CreateConnection(const std::optional<ConnectionProtocol> fixedProtocol)
{
    if (closing)
    {
        return;
    }
    ConnectionRecord record;
    if (fixedProtocol)
    {
        record.protocol = *fixedProtocol;
    }
    else
    {
        auto index = BrowserSourceIndex(browser->currentIndex());
        while (index.parent().isValid())
        {
            index = index.parent();
        }
        record.protocol = index.isValid() && index.row() == 1 ? ConnectionProtocol::Xyz : index.isValid() && index.row() == 2 ? ConnectionProtocol::ArcGisRest
                                                                                                                              : ConnectionProtocol::Wms;
    }
    ConnectionDialog dialog(record, fixedProtocol ? ConnectionDialogMode::RootCreate : ConnectionDialogMode::GlobalCreate, this);
    dialog.SetIdentityContext(runtime, session);
    dialog.SetConnectionStore(store);
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }
    if (!ActivateDraftAccess(dialog))
    {
        return;
    }
    auto result = store.AddConnection(dialog.GetConnection());
    if (result.IsSuccess())
    {
        RebuildConnections(dialog.GetConnection().id);
        result = PersistConnections();
    }
    else if (dialog.HasAuthChange())
    {
        accessManager->Forget(dialog.GetConnection());
    }
    UpdateStoreStatus(result);
    if (store.GetConnections().size() && browserModel->FindConnection(dialog.GetConnection().id) && dialog.GetConnection().protocol != ConnectionProtocol::Xyz)
    {
        controller->DiscoverConnection(dialog.GetConnection().id);
    }
}
void MainWindow::RemoveConnection()
{
    const auto context = browserModel->DescribeItem(BrowserSourceIndex(browser->currentIndex()));
    ExecuteBrowserCommand(BrowserCommand::RemoveConnection, context);
}
void MainWindow::RemoveConnection(const QUuid& id)
{
    if (id.isNull())
    {
        ShowNotice(QStringLiteral("请先选择一个连接。"));
        return;
    }
    const auto& records = store.GetConnections();
    const auto found = std::find_if(records.begin(), records.end(), [&](const ConnectionRecord& record)
                                    {
                                        return record.id == id;
                                    });
    if (found == records.end() || closing)
    {
        return;
    }
    const auto removed = *found;
    const auto prompt = removed.authProfile ? QStringLiteral("删除连接“%1”？将撤销它的身份并移除对应的受保护图层。") : QStringLiteral("删除连接“%1”？已加入地图的图层保持不变。");
    if (QMessageBox::question(this, QStringLiteral("删除连接"), prompt.arg(found->name), QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
    {
        return;
    }
    auto result = store.RemoveConnection(id);
    if (result.IsSuccess())
    {
        RetireAccess(removed);
        RebuildConnections();
        result = PersistConnections();
    }
    UpdateStoreStatus(result);
    if (!removed.authProfile && result.IsSuccess() && controller->GetScene() && !controller->GetScene()->layers.empty())
    {
        ShowNotice(QStringLiteral("连接已移除；已加入地图的图层保持不变。"));
    }
}
bool MainWindow::ActivateDraftAccess(ConnectionDialog& dialog)
{
    const auto& record = dialog.GetConnection();
    if (!dialog.HasAuthChange() || !record.authProfile)
    {
        return true;
    }
    const auto status = record.authProfile->spec.method == ResourceAuthMethod::ArcGisToken ? accessManager->ActivateArcGis(record, dialog.TakeArcGisIdentity(), dialog.TakeAuthSecret()) : accessManager->Activate(record, dialog.TakeAuthSecret());
    if (!status.IsSuccess())
    {
        ShowNotice(QString::fromStdString(status.GetDiagnostic()));
        return false;
    }
    if (record.authProfile->remembered)
    {
        unpersistedCredentialFiles.push_back(record);
    }
    return true;
}
void MainWindow::RetireAccess(const ConnectionRecord& record)
{
    if (record.authProfile)
    {
        accessManager->Revoke(record);
        controller->DropRevokedLayers();
        if (record.authProfile->remembered)
        {
            pendingCredentialDeletes.push_back(record);
        }
    }
}
StoreResult MainWindow::PersistConnections()
{
    const auto result = store.Save();
    if (result.IsSuccess() && result.persisted)
    {
        unpersistedCredentialFiles.clear();
        const auto& active = store.GetConnections();
        for (auto entry = pendingCredentialDeletes.begin(); entry != pendingCredentialDeletes.end();)
        {
            const bool referenced = std::any_of(active.begin(), active.end(), [&](const ConnectionRecord& current) { return current.authProfile && current.authProfile->revision == entry->authProfile->revision; });
            if (!referenced && !accessManager->Forget(*entry).IsSuccess())
            {
                return {StoreCode::IoError, QStringLiteral("连接已保存，但未能删除该连接旧的受保护凭据；请重试保存。"), true};
            }
            entry = pendingCredentialDeletes.erase(entry);
        }
    }
    return result;
}
bool MainWindow::SaveConnections()
{
    const auto result = PersistConnections();
    UpdateStoreStatus(result);
    return result.IsSuccess() && result.persisted;
}
void MainWindow::UpdateStoreStatus(const StoreResult& result)
{
    setWindowTitle(QStringLiteral("MapWeaver[*]"));
    setWindowModified(store.IsDirty());
    const bool connectionNeedsAttention = !result.IsSuccess() || store.IsDirty();
    QStringList diagnostics;
    if (connectionNeedsAttention)
    {
        diagnostics << (result.IsSuccess() ? QStringLiteral("连接目录尚未保存。") : result.diagnostic) + QStringLiteral("\n未保存的修改仅在当前会话中有效；可通过“文件 → 保存连接配置”重试。");
    }
    if (!settingsReadDiagnostic.isEmpty()) { diagnostics << settingsReadDiagnostic; }
    connectionStoreStatus->setVisible(!diagnostics.isEmpty());
    connectionStoreStatus->setText(store.IsDirty() ? QStringLiteral("连接配置未保存") : !settingsReadDiagnostic.isEmpty() ? QStringLiteral("配置读取异常") : connectionNeedsAttention ? QStringLiteral("连接配置异常") : QString());
    connectionStoreStatus->setToolTip(diagnostics.join(QLatin1Char('\n')));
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
    const auto handled = QMainWindow::event(event);
    if (mapCrs && (event->type() == QEvent::Resize || event->type() == QEvent::FontChange || event->type() == QEvent::ApplicationFontChange))
    {
        UpdateCrsButtonLabel();
    }
    return handled;
}
bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == browserFilter && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress))
    {
        const auto key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape && key->modifiers() == Qt::NoModifier)
        {
            key->accept();
            if (event->type() == QEvent::KeyPress && !key->isAutoRepeat())
            {
                if (!browserFilter->text().isEmpty())
                {
                    browserFilter->clear();
                }
                else if (map)
                {
                    map->setFocus();
                }
            }
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}
void MainWindow::UpdateBrowserSelection()
{
    const auto index = BrowserSourceIndex(browser->currentIndex());
    const auto context = BrowserActionContext(index);
    const bool connection = !closing && context.kind == BrowserNodeKind::Connection;
    editConnectionAction->setEnabled(connection);
    removeConnectionAction->setEnabled(connection);
    discoverAction->setEnabled(!closing && (connection || context.isArcResource) && context.backendSupported);
    discoverAction->setText(context.isLoading ? QStringLiteral("停止读取连接") : context.hasSource ? QStringLiteral("刷新连接")
                                                                                                   : QStringLiteral("连接 / 重试"));
    addLayerAction->setEnabled(!closing && (context.kind == BrowserNodeKind::Layer || (connection && context.rootProtocol == ConnectionProtocol::Xyz)));
    layerOptionsAction->setEnabled(!closing && context.kind == BrowserNodeKind::Layer);
    if (!showingLayerInformation)
    {
        selectionDetails->setPlainText(QStringLiteral("服务浏览器\n") + browserModel->GetSummary(index));
    }
}
void MainWindow::UpdateMapActions()
{
    const auto scene = controller->GetScene();
    const auto selected = layerModel->GetInstanceId(layerView->currentIndex());
    const bool active = !closing && controller->GetWorkState() != MapWorkState::Closing;
    const auto work = controller->GetWorkState();
    const bool hasLayers = scene && !scene->layers.empty();
    emptyLayersHint->setVisible(!hasLayers);
    canvasWelcome->setVisible(active && !hasLayers && (work == MapWorkState::NoView || work == MapWorkState::Empty || work == MapWorkState::Ready));
    proxySettingsAction->setEnabled(active);
    customCrsAction->setEnabled(active);
    const auto canvas = controller->GetCanvasCrs();
    browserModel->SetPreferredCrs(canvas);
    QString crsName = canvas ? canvas->GetDefinition().dialect == CrsDialect::Authority ? QString::fromStdString(canvas->GetDefinition().text) : QStringLiteral("自定义 CRS") : QStringLiteral("选择画布坐标系…");
    for (const auto& record : customLibrary->GetRecords())
    {
        if (customLibrary->FindResolved(record) == canvas && canvas)
        {
            crsName = record.name;
            break;
        }
    }
    mapCrsDisplayName = crsName;
    UpdateCrsButtonLabel();
    mapCrs->setEnabled(active);
    const bool waitingForAccess = controller->IsMapWaitingForAccess();
    mapProgress->setVisible(active && (work == MapWorkState::Loading || waitingForAccess));
    zoomInAction->setEnabled(active && controller->CanNavigate());
    zoomOutAction->setEnabled(active && controller->CanNavigate());
    refreshAction->setEnabled(active && scene && !controller->GetPhysicalSize().isEmpty());
    const bool canCancel = active && (work == MapWorkState::Loading || controller->HasPendingNavigation() || waitingForAccess);
    cancelAction->setVisible(canCancel);
    cancelAction->setEnabled(canCancel);
    fullExtentAction->setEnabled(active && scene && !scene->layers.empty());
    previousViewAction->setEnabled(active && controller->CanVisitExtent(-1));
    nextViewAction->setEnabled(active && controller->CanVisitExtent(1));
    layerExtentAction->setEnabled(active && selected);
    removeLayerAction->setEnabled(active && selected);
    moveUpAction->setEnabled(active && selected && layerView->currentIndex().row() > 0);
    moveDownAction->setEnabled(active && selected && layerView->currentIndex().row() + 1 < layerModel->rowCount());
    const auto notice = statusHint.isEmpty() ? statusNotice : statusHint;
    const auto details = controller->GetStatusText();
    mapStatus->setText(details + (notice.isEmpty() ? QString() : QStringLiteral(" · ") + notice));
    mapStatus->setToolTip(QStringLiteral("<qt>") + mapStatus->text().toHtmlEscaped() + QStringLiteral("</qt>"));
    const bool failed = work == MapWorkState::Failed || work == MapWorkState::Partial;
    QStringList flags;
    if (failed)
    {
        flags << (work == MapWorkState::Failed ? QStringLiteral("加载失败") : QStringLiteral("部分出图"));
    }
    if (controller->GetFrame() && !controller->IsFrameCurrent())
    {
        flags << QStringLiteral("旧图");
    }
    const auto quality = controller->GetDisplayQuality();
    if (quality != MapDisplayQuality::NoWarning)
    {
        flags << (quality == MapDisplayQuality::Approximate ? QStringLiteral("近似") : QStringLiteral("替代变换"));
    }
    if (flags.isEmpty() && !controller->GetLastStatus().IsSuccess())
    {
        flags << QStringLiteral("操作未接纳");
    }
    mapStatusDetails->setText(flags.join(QStringLiteral(" · ")) + QStringLiteral(" ›"));
    mapStatusDetails->setToolTip(QStringLiteral("<qt>") + details.toHtmlEscaped() + QStringLiteral("</qt>"));
    mapStatusDetails->setVisible(active && !flags.isEmpty());
    mapRetry->setVisible(active && failed && refreshAction->isEnabled());
    if (statusReport && statusReport->isVisible())
    {
        const auto report = GetMapReport();
        if (statusReport->toPlainText() != report)
        {
            statusReport->setPlainText(report);
        }
    }
}
void MainWindow::UpdateCrsButtonLabel()
{
    const int limit = std::clamp(width() / 4, 106, 226);
    mapCrs->setMaximumWidth(limit);
    const auto label = mapCrs->fontMetrics().elidedText(mapCrsDisplayName, Qt::ElideRight, limit - mapCrs->iconSize().width() - 22);
    mapCrs->setText(label);
    mapCrs->setAccessibleName(mapCrsDisplayName);
    mapCrs->setToolTip(QStringLiteral("<qt>") + mapCrsDisplayName.toHtmlEscaped() + QStringLiteral("<br>设置画布坐标系；保留当前区域，不改变图层请求坐标系。</qt>"));
}
QString MainWindow::GetMapReport() const
{
    auto result = controller->GetStatusText();
    const auto frame = controller->GetFrame();
    if (!frame || !controller->IsFrameCurrent())
    {
        return result;
    }
    for (const auto& layer : frame->GetMetadata().layers)
    {
        if (layer.status.IsSuccess() || !layer.source)
        {
            continue;
        }
        result += QStringLiteral("\n\n%1（实例 %2）：%3").arg(QString::fromStdString(layer.source->GetDisplayName())).arg(layer.source->GetInstanceId()).arg(QString::fromStdString(layer.status.GetDiagnostic()));
    }
    return result;
}
void MainWindow::ShowMapReport()
{
    if (statusReport)
    {
        statusReport->setPlainText(GetMapReport());
        const auto dialog = statusReport->window();
        dialog->show();
        dialog->raise();
        dialog->activateWindow();
        return;
    }
    const auto dialog = new QDialog(this);
    dialog->setWindowTitle(QStringLiteral("地图状态详情"));
    dialog->resize(540, 310);
    const auto page = CreateWorkbenchDialogPage(dialog, UiIcon::Information, QStringLiteral("当前地图状态"));
    statusReport = new QPlainTextEdit(dialog);
    statusReport->setObjectName(QStringLiteral("mapReportText"));
    statusReport->setAccessibleName(QStringLiteral("地图状态与原因"));
    statusReport->setReadOnly(true);
    statusReport->setPlainText(GetMapReport());
    page.body->addWidget(statusReport, 1);
    const auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::hide);
    page.footer->addWidget(buttons);
    dialog->show();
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
    const auto selection = browserModel->GetLayerInput(BrowserSourceIndex(browser->currentIndex()));
    if (selection.IsSuccess())
    {
        AddSelection(*selection.GetValue());
    }
    else
    {
        selectionDetails->setPlainText(browserModel->GetSummary(BrowserSourceIndex(browser->currentIndex())));
    }
}
void MainWindow::AddWithOptions()
{
    const auto context = browserModel->DescribeItem(BrowserSourceIndex(browser->currentIndex()));
    if (context.isWmts || context.isArcLayer)
    {
        ExecuteBrowserCommand(BrowserCommand::AddWithOptions, context);
        return;
    }
    const auto selected = browserModel->GetSelection(BrowserSourceIndex(browser->currentIndex()));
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
Status MainWindow::AddSelection(const BrowserLayerInput& input, const std::optional<std::uint64_t> insertBelow)
{
    if (const auto* selection = std::get_if<WmsLayerSelection>(&input); selection && WmsLayerDialog::NeedsDimensionChoice(*selection))
    {
        WmsLayerDialog dialog(*selection, this);
        return dialog.exec() == QDialog::Accepted ? AddSelection(dialog.GetSelection(), insertBelow) : Status::Error(StatusCode::Canceled, OperationStage::Validation, "已取消 WMS 维度选择");
    }
    if (const auto* wmts = std::get_if<WmtsLayerSelection>(&input))
    {
        auto chosen = *wmts;
        return ChooseWmtsLayer(chosen, this, false) ? controller->AddLayer(chosen, insertBelow) : Status::Error(StatusCode::Canceled, OperationStage::Validation, "已取消 WMTS 图层选择");
    }
    bool needsExplicitExtent = false;
    const auto result = controller->AddLayer(input, insertBelow, &needsExplicitExtent);
    const auto* wms = std::get_if<WmsLayerSelection>(&input);
    if (!needsExplicitExtent || controller->GetScene() || controller->GetPhysicalSize().isEmpty() || !wms || !wms->source)
    {
        return result;
    }
    const auto& selection = *wms;
    const auto& candidates = selection.source->GetCrsCandidates();
    const auto found = std::find_if(candidates.begin(), candidates.end(), [&](const WmsCrsCandidate& candidate)
                                    {
                                        return candidate.identifier == selection.crsIdentifier;
                                    });
    if (found == candidates.end() || !found->crs)
    {
        return result;
    }
    MapViewDialog dialog(controller, session, controller->GetCanvasCrs() ? controller->GetCanvasCrs() : found->crs, nullptr, this);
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
    return accepted.IsSuccess() ? controller->AddLayer(selection, insertBelow) : accepted;
}
void MainWindow::EditMapView()
{
    if (!closing)
    {
        CrsSelectionDialog dialog(controller, session, customLibrary.get(), this);
        dialog.exec();
    }
}
void MainWindow::EditAdvancedView()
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
    MapViewDialog dialog(controller, session, current ? current->crs : controller->GetCanvasCrs(), hasExtent ? &extent : nullptr, this);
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
void MainWindow::EditCustomCrs()
{
    if (!closing && customLibrary)
    {
        CustomCrsDialog dialog(customLibrary.get(), this);
        dialog.exec();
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
void MainWindow::ShowBrowserMenu(const QModelIndex& index, const QPoint& position)
{
    if (closing)
    {
        return;
    }
    const auto context = BrowserActionContext(BrowserSourceIndex(index));
    QMenu menu(this);
    for (const auto& action : GetBrowserActions(context))
    {
        const auto command = menu.addAction(action.text);
        connect(command, &QAction::triggered, this, [this, context, value = action.command]
                {
                    ExecuteBrowserCommand(value, context);
                });
    }
    if (!menu.isEmpty())
    {
        menu.exec(position);
    }
}
void MainWindow::ExecuteBrowserCommand(const BrowserCommand command, const BrowserItemContext& target)
{
    const auto index = browserModel->FindIndex(target);
    if (closing || !index.isValid() || !BrowserViewIndex(index).isValid())
    {
        ShowNotice(QStringLiteral("操作对象已改变，请重新选择。"));
        return;
    }
    const auto current = BrowserActionContext(index);
    const auto actions = GetBrowserActions(current);
    if (std::none_of(actions.begin(), actions.end(), [command](const BrowserAction& action)
                     {
                         return action.command == command;
                     }))
    {
        ShowNotice(QStringLiteral("此操作不适用于当前节点或读取状态。"));
        return;
    }
    if (command == BrowserCommand::NewConnection)
    {
        CreateConnection(current.rootProtocol);
    }
    else if (command == BrowserCommand::EditConnection)
    {
        EditConnection(current.connectionId);
    }
    else if (command == BrowserCommand::RemoveConnection)
    {
        RemoveConnection(current.connectionId);
    }
    else if (command == BrowserCommand::Connect || command == BrowserCommand::Stop)
    {
        const auto status = current.isArcResource ? (command == BrowserCommand::Stop ? controller->CancelArcResource(current.connectionId, current.arcUrl) : controller->DiscoverArcResource(current.connectionId, current.arcUrl)) : command == BrowserCommand::Stop ? controller->CancelDiscovery(current.connectionId) : controller->DiscoverConnection(current.connectionId);
        if (!status.IsSuccess())
        {
            ShowNotice(QString::fromStdString(status.GetDiagnostic()));
        }
    }
    else if (command == BrowserCommand::ToggleExpansion)
    {
        browser->setExpanded(BrowserViewIndex(index), !browser->isExpanded(BrowserViewIndex(index)));
    }
    else if (command == BrowserCommand::ShowInfo)
    {
        showingLayerInformation = false;
        selectionDetails->setPlainText(QStringLiteral("服务浏览器\n") + browserModel->GetSummary(index));
        findChild<QDockWidget*>(QStringLiteral("detailsDock"))->show();
    }
    else
    {
        const auto selection = browserModel->GetLayerInput(index);
        if (!selection.IsSuccess())
        {
            ShowNotice(QString::fromStdString(selection.GetStatus().GetDiagnostic()));
            return;
        }
        auto selected = *selection.GetValue();
        if (command == BrowserCommand::AddWithOptions)
        {
            if (auto* arcGis = std::get_if<ArcGisLayerSelection>(&selected))
            {
                if (ChooseArcGisLayer(*arcGis, this))
                {
                    const auto status = controller->AddLayer(selected);
                    if (!status.IsSuccess())
                    {
                        ShowNotice(QString::fromStdString(status.GetDiagnostic()));
                    }
                }
                return;
            }
            if (auto* wmts = std::get_if<WmtsLayerSelection>(&selected))
            {
                if (ChooseWmtsLayer(*wmts, this, true))
                {
                    const auto status = controller->AddLayer(selected);
                    if (!status.IsSuccess())
                    {
                        ShowNotice(QString::fromStdString(status.GetDiagnostic()));
                    }
                }
                return;
            }
            const auto* wms = std::get_if<WmsLayerSelection>(&selected);
            if (!wms)
            {
                return;
            }
            WmsLayerDialog dialog(*wms, this);
            if (dialog.exec() != QDialog::Accepted)
            {
                return;
            }
            selected = dialog.GetSelection();
        }
        const auto status = AddSelection(selected);
        if (!status.IsSuccess())
        {
            ShowNotice(QString::fromStdString(status.GetDiagnostic()));
        }
    }
    UpdateBrowserSelection();
}
void MainWindow::ActivateBrowserItem(const QModelIndex& index)
{
    const auto context = BrowserActionContext(BrowserSourceIndex(index));
    if (context.kind == BrowserNodeKind::Layer || (context.kind == BrowserNodeKind::Connection && context.rootProtocol == ConnectionProtocol::Xyz))
    {
        ExecuteBrowserCommand(BrowserCommand::AddLayer, context);
    }
    else if ((context.kind == BrowserNodeKind::Connection || context.isArcResource) && context.backendSupported && !context.hasSource && !context.isLoading)
    {
        ExecuteBrowserCommand(BrowserCommand::Connect, context);
    }
    else if (context.hasChildren)
    {
        ExecuteBrowserCommand(BrowserCommand::ToggleExpansion, context);
    }
}
void MainWindow::ShowLayerInformation(const std::uint64_t instanceId)
{
    for (int row = 0; row < layerModel->rowCount(); row++)
    {
        const auto index = layerModel->index(row, 0);
        if (layerModel->GetInstanceId(index) == instanceId)
        {
            showingLayerInformation = true;
            informationLayerId = instanceId;
            RefreshLayerInformation();
            findChild<QDockWidget*>(QStringLiteral("detailsDock"))->show();
            return;
        }
    }
}
void MainWindow::RefreshLayerInformation()
{
    if (!showingLayerInformation || !informationLayerId)
    {
        return;
    }
    QString text = QStringLiteral("地图图层实例 #%1 已移除。").arg(informationLayerId);
    for (int row = 0; row < layerModel->rowCount(); row++)
    {
        const auto index = layerModel->index(row, 0);
        if (layerModel->GetInstanceId(index) == informationLayerId)
        {
            text = QStringLiteral("地图图层实例 #%1\n").arg(informationLayerId) + layerModel->data(index, Qt::UserRole).toString();
            break;
        }
    }
    if (selectionDetails->toPlainText() != text)
    {
        const int scroll = selectionDetails->verticalScrollBar()->value();
        selectionDetails->setPlainText(text);
        selectionDetails->verticalScrollBar()->setValue(scroll);
    }
}
void MainWindow::ShowLayerMenu(const QModelIndex& index, const QPoint& position)
{
    const auto instanceId = layerModel->GetInstanceId(index);
    if (closing || !instanceId)
    {
        return;
    }
    const auto findRow = [this, instanceId]() -> int
    {
        for (int row = 0; row < layerModel->rowCount(); row++)
        {
            if (layerModel->GetInstanceId(layerModel->index(row, 0)) == instanceId)
            {
                return row;
            }
        }
        return -1;
    };
    QMenu menu(this);
    const auto addCommand = [this, &menu, instanceId, findRow](const QString& label, const std::function<void(int)>& operation) -> QAction*
    {
        const auto action = menu.addAction(label);
        connect(action, &QAction::triggered, this, [this, instanceId, findRow, operation]
                {
                    const int row = findRow();
                    if (!closing && row >= 0)
                    {
                        operation(row);
                    }
                    else
                    {
                        ShowNotice(QStringLiteral("地图图层实例 #%1 已失效，请重新选择。").arg(instanceId));
                    }
                });
        return action;
    };
    addCommand(QStringLiteral("缩放到图层"), [this, instanceId](int)
               {
                   controller->FitLayer(instanceId);
               });
    addCommand(QStringLiteral("以图层CRS设置画布"), [this, instanceId](int)
               {
                   const auto scene = controller->GetScene();
                   if (!scene)
                   {
                       return;
                   }
                   for (const auto& layer : scene->layers)
                   {
                       if (layer.source->GetInstanceId() == instanceId)
                       {
                           const auto requested = controller->RequestCanvasCrs(layer.source->GetCrs());
                           if (!requested.IsSuccess())
                           {
                               ShowNotice(QString::fromStdString(requested.GetStatus().GetDiagnostic()));
                           }
                           break;
                       }
                   }
               });
    const bool visible = layerModel->data(index, Qt::CheckStateRole).toInt() == Qt::Checked;
    addCommand(visible ? QStringLiteral("隐藏图层") : QStringLiteral("显示图层"), [this, instanceId, visible](int)
               {
                   controller->SetLayerVisible(instanceId, !visible);
               });
    for (const int offset : {1, -1})
    {
        const auto action = addCommand(offset == 1 ? QStringLiteral("上移图层") : QStringLiteral("下移图层"), [this, instanceId, offset](const int row)
                                       {
                                           const int destination = layerModel->rowCount() - row - 1 + offset;
                                           if (destination >= 0 && destination < layerModel->rowCount())
                                           {
                                               controller->MoveLayer(instanceId, static_cast<std::size_t>(destination));
                                           }
                                       });
        action->setEnabled(offset == 1 ? index.row() > 0 : index.row() + 1 < layerModel->rowCount());
    }
    addCommand(QStringLiteral("图层信息"), [this, instanceId](int)
               {
                   ShowLayerInformation(instanceId);
               });
    menu.addSeparator();
    addCommand(QStringLiteral("移除图层"), [this, instanceId](int)
               {
                   controller->RemoveLayer(instanceId);
               });
    menu.exec(position);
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
    identifyPanel->Stop();
    controller->PrepareClose();
    setEnabled(false);
    UpdateMapActions();
    UpdateBrowserSelection();
    QString closingNotice = QStringLiteral("正在关闭地图工作并等待后台释放……");
    if (layoutInitialized)
    {
        const auto current = saveState(1);
        if (current != initialLayout)
        {
            const auto saved = layoutStore.Save(current);
            if (!saved.IsSuccess())
            {
                closingNotice = QStringLiteral("工作台布局未保存：") + saved.diagnostic;
            }
        }
    }
    ShowNotice(closingNotice);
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
