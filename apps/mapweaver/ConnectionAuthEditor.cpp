#include "ConnectionAuthEditor.h"
#include "ProtectedCredentialStore.h"
#include "WorkbenchChrome.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <array>

namespace mapweaver
{
namespace app
{
namespace
{
const std::array<QString, 5> RoleLabels{{QStringLiteral("目录 / 能力"), QStringLiteral("地图 / 动态导出"), QStringLiteral("瓦片"), QStringLiteral("点查"), QStringLiteral("导出图像地址")}};
}
bool EditConnectionAuthentication(ConnectionRecord& draft, QByteArray& secret, QWidget* parent)
{
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("connectionAuthDialog"));
    dialog.setWindowTitle(QStringLiteral("本连接的服务身份"));
    dialog.resize(680, 500);
    const auto page = CreateWorkbenchDialogPage(&dialog, UiIcon::Connection, QStringLiteral("身份和授权地址"));
    const auto form = new QFormLayout();
    ConfigureWorkbenchForm(form);
    page.body->addLayout(form);
    const auto mode = new QComboBox(&dialog);
    mode->setObjectName(QStringLiteral("resourceAuthMode"));
    mode->addItems({QStringLiteral("匿名"), QStringLiteral("Bearer 令牌"), QStringLiteral("API Key 请求头"), QStringLiteral("HTTP Basic 用户名和密码"), QStringLiteral("API Key 查询参数")});
    mode->setCurrentIndex(draft.authProfile ? (draft.authProfile->spec.method == ResourceAuthMethod::ApiKeyQuery ? 4 : draft.authProfile->spec.method == ResourceAuthMethod::Basic ? 3 : draft.authProfile->spec.method == ResourceAuthMethod::Bearer ? 1 : 2) : 0);
    form->addRow(QStringLiteral("身份类型"), mode);
    const auto header = new QComboBox(&dialog);
    header->setObjectName(QStringLiteral("resourceKeyHeader"));
    header->addItems({QStringLiteral("X-Api-Key"), QStringLiteral("Api-Key"), QStringLiteral("apikey"), QStringLiteral("X-Goog-Api-Key"), QStringLiteral("Ocp-Apim-Subscription-Key")});
    if (draft.authProfile && !draft.authProfile->spec.headerName.empty())
    {
        header->setCurrentText(QString::fromStdString(draft.authProfile->spec.headerName));
    }
    form->addRow(QStringLiteral("密钥请求头"), header);
    const auto query = new QComboBox(&dialog);
    query->setObjectName(QStringLiteral("resourceKeyQuery"));
    query->addItems({QStringLiteral("key"), QStringLiteral("api_key"), QStringLiteral("apikey"), QStringLiteral("api-key"), QStringLiteral("tk"), QStringLiteral("access_key"), QStringLiteral("subscription-key")});
    if (draft.authProfile && draft.authProfile->spec.method == ResourceAuthMethod::ApiKeyQuery)
    {
        query->setCurrentText(QString::fromStdString(draft.authProfile->spec.queryName));
    }
    form->addRow(QStringLiteral("密钥查询参数"), query);
    const auto username = new QLineEdit(&dialog);
    username->setObjectName(QStringLiteral("resourceBasicUsername"));
    username->setMaxLength(65535);
    form->addRow(QStringLiteral("用户名"), username);
    const auto realm = new QLineEdit(&dialog);
    realm->setObjectName(QStringLiteral("resourceBasicRealm"));
    realm->setMaxLength(1024);
    realm->setPlaceholderText(QStringLiteral("可选；留空时绑定首次唯一的 Basic 认证域"));
    form->addRow(QStringLiteral("认证域（realm）"), realm);
    const auto fallback = new QComboBox(&dialog);
    fallback->setObjectName(QStringLiteral("resourceBasicCharset"));
    fallback->addItems({QStringLiteral("UTF-8（默认）"), QStringLiteral("Latin-1")});
    form->addRow(QStringLiteral("服务未声明编码时"), fallback);
    if (draft.authProfile)
    {
        realm->setText(QString::fromStdString(draft.authProfile->spec.basicRealm));
        fallback->setCurrentIndex(draft.authProfile->spec.basicDefaultCharset == BasicDefaultCharset::Utf8 ? 0 : 1);
    }
    const auto password = new QLineEdit(&dialog);
    password->setObjectName(QStringLiteral("resourceSecret"));
    password->setEchoMode(QLineEdit::Password);
    password->setMaxLength(65536);
    password->setPlaceholderText(QStringLiteral("更改身份时重新输入；不显示已保存的内容"));
    form->addRow(QStringLiteral("密码 / 令牌 / 密钥"), password);
    const auto remember = new QCheckBox(QStringLiteral("在此 Windows 用户下记住"), &dialog);
    remember->setObjectName(QStringLiteral("rememberResourceSecret"));
    remember->setChecked(draft.authProfile && draft.authProfile->remembered);
    form->addRow(QString(), remember);
    const auto note = new QLabel(QStringLiteral("按操作填写可接收凭据的地址；未列出的操作保持匿名。跨地址的图像引用不会继承导出请求的身份。"), &dialog);
    note->setWordWrap(true);
    page.body->addWidget(note);
    const auto table = new QTableWidget(0, 4, &dialog);
    table->setObjectName(QStringLiteral("resourceAuthScopes"));
    table->setHorizontalHeaderLabels({QStringLiteral("操作"), QStringLiteral("授权地址"), QStringLiteral("含子路径"), QStringLiteral("允许明文 HTTP")});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    page.body->addWidget(table, 1);
    const auto append = [&](const ResourceAccessScope& scope)
    {
        if (table->rowCount() >= 64)
        {
            return;
        }
        const auto row = table->rowCount();
        table->insertRow(row);
        const auto role = new QComboBox(table);
        for (const auto& label : RoleLabels)
        {
            role->addItem(label);
        }
        role->setCurrentIndex(static_cast<int>(scope.role));
        table->setCellWidget(row, 0, role);
        table->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(scope.url)));
        for (int index = 2; index < 4; index++)
        {
            const auto item = new QTableWidgetItem();
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            item->setCheckState((index == 2 ? scope.includeDescendants : scope.allowHttpCredentials) ? Qt::Checked : Qt::Unchecked);
            table->setItem(row, index, item);
        }
    };
    if (draft.authProfile)
    {
        for (const auto& scope : draft.authProfile->spec.scopes)
        {
            append(scope);
        }
    }
    else
    {
        append({draft.protocol == ConnectionProtocol::Xyz ? std::string() : draft.url.toStdString(), draft.protocol == ConnectionProtocol::Xyz ? ServiceRequestRole::Tile : ServiceRequestRole::Catalog, false, false});
    }
    const auto actions = new QHBoxLayout();
    const auto add = new QPushButton(QStringLiteral("添加授权地址"), &dialog);
    add->setObjectName(QStringLiteral("addResourceScope"));
    const auto remove = new QPushButton(QStringLiteral("移除所选"), &dialog);
    actions->addWidget(add);
    actions->addWidget(remove);
    actions->addStretch();
    page.body->addLayout(actions);
    const auto error = new QLabel(&dialog);
    error->setWordWrap(true);
    error->setTextFormat(Qt::PlainText);
    page.body->addWidget(error);
    const auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("应用到连接草稿"));
    page.footer->addWidget(buttons);
    const auto update = [&]
    {
        const bool active = mode->currentIndex() != 0;
        password->setEnabled(active);
        const bool basic = mode->currentIndex() == 3;
        form->setRowVisible(username, basic);
        form->setRowVisible(realm, basic);
        form->setRowVisible(fallback, basic);
        form->setRowVisible(header, mode->currentIndex() == 2);
        form->setRowVisible(query, mode->currentIndex() == 4);
        remember->setEnabled(active && ProtectedCredentialStore::IsSupported());
        header->setEnabled(mode->currentIndex() == 2);
        table->setEnabled(active);
        add->setEnabled(active && table->rowCount() < 64);
        remove->setEnabled(active && table->currentRow() >= 0);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!active || (table->rowCount() > 0 && (basic ? !username->text().isEmpty() && !username->text().contains(QChar(':')) : !password->text().isEmpty())));
    };
    QObject::connect(mode, &QComboBox::currentIndexChanged, &dialog, update);
    QObject::connect(password, &QLineEdit::textChanged, &dialog, update);
    QObject::connect(username, &QLineEdit::textChanged, &dialog, update);
    QObject::connect(table, &QTableWidget::itemSelectionChanged, &dialog, update);
    QObject::connect(add, &QPushButton::clicked, &dialog, [&]
    {
        append({{}, ServiceRequestRole::Map, false, false});
        table->setCurrentCell(table->rowCount() - 1, 1);
        update();
    });
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] { table->removeRow(table->currentRow()); update(); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]
    {
        ConnectionAuthProfile choice;
        if (mode->currentIndex() == 0)
        {
            draft.authProfile.reset();
            secret.fill(0);
            secret.clear();
        }
        else
        {
            choice.revision = QUuid::createUuid();
            choice.remembered = remember->isEnabled() && remember->isChecked();
            choice.spec.method = mode->currentIndex() == 4 ? ResourceAuthMethod::ApiKeyQuery : mode->currentIndex() == 3 ? ResourceAuthMethod::Basic : mode->currentIndex() == 1 ? ResourceAuthMethod::Bearer : ResourceAuthMethod::ApiKeyHeader;
            choice.spec.queryName = mode->currentIndex() == 4 ? query->currentText().toStdString() : std::string();
            choice.spec.headerName = mode->currentIndex() == 2 ? header->currentText().toStdString() : std::string();
            if (choice.spec.method == ResourceAuthMethod::Basic)
            {
                choice.spec.basicRealm = realm->text().toStdString();
                choice.spec.basicDefaultCharset = fallback->currentIndex() == 0 ? BasicDefaultCharset::Utf8 : BasicDefaultCharset::Latin1;
            }
            for (int row = 0; row < table->rowCount(); row++)
            {
                const auto address = table->item(row, 1)->text().trimmed();
                const bool insecure = table->item(row, 3)->checkState() == Qt::Checked;
                if (address.isEmpty() || (!address.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive) && !(insecure && address.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive))))
                {
                    error->setText(QStringLiteral("请检查第 %1 行的地址。仅在本行明确允许时才能使用 HTTP。").arg(row + 1));
                    return;
                }
                const auto role = static_cast<ServiceRequestRole>(qobject_cast<QComboBox*>(table->cellWidget(row, 0))->currentIndex());
                choice.spec.scopes.push_back({address.toStdString(), role, table->item(row, 2)->checkState() == Qt::Checked, insecure});
            }
            draft.authProfile = std::move(choice);
            secret.fill(0);
            secret = mode->currentIndex() == 3 ? username->text().toUtf8() + QByteArray(1, '\0') + password->text().toUtf8() : password->text().toUtf8();
        }
        password->clear();
        username->clear();
        dialog.accept();
    });
    update();
    return dialog.exec() == QDialog::Accepted;
}
}
}
