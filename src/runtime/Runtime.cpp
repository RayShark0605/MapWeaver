#include <mapweaver/Runtime.h>
#include "RuntimeState.h"
#include "../http/ConnectionAuth.h"
#include <algorithm>

namespace mapweaver
{
Runtime::Runtime(std::shared_ptr<detail::RuntimeState> state)
    : state(std::move(state))
{
}
Runtime::~Runtime()
{
    state->Close();
}
Result<std::shared_ptr<Runtime>> Runtime::Create(const RuntimeOptions& options)
{
    const auto created = detail::RuntimeState::Create(options);
    if (!created.IsSuccess())
    {
        return Result<std::shared_ptr<Runtime>>::Failure(created.GetStatus());
    }
    try
    {
        return Result<std::shared_ptr<Runtime>>::Success(std::shared_ptr<Runtime>(new Runtime(*created.GetValue())));
    }
    catch (...)
    {
        (*created.GetValue())->Close();
        throw;
    }
}
Result<std::shared_ptr<MapSession>> Runtime::CreateMapSession()
{
    return state->CreateMapSession();
}
Status Runtime::SetProxyOptions(const ProxyOptions& options)
{
    return state->SetProxyOptions(options);
}
Result<std::shared_ptr<ConnectionAuthentication>> Runtime::CreateConnectionAuthentication(const ConnectionAuthSpec& spec, const std::string& secret)
{
    if (spec.method == ResourceAuthMethod::Basic || spec.method == ResourceAuthMethod::ArcGisToken)
    {
        return Result<std::shared_ptr<ConnectionAuthentication>>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "请使用该身份类型的专用创建入口"));
    }
    return state->CreateConnectionAuthentication(spec, secret);
}
Result<std::shared_ptr<ConnectionAuthentication>> Runtime::CreateBasicConnectionAuthentication(const ConnectionAuthSpec& spec, const std::string& username, const std::string& password)
{
    return state->CreateBasicConnectionAuthentication(spec, username, password);
}
Result<std::shared_ptr<ConnectionAuthentication>> detail::RuntimeState::CreateBasicConnectionAuthentication(const ConnectionAuthSpec& spec, const std::string& username, const std::string& password)
{
    if (spec.method != ResourceAuthMethod::Basic || username.empty() || username.size() > 65535 || password.size() > 65535 || username.size() + password.size() + 1 > 65536 || username.find(':') != std::string::npos)
    {
        return Result<std::shared_ptr<ConnectionAuthentication>>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "Basic 用户名、密码长度或身份类型无效"));
    }
    std::string input;
    input.reserve(username.size() + 1 + password.size());
    input.append(username).push_back(':');
    input.append(password);
    const auto result = CreateConnectionAuthentication(spec, input);
    detail::ClearSecret(input);
    return result;
}
Result<std::shared_ptr<ConnectionAuthentication>> Runtime::ImportArcGisToken(const ArcGisTokenInfo& info, const std::vector<ResourceAccessScope>& scopes, const std::string& token)
{
    if (info.kind != ArcGisTokenKind::Provided)
    {
        return Result<std::shared_ptr<ConnectionAuthentication>>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "手工令牌不可冒充发行或交换的结果"));
    }
    ConnectionAuthSpec spec;
    spec.method = ResourceAuthMethod::ArcGisToken;
    spec.scopes = scopes;
    return state->CreateConnectionAuthentication(spec, token, std::make_shared<const ArcGisTokenInfo>(info));
}
Result<std::shared_ptr<ConnectionAuthentication>> detail::RuntimeState::CreateConnectionAuthentication(const ConnectionAuthSpec& spec, const std::string& secret, std::shared_ptr<const ArcGisTokenInfo> token, std::shared_ptr<ConnectionAuthentication> issueParent)
{
    const std::lock_guard<std::mutex> lock(mutex);
    if (closing)
    {
        return Result<std::shared_ptr<ConnectionAuthentication>>::Failure(Status::Error(StatusCode::Closed, OperationStage::Admission, "运行时已关闭"));
    }
    connectionIdentities.erase(std::remove_if(connectionIdentities.begin(), connectionIdentities.end(), [](const std::weak_ptr<ConnectionAuthentication>& weak)
    {
        const auto identity = weak.lock();
        return !identity || identity->IsRevoked();
    }), connectionIdentities.end());
    if (connectionIdentities.size() >= options.budgetLimits.numPlanUnits)
    {
        return Result<std::shared_ptr<ConnectionAuthentication>>::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Admission, "活动连接身份数量达到预算"));
    }
    const auto created = ConnectionAuthAccess::Create(spec, secret, ledger, ownerIdentity, authPublication, std::move(token), std::move(issueParent));
    if (created.IsSuccess())
    {
        connectionIdentities.push_back(*created.GetValue());
    }
    return created;
}
ProxyOptions Runtime::GetProxyOptions() const
{
    return state->GetProxyOptions();
}
std::shared_ptr<CloseHandle> Runtime::Close()
{
    return state->Close();
}
Result<std::shared_ptr<const LayerSource>> Runtime::CreateLayerSource(const WmsLayerSelection& selection)
{
    return state->CreateLayerSource(selection);
}
Result<std::shared_ptr<const LayerSource>> Runtime::CreateLayerSource(const ArcGisLayerSelection& selection)
{
    return state->CreateLayerSource(selection);
}
Result<std::shared_ptr<const LayerSource>> Runtime::CreateLayerSource(const XyzSourceSpec& spec)
{
    return state->CreateLayerSource(spec);
}
Result<std::shared_ptr<const LayerSource>> Runtime::CreateLayerSource(const WmtsLayerSelection& selection)
{
    return state->CreateLayerSource(selection);
}
} // namespace mapweaver
