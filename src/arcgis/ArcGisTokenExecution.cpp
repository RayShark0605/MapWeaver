#include "ArcGisProvider.h"
#include "../http/ConnectionAuth.h"
#include "../service/CatalogDiscovery.h"
#include <algorithm>
#include <chrono>
#include <limits>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

namespace mapweaver
{
namespace detail
{
namespace
{
using TokenTask = Result<std::shared_ptr<TaskHandle>>;
Status InvalidIssuer()
{
    return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "请明确令牌签发地址、资源服务器、绑定及凭据范围");
}
bool IpAddress(const std::string& value)
{
    if (value.empty() || value.size() > 64 || value.find('\0') != std::string::npos)
    {
        return false;
    }
    in_addr ipv4{};
    in6_addr ipv6{};
    return inet_pton(AF_INET, value.c_str(), &ipv4) == 1 || inet_pton(AF_INET6, value.c_str(), &ipv6) == 1;
}
void Field(std::string& form, const char* name, const std::string& value)
{
    if (!form.empty())
    {
        form.push_back('&');
    }
    form.append(name).push_back('=');
    AppendFormComponent(form, value);
}
bool Expiration(const servicejson::Node* node, std::int64_t& value)
{
    if (!node || (node->kind != servicejson::Kind::Number && node->kind != servicejson::Kind::String) || node->value.empty() || node->value.size() > 19)
    {
        return false;
    }
    value = 0;
    for (const char digit : node->value)
    {
        if (digit < '0' || digit > '9' || value > (std::numeric_limits<std::int64_t>::max() - (digit - '0')) / 10)
        {
            return false;
        }
        value = value * 10 + digit - '0';
    }
    return true;
}
struct SecretTree
{
    servicejson::Tree tree;
    ~SecretTree()
    {
        for (auto& node : tree.nodes)
        {
            ClearSecret(node.value);
        }
    }
};
}
bool ArcGisResourceSelectionValid(const std::string& audience, const std::vector<ResourceAccessScope>& scopes, const ArcGisTokenPlacement placement, const bool exchangeOnly)
{
    if ((!exchangeOnly && scopes.empty()) || scopes.size() > 64 || placement < ArcGisTokenPlacement::Authorization || placement > ArcGisTokenPlacement::Query || !ConnectionAuthAccess::AudienceContains(audience, audience))
    {
        return false;
    }
    std::size_t textBytes = 0;
    return std::all_of(scopes.begin(), scopes.end(), [&](const ResourceAccessScope& scope)
    {
        if (scope.url.size() > 65536 || (textBytes += scope.url.size()) > 262144 || scope.role < ServiceRequestRole::Catalog || scope.role > ServiceRequestRole::ImageReference)
        {
            return false;
        }
        return ValidateUrl(scope.url, scope.allowHttpCredentials).IsSuccess() && ConnectionAuthAccess::AudienceContains(audience, scope.url);
    });
}
TokenTask RuntimeState::AcquireArcGisToken(const std::uint64_t sessionId, const ArcGisTokenRequest& request, const std::string& username, const std::string& password)
{
    const auto endpoint = ValidateUrl(request.issuerUrl, request.allowHttpIssuer);
    if (!endpoint.IsSuccess() || request.issuerUrl.find('?') != std::string::npos || username.empty() || username.size() > 65536 || password.size() > 65536 || !IsBasicUtf8(username) || !IsBasicUtf8(password) || (request.kind != ArcGisTokenKind::Server && request.kind != ArcGisTokenKind::Portal) || !ArcGisResourceSelectionValid(request.resourceRoot, request.scopes, request.placement, request.kind == ArcGisTokenKind::Portal))
    {
        return TokenTask::Failure(InvalidIssuer());
    }
    if ((request.binding != ArcGisClientBinding::RequestIp && request.binding != ArcGisClientBinding::Referer && request.binding != ArcGisClientBinding::Ip) || request.bindingValue.size() > 4096 || (request.binding == ArcGisClientBinding::RequestIp && !request.bindingValue.empty()) || (request.binding == ArcGisClientBinding::Referer && !ValidateUrl(request.bindingValue, true).IsSuccess()) || (request.binding == ArcGisClientBinding::Ip && !IpAddress(request.bindingValue)))
    {
        return TokenTask::Failure(InvalidIssuer());
    }
    const auto maxBytes = 4096 + 3 * (username.size() + password.size() + request.bindingValue.size());
    const auto reserved = ledger.TryReserve(maxBytes + 2048);
    if (!reserved.IsSuccess())
    {
        return TokenTask::Failure(reserved.GetStatus());
    }
    auto form = std::make_shared<SensitiveHttpForm>();
    form->lease = *reserved.GetValue();
    form->encoded.reserve(maxBytes);
    Field(form->encoded, "f", "json");
    Field(form->encoded, "username", username);
    Field(form->encoded, "password", password);
    Field(form->encoded, "client", request.binding == ArcGisClientBinding::Referer ? "referer" : request.binding == ArcGisClientBinding::Ip ? "ip" : "requestip");
    if (request.binding != ArcGisClientBinding::RequestIp)
    {
        Field(form->encoded, request.binding == ArcGisClientBinding::Referer ? "referer" : "ip", request.bindingValue);
    }
    if (request.expirationMinutes)
    {
        Field(form->encoded, "expiration", std::to_string(request.expirationMinutes));
    }
    ArcGisTokenInfo info;
    info.kind = request.kind;
    info.issuerUrl = endpoint.GetValue()->value;
    info.resourceRoot = request.resourceRoot;
    info.placement = request.placement;
    info.binding = request.binding;
    info.bindingValue = request.bindingValue;
    return SubmitArcGisTokenForm(sessionId, info.issuerUrl, request.allowHttpIssuer, info, request.scopes, std::move(form), {});
}
TokenTask RuntimeState::ExchangeArcGisToken(const std::uint64_t sessionId, const ArcGisFederationRequest& request, const std::shared_ptr<ConnectionAuthentication>& portal)
{
    const auto endpoint = ValidateUrl(request.portalIssuerUrl, request.allowHttpIssuer);
    if (!endpoint.IsSuccess() || request.portalIssuerUrl.find('?') != std::string::npos || !ArcGisResourceSelectionValid(request.serverUrl, request.scopes, request.placement, false) || !portal || !portal->GetArcGisTokenInfo())
    {
        return TokenTask::Failure(InvalidIssuer());
    }
    const auto reserved = ledger.TryReserve(262144 + 4 * request.serverUrl.size());
    if (!reserved.IsSuccess())
    {
        return TokenTask::Failure(reserved.GetStatus());
    }
    auto form = std::make_shared<SensitiveHttpForm>();
    form->lease = *reserved.GetValue();
    form->encoded.reserve(196608 + 3 * request.serverUrl.size() + 128);
    Field(form->encoded, "f", "json");
    Field(form->encoded, "serverUrl", request.serverUrl);
    const auto authorized = ConnectionAuthAccess::AppendExchangeToken(portal, endpoint.GetValue()->value, ownerIdentity, form->encoded);
    if (!authorized.IsSuccess())
    {
        return TokenTask::Failure(authorized);
    }
    ArcGisTokenInfo info = *portal->GetArcGisTokenInfo();
    info.kind = ArcGisTokenKind::FederatedServer;
    info.resourceRoot = request.serverUrl;
    info.placement = request.placement;
    return SubmitArcGisTokenForm(sessionId, endpoint.GetValue()->value, request.allowHttpIssuer, info, request.scopes, std::move(form), portal);
}
TokenTask RuntimeState::SubmitArcGisTokenForm(const std::uint64_t sessionId, const std::string& endpoint, const bool allowHttp, ArcGisTokenInfo info, std::vector<ResourceAccessScope> scopes, std::shared_ptr<const SensitiveHttpForm> form, std::shared_ptr<ConnectionAuthentication> portal)
{
    std::uint64_t sourceId = 0;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (closing || lastSourceId == std::numeric_limits<std::uint64_t>::max())
        {
            return TokenTask::Failure(Status::Error(closing ? StatusCode::Closed : StatusCode::IdentityExhausted, OperationStage::Admission, "不能受理令牌任务"));
        }
        lastSourceId++;
        sourceId = lastSourceId;
    }
    const auto kind = TaskOutcomeKind::Authentication;
    const std::weak_ptr<RuntimeState> weak = shared_from_this();
    WorkRequest task;
    task.kind = kind;
    if (portal)
    {
        task.resourceIdentities.push_back(portal);
    }
    task.execute = [weak, kind, sourceId, endpoint, allowHttp, info, scopes = std::move(scopes), form, portal, workLedger = ledger, locations = options.resourceLocations, limits = options.budgetLimits](const WorkContext& cpu) mutable
    {
        if (cpu.IsStopRequested()) { return WorkResult::Failure(kind, cpu.GetStopStatus()); }
        const auto trust = HttpTrustStore::Open(locations, workLedger);
        if (!trust.IsSuccess()) { return WorkResult::Failure(kind, trust.GetStatus()); }
        HttpRequest http;
        http.url = endpoint;
        http.allowHttp = allowHttp;
        http.sourceId = sourceId;
        http.trustStore = *trust.GetValue();
        http.numBodyBytes = std::min<std::uint64_t>(limits.numMetadataBytes, 262144);
        http.form = std::move(form);
        http.allowTransportRetry = false;
        // 只监视父身份撤销/到期，不把父身份作为资源 Authorization 交给发行请求。
        http.issueParent = portal;
        return FetchThen(kind, std::move(http), [weak, kind, info, scopes = std::move(scopes), workLedger, limits, portal](const Result<HttpResponse>& response, const WorkContext& context) mutable
        {
            if (!response.IsSuccess()) { return WorkResult::Failure(kind, response.GetStatus()); }
            SecretTree parsed;
            auto& json = parsed.tree;
            const auto read = ArcReadJson(*response.GetValue(), json, workLedger, context, limits);
            if (!read.IsSuccess()) { return WorkResult::Failure(kind, read); }
            const auto& root = json.nodes.front();
            const auto token = json.Field(root, "token"), ssl = json.Field(root, "ssl");
            if (!token || token->kind != servicejson::Kind::String || token->value.empty() || !Expiration(json.Field(root, "expires"), info.expiresUtcMilliseconds) || (ssl && ssl->kind != servicejson::Kind::Boolean))
            {
                return WorkResult::Failure(kind, ArcGisError(StatusCode::UnexpectedResponse, "令牌回复缺少有效的 token、UTC 毫秒到期时间或 SSL 属性"));
            }
            const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            if (info.expiresUtcMilliseconds <= now)
            {
                return WorkResult::Failure(kind, ArcGisError(StatusCode::CredentialExpired, "发行方返回了已经到期的资源令牌"));
            }
            info.httpsOnly = info.httpsOnly || (ssl && ssl->value == "true");
            const auto runtime = weak.lock();
            if (!runtime || context.IsStopRequested()) { return WorkResult::Failure(kind, context.IsStopRequested() ? context.GetStopStatus() : ArcGisError(StatusCode::Closed, "运行时已关闭")); }
            ConnectionAuthSpec access;
            access.method = ResourceAuthMethod::ArcGisToken;
            access.scopes = std::move(scopes);
            const auto created = runtime->CreateConnectionAuthentication(access, token->value, std::make_shared<const ArcGisTokenInfo>(info), portal);
            if (!created.IsSuccess()) { return WorkResult::Failure(kind, created.GetStatus()); }
            WorkResult result;
            result.kind = kind;
            result.completionStatus = Status::Ok();
            result.authentication = *created.GetValue();
            return result;
        });
    };
    return Submit(sessionId, std::move(task));
}
}
}
