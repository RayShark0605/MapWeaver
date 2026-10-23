#pragma once

#include <mapweaver/MapSession.h>
#include <QDialog>
#include <QPointer>

class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTimer;

namespace mapweaver
{
namespace app
{
class MapController;
/**
 * @brief 显式地图目标/范围输入，CRS由正式核心异步解释，不从四角重投影猜范围。
 * @details 只在GUI线程使用。编辑/解析不提交场景；Accepted后由窗口消费GetView并调用
 * 控制器原子准入。定义变化取消旧解析，不能沿用迟到CRS；范围采用所示显示轴原单位。
 */
class MapViewDialog final : public QDialog
{
    Q_OBJECT
public:
    MapViewDialog(MapController* controller, std::shared_ptr<MapSession> session, std::shared_ptr<const CrsSnapshot> initialCrs, const std::array<double, 4>* initialExtent = nullptr, QWidget* parent = nullptr);
    ~MapViewDialog() override;
    Result<ViewSpec> GetView() const;
    void reject() override;

private:
    void DefinitionChanged();
    void StartResolve();
    void PollResolve();
    void CancelResolve();
    void ShowAxes();
    void UpdateAcceptance();
    void AcceptInput();
    bool ReadExtent(std::array<double, 4>& extent) const;
    QPointer<MapController> controller;
    std::shared_ptr<MapSession> session;
    std::shared_ptr<const CrsSnapshot> crs;
    std::shared_ptr<TaskHandle> resolution;
    QComboBox* dialect = nullptr;
    QPlainTextEdit* definition = nullptr;
    QPushButton* resolve = nullptr;
    QLabel* axes = nullptr;
    QLabel* diagnostic = nullptr;
    QDialogButtonBox* buttons = nullptr;
    QTimer* timer = nullptr;
    std::array<QLineEdit*, 4> extentEditors{};
    Result<ViewSpec> selected = Result<ViewSpec>::Failure(Status::Error(StatusCode::NotReady, OperationStage::Validation, "尚未确认地图目标和范围"));
};
} // namespace app
} // namespace mapweaver
