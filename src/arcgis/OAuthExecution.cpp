#include "OAuthLoopback.h"
#include "OAuthProof.h"
#include "OAuthRefreshMaterial.h"
#include "ArcGisProvider.h"
#include "../http/ConnectionAuth.h"
#include "../service/CatalogDiscovery.h"
#include <algorithm>
#include <limits>

namespace mapweaver
{
ArcGisOAuthLogin::ArcGisOAuthLogin(std::string value, std::string redirectUri)
    : url(std::move(value)), redirect(std::move(redirectUri))
{
}
ArcGisOAuthLogin::~ArcGisOAuthLogin()
{
    if (task)
    {
        task->Cancel();
    }
    detail::ClearSecret(url);
}
const std::string& ArcGisOAuthLogin::GetAuthorizationUrl() const noexcept
{
    return url;
}
const std::string& ArcGisOAuthLogin::GetRedirectUri() const noexcept
{
    return redirect;
}
std::shared_ptr<TaskHandle> ArcGisOAuthLogin::GetTask() const noexcept
{
    return task;
}
namespace detail
{
OAuthRefreshMaterial::~OAuthRefreshMaterial()
{
    ClearSecret(token);
}
OAuthRenewal::~OAuthRenewal()
{
    ClearSecret(usedToken);
}
namespace
{
constexpr auto kind = TaskOutcomeKind::Authentication;
Status OAuthError(const StatusCode code, const char* message)
{
    return Status::Error(code, OperationStage::Processing, message);
}
bool ValidScopeText(const std::string& scope)
{
    if (scope.empty())
    {
        return true;
    }
    return scope.size() <= 2048 && scope.front() != ' ' && scope.back() != ' ' && scope.find("  ") == std::string::npos && std::all_of(scope.begin(), scope.end(), [](const unsigned char value)
                                                                                                                                       {
                                                                                                                                           return value >= 32 && value <= 126 && value != '"' && value != '\\';
                                                                                                                                       });
}
bool ValidRegistration(const ArcGisOAuthRegistration& registration)
{
    const auto endpoint = [&](const std::string& value)
    {
        if (value.size() > 8192) { return false; }
        const auto url = ValidateUrl(value, registration.allowHttpIssuer);
        return url.IsSuccess() && !HasReservedQueryKey(*url.GetValue(), {"f", "client_id", "client_secret", "response_type", "redirect_uri", "scope", "state", "code", "code_verifier", "code_challenge", "code_challenge_method", "grant_type", "refresh_token", "access_token", "iss", "error"});
    };
    return registration.loopbackHost.size() <= 16 && registration.callbackPath.size() <= 2048 && registration.issuer.find('?') == std::string::npos && endpoint(registration.issuer) && endpoint(registration.authorizationEndpoint) && endpoint(registration.tokenEndpoint) && registration.authorizationEndpoint != registration.tokenEndpoint && !registration.clientId.empty() && registration.clientId.size() <= 1024 && IsUriComponentText(registration.clientId) && ValidScopeText(registration.authorizationScope) && registration.browserTimeout.count() > 0 && registration.browserTimeout <= std::chrono::minutes(15) && ArcGisResourceSelectionValid(registration.resourceRoot, registration.scopes, registration.placement, false);
}
void AddField(std::string& form, const char* name, const std::string& value)
{
    if (!form.empty())
    {
        form.push_back('&');
    }
    form += name;
    form.push_back('=');
    AppendFormComponent(form, value);
}
Status StoreGrant(const std::shared_ptr<ConnectionAuthentication>& identity, const ArcGisOAuthRegistration& registration, const std::string* refresh, BudgetLedger ledger)
{
    std::size_t bytes = 4096 + (refresh ? refresh->size() : 0) + registration.clientId.size() + registration.issuer.size() + registration.authorizationEndpoint.size() + registration.tokenEndpoint.size() + registration.resourceRoot.size() + registration.authorizationScope.size() + registration.callbackPath.size();
    for (const auto& scope : registration.scopes)
    {
        bytes += scope.url.size() + 256;
    }
    const auto reserved = ledger.TryReserve(2 * bytes);
    if (!reserved.IsSuccess()) { return reserved.GetStatus(); }
    auto material = std::make_shared<OAuthRefreshMaterial>();
    material->lease = *reserved.GetValue();
    material->registration = registration;
    if (refresh) { material->token = *refresh; }
    return ConnectionAuthAccess::SetOAuthRefresh(identity, std::move(material));
}
WorkResult AcceptOAuthToken(const HttpResponse& response, const ArcGisOAuthRegistration& registration, const std::weak_ptr<RuntimeState>& runtime, const BudgetLimits& limits, BudgetLedger ledger, const WorkContext& context, const std::shared_ptr<OAuthRenewal>& renewal = {})
{
    struct Scratch
    {
        servicejson::Tree tree;
        ~Scratch()
        {
            for (auto& node : tree.nodes)
            {
                ClearSecret(node.value);
            }
        }
    } parsed;
    auto& json = parsed.tree;
    const auto read = ArcReadJson(response, json, ledger, context, limits);
    if (!read.IsSuccess())
    {
        if (!json.nodes.empty() && json.nodes.front().kind == servicejson::Kind::Object && json.Field(json.nodes.front(), "error"))
        {
            return WorkResult::Failure(kind, OAuthError(StatusCode::OriginAuthenticationFailed, "OAuth 发行方没有接受本次授权"));
        }
        return WorkResult::Failure(kind, read);
    }
    const auto& root = json.nodes.front();
    const auto* access = json.Field(root, "access_token");
    const auto* refresh = json.Field(root, "refresh_token");
    const auto* tokenType = json.Field(root, "token_type");
    const auto* ssl = json.Field(root, "ssl");
    std::int64_t seconds = 0;
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    if (!access || access->kind != servicejson::Kind::String || access->value.empty() || access->value.size() > 65536 || !json.Integer(root, "expires_in", seconds) || seconds <= 0 || now < 0 || seconds > (std::numeric_limits<std::int64_t>::max() - now) / 1000 || (tokenType && (tokenType->kind != servicejson::Kind::String || ArcAsciiLower(tokenType->value) != "bearer")) || (ssl && ssl->kind != servicejson::Kind::Boolean) || (refresh && (refresh->kind != servicejson::Kind::String || refresh->value.empty() || refresh->value.size() > 65536 || !IsUriComponentText(refresh->value))))
    {
        return WorkResult::Failure(kind, OAuthError(StatusCode::UnexpectedResponse, "OAuth 回复缺少可用的资源令牌、有效秒数，或令牌类型不受支持"));
    }
    const auto owner = runtime.lock();
    if (!owner || context.IsStopRequested())
    {
        return WorkResult::Failure(kind, context.IsStopRequested() ? context.GetStopStatus() : OAuthError(StatusCode::Closed, "运行时已关闭"));
    }
    auto info = std::make_shared<ArcGisTokenInfo>();
    info->kind = ArcGisTokenKind::UserOAuth;
    info->binding = ArcGisClientBinding::NotApplicable;
    info->issuerUrl = registration.tokenEndpoint;
    info->resourceRoot = registration.resourceRoot;
    info->placement = registration.placement;
    info->expiresUtcMilliseconds = now + seconds * 1000;
    info->httpsOnly = (ssl && ssl->value == "true") || (renewal && renewal->original->GetArcGisTokenInfo()->httpsOnly);
    ConnectionAuthSpec spec;
    spec.method = ResourceAuthMethod::ArcGisToken;
    spec.scopes = registration.scopes;
    const auto identity = owner->CreateConnectionAuthentication(spec, access->value, std::move(info));
    if (!identity.IsSuccess())
    {
        return WorkResult::Failure(kind, identity.GetStatus());
    }
    const auto stored = StoreGrant(*identity.GetValue(), registration, refresh ? &refresh->value : renewal ? &renewal->usedToken : nullptr, ledger);
    if (!stored.IsSuccess())
    {
        return WorkResult::Failure(kind, stored);
    }
    WorkResult result;
    result.kind = kind;
    result.completionStatus = Status::Ok();
    result.authentication = *identity.GetValue();
    result.oauthRenewal = renewal;
    return result;
}
}
bool IsValidOAuthRegistration(const ArcGisOAuthRegistration& registration)
{
    const auto& host = registration.loopbackHost;
    const auto& path = registration.callbackPath;
    return ValidRegistration(registration) && (host == "127.0.0.1" || host == "::1" || host == "[::1]" || host == "localhost") && (registration.loopbackPort || registration.allowEphemeralPort) && !path.empty() && path.front() == '/' && path.find("//") != 0 && path.find_first_of("?#\\") == std::string::npos && ValidateUrl("http://127.0.0.1" + path, true).IsSuccess();
}
Result<std::shared_ptr<ConnectionAuthentication>> ConnectionAuthAccess::RestoreProtectedOAuth(Runtime& runtime, const ArcGisOAuthRegistration& registration, const std::int64_t expiry, const bool httpsOnly, const std::string& access, const std::string& refresh)
{
    using Output = Result<std::shared_ptr<ConnectionAuthentication>>;
    if (!IsValidOAuthRegistration(registration) || expiry <= 0 || access.empty() || access.size() > 65536 || refresh.size() > 65536 || !IsUriComponentText(refresh))
    {
        return Output::Failure(OAuthError(StatusCode::InvalidArgument, "保存的 OAuth 条目或绑定的客户端登记无效"));
    }
    auto info = std::make_shared<ArcGisTokenInfo>();
    info->kind = ArcGisTokenKind::UserOAuth;
    info->binding = ArcGisClientBinding::NotApplicable;
    info->issuerUrl = registration.tokenEndpoint;
    info->resourceRoot = registration.resourceRoot;
    info->expiresUtcMilliseconds = expiry;
    info->httpsOnly = httpsOnly;
    info->placement = registration.placement;
    ConnectionAuthSpec spec;
    spec.method = ResourceAuthMethod::ArcGisToken;
    spec.scopes = registration.scopes;
    const auto created = runtime.state->CreateConnectionAuthentication(spec, access, std::move(info));
    if (!created.IsSuccess()) { return created; }
    const auto stored = StoreGrant(*created.GetValue(), registration, &refresh, runtime.state->GetBudgetLedger());
    return stored.IsSuccess() ? created : Output::Failure(stored);
}
Result<std::shared_ptr<TaskHandle>> RuntimeState::RefreshArcGisOAuth(const std::uint64_t sessionId, const std::shared_ptr<ConnectionAuthentication>& identity)
{
    using Output = Result<std::shared_ptr<TaskHandle>>;
    if (!identity || !ConnectionAuthAccess::BelongsTo(identity, ownerIdentity))
    {
        return Output::Failure(OAuthError(StatusCode::InvalidArgument, "需要同一运行时的 OAuth 身份"));
    }
    const std::lock_guard<std::mutex> serialize(oauthRefreshAdmission);
    std::shared_ptr<TaskHandle> existing;
    const auto reserved = ConnectionAuthAccess::ReserveOAuthRenewal(identity, sessionId, existing);
    if (!reserved.IsSuccess()) { return Output::Failure(reserved.GetStatus()); }
    if (existing) { return Output::Success(std::move(existing)); }
    const auto attempt = *reserved.GetValue();
    const auto& registration = attempt->material->registration;
    if (identity->GetArcGisTokenInfo()->httpsOnly && !ValidateUrl(registration.tokenEndpoint, false).IsSuccess())
    {
        return Output::Failure(OAuthError(StatusCode::CredentialTargetRejected, "该 OAuth 授权要求 HTTPS，不能明文续期"));
    }
    // 预留最坏的单次表单；只有进入实际传输启动点才取走旧凭据，排队或信任资源失败不消耗它。
    const auto memory = ledger.TryReserve(8192 + 3 * (65536 + registration.clientId.size()));
    if (!memory.IsSuccess()) { return Output::Failure(memory.GetStatus()); }
    std::uint64_t sourceId = 0;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (closing || lastSourceId == std::numeric_limits<std::uint64_t>::max()) { return Output::Failure(OAuthError(closing ? StatusCode::Closed : StatusCode::IdentityExhausted, "当前不能受理 OAuth 续期")); }
        sourceId = lastSourceId + 1;
        lastSourceId++;
    }
    const std::weak_ptr<RuntimeState> weak = shared_from_this();
    WorkRequest task;
    task.kind = kind;
    task.resourceIdentities.push_back(identity);
    task.execute = [attempt, sourceId, weak, held = *memory.GetValue(), workLedger = ledger, limits = options.budgetLimits, locations = options.resourceLocations](const WorkContext& cpu)
    {
        if (cpu.IsStopRequested()) { return WorkResult::Failure(kind, cpu.GetStopStatus()); }
        const auto trust = HttpTrustStore::Open(locations, workLedger);
        if (!trust.IsSuccess()) { return WorkResult::Failure(kind, trust.GetStatus()); }
        WorkResult next;
        next.kind = kind;
        next.completionStatus = Status::Ok();
        next.continueNetwork = [attempt, sourceId, weak, held, workLedger, limits, trust = *trust.GetValue()](HttpTransport& transport, const WorkContext& network, std::function<void(WorkResult)> complete)
        {
            if (network.IsStopRequested()) { return network.GetStopStatus(); }
            const auto& config = attempt->material->registration;
            auto form = std::make_shared<SensitiveHttpForm>();
            form->lease = held;
            form->encoded.reserve(512 + 3 * (65536 + config.clientId.size()));
            AddField(form->encoded, "grant_type", "refresh_token");
            AddField(form->encoded, "client_id", config.clientId);
            AddField(form->encoded, "f", "json");
            HttpRequest http;
            http.url = config.tokenEndpoint;
            http.allowHttp = config.allowHttpIssuer;
            http.trustStore = trust;
            http.sourceId = sourceId;
            http.form = form;
            http.allowTransportRetry = false;
            http.issueParent = attempt->original;
            http.usesOAuthRefreshGrant = true;
            http.numBodyBytes = std::min<std::uint64_t>(limits.numMetadataBytes, 262144);
            const auto taken = ConnectionAuthAccess::TakeOAuthRefreshToken(*attempt);
            if (!taken.IsSuccess()) { return taken; }
            AddField(form->encoded, "refresh_token", attempt->usedToken);
            auto step = FetchThen(kind, std::move(http), [attempt, weak, workLedger, limits](const Result<HttpResponse>& response, const WorkContext& context)
            {
                return response.IsSuccess() ? AcceptOAuthToken(*response.GetValue(), attempt->material->registration, weak, limits, workLedger, context, attempt) : WorkResult::Failure(kind, response.GetStatus());
            });
            return step.continueNetwork(transport, network, std::move(complete));
        };
        return next;
    };
    const auto accepted = Submit(sessionId, std::move(task));
    if (accepted.IsSuccess()) { attempt->task = *accepted.GetValue(); }
    return accepted;
}
Result<std::shared_ptr<ArcGisOAuthLogin>> RuntimeState::BeginArcGisOAuth(const std::uint64_t sessionId, const ArcGisOAuthRegistration& registration)
{
    using Output = Result<std::shared_ptr<ArcGisOAuthLogin>>;
    if (!IsValidOAuthRegistration(registration))
    {
        return Output::Failure(OAuthError(StatusCode::InvalidArgument, "请提供完整的 OAuth 登记、确切发行操作与资源目标"));
    }
    std::size_t metadata = registration.issuer.size() + registration.authorizationEndpoint.size() + registration.tokenEndpoint.size() + registration.clientId.size() + registration.resourceRoot.size() + registration.authorizationScope.size() + registration.callbackPath.size();
    for (const auto& scope : registration.scopes)
    {
        metadata += scope.url.size() + 256;
    }
    const auto loginReservation = ledger.TryReserve(512 * 1024 + 8 * metadata);
    if (!loginReservation.IsSuccess())
    {
        return Output::Failure(loginReservation.GetStatus());
    }
    const auto publicStorage = ledger.TryReserve(4096 + registration.authorizationEndpoint.size() + 3 * (registration.clientId.size() + registration.callbackPath.size() + registration.authorizationScope.size()));
    if (!publicStorage.IsSuccess())
    {
        return Output::Failure(publicStorage.GetStatus());
    }
    std::uint64_t sourceId = 0;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (closing || lastSourceId == std::numeric_limits<std::uint64_t>::max())
        {
            return Output::Failure(OAuthError(closing ? StatusCode::Closed : StatusCode::IdentityExhausted, "当前不能受理浏览器登录"));
        }
        lastSourceId++;
        sourceId = lastSourceId;
    }
    const auto proof = CreateOAuthProof();
    if (!proof.IsSuccess())
    {
        return Output::Failure(proof.GetStatus());
    }
    const auto opened = OAuthLoopback::Open(registration.loopbackHost, registration.loopbackPort, registration.allowEphemeralPort, registration.callbackPath);
    if (!opened.IsSuccess())
    {
        return Output::Failure(opened.GetStatus());
    }
    const auto listener = *opened.GetValue();
    std::string query;
    AddField(query, "client_id", registration.clientId);
    AddField(query, "response_type", "code");
    AddField(query, "redirect_uri", listener->GetRedirectUri());
    AddField(query, "state", (*proof.GetValue())->state);
    AddField(query, "code_challenge", (*proof.GetValue())->challenge);
    AddField(query, "code_challenge_method", "S256");
    if (!registration.authorizationScope.empty())
    {
        AddField(query, "scope", registration.authorizationScope);
    }
    const auto& endpoint = registration.authorizationEndpoint;
    const char* separator = endpoint.find('?') == std::string::npos ? "?" : (endpoint.back() == '?' || endpoint.back() == '&' || endpoint.back() == ';') ? "" : "&";
    const auto login = std::shared_ptr<ArcGisOAuthLogin>(new ArcGisOAuthLogin(endpoint + separator + query, listener->GetRedirectUri()));
    login->storage = std::make_shared<AllocationLease>(*publicStorage.GetValue());
    WorkRequest work;
    work.kind = kind;
    work.domain = WorkDomain::Control;
    work.browserWait = registration.browserTimeout;
    const std::weak_ptr<RuntimeState> weak = shared_from_this();
    const auto expires = std::chrono::steady_clock::now() + registration.browserTimeout;
    work.startNetwork = [this, weak, registration, sourceId, listener, proof = *proof.GetValue(), expires, held = *loginReservation.GetValue()](HttpTransport&, const WorkContext& wait, std::function<void(WorkResult)> complete)
    {
        pendingBrowserReturns.emplace_back([this, weak, registration, sourceId, listener, proof, expires, held, wait, complete = std::move(complete)]() mutable
                                           {
                                               try
                                               {
                                                   if (wait.IsStopRequested() || std::chrono::steady_clock::now() >= expires)
                                                   {
                                                       listener->Close();
                                                       complete(WorkResult::Failure(kind, wait.IsStopRequested() ? wait.GetStopStatus() : OAuthError(StatusCode::DeadlineExceeded, "等待浏览器授权回传超时")));
                                                       return true;
                                                   }
                                                   const auto code = listener->Poll(proof->state, registration.issuer);
                                                   if (code.GetStatus().GetCode() == StatusCode::NotReady)
                                                   {
                                                       return false;
                                                   }
                                                   if (!code.IsSuccess())
                                                   {
                                                       complete(WorkResult::Failure(kind, code.GetStatus()));
                                                       return true;
                                                   }
                                                   auto form = std::make_shared<SensitiveHttpForm>();
                                                   form->lease = held;
                                                   form->encoded.reserve(512 + 3 * (code.GetValue()->size() + registration.clientId.size() + listener->GetRedirectUri().size() + proof->verifier.size()));
                                                   AddField(form->encoded, "grant_type", "authorization_code");
                                                   AddField(form->encoded, "client_id", registration.clientId);
                                                   AddField(form->encoded, "code", *code.GetValue());
                                                   AddField(form->encoded, "redirect_uri", listener->GetRedirectUri());
                                                   AddField(form->encoded, "code_verifier", proof->verifier);
                                                   AddField(form->encoded, "f", "json");
                                                   WorkResult next;
                                                   next.kind = kind;
                                                   next.completionStatus = Status::Ok();
                                                   next.continueCpu = [weak, registration, sourceId, form, workLedger = ledger, limits = options.budgetLimits, locations = options.resourceLocations](const WorkContext& cpu)
                                                   {
                                                       if (cpu.IsStopRequested())
                                                       {
                                                           return WorkResult::Failure(kind, cpu.GetStopStatus());
                                                       }
                                                       const auto trust = HttpTrustStore::Open(locations, workLedger);
                                                       if (!trust.IsSuccess())
                                                       {
                                                           return WorkResult::Failure(kind, trust.GetStatus());
                                                       }
                                                       HttpRequest http;
                                                       http.url = registration.tokenEndpoint;
                                                       http.allowHttp = registration.allowHttpIssuer;
                                                       http.trustStore = *trust.GetValue();
                                                       http.sourceId = sourceId;
                                                       http.form = form;
                                                       http.allowTransportRetry = false;
                                                       http.numBodyBytes = std::min<std::uint64_t>(limits.numMetadataBytes, 262144);
                                                       return FetchThen(kind, std::move(http), [weak, registration, limits, workLedger](const Result<HttpResponse>& response, const WorkContext& context)
                                                                        {
                                                                            return response.IsSuccess() ? AcceptOAuthToken(*response.GetValue(), registration, weak, limits, workLedger, context) : WorkResult::Failure(kind, response.GetStatus());
                                                                        });
                                                   };
                                                   complete(std::move(next));
                                               }
                                               catch (const std::bad_alloc&)
                                               {
                                                   listener->Close();
                                                   complete(WorkResult::Failure(kind, Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, {})));
                                               }
                                               catch (...)
                                               {
                                                   listener->Close();
                                                   complete(WorkResult::Failure(kind, Status::Error(StatusCode::InternalError, OperationStage::Processing, {})));
                                               }
                                               return true;
                                           });
        return Status::Ok();
    };
    const auto task = Submit(sessionId, std::move(work));
    if (!task.IsSuccess())
    {
        return Output::Failure(task.GetStatus());
    }
    login->task = *task.GetValue();
    return Output::Success(login);
}
}
}
