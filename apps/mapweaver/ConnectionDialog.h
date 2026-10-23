#pragma once

#include "ConnectionStore.h"
#include <QDialog>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QTableWidget;

namespace mapweaver
{
namespace app
{
/** @brief 编辑一个独立配置值；确认前不修改目录，不读取能力或发送地图请求。 */
class ConnectionDialog final : public QDialog
{
    Q_OBJECT
public:
    explicit ConnectionDialog(const ConnectionRecord& connection, QWidget* parent = nullptr);
    const ConnectionRecord& GetConnection() const noexcept;

private:
    void AddAliasRow(const CrsAliasBinding& alias);
    void ReadAndAccept();
    ConnectionRecord connection;
    QLineEdit* name = nullptr;
    QLineEdit* url = nullptr;
    QComboBox* protocol = nullptr;
    QComboBox* version = nullptr;
    QCheckBox* allowHttp = nullptr;
    QTableWidget* aliases = nullptr;
};
} // namespace app
} // namespace mapweaver
