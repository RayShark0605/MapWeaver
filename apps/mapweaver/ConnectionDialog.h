#pragma once

#include "ConnectionStore.h"
#include <QDialog>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QLabel;
class QDialogButtonBox;

namespace mapweaver
{
namespace app
{
/** @brief 全局创建可选类别；根内创建和编辑保持输入协议，不能由迟到树选择改变。 */
enum class ConnectionDialogMode
{
    GlobalCreate,
    RootCreate,
    Edit
};
/** @brief 编辑一个独立配置值；确认前不修改目录，不读取能力或发送地图请求。 */
class ConnectionDialog final : public QDialog
{
    Q_OBJECT
public:
    explicit ConnectionDialog(const ConnectionRecord& connection, QWidget* parent = nullptr);
    ConnectionDialog(const ConnectionRecord& connection, ConnectionDialogMode mode, QWidget* parent = nullptr);
    const ConnectionRecord& GetConnection() const noexcept;
    /** @brief 借用所属GUI线程的真实目录用于确认时检查名称；目录须存活到对话框关闭。 */
    void SetConnectionStore(const ConnectionStore& store) noexcept;

private:
    void ReadAndAccept();
    StoreResult ReadCandidate(ConnectionRecord& candidate) const;
    void UpdateValidation();
    ConnectionRecord connection;
    const ConnectionStore* store = nullptr;
    QLineEdit* name = nullptr;
    QPlainTextEdit* url = nullptr;
    QComboBox* protocol = nullptr;
    QLabel* explanation = nullptr;
    QLabel* diagnostic = nullptr;
    QDialogButtonBox* buttons = nullptr;
};
} // namespace app
} // namespace mapweaver
