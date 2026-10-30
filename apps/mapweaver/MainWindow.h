#pragma once

#include "ConnectionStore.h"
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
class MapController;
class MapLayerModel;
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
    Status AddSelection(const WmsLayerSelection& selection);
    void EditMapView();
    void EditAdvancedView();
    void EditProxySettings();
    void EditCustomCrs();
    void MoveSelectedLayer(int bottomToTopOffset);
    void RemoveSelectedLayer();
    std::shared_ptr<Runtime> runtime;
    std::shared_ptr<MapSession> session;
    std::shared_ptr<CloseHandle> closeHandle;
    ConnectionStore store;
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
    std::shared_ptr<const WmsSourceSnapshot> browserSelectedSource;
    std::vector<std::pair<BrowserItemContext, std::shared_ptr<const WmsSourceSnapshot>>> browserExpanded;
    MapLayerModel* layerModel = nullptr;
    MapController* controller = nullptr;
    MapWidget* map = nullptr;
    QPlainTextEdit* selectionDetails = nullptr;
    QLabel* mapStatus = nullptr;
    QLabel* connectionStoreStatus = nullptr;
    QLabel* mapCoordinates = nullptr;
    QToolButton* mapCrs = nullptr;
    QProgressBar* mapProgress = nullptr;
    QAction* discoverAction = nullptr;
    QAction* addLayerAction = nullptr;
    QAction* layerOptionsAction = nullptr;
    QAction* refreshAction = nullptr;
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
