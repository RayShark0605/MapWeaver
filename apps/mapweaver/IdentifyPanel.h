#pragma once
#include <mapweaver/MapSession.h>
#include <QDockWidget>
#include <QPointer>
#include <functional>

class QComboBox;
class QLabel;
class QMenu;
class QPlainTextEdit;
class QTimer;
class QTreeView;
namespace mapweaver
{
namespace app
{
class MapController;
class IdentifyTree;
/** @brief 窗口独立的识别结果区；选择及显示均在 GUI 线程，网络和解释只走公开 SDK。 */
class IdentifyPanel final : public QDockWidget
{
    Q_OBJECT
  public:
    IdentifyPanel(std::shared_ptr<MapSession> session, MapController* controller, std::function<std::uint64_t()> selected, QWidget* parent);
    void Query(int column, int row, bool choose, const QPoint& global);
    void SetMode(IdentifyMode mode);
    void CheckContext();
    void Stop();
  signals:
    void Notice(const QString& message);

  private:
    void Poll();
    void Display(int layerIndex = -1, int recordIndex = -1);
    void Choose();
    void ResetQuery();
    std::shared_ptr<MapSession> session;
    MapController* controller;
    std::function<std::uint64_t()> selected;
    std::shared_ptr<TaskHandle> task;
    std::weak_ptr<const FrameSnapshot> originalFrame;
    std::shared_ptr<const IdentifySnapshot> result;
    IdentifyMode pendingMode = IdentifyMode::CurrentLayer;
    std::uint64_t selectedAtClick = 0;
    bool stale = false;
    QPoint clickPosition;
    QTimer* timer;
    QComboBox* modes;
    QLabel* message;
    QTreeView* tree;
    IdentifyTree* model;
    QPlainTextEdit* detail;
    QPointer<QMenu> choices;
};
}
}
