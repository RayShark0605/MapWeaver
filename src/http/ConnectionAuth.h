#pragma once

#include "UrlPolicy.h"
#include "BasicAuthentication.h"
#include "../budget/BudgetLedger.h"
#include <mapweaver/ConnectionAuthentication.h>
#include <mapweaver/ArcGisToken.h>
#include <mapweaver/ArcGisOAuth.h>
#include <mutex>
#include <functional>

namespace mapweaver
{
class TaskHandle;
class Runtime;
namespace detail
{
struct OAuthRefreshMaterial;
struct OAuthRenewal;
void ClearSecret(std::string& text) noexcept;
void AppendFormComponent(std::string& output, const std::string& value);
/** @brief 根据当前实际目标重建资源凭据。公开 URL、重试和代理解析只持有不含秘密的原地址。 */
class ConnectionAuthAccess
{
public:
    static Status SetOAuthRefresh(const std::shared_ptr<ConnectionAuthentication>& identity, std::shared_ptr<OAuthRefreshMaterial> material);
    static Result<std::shared_ptr<OAuthRenewal>> ReserveOAuthRenewal(const std::shared_ptr<ConnectionAuthentication>& identity, std::uint64_t sessionId, std::shared_ptr<TaskHandle>& existing);
    static Status TakeOAuthRefreshToken(OAuthRenewal& renewal);
    static Status PublishOAuthRenewal(const OAuthRenewal& renewal, ConnectionAuthentication& replacement); ///< 调用者已持有此运行时的身份发布锁。
    static Status ProtectOAuth(const ConnectionAuthentication& identity, const ArcGisOAuthRegistration& expected, const std::function<Status(const ArcGisTokenInfo&, const std::string&, const std::string&)>& protect);
    static Result<std::shared_ptr<ConnectionAuthentication>> RestoreProtectedOAuth(Runtime& runtime, const ArcGisOAuthRegistration& registration, std::int64_t expiresUtcMilliseconds, bool httpsOnly, const std::string& access, const std::string& refresh);
    static Result<std::shared_ptr<ConnectionAuthentication>> Create(const ConnectionAuthSpec& spec, const std::string& secret, BudgetLedger ledger, const std::shared_ptr<const void>& owner, const std::shared_ptr<std::mutex>& publication, std::shared_ptr<const ArcGisTokenInfo> token, std::shared_ptr<ConnectionAuthentication> issueParent);
    static bool BelongsTo(const std::shared_ptr<ConnectionAuthentication>& auth, const std::shared_ptr<const void>& owner) noexcept;
    static bool HasInlineKey(const std::shared_ptr<ConnectionAuthentication>& auth, const std::string& address);
    static Status Prepare(const ConnectionAuthentication& auth, const ValidatedUrl& target, ServiceRequestRole role, const BasicOffer* offer, std::string& header, std::string& basicUserPass, bool& needsBasic, std::string& wireUrl, std::string& referer);
    static bool AudienceContains(const std::string& root, const std::string& target);
    static Status AppendExchangeToken(const std::shared_ptr<ConnectionAuthentication>& portal, const std::string& issuer, const std::shared_ptr<const void>& owner, std::string& form);
    /** @brief 仅正式应用内部的受保护保存接缝，不安装为 SDK 接口；调用者不能保留借用的秘密引用。 */
    static Status ProtectArcToken(const ConnectionAuthentication& auth, const std::function<Status(const ArcGisTokenInfo&, const std::string&)>& protect);
    static Status AdoptRenewedArcToken(ConnectionAuthentication& original, const std::shared_ptr<ConnectionAuthentication>& renewed);
    static bool ChooseOffer(const ConnectionAuthentication& auth, const std::vector<std::string>& headers, BasicOffer& offer);
};
}
}
