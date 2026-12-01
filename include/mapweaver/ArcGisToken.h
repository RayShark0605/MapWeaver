#pragma once

#include <mapweaver/ConnectionAuthentication.h>
#include <cstdint>

namespace mapweaver
{
enum class ArcGisTokenKind
{
    Provided, Server, Portal, FederatedServer, UserOAuth
};
enum class ArcGisTokenPlacement
{
    Authorization, EsriAuthorization, Query
};
enum class ArcGisClientBinding
{
    RequestIp, Referer, Ip, NotApplicable ///< 用户 OAuth 不是 generateToken，不推定绑定签发时的 IP 或 Referer。
};
/** @brief 公开的非秘密令牌属性。expiresUtcMilliseconds 为 Unix epoch UTC 毫秒，0 只用于未知到期时间的手工令牌。 */
struct ArcGisTokenInfo
{
    ArcGisTokenKind kind = ArcGisTokenKind::Provided;
    std::string issuerUrl; ///< 实际且显式授权的签发地址；手工导入不据字符串猜签发方。
    std::string resourceRoot; ///< 授权资源服务器根地址；同时还须匹配操作范围。
    std::int64_t expiresUtcMilliseconds = 0;
    bool httpsOnly = false; ///< 签发方要求 HTTPS；不可被普通连接明文选项覆盖。
    ArcGisTokenPlacement placement = ArcGisTokenPlacement::Authorization;
    ArcGisClientBinding binding = ArcGisClientBinding::RequestIp;
    std::string bindingValue; ///< Referer 或客户端 IP 的明确配置；RequestIp 留空。
};
/** @brief 一次明确的 Server/Portal 签发。凭据通过单独参数提交，不在本配置描述或公开结果中保留。 */
struct ArcGisTokenRequest
{
    ArcGisTokenKind kind = ArcGisTokenKind::Server; ///< 此入口只接受 Server 或 Portal。
    std::string issuerUrl; ///< 完整的 generateToken 地址，不按地图目录的发现结果自动提交密码。
    std::string resourceRoot; ///< 允许持该令牌访问的资源根地址。
    std::vector<ResourceAccessScope> scopes; ///< Portal 可为空，仅供后续显式联邦交换。
    ArcGisTokenPlacement placement = ArcGisTokenPlacement::Authorization;
    ArcGisClientBinding binding = ArcGisClientBinding::RequestIp;
    std::string bindingValue;
    std::uint32_t expirationMinutes = 60;
    bool allowHttpIssuer = false; ///< 只对该确切发行地址显式允许 HTTP，不扩展到资源或其他签发方。
};
/** @brief 用本运行时实际签发的 Portal 身份兑换注册服务器的专用令牌，不把 Portal 密码发给服务器。 */
struct ArcGisFederationRequest
{
    std::string portalIssuerUrl; ///< 必须同原 Portal 签发地址完全匹配。
    std::string serverUrl; ///< Portal 已登记的服务器资源根；作为 serverUrl 字段而非 form 提交目标。
    std::vector<ResourceAccessScope> scopes;
    ArcGisTokenPlacement placement = ArcGisTokenPlacement::Authorization;
    bool allowHttpIssuer = false;
};
}
