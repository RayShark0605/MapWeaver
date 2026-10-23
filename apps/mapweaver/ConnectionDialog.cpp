#include "ConnectionDialog.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace mapweaver
{
namespace app
{
ConnectionDialog::ConnectionDialog(const ConnectionRecord& input, QWidget* parent) : QDialog(parent), connection(input)
{
    setWindowTitle(input.id.isNull() ? QStringLiteral("新建连接") : QStringLiteral("编辑连接"));
    resize(720, 540);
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
    protocol = new QComboBox(this);
    protocol->setObjectName(QStringLiteral("connectionProtocol"));
    for (const auto value : {ConnectionProtocol::Wms, ConnectionProtocol::Wmts, ConnectionProtocol::Xyz, ConnectionProtocol::ArcGisRest})
    {
        protocol->addItem(GetConnectionProtocolName(value), static_cast<int>(value));
    }
    protocol->setCurrentIndex(protocol->findData(static_cast<int>(connection.protocol)));
    version = new QComboBox(this);
    version->addItem(QStringLiteral("WMS 1.3.0"), static_cast<int>(WmsVersion::V130));
    version->addItem(QStringLiteral("WMS 1.1.1"), static_cast<int>(WmsVersion::V111));
    version->setCurrentIndex(version->findData(static_cast<int>(connection.preferredVersion)));
    allowHttp = new QCheckBox(QStringLiteral("允许直接输入HTTP入口"), this);
    allowHttp->setChecked(connection.allowHttp);
    form->addRow(QStringLiteral("名称"), name);
    form->addRow(QStringLiteral("协议"), protocol);
    form->addRow(QStringLiteral("服务地址"), url);
    form->addRow(QStringLiteral("首选版本"), version);
    form->addRow(QString(), allowHttp);
    layout->addLayout(form);
    const auto explanation = new QLabel(QStringLiteral("配置只保存匿名连接，不保存能力或图像。WMS以外后端将在后续接入；HTTP选项仅控制初始入口。"), this);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    layout->addWidget(new QLabel(QStringLiteral("可选：明确解释服务的自定义CRS标识（不改写请求标识）"), this));
    aliases = new QTableWidget(0, 3, this);
    aliases->setObjectName(QStringLiteral("connectionAliases"));
    aliases->setHorizontalHeaderLabels({QStringLiteral("服务CRS标识"), QStringLiteral("定义方言"), QStringLiteral("完整定义")});
    aliases->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    aliases->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (const auto& alias : connection.crsAliases)
    {
        AddAliasRow(alias);
    }
    layout->addWidget(aliases, 1);
    const auto aliasButtons = new QHBoxLayout();
    const auto addAlias = new QPushButton(QStringLiteral("添加映射"), this);
    const auto removeAlias = new QPushButton(QStringLiteral("移除映射"), this);
    aliasButtons->addWidget(addAlias);
    aliasButtons->addWidget(removeAlias);
    aliasButtons->addStretch();
    layout->addLayout(aliasButtons);
    const auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);
    connect(addAlias, &QPushButton::clicked, this, [this]
    {
        AddAliasRow(CrsAliasBinding());
    });
    connect(removeAlias, &QPushButton::clicked, this, [this]
    {
        if (aliases->currentRow() >= 0)
        {
            aliases->removeRow(aliases->currentRow());
        }
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &ConnectionDialog::ReadAndAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(protocol, &QComboBox::currentIndexChanged, this, [this]
    {
        version->setEnabled(protocol->currentData().toInt() == static_cast<int>(ConnectionProtocol::Wms));
    });
    version->setEnabled(connection.protocol == ConnectionProtocol::Wms);
}
void ConnectionDialog::AddAliasRow(const CrsAliasBinding& alias)
{
    const auto row = aliases->rowCount();
    aliases->insertRow(row);
    const auto identifier = new QLineEdit(aliases);
    identifier->setMaxLength(64 * 1024);
    identifier->setText(QString::fromStdString(alias.identifier));
    const auto dialect = new QComboBox(aliases);
    dialect->addItem(QStringLiteral("权威标识"), static_cast<int>(CrsDialect::Authority));
    dialect->addItem(QStringLiteral("WKT"), static_cast<int>(CrsDialect::Wkt));
    dialect->addItem(QStringLiteral("PROJJSON"), static_cast<int>(CrsDialect::ProjJson));
    dialect->addItem(QStringLiteral("PROJ字符串"), static_cast<int>(CrsDialect::Proj));
    dialect->setCurrentIndex(dialect->findData(static_cast<int>(alias.definition.dialect)));
    const auto definition = new QPlainTextEdit(QString::fromStdString(alias.definition.text), aliases);
    aliases->setCellWidget(row, 0, identifier);
    aliases->setCellWidget(row, 1, dialect);
    aliases->setCellWidget(row, 2, definition);
    aliases->setRowHeight(row, 76);
}
void ConnectionDialog::ReadAndAccept()
{
    auto candidate = connection;
    candidate.name = name->text().trimmed();
    candidate.url = url->text();
    candidate.protocol = static_cast<ConnectionProtocol>(protocol->currentData().toInt());
    candidate.preferredVersion = static_cast<WmsVersion>(version->currentData().toInt());
    candidate.allowHttp = allowHttp->isChecked();
    candidate.crsAliases.clear();
    for (int row = 0; row < aliases->rowCount(); row++)
    {
        const auto identifier = static_cast<QLineEdit*>(aliases->cellWidget(row, 0));
        const auto dialect = static_cast<QComboBox*>(aliases->cellWidget(row, 1));
        const auto definition = static_cast<QPlainTextEdit*>(aliases->cellWidget(row, 2));
        candidate.crsAliases.push_back({identifier->text().toStdString(), {static_cast<CrsDialect>(dialect->currentData().toInt()), definition->toPlainText().toStdString()}});
    }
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
