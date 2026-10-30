#pragma once
#include "CustomCrsLibrary.h"
#include <QDialog>
class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QListWidget;
class QLabel;
class QTimer;
namespace mapweaver
{
namespace app
{
/**
 * @brief 命名自定义CRS的草稿编辑器，仅在GUI线程使用，library借用到窗口销毁。
 * @details 校验调用正式InspectCrs；保存条目/确认删除独立落盘。关闭只丢弃尚未保存
 * 草稿，不撤销已明确保存的库；条目切换/新增临时保留各条目草稿，不自动保存。
 * 不修改画布或来源。迟到校验不能保存或替换新草稿。
 */
class CustomCrsDialog final : public QDialog
{
    Q_OBJECT
  public:
    explicit CustomCrsDialog(CustomCrsLibrary* library, QWidget* parent = nullptr);
    ~CustomCrsDialog() override;
    void reject() override;

  private:
    void RefreshList(const QUuid& selected = {});
    void SetDraft(CustomCrsRecord record);
    void CacheCurrentDraft();
    void NewDraft();
    void DefinitionChanged();
    void UpdateSave();
    void ValidateDraft();
    void PollValidation();
    void CancelValidation();
    void SaveDraft();
    void DeleteEntry();
    CrsDefinition ReadDefinition() const;
    CustomCrsLibrary* library = nullptr;
    CustomCrsRecord draft;
    struct PendingDraft
    {
        CustomCrsRecord original;
        CustomCrsRecord edited;
        std::shared_ptr<const CrsSnapshot> resolved;
        QString diagnostic;
    };
    QVector<PendingDraft> pendingDrafts; ///< 仅管理器拥有期的未落盘编辑，不进入配置或活动画布。
    std::shared_ptr<const CrsSnapshot> resolved;
    std::shared_ptr<TaskHandle> task;
    QListWidget* list = nullptr;
    QLineEdit* name = nullptr;
    QComboBox* dialect = nullptr;
    QPlainTextEdit* definition = nullptr;
    QPushButton* save = nullptr;
    QLabel* status = nullptr;
    QTimer* timer = nullptr;
};
}
}
