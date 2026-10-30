#include "ConnectionDialog.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace mapweaver
{
namespace app
{
ConnectionDialog::ConnectionDialog(const ConnectionRecord& input, QWidget* parent) : QDialog(parent), connection(input)
{
    setWindowTitle(input.id.isNull() ? QStringLiteral("新建连接") : QStringLiteral("编辑连接"));
    resize(580, 220);
    if (connection.id.isNull())
    {
        connection.id = QUuid::createUuid();
    }
    const auto layout = new QVBoxLayout(this);
    const auto form = new QFormLayout();
    name = new QLineEdit(this);
    name->setMaxLength(64 * 1024);
    name->setText(connection.name);
    name->setObjectName(QStringLiteral("connectionName"));
    url = new QLineEdit(this);
    url->setMaxLength(64 * 1024);
    url->setText(connection.url);
    url->setObjectName(QStringLiteral("connectionUrl"));
    url->setPlaceholderText(QStringLiteral("服务地址或完整的 GetCapabilities 链接"));
    url->setClearButtonEnabled(true);
    protocol = new QComboBox(this);
    protocol->setObjectName(QStringLiteral("connectionProtocol"));
    for (const auto value : {ConnectionProtocol::Wms, ConnectionProtocol::Wmts, ConnectionProtocol::Xyz, ConnectionProtocol::ArcGisRest})
    {
        protocol->addItem(GetConnectionProtocolName(value), static_cast<int>(value));
    }
    protocol->setCurrentIndex(protocol->findData(static_cast<int>(connection.protocol)));
    form->addRow(QStringLiteral("名称"), name);
    form->addRow(QStringLiteral("服务类型"), protocol);
    form->addRow(QStringLiteral("服务地址"), url);
    layout->addLayout(form);
    const auto explanation = new QLabel(QStringLiteral("支持 HTTP 和 HTTPS，WMS 版本自动适配。连接创建后，双击浏览器中的连接即可查看图层。"), this);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    layout->addStretch();
    const auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &ConnectionDialog::ReadAndAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}
void ConnectionDialog::ReadAndAccept()
{
    auto candidate = connection;
    candidate.name = name->text().trimmed();
    candidate.url = url->text().trimmed();
    candidate.protocol = static_cast<ConnectionProtocol>(protocol->currentData().toInt());
    candidate.allowHttp = true;
    ConnectionStore validation;
    const auto result = validation.AddConnection(candidate);
    if (!result.IsSuccess())
    {
        QMessageBox::warning(this, QStringLiteral("连接未接纳"), result.diagnostic);
        return;
    }
    connection = std::move(candidate);
    accept();
}
const ConnectionRecord& ConnectionDialog::GetConnection() const noexcept
{
    return connection;
}
} // namespace app
} // namespace mapweaver
