#pragma once

#include <mapweaver/ConnectionAuthentication.h>
#include <mapweaver/ArcGisToken.h>
#include <mapweaver/ArcGisOAuth.h>
#include <QJsonObject>
#include <QUuid>

namespace mapweaver
{
namespace app
{
enum class DesktopArcGisLogin
{
    Provided, Server, Portal, Federated, UserOAuth
};
/** @brief 部署者的非秘密 OAuth 浏览器登记。换码端点、资源根、载体及允许操作复用同一连接记录。 */
struct OAuthClientProfile
{
    QString issuer, authorizationEndpoint, clientId, scope;
    QString loopbackHost = QStringLiteral("127.0.0.1"), callbackPath = QStringLiteral("/oauth/callback");
    std::uint16_t port = 0;
    bool allowEphemeral = false;
};
struct ArcGisLoginProfile
{
    DesktopArcGisLogin mode = DesktopArcGisLogin::Provided;
    QString issuerUrl, resourceRoot, portalRoot, bindingValue;
    ArcGisTokenPlacement placement = ArcGisTokenPlacement::Authorization;
    ArcGisClientBinding binding = ArcGisClientBinding::RequestIp;
    std::uint32_t expirationMinutes = 60;
    bool allowHttpIssuer = false, rememberIssuerPassword = false;
    bool providedHttpsOnly = false;
    OAuthClientProfile oauth;
};
/** @brief 可进连接目录的非秘密部分。换身份会换 revision；改连接名称不会换身份。
 * remembered 表示用户选择了保存，不表示当前已经登录。 */
struct ConnectionAuthProfile
{
    QUuid revision;
    ConnectionAuthSpec spec;
    bool remembered = false;
    ArcGisLoginProfile arcGis; ///< 仅 ArcGisToken 解释；不含用户名、密码、刷新令牌或访问令牌。
};
QString RoleName(ServiceRequestRole role);
QJsonObject EncodeAuthProfile(const ConnectionAuthProfile& profile);
bool DecodeAuthProfile(const QJsonObject& object, ConnectionAuthProfile& profile);
ArcGisOAuthRegistration ToOAuthRegistration(const ConnectionAuthProfile& profile);
}
}
