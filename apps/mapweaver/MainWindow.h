#pragma once

#include "ConnectionStore.h"
#include <mapweaver/Runtime.h>
#include <QMainWindow>

class QCloseEvent;
class QTreeWidget;
class QTreeWidgetItem;

namespace mapweaver
{
namespace app
{
/** @brief 正式桌面窗口；拥有核心运行时/会话，事件循环存活到实际异步关闭屏障完成。 */
class MainWindow final : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow(std::shared_ptr<Runtime> runtime, std::shared_ptr<MapSession> session, const QString& configPath, QWidget* parent = nullptr);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void RebuildConnections();
    void EditConnection(bool create);
    void RemoveConnection();
    bool SaveConnections();
    void UpdateStoreStatus(const StoreResult& result);
    QUuid GetSelectedConnectionId() const;
    std::shared_ptr<Runtime> runtime;
    std::shared_ptr<MapSession> session;
    std::shared_ptr<CloseHandle> closeHandle;
    ConnectionStore store;
    QTreeWidget* browser = nullptr;
    bool closing = false;
    bool closeReady = false;
};
} // namespace app
} // namespace mapweaver
