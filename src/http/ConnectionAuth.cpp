#include "ConnectionAuth.h"
#include "../arcgis/OAuthRefreshMaterial.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>

namespace mapweaver
{
namespace detail
{
namespace
{
using Fields = std::vector<std::pair<std::string, std::string>>;
struct Scope
{
    std::string origin, path;
    Fields fields;
    ServiceRequestRole role;
    bool subtree;
};
std::string LowerAscii(std::string text)
{
    for (auto& character : text)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return text;
}
std::string Origin(const ValidatedUrl& url)
{
    const std::string defaultPort = url.isHttps ? ":443" : ":80";
    const auto& origin = url.origin;
    return origin.size() > defaultPort.size() && origin.compare(origin.size() - defaultPort.size(), defaultPort.size(), defaultPort) == 0 ? origin.substr(0, origin.size() - defaultPort.size()) : origin;
}
int Hex(const char character)
{
    if (character >= '0' && character <= '9')
    {
        return character - '0';
    }
    if (character >= 'A' && character <= 'F')
    {
        return character - 'A' + 10;
    }
    return character >= 'a' && character <= 'f' ? character - 'a' + 10 : -1;
}
bool Decode(const std::string& raw, const bool path, std::string& result)
{
    result.clear();
    for (std::size_t index = 0; index < raw.size(); index++)
    {
        unsigned char character = static_cast<unsigned char>(raw[index]);
        if (character == '%')
        {
            if (index + 2 >= raw.size() || Hex(raw[index + 1]) < 0 || Hex(raw[index + 2]) < 0)
            {
                return false;
            }
            character = static_cast<unsigned char>(16 * Hex(raw[index + 1]) + Hex(raw[index + 2]));
            index += 2;
            if (path && (character == '/' || character == '%' || character == '?' || character == '#'))
            {
                return false;
            }
        }
        else if (!path && character == '+')
        {
            character = ' ';
        }
        if (character < 32 || character == 127 || (path && (character == '\\' || character == ';')))
        {
            return false;
        }
        result.push_back(static_cast<char>(character));
    }
    return true;
}
bool ReadTarget(const ValidatedUrl& url, std::string& path, Fields& fields)
{
    const auto question = url.pathAndQuery.find('?');
    if (!Decode(url.pathAndQuery.substr(0, question), true, path) || path.empty() || path.front() != '/' || path.find("//") != std::string::npos)
    {
        return false;
    }
    for (std::size_t start = 1; start < path.size();)
    {
        const auto slash = path.find('/', start);
        const auto length = slash == std::string::npos ? path.size() - start : slash - start;
        if ((length == 1 && path[start] == '.') || (length == 2 && path.compare(start, 2, "..") == 0))
        {
            return false;
        }
        if (slash == std::string::npos)
        {
            break;
        }
        start = slash + 1;
    }
    if (question == std::string::npos)
    {
        return true;
    }
    for (std::size_t start = question + 1; start < url.pathAndQuery.size();)
    {
        const auto delimiter = url.pathAndQuery.find('&', start);
        const auto item = url.pathAndQuery.substr(start, delimiter == std::string::npos ? std::string::npos : delimiter - start);
        const auto equals = item.find('=');
        std::string name, value;
        if (fields.size() >= 256 || !Decode(item.substr(0, equals), false, name) || !Decode(equals == std::string::npos ? std::string() : item.substr(equals + 1), false, value))
        {
            return false;
        }
        fields.emplace_back(std::move(name), std::move(value));
        if (delimiter == std::string::npos)
        {
            break;
        }
        start = delimiter + 1;
    }
    return true;
}
bool ValidRole(const ServiceRequestRole role)
{
    return role == ServiceRequestRole::Catalog || role == ServiceRequestRole::Map || role == ServiceRequestRole::Tile || role == ServiceRequestRole::Identify || role == ServiceRequestRole::ImageReference;
}
bool KeyHeader(const std::string& field)
{
    const auto name = LowerAscii(field);
    return name == "x-api-key" || name == "api-key" || name == "apikey" || name == "x-goog-api-key" || name == "ocp-apim-subscription-key";
}
bool QueryKeyName(const std::string& field)
{
    const auto name = LowerAscii(field);
    return name == "key" || name == "api_key" || name == "api-key" || name == "apikey" || name == "tk" || name == "access_key" || name == "subscription-key";
}
bool HasInlineQueryKey(const ValidatedUrl& target, const std::string& field)
{
    const auto query = target.pathAndQuery.find('?');
    if (query == std::string::npos)
    {
        return false;
    }
    const auto name = LowerAscii(field);
    for (std::size_t cursor = query + 1; cursor < target.pathAndQuery.size();)
    {
        const auto delimiter = target.pathAndQuery.find_first_of("&;", cursor);
        const auto end = delimiter == std::string::npos ? target.pathAndQuery.size() : delimiter;
        const auto equals = target.pathAndQuery.find('=', cursor);
        std::string key;
        if (Decode(target.pathAndQuery.substr(cursor, std::min(end, equals) - cursor), false, key) && LowerAscii(key) == name)
        {
            return true;
        }
        cursor = end + 1;
    }
    return false;
}
Status Denied()
{
    return Status::Error(StatusCode::CredentialTargetRejected, OperationStage::Admission, "此连接未授权向该操作地址发送凭据");
}
}
void ClearSecret(std::string& text) noexcept
{
    if (!text.empty())
    {
        volatile char* data = &text[0];
        for (std::size_t index = 0; index < text.size(); index++)
        {
            data[index] = 0;
        }
    }
    text.clear();
}
void AppendFormComponent(std::string& output, const std::string& value)
{
    AppendUriComponent(output, value);
}
struct ConnectionAuthRecord
{
    AllocationLease lease;
    std::shared_ptr<const void> owner;
    std::shared_ptr<std::mutex> publication;
    std::shared_ptr<const ArcGisTokenInfo> token;
    std::shared_ptr<ConnectionAuthentication> issueParent;
    std::shared_ptr<OAuthRefreshMaterial> oauthRefresh;
    std::weak_ptr<OAuthRenewal> pendingOAuth;
    std::shared_ptr<ConnectionAuthentication> renewed; ///< 仅用 atomic_load/store 访问；续期仍需本连接未撤销，替换而不积累链。
    std::vector<Scope> scopes;
    std::string headerPrefix, secret, queryName;
    ResourceAuthMethod method = ResourceAuthMethod::Bearer;
    BasicDefaultCharset basicFallback = BasicDefaultCharset::Utf8;
    std::string realm;
    bool hasRealm = false;
    std::atomic<bool> revoked{false};
    std::mutex mutex;
    ~ConnectionAuthRecord()
    {
        ClearSecret(secret);
    }
};
Result<std::shared_ptr<ConnectionAuthentication>> ConnectionAuthAccess::Create(const ConnectionAuthSpec& spec, const std::string& secret, BudgetLedger ledger, const std::shared_ptr<const void>& owner, const std::shared_ptr<std::mutex>& publication, std::shared_ptr<const ArcGisTokenInfo> token, std::shared_ptr<ConnectionAuthentication> issueParent)
{
    using Output = Result<std::shared_ptr<ConnectionAuthentication>>;
    const auto invalid = [] { return Output::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "资源凭据、头名称或目标授权无效")); };
    if (!owner || secret.empty() || secret.size() > 65536 || (spec.scopes.empty() && !(token && token->kind == ArcGisTokenKind::Portal)) || spec.scopes.size() > 64 || spec.headerName.size() > 128 || spec.basicRealm.size() > 1024 || spec.queryName.size() > 128 || (spec.method != ResourceAuthMethod::ApiKeyQuery && !spec.queryName.empty()) || (spec.method == ResourceAuthMethod::ArcGisToken) != static_cast<bool>(token))
    {
        return invalid();
    }
    if (spec.method == ResourceAuthMethod::Basic)
    {
        if (!spec.headerName.empty() || !IsBasicUtf8(secret) || !IsBasicUtf8(spec.basicRealm) || (spec.basicDefaultCharset != BasicDefaultCharset::Utf8 && spec.basicDefaultCharset != BasicDefaultCharset::Latin1))
        {
            return invalid();
        }
    }
    else if (!spec.basicRealm.empty() || spec.basicDefaultCharset != BasicDefaultCharset::Utf8)
    {
        return invalid();
    }
    else if (spec.method == ResourceAuthMethod::ArcGisToken)
    {
        const bool bindingValid = token->kind == ArcGisTokenKind::UserOAuth ? token->binding == ArcGisClientBinding::NotApplicable && token->bindingValue.empty() : token->binding >= ArcGisClientBinding::RequestIp && token->binding <= ArcGisClientBinding::Ip;
        if (!spec.headerName.empty() || token->resourceRoot.empty() || !AudienceContains(token->resourceRoot, token->resourceRoot) || token->expiresUtcMilliseconds < 0 || token->placement < ArcGisTokenPlacement::Authorization || token->placement > ArcGisTokenPlacement::Query || !bindingValid || token->bindingValue.size() > 4096 || (token->binding == ArcGisClientBinding::Referer && !ValidateUrl(token->bindingValue, true).IsSuccess()) || (token->binding == ArcGisClientBinding::RequestIp && !token->bindingValue.empty()) || std::any_of(secret.begin(), secret.end(), [](const unsigned char character) { return character < 33 || character > 126; }))
        {
            return invalid();
        }
    }
    else if (spec.method == ResourceAuthMethod::ApiKeyQuery)
    {
        if (!spec.headerName.empty() || !QueryKeyName(spec.queryName) || !IsBasicUtf8(secret))
        {
            return invalid();
        }
    }
    else if (std::any_of(secret.begin(), secret.end(), [](const unsigned char character) { return character < 33 || character > 126; }))
    {
        return invalid();
    }
    else if (spec.method == ResourceAuthMethod::Bearer)
    {
        if (!spec.headerName.empty() || secret.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~+/=") != std::string::npos || secret.front() == '=')
        {
            return invalid();
        }
        const auto padding = secret.find('=');
        if (padding != std::string::npos && secret.find_first_not_of('=', padding) != std::string::npos)
        {
            return invalid();
        }
    }
    else if (spec.method != ResourceAuthMethod::ApiKeyHeader || !KeyHeader(spec.headerName))
    {
        return invalid();
    }
    std::uint64_t bytes = secret.size();
    for (const auto& scope : spec.scopes)
    {
        if (scope.url.empty() || scope.url.size() > 65536 || (bytes += scope.url.size()) > 262144 || !ValidRole(scope.role))
        {
            return invalid();
        }
    }
    const auto reservation = ledger.TryReserve(4096 + 10 * bytes + 2048 * spec.scopes.size());
    if (!reservation.IsSuccess())
    {
        return Output::Failure(reservation.GetStatus());
    }
    auto record = std::make_shared<ConnectionAuthRecord>();
    record->lease = *reservation.GetValue();
    record->owner = owner;
    record->publication = publication;
    record->method = spec.method;
    record->token = std::move(token);
    record->issueParent = std::move(issueParent);
    record->basicFallback = spec.basicDefaultCharset;
    record->hasRealm = !spec.basicRealm.empty();
    record->realm = spec.basicRealm;
    record->queryName = spec.queryName;
    record->headerPrefix = spec.method == ResourceAuthMethod::Bearer || (record->token && record->token->placement == ArcGisTokenPlacement::Authorization) ? "Authorization: Bearer " : record->token && record->token->placement == ArcGisTokenPlacement::EsriAuthorization ? "X-Esri-Authorization: Bearer " : spec.headerName + ": ";
    if (record->token && record->token->placement == ArcGisTokenPlacement::Query)
    {
        record->queryName = "token";
    }
    for (const auto& entry : spec.scopes)
    {
        const auto url = ValidateUrl(entry.url, entry.allowHttpCredentials);
        Scope scope;
        if (!url.IsSuccess() || !ReadTarget(*url.GetValue(), scope.path, scope.fields) || scope.fields.size() > 16 || (record->token && !AudienceContains(record->token->resourceRoot, entry.url)))
        {
            return invalid();
        }
        for (const auto& field : scope.fields)
        {
            if (field.first.empty() || (!spec.queryName.empty() && LowerAscii(field.first) == LowerAscii(spec.queryName)) || std::count_if(scope.fields.begin(), scope.fields.end(), [&](const auto& other) { return LowerAscii(other.first) == LowerAscii(field.first); }) != 1)
            {
                return invalid();
            }
        }
        scope.origin = Origin(*url.GetValue());
        scope.role = entry.role;
        scope.subtree = entry.includeDescendants;
        if (scope.subtree && scope.path.size() > 1 && scope.path.back() == '/')
        {
            scope.path.pop_back();
        }
        record->scopes.push_back(std::move(scope));
    }
    record->secret = secret;
    return Output::Success(std::shared_ptr<ConnectionAuthentication>(new ConnectionAuthentication(std::move(record))));
}
bool ConnectionAuthAccess::BelongsTo(const std::shared_ptr<ConnectionAuthentication>& auth, const std::shared_ptr<const void>& owner) noexcept
{
    return !auth || auth->record->owner == owner;
}
Status ConnectionAuthAccess::SetOAuthRefresh(const std::shared_ptr<ConnectionAuthentication>& identity, std::shared_ptr<OAuthRefreshMaterial> material)
{
    if (!identity || !material)
    {
        return Denied();
    }
    const std::lock_guard<std::mutex> lock(identity->record->mutex);
    const auto info = std::atomic_load(&identity->record->token);
    if (identity->IsRevoked() || identity->record->oauthRefresh || !info || info->kind != ArcGisTokenKind::UserOAuth)
    {
        return Denied();
    }
    identity->record->oauthRefresh = std::move(material);
    return Status::Ok();
}
Result<std::shared_ptr<OAuthRenewal>> ConnectionAuthAccess::ReserveOAuthRenewal(const std::shared_ptr<ConnectionAuthentication>& identity, const std::uint64_t sessionId, std::shared_ptr<TaskHandle>& existing)
{
    using Output = Result<std::shared_ptr<OAuthRenewal>>;
    if (!identity) { return Output::Failure(Denied()); }
    auto& record = *identity->record;
    const std::lock_guard<std::mutex> lock(record.mutex);
    if (identity->IsRevoked())
    {
        return Output::Failure(Status::Error(StatusCode::CredentialRevoked, OperationStage::Admission, "连接的 OAuth 授权已撤销"));
    }
    const auto info = std::atomic_load(&record.token);
    if (!info || info->kind != ArcGisTokenKind::UserOAuth) { return Output::Failure(Denied()); }
    if (const auto pending = record.pendingOAuth.lock())
    {
        if (pending->sessionId == sessionId && (existing = pending->task.lock()))
        {
            return Output::Success(pending);
        }
        return Output::Failure(Status::Error(StatusCode::NotReady, OperationStage::Admission, "此 OAuth 身份已有续期任务"));
    }
    if (!record.oauthRefresh || record.oauthRefresh->token.empty())
    {
        return Output::Failure(Status::Error(StatusCode::CredentialExpired, OperationStage::Admission, "此连接没有可用的 OAuth 刷新授权，需要重新登录"));
    }
    const auto attempt = std::make_shared<OAuthRenewal>();
    attempt->original = identity;
    attempt->material = record.oauthRefresh;
    attempt->sessionId = sessionId;
    record.pendingOAuth = attempt;
    return Output::Success(attempt);
}
Status ConnectionAuthAccess::TakeOAuthRefreshToken(OAuthRenewal& renewal)
{
    auto& record = *renewal.original->record;
    const std::lock_guard<std::mutex> lock(record.mutex);
    if (renewal.original->IsRevoked())
    {
        return Status::Error(StatusCode::CredentialRevoked, OperationStage::Admission, "连接的 OAuth 授权已撤销");
    }
    if (record.pendingOAuth.lock().get() != &renewal || record.oauthRefresh != renewal.material || !renewal.usedToken.empty() || renewal.material->token.empty()) { return Denied(); }
    renewal.usedToken.swap(renewal.material->token);
    return Status::Ok();
}
Status ConnectionAuthAccess::PublishOAuthRenewal(const OAuthRenewal& renewal, ConnectionAuthentication& replacement)
{
    auto& record = *renewal.original->record;
    auto& fresh = *replacement.record;
    if (&record == &fresh || record.owner != fresh.owner) { return Denied(); }
    const std::lock_guard<std::mutex> lock(record.mutex);
    const std::lock_guard<std::mutex> freshLock(fresh.mutex);
    const auto previous = std::atomic_load(&record.token);
    const auto next = std::atomic_load(&fresh.token);
    if (renewal.original->IsRevoked() || replacement.IsRevoked() || replacement.IsExpired() || record.pendingOAuth.lock().get() != &renewal || record.oauthRefresh != renewal.material || !previous || !next || previous->kind != ArcGisTokenKind::UserOAuth || next->kind != previous->kind || previous->issuerUrl != next->issuerUrl || previous->resourceRoot != next->resourceRoot || previous->placement != next->placement || (previous->httpsOnly && !next->httpsOnly) || !fresh.oauthRefresh)
    {
        return Denied();
    }
    // replacement 从原登记及新响应建立，从未交给调用者。原句柄、地图实例和权限范围均不替换。
    ClearSecret(record.secret);
    record.secret.swap(fresh.secret);
    std::swap(record.lease, fresh.lease);
    record.oauthRefresh = std::move(fresh.oauthRefresh);
    std::atomic_store(&record.token, next);
    record.pendingOAuth.reset();
    return Status::Ok();
}
bool ConnectionAuthAccess::HasInlineKey(const std::shared_ptr<ConnectionAuthentication>& auth, const std::string& address)
{
    if (!auth || auth->record->queryName.empty() || address.find('?') == std::string::npos)
    {
        return false;
    }
    ValidatedUrl descriptor;
    descriptor.pathAndQuery = address;
    return HasInlineQueryKey(descriptor, auth->record->queryName);
}
bool ConnectionAuthAccess::AudienceContains(const std::string& root, const std::string& address)
{
    const auto a = ValidateUrl(root, true), b = ValidateUrl(address, true);
    if (!a.IsSuccess() || !b.IsSuccess() || root.find('?') != std::string::npos || Origin(*a.GetValue()) != Origin(*b.GetValue()))
    {
        return false;
    }
    std::string prefix, path;
    Fields ignored;
    if (!ReadTarget(*a.GetValue(), prefix, ignored) || !ReadTarget(*b.GetValue(), path, ignored))
    {
        return false;
    }
    if (prefix.size() > 1 && prefix.back() == '/') { prefix.pop_back(); }
    return prefix == "/" || path == prefix || (path.size() > prefix.size() && path.compare(0, prefix.size(), prefix) == 0 && path[prefix.size()] == '/');
}
Status ConnectionAuthAccess::AppendExchangeToken(const std::shared_ptr<ConnectionAuthentication>& portal, const std::string& issuer, const std::shared_ptr<const void>& owner, std::string& form)
{
    if (!portal || !BelongsTo(portal, owner))
    {
        return Denied();
    }
    const auto& record = *portal->record;
    const auto current = std::atomic_load(&record.renewed);
    if (current && !record.revoked.load())
    {
        return AppendExchangeToken(current, issuer, owner, form);
    }
    const std::lock_guard<std::mutex> lock(portal->record->mutex);
    if (portal->IsRevoked() || portal->IsExpired() || !record.token || record.token->kind != ArcGisTokenKind::Portal || record.token->issuerUrl != issuer || (record.token->httpsOnly && issuer.compare(0, 8, "https://") != 0))
    {
        return Denied();
    }
    form.append("&token=");
    AppendUriComponent(form, record.secret);
    return Status::Ok();
}
bool ConnectionAuthAccess::ChooseOffer(const ConnectionAuthentication& auth, const std::vector<std::string>& headers, BasicOffer& offer)
{
    auto& record = *auth.record;
    const std::lock_guard<std::mutex> lock(record.mutex);
    if (auth.IsRevoked() || record.method != ResourceAuthMethod::Basic || !SelectBasicOffer(headers, record.realm, offer) || (record.hasRealm && record.realm != offer.realm))
    {
        return false;
    }
    record.realm = offer.realm;
    record.hasRealm = true;
    return true;
}
Status ConnectionAuthAccess::ProtectArcToken(const ConnectionAuthentication& auth, const std::function<Status(const ArcGisTokenInfo&, const std::string&)>& protect)
{
    auto& record = *auth.record;
    const auto current = std::atomic_load(&record.renewed);
    if (current && !record.revoked.load())
    {
        return ProtectArcToken(*current, protect);
    }
    const std::lock_guard<std::mutex> lock(record.mutex);
    if (auth.IsRevoked() || auth.IsExpired() || !record.token || record.token->kind == ArcGisTokenKind::UserOAuth || !protect)
    {
        return Denied();
    }
    return protect(*record.token, record.secret);
}
Status ConnectionAuthAccess::ProtectOAuth(const ConnectionAuthentication& identity, const ArcGisOAuthRegistration& expected, const std::function<Status(const ArcGisTokenInfo&, const std::string&, const std::string&)>& protect)
{
    const auto& record = *identity.record;
    const std::lock_guard<std::mutex> lock(identity.record->mutex);
    const auto info = std::atomic_load(&record.token);
    if (!protect || identity.IsRevoked() || !info || info->kind != ArcGisTokenKind::UserOAuth || !record.oauthRefresh) { return Denied(); }
    const auto& saved = record.oauthRefresh->registration;
    const auto sameScope = [](const ResourceAccessScope& left, const ResourceAccessScope& right)
    {
        return left.url == right.url && left.role == right.role && left.includeDescendants == right.includeDescendants && left.allowHttpCredentials == right.allowHttpCredentials;
    };
    if (saved.issuer != expected.issuer || saved.clientId != expected.clientId || saved.authorizationEndpoint != expected.authorizationEndpoint || saved.tokenEndpoint != expected.tokenEndpoint || saved.authorizationScope != expected.authorizationScope || saved.loopbackHost != expected.loopbackHost || saved.loopbackPort != expected.loopbackPort || saved.allowEphemeralPort != expected.allowEphemeralPort || saved.callbackPath != expected.callbackPath || saved.resourceRoot != expected.resourceRoot || saved.placement != expected.placement || saved.allowHttpIssuer != expected.allowHttpIssuer || saved.scopes.size() != expected.scopes.size() || !std::equal(saved.scopes.begin(), saved.scopes.end(), expected.scopes.begin(), sameScope))
    {
        return Denied();
    }
    return protect(*info, record.secret, record.oauthRefresh->token);
}
Status ConnectionAuthAccess::AdoptRenewedArcToken(ConnectionAuthentication& original, const std::shared_ptr<ConnectionAuthentication>& renewed)
{
    if (!renewed || renewed.get() == &original || original.record->owner != renewed->record->owner || std::atomic_load(&renewed->record->renewed))
    {
        return Denied();
    }
    auto& record = *original.record;
    const auto& fresh = *renewed->record;
    const std::lock_guard<std::mutex> gate(*record.publication);
    const std::lock_guard<std::mutex> lock(record.mutex);
    if (original.IsRevoked() || !original.IsExpired() || renewed->IsRevoked() || renewed->IsExpired() || !record.token || !fresh.token || record.token->kind == ArcGisTokenKind::UserOAuth || fresh.token->kind == ArcGisTokenKind::UserOAuth || record.token->issuerUrl != fresh.token->issuerUrl || record.token->resourceRoot != fresh.token->resourceRoot || record.token->placement != fresh.token->placement || record.token->binding != fresh.token->binding || record.token->bindingValue != fresh.token->bindingValue || (record.token->httpsOnly && !fresh.token->httpsOnly) || record.scopes.size() != fresh.scopes.size())
    {
        return Denied();
    }
    for (std::size_t index = 0; index < record.scopes.size(); index++)
    {
        const auto& oldScope = record.scopes[index];
        const auto& newScope = fresh.scopes[index];
        if (oldScope.role != newScope.role || oldScope.origin != newScope.origin || oldScope.path != newScope.path || oldScope.subtree != newScope.subtree || oldScope.fields != newScope.fields)
        {
            return Denied();
        }
    }
    ClearSecret(record.secret);
    std::atomic_store(&record.renewed, renewed);
    return Status::Ok();
}
Status ConnectionAuthAccess::Prepare(const ConnectionAuthentication& auth, const ValidatedUrl& target, const ServiceRequestRole role, const BasicOffer* offer, std::string& header, std::string& basicUserPass, bool& needsBasic, std::string& wireUrl, std::string& referer)
{
    ClearSecret(wireUrl);
    referer.clear();
    ClearSecret(header);
    ClearSecret(basicUserPass);
    needsBasic = false;
    const auto& record = *auth.record;
    if (auth.IsRevoked())
    {
        return Status::Error(StatusCode::CredentialRevoked, OperationStage::Admission, "此连接身份已撤销");
    }
    const auto current = std::atomic_load(&record.renewed);
    if (current)
    {
        return Prepare(*current, target, role, offer, header, basicUserPass, needsBasic, wireUrl, referer);
    }
    if (auth.IsExpired())
    {
        return Status::Error(StatusCode::CredentialExpired, OperationStage::Admission, "资源令牌已到期，请重新登录");
    }
    if (!record.queryName.empty() && HasInlineQueryKey(target, record.queryName))
    {
        return Status::Error(StatusCode::CredentialTargetRejected, OperationStage::Validation, "原地址已包含所选的密钥参数，不重复授权或改写");
    }
    if (std::none_of(record.scopes.begin(), record.scopes.end(), [&](const Scope& scope) { return scope.role == role; }))
    {
        return Status::Ok();
    }
    std::string path;
    Fields fields;
    if (!ReadTarget(target, path, fields))
    {
        return Denied();
    }
    const auto origin = Origin(target);
    const auto accessInfo = std::atomic_load(&record.token);
    if (accessInfo && ((accessInfo->httpsOnly && !target.isHttps) || !AudienceContains(accessInfo->resourceRoot, target.value)))
    {
        return Denied();
    }
    for (const auto& scope : record.scopes)
    {
        if (scope.role != role || scope.origin != origin || (scope.path != path && !(scope.subtree && (scope.path == "/" || (path.size() > scope.path.size() && path.compare(0, scope.path.size(), scope.path) == 0 && path[scope.path.size()] == '/')))))
        {
            continue;
        }
        const bool matches = std::all_of(scope.fields.begin(), scope.fields.end(), [&](const auto& required)
        {
            const auto name = LowerAscii(required.first);
            return std::count_if(fields.begin(), fields.end(), [&](const auto& item) { return LowerAscii(item.first) == name; }) == 1 && std::find(fields.begin(), fields.end(), required) != fields.end();
        });
        if (!matches)
        {
            continue;
        }
        const std::lock_guard<std::mutex> lock(auth.record->mutex);
        if (auth.IsRevoked())
        {
            return Status::Error(StatusCode::CredentialRevoked, OperationStage::Admission, "此连接身份已撤销");
        }
        if (record.token && record.token->httpsOnly && !target.isHttps) { return Denied(); }
        if (record.token && record.token->binding == ArcGisClientBinding::Referer)
        {
            referer = record.token->bindingValue;
        }
        if (record.method == ResourceAuthMethod::Basic)
        {
            needsBasic = !offer;
            if (offer && (!record.hasRealm || record.realm != offer->realm || !EncodeBasicInput(record.secret, offer->utf8 || record.basicFallback == BasicDefaultCharset::Utf8, offer->utf8, basicUserPass)))
            {
                ClearSecret(basicUserPass);
                return Status::Error(StatusCode::OriginAuthenticationFailed, OperationStage::Admission, "认证域不匹配，或凭据不能用所选编码表示；未发送");
            }
        }
        else if (!record.queryName.empty())
        {
            std::size_t required = target.value.size() + record.queryName.size() + 2;
            for (const unsigned char character : record.secret)
            {
                required += ((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') || character == '-' || character == '_' || character == '.' || character == '~') ? 1 : 3;
            }
            if (required > 65536)
            {
                return Status::Error(StatusCode::ResourceExhausted, OperationStage::Admission, "带密钥的请求超过地址上限");
            }
            wireUrl.reserve(required);
            wireUrl.assign(target.value);
            if (target.value.find('?') == std::string::npos)
            {
                wireUrl.push_back('?');
            }
            else if (target.value.back() != '?' && target.value.back() != '&')
            {
                wireUrl.push_back('&');
            }
            wireUrl.append(record.queryName).push_back('=');
            AppendUriComponent(wireUrl, record.secret);
        }
        else
        {
            header = record.headerPrefix + record.secret;
        }
        return Status::Ok();
    }
    return Denied();
}
}
ConnectionAuthentication::ConnectionAuthentication(std::shared_ptr<detail::ConnectionAuthRecord> record)
    : record(std::move(record))
{
}
void ConnectionAuthentication::Revoke() noexcept
{
    std::shared_ptr<ConnectionAuthentication> current;
    {
        const std::lock_guard<std::mutex> gate(*record->publication);
        const std::lock_guard<std::mutex> lock(record->mutex);
        record->revoked.store(true);
        detail::ClearSecret(record->secret);
        if (record->oauthRefresh) { detail::ClearSecret(record->oauthRefresh->token); }
        record->oauthRefresh.reset();
        current = std::atomic_exchange(&record->renewed, std::shared_ptr<ConnectionAuthentication>());
    }
    if (current) { current->Revoke(); }
}
bool ConnectionAuthentication::IsRevoked() const noexcept
{
    const auto current = std::atomic_load(&record->renewed);
    return record->revoked.load() || (current ? current->IsRevoked() : record->issueParent && record->issueParent->IsRevoked());
}
bool ConnectionAuthentication::IsExpired() const noexcept
{
    const auto current = std::atomic_load(&record->renewed);
    if (current) { return current->IsExpired(); }
    const auto info = std::atomic_load(&record->token);
    if (!info || !info->expiresUtcMilliseconds)
    {
        return false;
    }
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    return now >= info->expiresUtcMilliseconds;
}
bool ConnectionAuthentication::HasOAuthRefreshGrant() const noexcept
{
    const std::lock_guard<std::mutex> lock(record->mutex);
    return !IsRevoked() && record->oauthRefresh && !record->oauthRefresh->token.empty();
}
std::shared_ptr<const ArcGisTokenInfo> ConnectionAuthentication::GetArcGisTokenInfo() const noexcept
{
    const auto current = std::atomic_load(&record->renewed);
    return current ? current->GetArcGisTokenInfo() : std::atomic_load(&record->token);
}
}
