#include "ProxySettingsDialog.h"
#include "WorkbenchChrome.h"
#include "ProxySettingsStore.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QUrl>
#include <QVBoxLayout>

namespace mapweaver
{
namespace app
{
namespace
{
bool ParseAddress(const QString& input, const ProxyType selectedType, QString& host, int& port, ProxyType& type, QString& username, QString& password, QString& diagnostic)
{
    const auto text = input.trimmed();
    if (text.isEmpty() || text.contains(QRegularExpression(QStringLiteral("[\\s\\x00-\\x1f\\x7f]"))))
    {
        diagnostic = QStringLiteral("请输入代理主机名或IP，不要包含空白或控制字符。");
        return false;
    }
    const bool hasScheme = text.contains(QStringLiteral("://"));
    const auto address = hasScheme ? text : QStringLiteral("http://") + (text.count(QLatin1Char(':')) > 1 && !text.startsWith(QLatin1Char('[')) ? QLatin1Char('[') + text + QLatin1Char(']') : text);
    const QUrl url(address, QUrl::StrictMode);
    const auto scheme = url.scheme().toLower();
    if (!url.isValid() || url.host().isEmpty() || (hasScheme && scheme != QStringLiteral("http") && scheme != QStringLiteral("socks5") && scheme != QStringLiteral("socks5h")) || (!url.path().isEmpty() && url.path() != QStringLiteral("/")) || url.hasQuery() || url.hasFragment())
    {
        diagnostic = QStringLiteral("代理地址应为主机/IP、HTTP或SOCKS5代理URL，不能包含服务路径、查询或片段。");
        return false;
    }
    if (!hasScheme && !url.userInfo().isEmpty())
    {
        diagnostic = QStringLiteral("带认证的代理URL需要明确http://或socks5://；也可使用下方用户名和密码。");
        return false;
    }
    host = url.host(QUrl::EncodeUnicode);
    port = url.port(-1);
    type = hasScheme ? scheme == QStringLiteral("http") ? ProxyType::Http : ProxyType::Socks5 : selectedType;
    username = url.userName(QUrl::FullyDecoded);
    password = url.password(QUrl::FullyDecoded);
    return true;
}
} // namespace

ProxySettingsDialog::ProxySettingsDialog(const ProxyOptions& initialOptions, QWidget* parent)
    : QDialog(parent), selected(initialOptions)
{
    setWindowTitle(QStringLiteral("代理设置"));
    setObjectName(QStringLiteral("proxySettingsDialog"));
    resize(560, 490);
    const auto page = CreateWorkbenchDialogPage(this, UiIcon::Server, QStringLiteral("地图服务的网络代理"));
    const auto layout = page.body;
    const auto description = new QLabel(QStringLiteral("更改用于后续请求，不影响正在加载的地图。"), this);
    description->setTextFormat(Qt::PlainText);
    description->setWordWrap(true);
    layout->addWidget(description);
    const auto modeForm = new QFormLayout();
    ConfigureWorkbenchForm(modeForm);
    mode = new QComboBox(this);
    mode->setObjectName(QStringLiteral("proxyMode"));
    mode->addItem(QStringLiteral("跟随系统代理"), static_cast<int>(ProxyMode::System));
    mode->addItem(QStringLiteral("自定义代理"), static_cast<int>(ProxyMode::Custom));
    mode->addItem(QStringLiteral("不使用代理"), static_cast<int>(ProxyMode::Direct));
    mode->setCurrentIndex(mode->findData(static_cast<int>(initialOptions.mode)));
    modeForm->addRow(QStringLiteral("代理模式"), mode);
    layout->addLayout(modeForm);
    customFields = new QWidget(this);
    const auto customForm = new QFormLayout(customFields);
    ConfigureWorkbenchForm(customForm);
    customForm->setContentsMargins(0, 0, 0, 0);
    type = new QComboBox(customFields);
    type->setObjectName(QStringLiteral("proxyType"));
    type->addItem(QStringLiteral("HTTP（HTTPS目标使用CONNECT）"), static_cast<int>(ProxyType::Http));
    type->addItem(QStringLiteral("SOCKS5（由代理解析目标名称）"), static_cast<int>(ProxyType::Socks5));
    type->setCurrentIndex(type->findData(static_cast<int>(initialOptions.type)));
    customForm->addRow(QStringLiteral("代理类型"), type);
    host = new QLineEdit(QString::fromStdString(initialOptions.host), customFields);
    host->setObjectName(QStringLiteral("proxyHost"));
    host->setMaxLength(65536);
    host->setPlaceholderText(QStringLiteral("主机/IP，也可粘贴http://host:port或socks5://host:port"));
    customForm->addRow(QStringLiteral("地址"), host);
    port = new QLineEdit(initialOptions.port == 0 ? QString() : QString::number(initialOptions.port), customFields);
    port->setObjectName(QStringLiteral("proxyPort"));
    port->setMaxLength(16);
    port->setPlaceholderText(QStringLiteral("1–65535"));
    customForm->addRow(QStringLiteral("端口"), port);
    username = new QLineEdit(QString::fromStdString(initialOptions.username), customFields);
    username->setObjectName(QStringLiteral("proxyUsername"));
    username->setMaxLength(16384);
    username->setPlaceholderText(QStringLiteral("可选；无需代理认证时留空"));
    customForm->addRow(QStringLiteral("用户名"), username);
    password = new QLineEdit(QString::fromStdString(initialOptions.password), customFields);
    password->setObjectName(QStringLiteral("proxyPassword"));
    password->setEchoMode(QLineEdit::Password);
    password->setMaxLength(16384);
    password->setPlaceholderText(QStringLiteral("仅当前会话使用，不写入设置文件"));
    customForm->addRow(QStringLiteral("密码"), password);
    bypassHosts = new QPlainTextEdit(customFields);
    bypassHosts->setObjectName(QStringLiteral("proxyBypassHosts"));
    bypassHosts->setMaximumHeight(110);
    bypassHosts->setPlaceholderText(QStringLiteral("每行一项，或用分号/逗号分隔；例如localhost、*.example.invalid"));
    QStringList bypass;
    for (const auto& entry : initialOptions.bypassHosts)
    {
        bypass.append(QString::fromStdString(entry));
    }
    bypassHosts->setPlainText(bypass.join(QLatin1Char('\n')));
    customForm->addRow(QStringLiteral("不代理的地址"), bypassHosts);
    layout->addWidget(customFields);
    const auto secretNotice = new QLabel(QStringLiteral("密码仅在本次会话中使用，不会保存。"), customFields);
    secretNotice->setWordWrap(true);
    secretNotice->setTextFormat(Qt::PlainText);
    customForm->addRow(secretNotice);
    diagnostic = new QLabel(this);
    diagnostic->setObjectName(QStringLiteral("proxyValidationStatus"));
    diagnostic->setTextFormat(Qt::PlainText);
    diagnostic->setWordWrap(true);
    layout->addWidget(diagnostic);
    layout->addStretch();
    buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->setObjectName(QStringLiteral("proxyButtons"));
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    page.footer->addWidget(buttons);
    connect(mode, &QComboBox::currentIndexChanged, this, &ProxySettingsDialog::UpdateAcceptance);
    connect(type, &QComboBox::currentIndexChanged, this, &ProxySettingsDialog::UpdateAcceptance);
    connect(host, &QLineEdit::textChanged, this, &ProxySettingsDialog::UpdateAcceptance);
    connect(host, &QLineEdit::editingFinished, this, &ProxySettingsDialog::NormalizePastedAddress);
    for (const auto editor : {port, username, password})
    {
        connect(editor, &QLineEdit::textChanged, this, &ProxySettingsDialog::UpdateAcceptance);
    }
    connect(bypassHosts, &QPlainTextEdit::textChanged, this, &ProxySettingsDialog::UpdateAcceptance);
    connect(buttons, &QDialogButtonBox::accepted, this, &ProxySettingsDialog::AcceptInput);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UpdateAcceptance();
}
ProxyOptions ProxySettingsDialog::GetProxyOptions() const
{
    return selected;
}
bool ProxySettingsDialog::ReadOptions(ProxyOptions& result, QString& message) const
{
    result.mode = static_cast<ProxyMode>(mode->currentData().toInt());
    result.type = static_cast<ProxyType>(type->currentData().toInt());
    QString normalizedHost;
    QString addressUsername;
    QString addressPassword;
    ProxyType addressType = result.type;
    int addressPort = -1;
    const bool validAddress = ParseAddress(host->text(), result.type, normalizedHost, addressPort, addressType, addressUsername, addressPassword, message);
    if (!validAddress && result.mode == ProxyMode::Custom)
    {
        return false;
    }
    // 非自定义模式不要求端点完整，但不能把含URL认证的未完成输入当成普通主机写盘。
    result.host = validAddress ? normalizedHost.toUtf8().toStdString() : selected.host;
    result.type = addressType;
    bool validPort = false;
    const int fieldPort = port->text().trimmed().toInt(&validPort);
    const int parsedPort = addressPort >= 0 ? addressPort : fieldPort;
    validPort = addressPort >= 0 || (validPort && port->text().trimmed().contains(QRegularExpression(QStringLiteral("^[0-9]+$"))));
    if ((!validPort || parsedPort < 1 || parsedPort > 65535) && result.mode == ProxyMode::Custom)
    {
        message = QStringLiteral("请输入1至65535的整数端口，或在代理URL中提供端口。");
        return false;
    }
    result.port = validPort && parsedPort >= 1 && parsedPort <= 65535 ? static_cast<std::uint16_t>(parsedPort) : 0;
    const bool addressHasAuthentication = validAddress && host->text().contains(QStringLiteral("://")) && host->text().contains(QLatin1Char('@'));
    result.username = (addressHasAuthentication ? addressUsername : username->text()).toUtf8().toStdString();
    result.password = (addressHasAuthentication ? addressPassword : password->text()).toUtf8().toStdString();
    result.bypassHosts.clear();
    const auto bypassText = bypassHosts->toPlainText();
    if (bypassText.toUtf8().size() > 65536)
    {
        message = QStringLiteral("不代理的地址列表超过64KiB，请缩短后再保存。");
        return false;
    }
    for (const auto& entry : bypassText.split(QRegularExpression(QStringLiteral("[\\r\\n;,]+")), Qt::SkipEmptyParts))
    {
        const auto value = entry.trimmed();
        if (!value.isEmpty())
        {
            result.bypassHosts.push_back(value.toUtf8().toStdString());
        }
    }
    const auto validation = ProxySettingsStore::ValidateOptions(result);
    message = validation.diagnostic;
    return validation.IsSuccess();
}
void ProxySettingsDialog::UpdateAcceptance()
{
    const bool custom = static_cast<ProxyMode>(mode->currentData().toInt()) == ProxyMode::Custom;
    customFields->setEnabled(custom);
    customFields->setVisible(custom);
    ProxyOptions candidate;
    QString message;
    const bool valid = ReadOptions(candidate, message);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(valid);
    diagnostic->setText(!valid ? message : custom ? QStringLiteral("确定后应用于新请求；密码仅在当前会话保留。") : QStringLiteral("此模式无需填写自定义代理；已有自定义输入保持不变。"));
}
void ProxySettingsDialog::NormalizePastedAddress()
{
    if (!host->text().contains(QStringLiteral("://")))
    {
        return;
    }
    QString normalizedHost;
    QString addressUsername;
    QString addressPassword;
    QString message;
    ProxyType addressType = static_cast<ProxyType>(type->currentData().toInt());
    int addressPort = -1;
    if (!ParseAddress(host->text(), addressType, normalizedHost, addressPort, addressType, addressUsername, addressPassword, message))
    {
        return;
    }
    const bool addressHasAuthentication = host->text().contains(QLatin1Char('@'));
    const QSignalBlocker blockHost(host);
    const QSignalBlocker blockType(type);
    const QSignalBlocker blockPort(port);
    const QSignalBlocker blockUsername(username);
    const QSignalBlocker blockPassword(password);
    host->setText(normalizedHost);
    type->setCurrentIndex(type->findData(static_cast<int>(addressType)));
    if (addressPort >= 0)
    {
        port->setText(QString::number(addressPort));
    }
    if (addressHasAuthentication)
    {
        username->setText(addressUsername);
        password->setText(addressPassword);
    }
    UpdateAcceptance();
}
void ProxySettingsDialog::AcceptInput()
{
    ProxyOptions candidate;
    QString message;
    if (!ReadOptions(candidate, message))
    {
        diagnostic->setText(message);
        return;
    }
    NormalizePastedAddress();
    selected = std::move(candidate);
    accept();
}
} // namespace app
} // namespace mapweaver
