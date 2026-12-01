#include "ArcGisIdentityDialog.h"
#include <QDesktopServices>
#include <QUrl>
#include "ArcGisLoginJob.h"
#include "ProtectedCredentialStore.h"
#include "WorkbenchChrome.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <array>
#include <algorithm>

namespace mapweaver
{
namespace app
{
bool ChooseArcGisIdentity(ConnectionRecord& draft, std::shared_ptr<ConnectionAuthentication>& granted, QByteArray& issuerAccount, const std::shared_ptr<Runtime>& runtime, const std::shared_ptr<MapSession>& session, QWidget* parent)
{
    if (!runtime || !session) { return false; }
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("arcGisIdentityDialog"));
    dialog.setWindowTitle(QStringLiteral("ArcGIS 令牌登录"));
    dialog.resize(660, 580);
    const auto page = CreateWorkbenchDialogPage(&dialog, UiIcon::Connection, QStringLiteral("ArcGIS 资源身份"));
    const auto fields = new QWidget(&dialog);
    const auto form = new QFormLayout(fields);
    ConfigureWorkbenchForm(form);
    page.body->addWidget(fields);
    const auto existing = draft.authProfile && draft.authProfile->spec.method == ResourceAuthMethod::ArcGisToken ? &*draft.authProfile : nullptr;
    const auto original = existing ? existing->arcGis : ArcGisLoginProfile{};
    const auto text = [&](const QString& name, const QString& label, const QString& value = {})
    {
        const auto input = new QLineEdit(value, fields);
        input->setObjectName(name);
        input->setMaxLength(65536);
        form->addRow(label, input);
        return input;
    };
    const auto combo = [&](const QString& name, const QString& label, const QStringList& labels, const int index)
    {
        const auto input = new QComboBox(fields);
        input->setObjectName(name);
        input->addItems(labels);
        input->setCurrentIndex(index);
        form->addRow(label, input);
        return input;
    };
    const auto check = [&](const QString& name, const QString& label, const bool selected)
    {
        const auto input = new QCheckBox(label, fields);
        input->setObjectName(name);
        input->setChecked(selected);
        form->addRow(QString(), input);
        return input;
    };
    const auto source = combo("arcLoginType", QStringLiteral("令牌来源"), {QStringLiteral("已有资源令牌"), QStringLiteral("ArcGIS Server 签发"), QStringLiteral("Portal 签发"), QStringLiteral("Portal 登录并交换联邦服务器令牌"), QStringLiteral("系统浏览器 OAuth（PKCE）")}, static_cast<int>(original.mode));
    const auto audience = text("arcResourceRoot", QStringLiteral("可访问的资源根地址"), existing ? original.resourceRoot : draft.url.contains(QChar('?')) ? QString() : draft.url);
    const auto endpoint = text("arcIssuer", QStringLiteral("完整签发地址"), original.issuerUrl);
    const auto oauthIssuer = text("oauthIssuer", QStringLiteral("发行方标识（issuer）"), original.oauth.issuer);
    const auto authorize = text("oauthAuthorize", QStringLiteral("浏览器授权端点"), original.oauth.authorizationEndpoint);
    const auto clientId = text("oauthClientId", QStringLiteral("登记的公共 client ID"), original.oauth.clientId);
    const auto scope = text("oauthScope", QStringLiteral("授权 scope（可选）"), original.oauth.scope);
    const QStringList localHosts{"127.0.0.1", "localhost", "::1"};
    const auto localHost = combo("oauthLoopbackHost", QStringLiteral("登记的回环主机"), localHosts, std::max(0, static_cast<int>(localHosts.indexOf(original.oauth.loopbackHost == "[::1]" ? QStringLiteral("::1") : original.oauth.loopbackHost))));
    const auto callback = text("oauthPath", QStringLiteral("登记的回调路径"), original.oauth.callbackPath);
    const auto port = new QSpinBox(fields);
    port->setObjectName(QStringLiteral("oauthLoopbackPort"));
    port->setRange(0, 65535);
    port->setSpecialValueText(QStringLiteral("临时端口（需登记允许）"));
    port->setValue(original.oauth.port);
    form->addRow(QStringLiteral("登记的回环端口"), port);
    const auto ephemeral = check("oauthEphemeral", QStringLiteral("客户端登记允许使用临时回环端口"), original.oauth.allowEphemeral);
    const auto portalRoot = text("arcPortalRoot", QStringLiteral("Portal 资源根地址"), original.portalRoot);
    const auto user = text("arcLoginUser", QStringLiteral("签发账号"));
    const auto secret = text("arcLoginSecret", QStringLiteral("令牌或密码"));
    secret->setEchoMode(QLineEdit::Password);
    const auto placement = combo("arcCarrier", QStringLiteral("资源请求载体"), {QStringLiteral("Authorization: Bearer"), QStringLiteral("X-Esri-Authorization: Bearer"), QStringLiteral("token 查询参数")}, static_cast<int>(original.placement));
    const auto binding = combo("arcClientBinding", QStringLiteral("客户端绑定"), {QStringLiteral("签发方所见的请求 IP"), QStringLiteral("明确的 Referer"), QStringLiteral("明确的客户端 IP")}, original.mode == DesktopArcGisLogin::UserOAuth ? 0 : static_cast<int>(original.binding));
    const auto bindingValue = text("arcBindingValue", QStringLiteral("绑定值"), original.bindingValue);
    const auto minutes = new QSpinBox(fields);
    minutes->setObjectName("arcLifetimeMinutes");
    minutes->setRange(0, 2147483647);
    minutes->setValue(static_cast<int>(std::min<std::uint32_t>(2147483647, original.expirationMinutes)));
    minutes->setSpecialValueText(QStringLiteral("由签发方决定"));
    form->addRow(QStringLiteral("申请时长（分钟）"), minutes);
    const auto expires = text("arcManualExpiry", QStringLiteral("已知到期时刻（UTC Unix 毫秒）"));
    expires->setPlaceholderText(QStringLiteral("发行方未提供时可留空"));
    const auto ssl = check("arcTokenSsl", QStringLiteral("此令牌仅限 HTTPS"), original.providedHttpsOnly);
    const auto issuerHttp = check("arcIssuerHttp", QStringLiteral("允许向此签发地址以明文 HTTP 提交"), original.allowHttpIssuer);
    const auto resourceHttp = check("arcResourceHttp", QStringLiteral("允许向此资源根明文发送令牌"), existing && std::any_of(existing->spec.scopes.begin(), existing->spec.scopes.end(), [](const auto& scope) { return scope.allowHttpCredentials; }));
    const std::array<QString, 5> names{{QStringLiteral("目录"), QStringLiteral("地图导出"), QStringLiteral("瓦片"), QStringLiteral("点查"), QStringLiteral("此资源根内的导出图像地址")}};
    std::array<QCheckBox*, 5> roles{};
    const auto roleRow = new QHBoxLayout();
    for (std::size_t index = 0; index < roles.size(); index++)
    {
        const auto role = static_cast<ServiceRequestRole>(index);
        roles[index] = new QCheckBox(names[index], fields);
        roles[index]->setChecked(existing ? std::any_of(existing->spec.scopes.begin(), existing->spec.scopes.end(), [&](const auto& scope) { return scope.role == role; }) : index < 4);
        roleRow->addWidget(roles[index]);
    }
    form->addRow(QStringLiteral("允许操作"), roleRow);
    const auto remember = check("arcRememberToken", QStringLiteral("记住有效的资源令牌（当前 Windows 用户）"), existing && existing->remembered);
    const auto savePassword = check("arcRememberIssuerPassword", QStringLiteral("另存签发密码，允许仅向原地址自动续期"), original.rememberIssuerPassword);
    const auto detail = new QLabel(&dialog);
    detail->setWordWrap(true);
    detail->setTextFormat(Qt::PlainText);
    page.body->addWidget(detail);
    const auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    const auto ok = buttons->button(QDialogButtonBox::Ok);
    page.footer->addWidget(buttons);
    QTimer timer(&dialog);
    timer.setInterval(35);
    std::shared_ptr<ArcGisLoginJob> job;
    ConnectionAuthProfile selected;
    QByteArray account;
    const auto update = [&]
    {
        const bool browserLogin = source->currentIndex() == static_cast<int>(DesktopArcGisLogin::UserOAuth);
        const bool login = source->currentIndex() != 0 && !browserLogin;
        form->setRowVisible(endpoint, login || browserLogin);
        if (const auto label = qobject_cast<QLabel*>(form->labelForField(endpoint))) { label->setText(browserLogin ? QStringLiteral("准确的换码端点") : QStringLiteral("完整签发地址")); }
        for (QWidget* input : std::array<QWidget*, 8>{{oauthIssuer, authorize, clientId, scope, localHost, callback, port, ephemeral}})
        {
            form->setRowVisible(input, browserLogin);
        }
        form->setRowVisible(secret, !browserLogin);
        form->setRowVisible(binding, !browserLogin);
        form->setRowVisible(portalRoot, source->currentIndex() == 3);
        form->setRowVisible(user, login);
        form->setRowVisible(minutes, login);
        form->setRowVisible(expires, !login && !browserLogin);
        form->setRowVisible(ssl, !login && !browserLogin);
        form->setRowVisible(issuerHttp, login || browserLogin);
        form->setRowVisible(bindingValue, !browserLogin && binding->currentIndex() != 0);
        remember->setText(browserLogin ? QStringLiteral("记住此连接及可用的续期授权（当前 Windows 用户）") : QStringLiteral("记住有效的资源令牌（当前 Windows 用户）"));
        remember->setEnabled(ProtectedCredentialStore::IsSupported());
        form->setRowVisible(savePassword, login && remember->isEnabled() && remember->isChecked());
        ok->setText(browserLogin ? QStringLiteral("用系统浏览器登录") : login ? QStringLiteral("登录并应用") : QStringLiteral("使用此令牌"));
        const bool available = browserLogin ? (!oauthIssuer->text().trimmed().isEmpty() && !authorize->text().trimmed().isEmpty() && !endpoint->text().trimmed().isEmpty() && !clientId->text().trimmed().isEmpty() && !callback->text().trimmed().isEmpty() && (port->value() > 0 || ephemeral->isChecked())) : !secret->text().isEmpty() && (!login || (!user->text().isEmpty() && !endpoint->text().trimmed().isEmpty()));
        ok->setEnabled(!job && !audience->text().trimmed().isEmpty() && available);
    };
    const auto finish = [&](const Result<std::shared_ptr<ConnectionAuthentication>>& result)
    {
        timer.stop();
        job.reset();
        if (!result.IsSuccess())
        {
            account.fill(0);
            account.clear();
            fields->setEnabled(true);
            detail->setText(QString::fromStdString(result.GetStatus().GetDiagnostic()));
            update();
            return;
        }
        draft.authProfile = selected;
        granted = *result.GetValue();
        issuerAccount.fill(0);
        issuerAccount = selected.arcGis.rememberIssuerPassword ? std::move(account) : QByteArray();
        account.fill(0);
        secret->clear();
        user->clear();
        dialog.accept();
    };
    QObject::connect(&timer, &QTimer::timeout, &dialog, [&]
    {
        if (!job) { return; }
        const auto result = job->Poll();
        if (result.IsSuccess() || result.GetStatus().GetCode() != StatusCode::NotReady) { finish(result); }
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]
    {
        selected = {};
        selected.revision = QUuid::createUuid();
        selected.remembered = remember->isEnabled() && remember->isChecked();
        selected.spec.method = ResourceAuthMethod::ArcGisToken;
        auto& arc = selected.arcGis;
        arc.mode = static_cast<DesktopArcGisLogin>(source->currentIndex());
        arc.resourceRoot = audience->text().trimmed();
        arc.issuerUrl = arc.mode == DesktopArcGisLogin::Provided ? QString() : endpoint->text().trimmed();
        arc.portalRoot = arc.mode == DesktopArcGisLogin::Federated ? portalRoot->text().trimmed() : QString();
        arc.placement = static_cast<ArcGisTokenPlacement>(placement->currentIndex());
        arc.binding = static_cast<ArcGisClientBinding>(binding->currentIndex());
        arc.bindingValue = arc.binding == ArcGisClientBinding::RequestIp ? QString() : bindingValue->text().trimmed();
        arc.expirationMinutes = static_cast<std::uint32_t>(minutes->value());
        arc.allowHttpIssuer = arc.mode != DesktopArcGisLogin::Provided && issuerHttp->isChecked();
        arc.rememberIssuerPassword = arc.mode != DesktopArcGisLogin::Provided && arc.mode != DesktopArcGisLogin::UserOAuth && selected.remembered && savePassword->isChecked();
        arc.providedHttpsOnly = arc.mode == DesktopArcGisLogin::Provided && ssl->isChecked();
        for (std::size_t index = 0; index < roles.size(); index++)
        {
            if (roles[index]->isChecked()) { selected.spec.scopes.push_back({arc.resourceRoot.toStdString(), static_cast<ServiceRequestRole>(index), true, resourceHttp->isChecked()}); }
        }
        if (selected.spec.scopes.empty())
        {
            detail->setText(QStringLiteral("请至少选择一个允许的资源操作。"));
            return;
        }
        if (arc.mode == DesktopArcGisLogin::Provided)
        {
            ArcGisTokenInfo info;
            info.resourceRoot = arc.resourceRoot.toStdString();
            info.binding = arc.binding;
            info.placement = arc.placement;
            info.bindingValue = arc.bindingValue.toStdString();
            info.httpsOnly = arc.providedHttpsOnly;
            if (!expires->text().trimmed().isEmpty())
            {
                bool valid = false;
                info.expiresUtcMilliseconds = expires->text().trimmed().toLongLong(&valid);
                if (!valid || info.expiresUtcMilliseconds <= QDateTime::currentMSecsSinceEpoch())
                {
                    detail->setText(QStringLiteral("令牌到期时刻无效或已过期。"));
                    return;
                }
            }
            finish(runtime->ImportArcGisToken(info, selected.spec.scopes, secret->text().toStdString()));
            return;
        }
        if (arc.mode == DesktopArcGisLogin::UserOAuth)
        {
            arc.oauth.issuer = oauthIssuer->text().trimmed();
            arc.oauth.authorizationEndpoint = authorize->text().trimmed();
            arc.oauth.clientId = clientId->text().trimmed();
            arc.oauth.scope = scope->text().trimmed();
            arc.oauth.loopbackHost = localHost->currentText();
            arc.oauth.port = static_cast<std::uint16_t>(port->value());
            arc.oauth.allowEphemeral = ephemeral->isChecked();
            arc.oauth.callbackPath = callback->text().trimmed();
            arc.binding = ArcGisClientBinding::NotApplicable;
            arc.bindingValue.clear();
            const auto started = ArcGisLoginJob::StartBrowser(session, selected);
            if (!started.IsSuccess()) { finish(Result<std::shared_ptr<ConnectionAuthentication>>::Failure(started.GetStatus())); return; }
            job = *started.GetValue();
            const auto url = QUrl::fromEncoded(QByteArray::fromStdString(job->GetBrowserUrl()), QUrl::StrictMode);
            if (!url.isValid() || !QDesktopServices::openUrl(url))
            {
                job->Cancel();
                finish(Result<std::shared_ptr<ConnectionAuthentication>>::Failure(Status::Error(StatusCode::UnsupportedInput, OperationStage::Admission, "未能请求打开系统浏览器，登录已取消")));
                return;
            }
            fields->setEnabled(false);
            ok->setEnabled(false);
            detail->setText(QStringLiteral("请在外部浏览器完成授权；正在等待回传和换码，可取消。"));
            timer.start();
            return;
        }
        account = user->text().toUtf8() + QByteArray(1, '\0') + secret->text().toUtf8();
        const auto started = ArcGisLoginJob::Start(session, selected, account);
        if (!arc.rememberIssuerPassword) { account.fill(0); account.clear(); }
        if (!started.IsSuccess()) { finish(Result<std::shared_ptr<ConnectionAuthentication>>::Failure(started.GetStatus())); return; }
        job = *started.GetValue();
        fields->setEnabled(false);
        ok->setEnabled(false);
        detail->setText(QStringLiteral("正在联系所选签发方，可取消。"));
        timer.start();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(source, &QComboBox::currentIndexChanged, &dialog, update);
    QObject::connect(binding, &QComboBox::currentIndexChanged, &dialog, update);
    QObject::connect(remember, &QCheckBox::toggled, &dialog, update);
    QObject::connect(port, &QSpinBox::valueChanged, &dialog, update);
    QObject::connect(ephemeral, &QCheckBox::toggled, &dialog, update);
    for (const auto input : {user, secret, audience, endpoint, oauthIssuer, authorize, clientId, callback})
    {
        QObject::connect(input, &QLineEdit::textChanged, &dialog, update);
    }
    update();
    const bool accepted = dialog.exec() == QDialog::Accepted;
    if (job) { job->Cancel(); }
    account.fill(0);
    return accepted;
}
}
}
