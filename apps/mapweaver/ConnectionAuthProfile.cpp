#include "ConnectionAuthProfile.h"
#include "arcgis/OAuthRefreshMaterial.h"
#include <QJsonArray>
#include <QStringList>
#include <algorithm>
#include <array>

namespace mapweaver
{
namespace app
{
QString RoleName(const ServiceRequestRole role)
{
    switch (role)
    {
    case ServiceRequestRole::Catalog: return QStringLiteral("catalog");
    case ServiceRequestRole::Map: return QStringLiteral("map");
    case ServiceRequestRole::Tile: return QStringLiteral("tile");
    case ServiceRequestRole::Identify: return QStringLiteral("identify");
    case ServiceRequestRole::ImageReference: return QStringLiteral("image-reference");
    }
    return {};
}
QJsonObject EncodeAuthProfile(const ConnectionAuthProfile& profile)
{
    QJsonArray scopes;
    for (const auto& scope : profile.spec.scopes)
    {
        scopes.append(QJsonObject{{QStringLiteral("url"), QString::fromStdString(scope.url)}, {QStringLiteral("role"), RoleName(scope.role)}, {QStringLiteral("subpaths"), scope.includeDescendants}, {QStringLiteral("allowHttp"), scope.allowHttpCredentials}});
    }
    QJsonObject result{{QStringLiteral("revision"), profile.revision.toString(QUuid::WithoutBraces)}, {QStringLiteral("remembered"), profile.remembered}, {QStringLiteral("method"), profile.spec.method == ResourceAuthMethod::ApiKeyQuery ? QStringLiteral("api-key-query") : profile.spec.method == ResourceAuthMethod::Basic ? QStringLiteral("basic") : profile.spec.method == ResourceAuthMethod::Bearer ? QStringLiteral("bearer") : QStringLiteral("api-key-header")}, {QStringLiteral("header"), QString::fromStdString(profile.spec.headerName)}, {QStringLiteral("scopes"), scopes}};
    if (profile.spec.method == ResourceAuthMethod::Basic)
    {
        result.insert(QStringLiteral("realm"), QString::fromStdString(profile.spec.basicRealm));
        result.insert(QStringLiteral("unadvertisedCharset"), profile.spec.basicDefaultCharset == BasicDefaultCharset::Utf8 ? QStringLiteral("utf-8") : QStringLiteral("latin-1"));
    }
    if (profile.spec.method == ResourceAuthMethod::ApiKeyQuery)
    {
        result.insert(QStringLiteral("queryName"), QString::fromStdString(profile.spec.queryName));
    }
    if (profile.spec.method == ResourceAuthMethod::ArcGisToken)
    {
        const auto& arc = profile.arcGis;
        if (arc.mode == DesktopArcGisLogin::UserOAuth)
        {
            const auto& client = arc.oauth;
            result.insert("method", "arcgis-oauth");
            result.insert("oauth", QJsonObject{{"issuer", client.issuer}, {"authorize", client.authorizationEndpoint}, {"tokenEndpoint", arc.issuerUrl}, {"clientId", client.clientId}, {"scope", client.scope}, {"host", client.loopbackHost}, {"port", client.port}, {"ephemeral", client.allowEphemeral}, {"path", client.callbackPath}, {"resourceRoot", arc.resourceRoot}, {"placement", static_cast<int>(arc.placement)}, {"allowHttpIssuer", arc.allowHttpIssuer}});
            return result;
        }
        result.insert(QStringLiteral("method"), QStringLiteral("arcgis-token"));
        result.insert(QStringLiteral("arcgis"), QJsonObject{{"login", static_cast<int>(arc.mode)}, {"issuer", arc.issuerUrl}, {"resourceRoot", arc.resourceRoot}, {"portalRoot", arc.portalRoot}, {"placement", static_cast<int>(arc.placement)}, {"client", static_cast<int>(arc.binding)}, {"binding", arc.bindingValue}, {"minutes", static_cast<qint64>(arc.expirationMinutes)}, {"allowHttpIssuer", arc.allowHttpIssuer}, {"rememberIssuerPassword", arc.rememberIssuerPassword}, {"providedHttpsOnly", arc.providedHttpsOnly}});
    }
    return result;
}
bool DecodeAuthProfile(const QJsonObject& object, ConnectionAuthProfile& profile)
{
    const auto method = object.value(QStringLiteral("method")).toString();
    const auto scopes = object.value(QStringLiteral("scopes")).toArray();
    ConnectionAuthProfile result;
    result.revision = QUuid(object.value(QStringLiteral("revision")).toString());
    const bool basic = method == QStringLiteral("basic");
    const bool query = method == QStringLiteral("api-key-query");
    const bool arcToken = method == QStringLiteral("arcgis-token");
    const bool oauth = method == QStringLiteral("arcgis-oauth");
    if (object.size() != (basic ? 7 : query || arcToken || oauth ? 6 : 5) || result.revision.isNull() || !object.value(QStringLiteral("remembered")).isBool() || !object.value(QStringLiteral("header")).isString() || (!basic && !query && !arcToken && !oauth && method != QStringLiteral("bearer") && method != QStringLiteral("api-key-header")) || scopes.isEmpty() || scopes.size() > 64)
    {
        return false;
    }
    result.spec.method = arcToken || oauth ? ResourceAuthMethod::ArcGisToken : query ? ResourceAuthMethod::ApiKeyQuery : basic ? ResourceAuthMethod::Basic : method == QStringLiteral("bearer") ? ResourceAuthMethod::Bearer : ResourceAuthMethod::ApiKeyHeader;
    if (basic)
    {
        const auto fallback = object.value(QStringLiteral("unadvertisedCharset")).toString();
        if (!object.value(QStringLiteral("realm")).isString() || (fallback != QStringLiteral("utf-8") && fallback != QStringLiteral("latin-1")))
        {
            return false;
        }
        result.spec.basicRealm = object.value(QStringLiteral("realm")).toString().toStdString();
        result.spec.basicDefaultCharset = fallback == QStringLiteral("utf-8") ? BasicDefaultCharset::Utf8 : BasicDefaultCharset::Latin1;
    }
    if (query)
    {
        const auto name = object.value(QStringLiteral("queryName")).toString();
        const QStringList supported{QStringLiteral("key"), QStringLiteral("api_key"), QStringLiteral("apikey"), QStringLiteral("api-key"), QStringLiteral("tk"), QStringLiteral("access_key"), QStringLiteral("subscription-key")};
        if (!supported.contains(name, Qt::CaseInsensitive))
        {
            return false;
        }
        result.spec.queryName = name.toStdString();
    }
    result.spec.headerName = object.value(QStringLiteral("header")).toString().toStdString();
    if (result.spec.headerName.size() > 128 || (result.spec.method != ResourceAuthMethod::ApiKeyHeader && !result.spec.headerName.empty()) || result.spec.basicRealm.size() > 1024)
    {
        return false;
    }
    result.remembered = object.value(QStringLiteral("remembered")).toBool();
    if (arcToken)
    {
        const auto entry = object.value(QStringLiteral("arcgis")).toObject();
        auto& arc = result.arcGis;
        const auto mode = entry.value("login").toInt(-1), placement = entry.value("placement").toInt(-1), client = entry.value("client").toInt(-1);
        const auto minutes = entry.value("minutes").toInteger(-1);
        if (entry.size() != 11 || mode < 0 || mode > 3 || placement < 0 || placement > 2 || client < 0 || client > 2 || minutes < 0 || minutes > UINT32_MAX || !entry.value("allowHttpIssuer").isBool() || !entry.value("rememberIssuerPassword").isBool() || !entry.value("providedHttpsOnly").isBool())
        {
            return false;
        }
        for (const auto& key : {"issuer", "resourceRoot", "portalRoot", "binding"})
        {
            if (!entry.value(key).isString() || entry.value(key).toString().size() > 65536)
            {
                return false;
            }
        }
        arc.mode = static_cast<DesktopArcGisLogin>(mode);
        arc.placement = static_cast<ArcGisTokenPlacement>(placement);
        arc.binding = static_cast<ArcGisClientBinding>(client);
        arc.expirationMinutes = static_cast<std::uint32_t>(minutes);
        arc.issuerUrl = entry.value("issuer").toString();
        arc.resourceRoot = entry.value("resourceRoot").toString();
        arc.portalRoot = entry.value("portalRoot").toString();
        arc.bindingValue = entry.value("binding").toString();
        arc.allowHttpIssuer = entry.value("allowHttpIssuer").toBool();
        arc.rememberIssuerPassword = entry.value("rememberIssuerPassword").toBool();
        arc.providedHttpsOnly = entry.value("providedHttpsOnly").toBool();
        if (arc.resourceRoot.isEmpty() || (arc.mode != DesktopArcGisLogin::Provided && arc.issuerUrl.isEmpty()) || (arc.mode == DesktopArcGisLogin::Federated && arc.portalRoot.isEmpty()) || (arc.rememberIssuerPassword && (!result.remembered || arc.mode == DesktopArcGisLogin::Provided)))
        {
            return false;
        }
    }
    if (oauth)
    {
        const auto entry = object.value("oauth").toObject();
        const auto port = entry.value("port").toInteger(-1), placement = entry.value("placement").toInteger(-1);
        if (entry.size() != 12 || port < 0 || port > 65535 || placement < 0 || placement > 2 || !entry.value("ephemeral").isBool() || !entry.value("allowHttpIssuer").isBool()) { return false; }
        for (const auto* key : {"issuer", "authorize", "tokenEndpoint", "clientId", "scope", "host", "path", "resourceRoot"})
        {
            if (!entry.value(key).isString() || entry.value(key).toString().size() > 65536) { return false; }
        }
        auto& arc = result.arcGis;
        auto& client = arc.oauth;
        arc.mode = DesktopArcGisLogin::UserOAuth;
        arc.issuerUrl = entry.value("tokenEndpoint").toString();
        arc.resourceRoot = entry.value("resourceRoot").toString();
        arc.allowHttpIssuer = entry.value("allowHttpIssuer").toBool();
        arc.placement = static_cast<ArcGisTokenPlacement>(placement);
        client.issuer = entry.value("issuer").toString();
        client.authorizationEndpoint = entry.value("authorize").toString();
        client.clientId = entry.value("clientId").toString();
        client.scope = entry.value("scope").toString();
        client.loopbackHost = entry.value("host").toString();
        client.port = static_cast<std::uint16_t>(port);
        client.allowEphemeral = entry.value("ephemeral").toBool();
        client.callbackPath = entry.value("path").toString();
    }
    for (const auto& value : scopes)
    {
        const auto entry = value.toObject();
        const auto name = entry.value(QStringLiteral("role")).toString();
        const auto url = entry.value(QStringLiteral("url")).toString();
        const std::array<ServiceRequestRole, 5> roles{{ServiceRequestRole::Catalog, ServiceRequestRole::Map, ServiceRequestRole::Tile, ServiceRequestRole::Identify, ServiceRequestRole::ImageReference}};
        const auto role = std::find_if(roles.begin(), roles.end(), [&](const auto item) { return RoleName(item) == name; });
        if (entry.size() != 4 || role == roles.end() || url.isEmpty() || url.size() > 65536 || !entry.value(QStringLiteral("allowHttp")).isBool() || !entry.value(QStringLiteral("subpaths")).isBool())
        {
            return false;
        }
        result.spec.scopes.push_back({url.toStdString(), *role, entry.value(QStringLiteral("subpaths")).toBool(), entry.value(QStringLiteral("allowHttp")).toBool()});
    }
    if (oauth && !mapweaver::detail::IsValidOAuthRegistration(ToOAuthRegistration(result))) { return false; }
    profile = std::move(result);
    return true;
}
ArcGisOAuthRegistration ToOAuthRegistration(const ConnectionAuthProfile& profile)
{
    const auto& arc = profile.arcGis;
    const auto& source = arc.oauth;
    ArcGisOAuthRegistration result;
    result.issuer = source.issuer.toStdString();
    result.authorizationEndpoint = source.authorizationEndpoint.toStdString();
    result.tokenEndpoint = arc.issuerUrl.toStdString();
    result.clientId = source.clientId.toStdString();
    result.authorizationScope = source.scope.toStdString();
    result.loopbackHost = source.loopbackHost.toStdString();
    result.loopbackPort = source.port;
    result.allowEphemeralPort = source.allowEphemeral;
    result.callbackPath = source.callbackPath.toStdString();
    result.resourceRoot = arc.resourceRoot.toStdString();
    result.scopes = profile.spec.scopes;
    result.placement = arc.placement;
    result.allowHttpIssuer = arc.allowHttpIssuer;
    return result;
}
}
}
