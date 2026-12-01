#pragma once

#include <mapweaver/ArcGisToken.h>
#include <mapweaver/TaskHandle.h>
#include <chrono>

namespace mapweaver
{
namespace detail
{
class RuntimeState;
}
/** @brief 部署者登记的原生公共客户端，不包含 client secret、用户密码、授权码或令牌。
 * @details 发行方、授权端点、换码端点与资源目标分别明示，不从地图地址猜测或自动发现。
 * 浏览器实际返回 iss 时须与 issuer 完全一致；不接受其他地址把 code 交给调用方回填。
 */
struct ArcGisOAuthRegistration
{
    std::string issuer, authorizationEndpoint, tokenEndpoint, clientId;
    std::string authorizationScope; ///< 非必填，发行端 OAuth scope 的空格分隔列表，不是下方的地图资源授权范围。
    std::string loopbackHost = "127.0.0.1"; ///< 可为 127.0.0.1、::1 或 localhost；不绑定通配地址、不解析其他名称。
    std::uint16_t loopbackPort = 0; ///< 非零为固定登记端口，不可用就失败；0 仅在显式允许临时端口时有效。
    bool allowEphemeralPort = false; ///< 只有客户端登记允许临时端口时才置 true。
    std::string callbackPath = "/oauth/callback";
    std::string resourceRoot;
    std::vector<ResourceAccessScope> scopes; ///< 每个实际资源操作的授权另按其角色、目标路径及 HTTP 策略判断。
    ArcGisTokenPlacement placement = ArcGisTokenPlacement::Authorization;
    bool allowHttpIssuer = false; ///< 对配置的确切非 TLS 发行端点显式兼容；回环的本机 HTTP 不需要此开关。
    std::chrono::milliseconds browserTimeout{300000}; ///< 从建立事务起等待用户回传的最长时间；与取图／HTTP 超时分开，最多 15 分钟。
};
/** @brief 一次已绑定回环地址的进行中登录，仅此事务使用其授权 URL；不托管浏览器。
 * @details 保留此对象至任务终态。宿主用自己的系统浏览器打开 GetAuthorizationUrl()；
 * 打开网址不表示取得权限，最终检查 GetTask()->GetOutcome() 的 GetAuthentication()。
 * 取消、释放此对象、会话／运行时关闭或达到期限都会使未完成事务收束，不登录其他连接。
 */
class ArcGisOAuthLogin final
{
public:
    ArcGisOAuthLogin(const ArcGisOAuthLogin&) = delete;
    ArcGisOAuthLogin& operator=(const ArcGisOAuthLogin&) = delete;
    ~ArcGisOAuthLogin();
    const std::string& GetAuthorizationUrl() const noexcept; ///< 含短时 state 和 S256 challenge，仅交给此登录的浏览器，不持久化或写日志。
    const std::string& GetRedirectUri() const noexcept; ///< SDK 已绑定的实际回环 URI。
    std::shared_ptr<TaskHandle> GetTask() const noexcept;
private:
    friend class detail::RuntimeState;
    ArcGisOAuthLogin(std::string url, std::string redirect);
    std::string url, redirect;
    std::shared_ptr<const void> storage;
    std::shared_ptr<TaskHandle> task;
};
}
