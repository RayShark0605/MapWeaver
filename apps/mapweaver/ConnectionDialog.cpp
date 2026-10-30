#include "ConnectionDialog.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextOption>
#include <QVBoxLayout>

namespace mapweaver
{
namespace app
{
namespace
{
QString GroupName(const ConnectionProtocol protocol)
{
    return GetConnectionRoot(protocol) == 0 ? QStringLiteral("WMS/WMTS") : GetConnectionProtocolName(protocol);
}
}
ConnectionDialog::ConnectionDialog(const ConnectionRecord& input, QWidget* parent)
    : ConnectionDialog(input, input.id.isNull() ? ConnectionDialogMode::GlobalCreate : ConnectionDialogMode::Edit, parent)
{
}
ConnectionDialog::ConnectionDialog(const ConnectionRecord& input, const ConnectionDialogMode mode, QWidget* parent)
    : QDialog(parent), connection(input)
{
    setWindowTitle(mode == ConnectionDialogMode::Edit ? QStringLiteral("编辑连接") : QStringLiteral("新建连接"));
    resize(650, 330);
    if (connection.id.isNull())
    {
        connection.id = QUuid::createUuid();
    }
    const auto layout = new QVBoxLayout(this);
    const auto form = new QFormLayout();
    name = new QLineEdit(connection.name, this);
    name->setMaxLength(65536);
    name->setObjectName(QStringLiteral("connectionName"));
    url = new QPlainTextEdit(this);
    url->setObjectName(QStringLiteral("connectionUrl"));
    url->setPlainText(connection.url);
    url->setPlaceholderText(QStringLiteral("输入一个完整的服务地址；长链接会自动折行显示"));
    url->setTabChangesFocus(true);
    url->setWordWrapMode(QTextOption::WrapAnywhere);
    url->setMinimumHeight(100);
    url->setMaximumHeight(180);
    form->addRow(QStringLiteral("名称"), name);
    if (mode == ConnectionDialogMode::GlobalCreate)
    {
        protocol = new QComboBox(this);
        protocol->setObjectName(QStringLiteral("connectionProtocol"));
        for (const auto value : {ConnectionProtocol::Wms, ConnectionProtocol::Xyz, ConnectionProtocol::ArcGisRest})
        {
            protocol->addItem(GroupName(value), static_cast<int>(value));
        }
        const auto selected = connection.protocol == ConnectionProtocol::Wmts ? ConnectionProtocol::Wms : connection.protocol;
        protocol->setCurrentIndex(protocol->findData(static_cast<int>(selected)));
        form->addRow(QStringLiteral("服务类型"), protocol);
        connect(protocol, &QComboBox::currentIndexChanged, this, &ConnectionDialog::UpdateValidation);
    }
    else
    {
        const auto type = new QLabel(GroupName(connection.protocol), this);
        type->setObjectName(QStringLiteral("connectionProtocol"));
        type->setTextFormat(Qt::PlainText);
        type->setTextInteractionFlags(Qt::TextSelectableByMouse);
        form->addRow(QStringLiteral("服务类型"), type);
    }
    form->addRow(QStringLiteral("服务地址"), url);
    layout->addLayout(form);
    explanation = new QLabel(this);
    explanation->setTextFormat(Qt::PlainText);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    diagnostic = new QLabel(this);
    diagnostic->setObjectName(QStringLiteral("connectionValidationStatus"));
    diagnostic->setTextFormat(Qt::PlainText);
    diagnostic->setWordWrap(true);
    layout->addWidget(diagnostic);
    layout->addStretch();
    buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    layout->addWidget(buttons);
    connect(name, &QLineEdit::textChanged, this, &ConnectionDialog::UpdateValidation);
    connect(url, &QPlainTextEdit::textChanged, this, &ConnectionDialog::UpdateValidation);
    connect(buttons, &QDialogButtonBox::accepted, this, &ConnectionDialog::ReadAndAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UpdateValidation();
    name->setFocus();
}
StoreResult ConnectionDialog::ReadCandidate(ConnectionRecord& candidate) const
{
    candidate = connection;
    candidate.name = name->text().trimmed();
    candidate.url = url->toPlainText().trimmed();
    if (protocol)
    {
        candidate.protocol = static_cast<ConnectionProtocol>(protocol->currentData().toInt());
    }
    candidate.allowHttp = true;
    if (candidate.url.contains(QLatin1Char('\n')) || candidate.url.contains(QLatin1Char('\r')) || candidate.url.contains(QChar(0x2028)) || candidate.url.contains(QChar(0x2029)))
    {
        return {StoreCode::InvalidInput, QStringLiteral("请只输入一个完整服务地址，不要插入换行；长链接会自动折行显示。"), false};
    }
    ConnectionStore validation;
    return validation.AddConnection(candidate);
}
void ConnectionDialog::UpdateValidation()
{
    if (!buttons)
    {
        return;
    }
    ConnectionRecord candidate;
    const auto result = ReadCandidate(candidate);
    diagnostic->setText(result.IsSuccess() ? QString() : result.diagnostic);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(result.IsSuccess());
    explanation->setText(candidate.protocol == ConnectionProtocol::Wms ? QStringLiteral("支持HTTP和HTTPS，WMS版本自动适配；可输入服务入口或完整GetCapabilities链接。") : candidate.protocol == ConnectionProtocol::Xyz ? QStringLiteral("支持保存包含{z}/{x}/{y}的XYZ模板；当前版本尚未实现XYZ地图加载。")
                                                                                                                                                                     : candidate.protocol == ConnectionProtocol::Wmts  ? QStringLiteral("保留此WMTS连接配置；当前版本尚未实现WMTS地图加载。")
                                                                                                                                                                                                                       : QStringLiteral("支持保存ArcGIS REST服务入口；当前版本尚未实现该类型的地图加载。"));
}
void ConnectionDialog::ReadAndAccept()
{
    ConnectionRecord candidate;
    const auto result = ReadCandidate(candidate);
    if (!result.IsSuccess())
    {
        diagnostic->setText(result.diagnostic);
        (candidate.name.isEmpty() ? static_cast<QWidget*>(name) : static_cast<QWidget*>(url))->setFocus();
        return;
    }
    if (store)
    {
        const auto nameValidation = store->ValidateConnectionName(candidate);
        if (!nameValidation.IsSuccess())
        {
            QMessageBox::warning(this, QStringLiteral("连接名称重复"), nameValidation.diagnostic);
            name->setFocus();
            name->selectAll();
            return;
        }
    }
    connection = std::move(candidate);
    accept();
}
void ConnectionDialog::SetConnectionStore(const ConnectionStore& connectionStore) noexcept
{
    store = &connectionStore;
}
const ConnectionRecord& ConnectionDialog::GetConnection() const noexcept
{
    return connection;
}
}
}
