#pragma once

#include "ConnectionStore.h"
#include "BrowserLayerInput.h"
#include "WorkspaceLayoutStore.h"
#include "BrowserInteraction.h"
#include "ProxySettingsStore.h"
#include <mapweaver/Runtime.h>
#include <QMainWindow>
#include <optional>
#include <vector>

class QCloseEvent;
class QTreeView;
class QPlainTextEdit;
class QLabel;
class QAction;
class QToolButton;
class QProgressBar;
class QLineEdit;

namespace mapweaver
{
namespace app
{
class ConnectionAccessManager;
class ConnectionDialog;
class MapController;
class MapLayerModel;
class IdentifyPanel;
class MapWidget;
class ServiceBrowserModel;
class ServiceBrowserFilterModel;
class CustomCrsLibrary;
/** @brief 正式桌面窗口；拥有核心运行时/会话，事件循环存活到实际异步关闭屏障完成。 */
class MainWindow final : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow(std::shared_ptr<Runtime> runtime, std::shared_ptr<MapSession> session, const QString& configPath, QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void RebuildConnections(const QUuid& preferredConnection = QUuid());
    void EditConnection(const QUuid& connectionId);
    void CreateConnection(std::optional<ConnectionProtocol> fixedProtocol = std::nullopt);
    void RemoveConnection();
    void RemoveConnection(const QUuid& connectionId);
    void ExecuteBrowserCommand(BrowserCommand command, const BrowserItemContext& context);
    void ShowBrowserMenu(const QModelIndex& index, const QPoint& position);
    void ShowLayerMenu(const QModelIndex& index, const QPoint& position);
    void ShowLayerInformation(std::uint64_t instanceId);
    void RefreshLayerInformation(); ///< 按被查看实例更新，实例消失时清理说明，不绑定到其他行。
    void ActivateBrowserItem(const QModelIndex& index);
    QModelIndex BrowserSourceIndex(const QModelIndex& index) const;
    QModelIndex BrowserViewIndex(const QModelIndex& index) const;
    BrowserItemContext BrowserActionContext(const QModelIndex& sourceIndex) const;
    void CaptureBrowserState();
    void RestoreBrowserState();
    void EnsureConnectionDiscovered(const QModelIndex& index);
    bool SaveConnections();
    void UpdateStoreStatus(const StoreResult& result);
    void ShowNotice(const QString& message);
    QUuid GetSelectedConnectionId() const;
    void UpdateBrowserSelection();
    void UpdateMapActions();
    void RestoreLayerSelection();
    void AddCurrentSelection();
    void AddWithOptions();
    Status AddSelection(const BrowserLayerInput& selection, std::optional<std::uint64_t> insertBelow = std::nullopt);
    void EditMapView();
    void EditAdvancedView();
    void EditProxySettings();
    void EditCustomCrs();
    void MoveSelectedLayer(int bottomToTopOffset);
    void RemoveSelectedLayer();
    void KeepFloatingToolsOnScreen();
    void ShowMapReport();
    QString GetMapReport() const;
    void UpdateCrsButtonLabel(); ///< 状态栏只显示能容纳的名称；完整值保留在提示与无障碍名称中。
    std::shared_ptr<Runtime> runtime;
    std::shared_ptr<MapSession> session;
    std::shared_ptr<CloseHandle> closeHandle;
    ConnectionStore store;
    std::unique_ptr<ConnectionAccessManager> accessManager;
    std::vector<ConnectionRecord> pendingCredentialDeletes, unpersistedCredentialFiles;
    bool ActivateDraftAccess(ConnectionDialog& dialog);
    void RetireAccess(const ConnectionRecord& record);
    StoreResult PersistConnections();
    WorkspaceLayoutStore layoutStore;
    QString workspaceConfigPath;
    QByteArray defaultLayout;
    QByteArray initialLayout;
    bool layoutInitialized = false;
    ProxySettingsStore proxyStore;
    std::unique_ptr<CustomCrsLibrary> customLibrary;
    QTreeView* browser = nullptr;
    QTreeView* layerView = nullptr;
    ServiceBrowserModel* browserModel = nullptr;
    ServiceBrowserFilterModel* browserProxy = nullptr;
    QLineEdit* browserFilter = nullptr;
    bool restoringBrowser = false;
    bool browserInitialized = false;
    int browserScroll = 0;
    BrowserItemContext browserSelected;
    std::vector<BrowserItemContext> browserExpanded;
    MapLayerModel* layerModel = nullptr;
    MapController* controller = nullptr;
    MapWidget* map = nullptr;
    IdentifyPanel* identifyPanel = nullptr;
    QWidget* canvasWelcome = nullptr;
    QLabel* emptyLayersHint = nullptr;
    QPlainTextEdit* selectionDetails = nullptr;
    QLabel* mapStatus = nullptr;
    QToolButton* mapRetry = nullptr;
    QToolButton* mapStatusDetails = nullptr;
    QPlainTextEdit* statusReport = nullptr;
    QLabel* connectionStoreStatus = nullptr;
    QString settingsReadDiagnostic; ///< 本次启动未能载入的其他配置；保存连接目录不会修复这些独立文件。
    QLabel* mapCoordinates = nullptr;
    QToolButton* mapCrs = nullptr;
    QString mapCrsDisplayName;
    QProgressBar* mapProgress = nullptr;
    QAction* discoverAction = nullptr;
    QAction* addLayerAction = nullptr;
    QAction* layerOptionsAction = nullptr;
    QAction* refreshAction = nullptr;
    QAction* previousViewAction = nullptr;
    QAction* nextViewAction = nullptr;
    QAction* cancelAction = nullptr;
    QAction* zoomInAction = nullptr;
    QAction* zoomOutAction = nullptr;
    QAction* fullExtentAction = nullptr;
    QAction* layerExtentAction = nullptr;
    QAction* moveUpAction = nullptr;
    QAction* moveDownAction = nullptr;
    QAction* removeLayerAction = nullptr;
    QAction* proxySettingsAction = nullptr;
    QAction* customCrsAction = nullptr;
    QAction* editConnectionAction = nullptr;
    QAction* removeConnectionAction = nullptr;
    bool showingLayerInformation = false;
    std::uint64_t informationLayerId = 0;
    std::uint64_t selectedLayerId = 0;
    bool closing = false;
    bool closeReady = false;
    QString statusNotice;
    QString statusHint;
};
} // namespace app
} // namespace mapweaver
