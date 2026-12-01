#include "ConnectionAccessManager.h"
#include "http/ConnectionAuth.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <algorithm>

namespace mapweaver
{
namespace app
{
namespace
{
using IdentityResult = Result<std::shared_ptr<ConnectionAuthentication>>;
QUuid AccountKey(const ConnectionAuthProfile& profile)
{
    return QUuid::createUuidV5(profile.revision, QByteArrayLiteral("ArcGIS/issuer-account/1"));
}
IdentityResult RestoreOAuth(Runtime& runtime, const ConnectionAuthProfile& profile, const QByteArray& bytes)
{
    const auto first = bytes.indexOf('\n', 6);
    const auto second = first < 0 ? -1 : bytes.indexOf('\n', first + 1);
    const auto third = second < 0 ? -1 : bytes.indexOf('\n', second + 1);
    bool valid = false;
    const auto expiry = first < 0 ? -1 : bytes.sliced(6, first - 6).toLongLong(&valid);
    if (!bytes.startsWith("MWOA1\n") || !valid || expiry <= 0 || second != first + 2 || (bytes[first + 1] != '1' && bytes[first + 1] != '0') || third <= second + 1 || third - second - 1 > 65536 || bytes.size() - third - 1 > 65536)
    {
        return IdentityResult::Failure(Status::Error(StatusCode::UnexpectedResponse, OperationStage::Validation, "保存的 OAuth 条目格式无效，请重新登录"));
    }
    struct Secrets
    {
        std::string access, refresh;
        ~Secrets() { mapweaver::detail::ClearSecret(access); mapweaver::detail::ClearSecret(refresh); }
    } values;
    values.access.assign(bytes.constData() + second + 1, static_cast<std::size_t>(third - second - 1));
    values.refresh.assign(bytes.constData() + third + 1, static_cast<std::size_t>(bytes.size() - third - 1));
    return mapweaver::detail::ConnectionAuthAccess::RestoreProtectedOAuth(runtime, ToOAuthRegistration(profile), expiry, bytes[first + 1] == '1', values.access, values.refresh);
}
IdentityResult Create(Runtime& runtime, const ConnectionAuthSpec& spec, QByteArray& bytes)
{
    std::string input(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    const auto identity = [&]
    {
        if (spec.method != ResourceAuthMethod::Basic)
        {
            return runtime.CreateConnectionAuthentication(spec, input);
        }
        const auto delimiter = input.find('\0');
        if (delimiter == std::string::npos)
        {
            return IdentityResult::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "Basic 凭据条目格式无效"));
        }
        std::string user(input, 0, delimiter), password(input, delimiter + 1);
        const auto basic = runtime.CreateBasicConnectionAuthentication(spec, user, password);
        std::fill(user.begin(), user.end(), '\0');
        std::fill(password.begin(), password.end(), '\0');
        return basic;
    }();
    if (!input.empty())
    {
        volatile char* data = &input[0];
        for (std::size_t index = 0; index < input.size(); index++)
        {
            data[index] = 0;
        }
    }
    return identity;
}
}
ConnectionAccessManager::ConnectionAccessManager(const QString& configPath, std::shared_ptr<Runtime> runtime, std::shared_ptr<MapSession> session)
    : runtime(std::move(runtime)), vault(configPath), session(std::move(session))
{
    timer.setInterval(35);
    QObject::connect(&timer, &QTimer::timeout, &timer, [this] { PollRenewals(); });
}
QByteArray ConnectionAccessManager::Binding(const ConnectionRecord& record) const
{
    const QJsonObject data{{QStringLiteral("id"), record.id.toString(QUuid::WithoutBraces)}, {QStringLiteral("url"), record.url}, {QStringLiteral("protocol"), static_cast<int>(record.protocol)}, {QStringLiteral("profile"), EncodeAuthProfile(*record.authProfile)}};
    return QCryptographicHash::hash(QJsonDocument(data).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256);
}
IdentityResult ConnectionAccessManager::Resolve(const ConnectionRecord& record)
{
    if (!record.authProfile)
    {
        return IdentityResult::Success({});
    }
    const auto& profile = *record.authProfile;
    const auto binding = Binding(record);
    const auto active = entries.constFind(profile.revision);
    const bool oauth = profile.spec.method == ResourceAuthMethod::ArcGisToken && profile.arcGis.mode == DesktopArcGisLogin::UserOAuth;
    if (oauth && active != entries.cend())
    {
        if (active->binding != binding || active->identity->IsRevoked()) { return IdentityResult::Failure(Status::Error(StatusCode::CredentialRevoked, OperationStage::Admission, "原连接或 OAuth 身份已更改，请重新登录")); }
        // 核心可能已发布新身份，但桌面尚未核验保存版本；此时仍把后续操作并入原续期。
        if (renewals.contains(profile.revision))
        {
            return IdentityResult::Failure(Status::Error(StatusCode::NotReady, OperationStage::Admission, "正在完成此连接的 OAuth 续期"));
        }
        return active->identity->IsExpired() ? BeginRenewal(record) : IdentityResult::Success(active->identity);
    }
    if (active != entries.cend() && active->binding == binding && !active->identity->IsRevoked() && !active->identity->IsExpired())
    {
        return IdentityResult::Success(active->identity);
    }
    if (!profile.remembered)
    {
        return IdentityResult::Failure(Status::Error(StatusCode::OriginAuthenticationFailed, OperationStage::Admission, "请编辑此连接并重新输入本次会话的凭据"));
    }
    QByteArray savedRevision;
    auto secret = vault.Recall(profile.revision, binding, oauth ? &savedRevision : nullptr);
    if (!secret.IsSuccess())
    {
        return IdentityResult::Failure(secret.GetStatus());
    }
    QByteArray bytes = std::move(*secret.GetValue());
    if (oauth)
    {
        const auto identity = RestoreOAuth(*runtime, profile, bytes);
        bytes.fill(0);
        if (!identity.IsSuccess()) { return identity; }
        entries.insert(profile.revision, {binding, *identity.GetValue(), record.id, savedRevision});
        return (*identity.GetValue())->IsExpired() ? BeginRenewal(record) : identity;
    }
    if (profile.spec.method == ResourceAuthMethod::ArcGisToken)
    {
        const auto first = bytes.indexOf('\n', 6);
        const auto next = first < 0 ? -1 : bytes.indexOf('\n', first + 1);
        bool valid = false;
        const auto expiry = first < 0 ? -1 : bytes.sliced(6, first - 6).toLongLong(&valid);
        if (!bytes.startsWith("MWAT1\n") || !valid || expiry < 0 || next != first + 2 || (bytes[first + 1] != '1' && bytes[first + 1] != '0') || bytes.size() <= next + 1)
        {
            bytes.fill(0);
            return IdentityResult::Failure(Status::Error(StatusCode::UnexpectedResponse, OperationStage::Validation, "保存的 ArcGIS 令牌格式无效，请重新登录"));
        }
        const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        if (expiry && expiry <= now)
        {
            bytes.fill(0);
            return BeginRenewal(record);
        }
        ArcGisTokenInfo info;
        info.issuerUrl = profile.arcGis.issuerUrl.toStdString();
        info.resourceRoot = profile.arcGis.resourceRoot.toStdString();
        info.expiresUtcMilliseconds = expiry;
        info.httpsOnly = bytes[first + 1] == '1';
        info.placement = profile.arcGis.placement;
        info.binding = profile.arcGis.binding;
        info.bindingValue = profile.arcGis.bindingValue.toStdString();
        std::string token(bytes.constData() + next + 1, static_cast<std::size_t>(bytes.size() - next - 1));
        const auto identity = runtime->ImportArcGisToken(info, profile.spec.scopes, token);
        mapweaver::detail::ClearSecret(token);
        bytes.fill(0);
        if (identity.IsSuccess())
        {
            entries.insert(profile.revision, {binding, *identity.GetValue(), record.id});
        }
        return identity;
    }
    const auto identity = Create(*runtime, profile.spec, bytes);
    bytes.fill(0);
    if (identity.IsSuccess())
    {
        entries.insert(profile.revision, {binding, *identity.GetValue(), record.id});
    }
    return identity;
}
Status ConnectionAccessManager::Activate(const ConnectionRecord& record, QByteArray secret)
{
    if (!record.authProfile || record.authProfile->revision.isNull() || entries.contains(record.authProfile->revision))
    {
        return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "缺少新的连接身份配置");
    }
    const auto& profile = *record.authProfile;
    const auto binding = Binding(record);
    const auto identity = Create(*runtime, profile.spec, secret);
    Status status = identity.GetStatus();
    if (status.IsSuccess() && profile.remembered)
    {
        status = vault.Remember(profile.revision, binding, secret);
    }
    secret.fill(0);
    if (status.IsSuccess())
    {
        entries.insert(profile.revision, {binding, *identity.GetValue(), record.id});
    }
    return status;
}
Status ConnectionAccessManager::SaveToken(const ConnectionRecord& record, const std::shared_ptr<ConnectionAuthentication>& identity)
{
    return mapweaver::detail::ConnectionAuthAccess::ProtectArcToken(*identity, [&](const ArcGisTokenInfo& info, const std::string& token)
    {
        QByteArray payload = QByteArrayLiteral("MWAT1\n") + QByteArray::number(info.expiresUtcMilliseconds) + (info.httpsOnly ? "\n1\n" : "\n0\n");
        payload.append(token.data(), static_cast<qsizetype>(token.size()));
        const auto result = vault.Remember(record.authProfile->revision, Binding(record), payload);
        payload.fill(0);
        return result;
    });
}
Status ConnectionAccessManager::ActivateArcGis(const ConnectionRecord& record, const std::shared_ptr<ConnectionAuthentication>& identity, QByteArray issuerAccount)
{
    if (!record.authProfile || record.authProfile->spec.method != ResourceAuthMethod::ArcGisToken || !identity || !identity->GetArcGisTokenInfo() || identity->IsRevoked() || identity->IsExpired() || entries.contains(record.authProfile->revision))
    {
        return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "需要此连接有效且独立的 ArcGIS 资源身份");
    }
    const auto& profile = *record.authProfile;
    const auto binding = Binding(record);
    if (profile.arcGis.mode == DesktopArcGisLogin::UserOAuth)
    {
        QByteArray version;
        const auto checked = profile.remembered ? SaveOAuth(record, identity, true, nullptr, &version) : mapweaver::detail::ConnectionAuthAccess::ProtectOAuth(*identity, ToOAuthRegistration(profile), [](const ArcGisTokenInfo&, const std::string&, const std::string&) { return Status::Ok(); });
        if (!checked.IsSuccess()) { return checked; }
        entries.insert(profile.revision, {binding, identity, record.id, version});
        return Status::Ok();
    }
    if (identity->GetArcGisTokenInfo()->kind == ArcGisTokenKind::UserOAuth)
    {
        return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "不能将浏览器身份保存成其它签发模式");
    }
    if (profile.remembered)
    {
        const auto result = SaveToken(record, identity);
        if (!result.IsSuccess()) { return result; }
        if (profile.arcGis.rememberIssuerPassword)
        {
            const auto stored = vault.Remember(AccountKey(profile), binding + "/issuer", issuerAccount);
            issuerAccount.fill(0);
            if (!stored.IsSuccess())
            {
                vault.Forget(profile.revision);
                return stored;
            }
        }
    }
    entries.insert(profile.revision, {binding, identity, record.id});
    return Status::Ok();
}
Status ConnectionAccessManager::SaveOAuth(const ConnectionRecord& record, const std::shared_ptr<ConnectionAuthentication>& identity, const bool includeRefresh, const QByteArray* expectedRevision, QByteArray* savedRevision)
{
    const auto& profile = *record.authProfile;
    const auto binding = Binding(record);
    return mapweaver::detail::ConnectionAuthAccess::ProtectOAuth(*identity, ToOAuthRegistration(profile), [&](const ArcGisTokenInfo& info, const std::string& access, const std::string& refresh)
    {
        QByteArray payload;
        payload.reserve(static_cast<qsizetype>(96 + access.size() + (includeRefresh ? refresh.size() : 0)));
        payload.append("MWOA1\n").append(QByteArray::number(info.expiresUtcMilliseconds)).append(info.httpsOnly ? "\n1\n" : "\n0\n");
        payload.append(access.data(), static_cast<qsizetype>(access.size())).append('\n');
        if (includeRefresh) { payload.append(refresh.data(), static_cast<qsizetype>(refresh.size())); }
        const auto result = vault.Remember(profile.revision, binding, payload, expectedRevision, savedRevision);
        payload.fill(0);
        return result;
    });
}
IdentityResult ConnectionAccessManager::BeginRenewal(const ConnectionRecord& record)
{
    const auto& profile = *record.authProfile;
    const bool oauth = profile.arcGis.mode == DesktopArcGisLogin::UserOAuth;
    if (!session || (!oauth && (!profile.remembered || !profile.arcGis.rememberIssuerPassword)))
    {
        return IdentityResult::Failure(Status::Error(StatusCode::CredentialExpired, OperationStage::Admission, "ArcGIS 令牌已过期，请编辑连接并重新登录"));
    }
    const auto previous = renewalFailures.constFind(profile.revision);
    if (previous != renewalFailures.cend())
    {
        return IdentityResult::Failure(previous.value());
    }
    if (!renewals.contains(profile.revision))
    {
        if (oauth)
        {
            const auto active = entries.find(profile.revision);
            if (active == entries.end() || !active->identity->HasOAuthRefreshGrant())
            {
                return IdentityResult::Failure(Status::Error(StatusCode::CredentialExpired, OperationStage::Admission, "此 OAuth 授权到期且不能续期，请编辑连接重新登录"));
            }
            if (profile.remembered)
            {
                // 先原子取走磁盘上的旧刷新权。进程退出、忘记或发行端回复不明时，下次启动不会重放。
                QByteArray claimed;
                const auto claim = SaveOAuth(record, active->identity, false, &active->savedRevision, &claimed);
                if (!claim.IsSuccess()) { return IdentityResult::Failure(claim); }
                active->savedRevision = claimed;
            }
            const auto job = ArcGisLoginJob::RenewOAuth(session, active->identity);
            if (!job.IsSuccess())
            {
                if (profile.remembered && active->identity->HasOAuthRefreshGrant())
                {
                    QByteArray restored;
                    const auto saved = SaveOAuth(record, active->identity, true, &active->savedRevision, &restored);
                    if (!saved.IsSuccess()) { return IdentityResult::Failure(saved); }
                    active->savedRevision = restored;
                }
                return IdentityResult::Failure(job.GetStatus());
            }
            renewals.insert(profile.revision, {record, *job.GetValue()});
            timer.start();
            return IdentityResult::Failure(Status::Error(StatusCode::NotReady, OperationStage::Admission, "正在向本连接的 OAuth 发行方续期"));
        }
        const auto account = vault.Recall(AccountKey(profile), Binding(record) + "/issuer");
        if (!account.IsSuccess()) { return IdentityResult::Failure(account.GetStatus()); }
        const auto job = ArcGisLoginJob::Start(session, profile, *account.GetValue());
        if (!job.IsSuccess()) { return IdentityResult::Failure(job.GetStatus()); }
        renewals.insert(profile.revision, {record, *job.GetValue()});
        timer.start();
    }
    return IdentityResult::Failure(Status::Error(StatusCode::NotReady, OperationStage::Admission, "正在向本连接原签发方续期"));
}
bool ConnectionAccessManager::IsRenewing(const ConnectionRecord& record) const
{
    return record.authProfile && renewals.contains(record.authProfile->revision);
}
QUuid ConnectionAccessManager::FindConnection(const std::shared_ptr<ConnectionAuthentication>& identity) const
{
    for (const auto& entry : entries)
    {
        if (entry.identity == identity) { return entry.connectionId; }
    }
    return {};
}
void ConnectionAccessManager::CancelRenewals()
{
    for (const auto& entry : renewals) { entry.job->Cancel(); }
    renewals.clear();
    timer.stop();
}
void ConnectionAccessManager::CancelRenewal(const QUuid& revision)
{
    const auto pending = renewals.take(revision);
    if (pending.job) { pending.job->Cancel(); }
    if (renewals.isEmpty()) { timer.stop(); }
}
void ConnectionAccessManager::SetRenewalFinished(std::function<void(const QUuid&, const QUuid&, const Status&)> callback)
{
    finished = std::move(callback);
}
void ConnectionAccessManager::PollRenewals()
{
    const auto revisions = renewals.keys();
    for (const auto& revision : revisions)
    {
        const auto pending = renewals.find(revision);
        if (pending == renewals.end()) { continue; }
        const auto result = pending->job->Poll();
        if (!result.IsSuccess() && result.GetStatus().GetCode() == StatusCode::NotReady) { continue; }
        const auto record = pending->connection;
        renewals.erase(pending);
        auto status = result.GetStatus();
        if (result.IsSuccess() && record.authProfile->arcGis.mode == DesktopArcGisLogin::UserOAuth)
        {
            const auto active = entries.find(revision);
            if (active == entries.end() || active->binding != Binding(record) || active->identity != *result.GetValue() || active->identity->IsRevoked())
            {
                status = Status::Error(StatusCode::CredentialRevoked, OperationStage::Admission, "OAuth 续期结果已不属于当前连接");
            }
            else if (record.authProfile->remembered)
            {
                QByteArray version;
                status = SaveOAuth(record, active->identity, true, &active->savedRevision, &version);
                if (status.IsSuccess()) { active->savedRevision = version; }
                else { active->identity->Revoke(); }
            }
        }
        else if (result.IsSuccess())
        {
            status = SaveToken(record, *result.GetValue());
            if (status.IsSuccess())
            {
                const auto active = entries.constFind(revision);
                if (active != entries.cend())
                {
                    status = mapweaver::detail::ConnectionAuthAccess::AdoptRenewedArcToken(*active->identity, *result.GetValue());
                }
                else
                {
                    entries.insert(revision, {Binding(record), *result.GetValue(), record.id});
                }
            }
        }
        if (!status.IsSuccess())
        {
            renewalFailures.insert(revision, status);
        }
        if (finished) { finished(record.id, revision, status); }
    }
    if (renewals.isEmpty()) { timer.stop(); }
}
void ConnectionAccessManager::Revoke(const ConnectionRecord& record)
{
    if (!record.authProfile)
    {
        return;
    }
    const auto found = entries.find(record.authProfile->revision);
    const auto pending = renewals.take(record.authProfile->revision);
    if (pending.job) { pending.job->Cancel(); }
    renewalFailures.remove(record.authProfile->revision);
    if (found != entries.end() && found->binding == Binding(record))
    {
        found->identity->Revoke();
        entries.erase(found);
    }
}
Status ConnectionAccessManager::Forget(const ConnectionRecord& record)
{
    Revoke(record);
    if (!record.authProfile || !record.authProfile->remembered) { return Status::Ok(); }
    const auto first = record.authProfile->arcGis.rememberIssuerPassword ? vault.Forget(AccountKey(*record.authProfile)) : Status::Ok();
    const auto second = vault.Forget(record.authProfile->revision);
    return first.IsSuccess() ? second : first;
}
}
}
