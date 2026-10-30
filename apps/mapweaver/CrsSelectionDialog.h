#pragma once
#include "CrsCatalogModel.h"
#include <QDialog>
#include <QPointer>
class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QTableView;
class QLabel;
class QCheckBox;
class QDialogButtonBox;
class QTimer;
namespace mapweaver
{
namespace app
{
class MapController;
class CrsAreaPreview;
/**
 * @brief 正式画布CRS目录选择器；所属GUI线程使用，不改服务来源请求。
 * @details library借用到窗口销毁，controller由QPointer守护。查询和预选不提交地图；
 * 应用/确定等待真实范围转换和场景准入完成。取消只撤未完成的请求，不撤已应用状态
 * 或自定义管理器中明确保存的条目。快速选择/关闭撤去旧详情资格，不使用迟到结果。
 */
class CrsSelectionDialog final : public QDialog
{
    Q_OBJECT
  public:
    CrsSelectionDialog(MapController* controller, std::shared_ptr<MapSession> session, CustomCrsLibrary* library, QWidget* parent = nullptr);
    ~CrsSelectionDialog() override;
    void reject() override;

  private:
    void Poll();
    void RebuildRows();
    void UpdateFilters();
    void SelectRow(int row);
    void SelectCurrent();
    void SelectionChanged();
    void ApplySelection(bool closeAfterSuccess);
    void UpdateButtons();
    void UpdateCurrentLabel();
    void SetStatusText(const QString& text);
    void CancelDetails();
    void CancelApply();
    QPointer<MapController> controller;
    std::shared_ptr<MapSession> session;
    CustomCrsLibrary* library = nullptr;
    std::shared_ptr<const CrsCatalogSnapshot> catalog;
    std::shared_ptr<TaskHandle> catalogTask;
    std::shared_ptr<TaskHandle> detailsTask;
    std::optional<CrsChoice> selected;
    std::shared_ptr<const CrsSnapshot> selectedCrs;
    std::uint64_t pendingApply = 0;
    bool closeAfterApply = false;
    bool rebuildingRows = false; ///< 内部模型重建不是用户改选，不撤销详情或应用资格。
    CrsCatalogModel* model = nullptr;
    CrsCatalogFilterModel* proxy = nullptr;
    QTableView* table = nullptr;
    QLineEdit* search = nullptr;
    QComboBox* authority = nullptr;
    QComboBox* type = nullptr;
    QComboBox* layerShortcut = nullptr;
    QCheckBox* deprecated = nullptr;
    QLabel* details = nullptr;
    QPlainTextEdit* wkt = nullptr;
    CrsAreaPreview* preview = nullptr;
    QPlainTextEdit* areaDescription = nullptr;
    QLabel* status = nullptr;
    QLabel* currentLabel = nullptr;
    QDialogButtonBox* buttons = nullptr;
    QTimer* timer = nullptr;
    QVector<std::shared_ptr<const CrsSnapshot>> layerCrs;
};
}
}
