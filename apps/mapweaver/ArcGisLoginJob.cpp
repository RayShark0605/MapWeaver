#include "ArcGisLoginJob.h"
#include <algorithm>

namespace mapweaver
{
namespace app
{
Result<std::shared_ptr<ArcGisLoginJob>> ArcGisLoginJob::Start(std::shared_ptr<MapSession> session, const ConnectionAuthProfile& profile, const QByteArray& account)
{
    using Output = Result<std::shared_ptr<ArcGisLoginJob>>;
    const auto delimiter = account.indexOf('\0');
    const auto& arc = profile.arcGis;
    if (!session || profile.spec.method != ResourceAuthMethod::ArcGisToken || arc.mode == DesktopArcGisLogin::Provided || arc.mode == DesktopArcGisLogin::UserOAuth || delimiter <= 0 || account.size() > 131072)
    {
        return Output::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "请提供本连接的签发端点及账户"));
    }
    ArcGisTokenRequest request;
    request.kind = arc.mode == DesktopArcGisLogin::Server ? ArcGisTokenKind::Server : ArcGisTokenKind::Portal;
    request.issuerUrl = arc.issuerUrl.toStdString();
    request.resourceRoot = (arc.mode == DesktopArcGisLogin::Federated ? arc.portalRoot : arc.resourceRoot).toStdString();
    if (arc.mode != DesktopArcGisLogin::Federated)
    {
        request.scopes = profile.spec.scopes;
    }
    request.placement = arc.placement;
    request.binding = arc.binding;
    request.bindingValue = arc.bindingValue.toStdString();
    request.expirationMinutes = arc.expirationMinutes;
    request.allowHttpIssuer = arc.allowHttpIssuer;
    std::string username(account.constData(), static_cast<std::size_t>(delimiter));
    std::string password(account.constData() + delimiter + 1, static_cast<std::size_t>(account.size() - delimiter - 1));
    const auto submitted = session->AcquireArcGisToken(request, username, password);
    std::fill(username.begin(), username.end(), '\0');
    std::fill(password.begin(), password.end(), '\0');
    if (!submitted.IsSuccess())
    {
        return Output::Failure(submitted.GetStatus());
    }
    const auto job = std::make_shared<ArcGisLoginJob>();
    job->session = std::move(session);
    job->task = *submitted.GetValue();
    if (arc.mode == DesktopArcGisLogin::Federated)
    {
        job->exchange.portalIssuerUrl = request.issuerUrl;
        job->exchange.serverUrl = arc.resourceRoot.toStdString();
        job->exchange.placement = arc.placement;
        job->exchange.scopes = profile.spec.scopes;
        job->exchange.allowHttpIssuer = arc.allowHttpIssuer;
    }
    return Output::Success(job);
}
Result<std::shared_ptr<ArcGisLoginJob>> ArcGisLoginJob::StartBrowser(std::shared_ptr<MapSession> session, const ConnectionAuthProfile& profile)
{
    using Output = Result<std::shared_ptr<ArcGisLoginJob>>;
    if (!session || profile.arcGis.mode != DesktopArcGisLogin::UserOAuth) { return Output::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "缺少 OAuth 会话或登记")); }
    const auto started = session->BeginArcGisOAuth(ToOAuthRegistration(profile));
    if (!started.IsSuccess()) { return Output::Failure(started.GetStatus()); }
    const auto job = std::make_shared<ArcGisLoginJob>();
    job->session = std::move(session);
    job->oauth = *started.GetValue();
    job->task = job->oauth->GetTask();
    return Output::Success(job);
}
Result<std::shared_ptr<ArcGisLoginJob>> ArcGisLoginJob::RenewOAuth(std::shared_ptr<MapSession> session, const std::shared_ptr<ConnectionAuthentication>& identity)
{
    using Output = Result<std::shared_ptr<ArcGisLoginJob>>;
    if (!session) { return Output::Failure(Status::Error(StatusCode::Closed, OperationStage::Validation, "缺少 OAuth 会话")); }
    const auto started = session->RefreshArcGisOAuth(identity);
    if (!started.IsSuccess()) { return Output::Failure(started.GetStatus()); }
    const auto job = std::make_shared<ArcGisLoginJob>();
    job->session = std::move(session);
    job->task = *started.GetValue();
    return Output::Success(job);
}
const std::string& ArcGisLoginJob::GetBrowserUrl() const
{
    return oauth->GetAuthorizationUrl();
}
Result<std::shared_ptr<ConnectionAuthentication>> ArcGisLoginJob::Poll()
{
    using Output = Result<std::shared_ptr<ConnectionAuthentication>>;
    if (!task)
    {
        return Output::Failure(Status::Error(StatusCode::Canceled, OperationStage::Processing, "登录已结束"));
    }
    const auto outcome = task->GetOutcome();
    if (!outcome.IsSuccess())
    {
        return Output::Failure(outcome.GetStatus());
    }
    task.reset();
    const auto identity = outcome.GetValue()->GetAuthentication();
    if (!identity.IsSuccess())
    {
        Cancel();
        return identity;
    }
    if (!exchanging && !exchange.serverUrl.empty())
    {
        portal = *identity.GetValue();
        const auto submitted = session->ExchangeArcGisToken(exchange, portal);
        if (!submitted.IsSuccess())
        {
            Cancel();
            return Output::Failure(submitted.GetStatus());
        }
        exchanging = true;
        task = *submitted.GetValue();
        return Output::Failure(Status::Error(StatusCode::NotReady, OperationStage::Processing, "正在等待联邦服务器令牌"));
    }
    portal.reset(); // 成功交付的 server 身份持有自己的父引用，不在这里注销。
    return identity;
}
void ArcGisLoginJob::Cancel()
{
    if (task)
    {
        task->Cancel();
        task.reset();
    }
    if (portal)
    {
        portal->Revoke();
        portal.reset();
    }
    oauth.reset();
}
ArcGisLoginJob::~ArcGisLoginJob()
{
    Cancel();
}
}
}
