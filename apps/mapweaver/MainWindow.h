#pragma once

#include "ConnectionStore.h"
#include <mapweaver/Runtime.h>
#include <QMainWindow>

class QCloseEvent;
class QTreeView;
class QPlainTextEdit;
class QLabel;
class QAction;

namespace mapweaver
{
namespace app
{
class MapController;
class MapLayerModel;
class MapWidget;
class ServiceBrowserModel;
/** @brief 正式桌面窗口；拥有核心运行时/会话，事件循环存活到实际异步关闭屏障完成。 */
class MainWindow final : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow(std::shared_ptr<Runtime> runtime, std::shared_ptr<MapSession> session, const QString& configPath, QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void RebuildConnections(const QUuid& preferredConnection = QUuid());
    void EditConnection(bool create);
    void RemoveConnection();
    bool SaveConnections();
    void UpdateStoreStatus(const StoreResult& result);
    QUuid GetSelectedConnectionId() const;
    void UpdateBrowserSelection();
    void UpdateMapActions();
    void RestoreLayerSelection();
    void AddCurrentSelection();
    Status AddSelection(const WmsLayerSelection& selection);
    void EditMapView();
    void MoveSelectedLayer(int bottomToTopOffset);
    void RemoveSelectedLayer();
    std::shared_ptr<Runtime> runtime;
    std::shared_ptr<MapSession> session;
    std::shared_ptr<CloseHandle> closeHandle;
    ConnectionStore store;
    QTreeView* browser = nullptr;
    QTreeView* layerView = nullptr;
    ServiceBrowserModel* browserModel = nullptr;
    MapLayerModel* layerModel = nullptr;
    MapController* controller = nullptr;
    MapWidget* map = nullptr;
    QPlainTextEdit* selectionDetails = nullptr;
    QLabel* mapStatus = nullptr;
    QAction* discoverAction = nullptr;
    QAction* addLayerAction = nullptr;
    QAction* refreshAction = nullptr;
    QAction* cancelAction = nullptr;
    QAction* zoomInAction = nullptr;
    QAction* zoomOutAction = nullptr;
    QAction* fullExtentAction = nullptr;
    QAction* layerExtentAction = nullptr;
    QAction* moveUpAction = nullptr;
    QAction* moveDownAction = nullptr;
    QAction* removeLayerAction = nullptr;
    std::uint64_t selectedLayerId = 0;
    bool closing = false;
    bool closeReady = false;
};
} // namespace app
} // namespace mapweaver
