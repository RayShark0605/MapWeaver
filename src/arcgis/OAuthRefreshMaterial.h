#pragma once

#include <mapweaver/ArcGisOAuth.h>
#include "../budget/BudgetLedger.h"

namespace mapweaver
{
namespace detail
{
bool IsValidOAuthRegistration(const ArcGisOAuthRegistration& registration);
/** @brief 仅随当前连接身份持有；公开 SDK 不读取 refresh token，身份撤销时放弃持有。 */
struct OAuthRefreshMaterial
{
    ArcGisOAuthRegistration registration;
    AllocationLease lease;
    std::string token;
    ~OAuthRefreshMaterial();
};
/** @brief 本连接的一次续期。任务受理与实际提交表单分开；被发送的旧刷新材料在结果不明时不自动重放。 */
struct OAuthRenewal
{
    std::shared_ptr<ConnectionAuthentication> original;
    std::shared_ptr<OAuthRefreshMaterial> material;
    std::weak_ptr<TaskHandle> task; ///< 仅在运行时续期入场互斥量保护下赋值和读取。
    std::uint64_t sessionId = 0;
    std::string usedToken; ///< 从旧材料移动，成功且未轮换时用于新材料；使用后或失败时清零。
    ~OAuthRenewal();
};
}
}
