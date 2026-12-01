#include "ConnectionStore.h"
#include "SignedImageTargets.h"
#include "http/SignedImageReference.h"
#include "xyz/XyzSource.h"
#include "ConnectionStoreIo.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSet>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>

namespace mapweaver
{
namespace app
{
namespace
{
constexpr qint64 numFileBytes = 8 * 1024 * 1024;
constexpr qsizetype numConnections = 1024;
constexpr qsizetype numFieldBytes = 64 * 1024;

StoreResult Failure(const StoreCode code, const QString& diagnostic)
{
    return {code, diagnostic, false};
}
bool IsBoundedText(const QString& text)
{
    return text.toUtf8().size() <= numFieldBytes;
}
bool HasOnlyKeys(const QJsonObject& object, QStringList expected)
{
    expected.sort();
    return object.keys() == expected;
}
QString ProtocolKey(const ConnectionProtocol protocol)
{
    switch (protocol)
    {
    case ConnectionProtocol::Wms: return QStringLiteral("wms");
    case ConnectionProtocol::Wmts: return QStringLiteral("wmts");
    case ConnectionProtocol::Xyz: return QStringLiteral("xyz");
    case ConnectionProtocol::ArcGisRest: return QStringLiteral("arcgis-rest");
    }
    return {};
}
QString DialectKey(const CrsDialect dialect)
{
    switch (dialect)
    {
    case CrsDialect::Authority: return QStringLiteral("authority");
    case CrsDialect::Wkt: return QStringLiteral("wkt");
    case CrsDialect::ProjJson: return QStringLiteral("projjson");
    case CrsDialect::Proj: return QStringLiteral("proj");
    }
    return {};
}
bool HasAnonymousAddress(const ConnectionRecord& record)
{
    if (mapweaver::detail::HasImageCredentialKey(record.url.toStdString()))
    {
        return false;
    }
    if (std::any_of(record.url.cbegin(), record.url.cend(), [](const QChar character)
    {
        return character.unicode() < 32 || character.unicode() == 127;
    }))
    {
        return false;
    }
    // 模板是待解释的配置值，不把花括号当成已展开的HTTP地址或改写持久化原文。
    const QUrl url(record.url, record.protocol == ConnectionProtocol::Xyz ? QUrl::TolerantMode : QUrl::StrictMode);
    const auto scheme = url.scheme().toLower();
    if (!url.isValid() || url.host().isEmpty() || (scheme != QStringLiteral("https") && scheme != QStringLiteral("http")) || url.hasFragment() || url.authority(QUrl::FullyEncoded).contains(QLatin1Char('@')))
    {
        return false;
    }
    static const QSet<QString> secretKeys{QStringLiteral("token"), QStringLiteral("accesstoken"), QStringLiteral("refreshtoken"), QStringLiteral("idtoken"), QStringLiteral("apikey"), QStringLiteral("apiaccesskey"), QStringLiteral("key"), QStringLiteral("password"), QStringLiteral("passwd"), QStringLiteral("authorization"), QStringLiteral("auth"), QStringLiteral("credential"), QStringLiteral("credentials"), QStringLiteral("signature"), QStringLiteral("sig"), QStringLiteral("cookie"), QStringLiteral("sessionid"), QStringLiteral("clientsecret")};
    auto query = url.query(QUrl::FullyEncoded);
    query.replace(QLatin1Char(';'), QLatin1Char('&'));
    const auto items = QUrlQuery(query).queryItems(QUrl::FullyDecoded);
    for (const auto& item : items)
    {
        auto key = item.first.toLower();
        key.remove(QLatin1Char('_'));
        key.remove(QLatin1Char('-'));
        if (secretKeys.contains(key))
        {
            return false;
        }
    }
    return true;
}
bool IsValidRecord(const ConnectionRecord& record)
{
    if (!record.signedImageTargetRoots.empty() && (record.protocol != ConnectionProtocol::ArcGisRest || !mapweaver::detail::ValidateSignedImageTargets(record.signedImageTargetRoots).IsSuccess()))
    {
        return false;
    }
    if (record.defaultServiceDpi < 0 || (record.defaultServiceDpi && record.protocol != ConnectionProtocol::Wms && record.protocol != ConnectionProtocol::ArcGisRest))
    {
        return false;
    }
    if (record.xyzProfile)
    {
        if (record.protocol != ConnectionProtocol::Xyz || !mapweaver::detail::ValidateXyzConfiguration(record.ToXyzSource({}), record.GetXyzCrsDefinition(), BudgetLimits()).IsSuccess())
        {
            return false;
        }
    }
    if (record.authProfile)
    {
        ConnectionAuthProfile validated;
        if (!DecodeAuthProfile(EncodeAuthProfile(*record.authProfile), validated))
        {
            return false;
        }
        if (validated.spec.method == ResourceAuthMethod::ArcGisToken && validated.arcGis.mode != DesktopArcGisLogin::UserOAuth)
        {
            const auto& arc = validated.arcGis;
            for (const auto& address : {arc.resourceRoot, arc.portalRoot, arc.issuerUrl, arc.binding == ArcGisClientBinding::Referer ? arc.bindingValue : QString()})
            {
                ConnectionRecord endpoint;
                endpoint.url = address;
                if (!address.isEmpty() && (address.contains(QChar('?')) || !HasAnonymousAddress(endpoint)))
                {
                    return false;
                }
            }
        }
        const auto carriesKey = [&](const QString& address)
        {
            if (validated.spec.method != ResourceAuthMethod::ApiKeyQuery)
            {
                return false;
            }
            auto query = QUrl(address, QUrl::TolerantMode).query(QUrl::FullyEncoded);
            query.replace(QLatin1Char(';'), QLatin1Char('&'));
            const auto fields = QUrlQuery(query).queryItems(QUrl::FullyDecoded);
            const auto name = QString::fromStdString(validated.spec.queryName);
            return std::any_of(fields.begin(), fields.end(), [&](const auto& field) { return field.first.compare(name, Qt::CaseInsensitive) == 0; });
        };
        if (carriesKey(record.url))
        {
            return false;
        }
        for (const auto& scope : validated.spec.scopes)
        {
            ConnectionRecord target;
            target.url = QString::fromStdString(scope.url);
            if (!HasAnonymousAddress(target) || carriesKey(target.url))
            {
                return false;
            }
        }
    }
    if (record.protocol == ConnectionProtocol::Xyz && (record.xyzMinZoom < 0 || record.xyzMaxZoom > 30 || record.xyzMinZoom > record.xyzMaxZoom))
    {
        return false;
    }
    if (record.id.isNull() || record.name.trimmed().isEmpty() || !IsBoundedText(record.name) || record.url.isEmpty() || !IsBoundedText(record.url) || ProtocolKey(record.protocol).isEmpty() || (record.preferredVersion != WmsVersion::V111 && record.preferredVersion != WmsVersion::V130) || (!record.xyzProfile && !HasAnonymousAddress(record)))
    {
        return false;
    }
    QSet<QString> aliases;
    for (const auto& alias : record.crsAliases)
    {
        if (alias.identifier.empty() || alias.identifier.size() > static_cast<std::size_t>(numFieldBytes) || alias.definition.text.empty() || alias.definition.text.size() > static_cast<std::size_t>(numFieldBytes) || DialectKey(alias.definition.dialect).isEmpty())
        {
            return false;
        }
        const QByteArray identifierBytes(alias.identifier.data(), static_cast<qsizetype>(alias.identifier.size()));
        const QByteArray definitionBytes(alias.definition.text.data(), static_cast<qsizetype>(alias.definition.text.size()));
        const auto identifier = QString::fromUtf8(identifierBytes);
        if (identifier.toUtf8() != identifierBytes || QString::fromUtf8(definitionBytes).toUtf8() != definitionBytes || aliases.contains(identifier))
        {
            return false;
        }
        aliases.insert(identifier);
    }
    return true;
}
bool HasUniqueRecords(const QVector<ConnectionRecord>& records)
{
    QSet<QUuid> identities;
    QSet<QString> names;
    for (const auto& record : records)
    {
        const auto name = QString::number(GetConnectionRoot(record.protocol)) + QLatin1Char(':') + record.name.trimmed();
        if (!IsValidRecord(record) || identities.contains(record.id) || names.contains(name))
        {
            return false;
        }
        identities.insert(record.id);
        names.insert(name);
    }
    return true;
}
QByteArray Encode(const QVector<ConnectionRecord>& records)
{
    QJsonArray array;
    for (const auto& record : records)
    {
        QJsonArray aliases;
        for (const auto& alias : record.crsAliases)
        {
            aliases.append(QJsonObject{{QStringLiteral("identifier"), QString::fromStdString(alias.identifier)}, {QStringLiteral("dialect"), DialectKey(alias.definition.dialect)}, {QStringLiteral("text"), QString::fromStdString(alias.definition.text)}});
        }
        QJsonObject entry{{QStringLiteral("id"), record.id.toString(QUuid::WithoutBraces)}, {QStringLiteral("name"), record.name}, {QStringLiteral("protocol"), ProtocolKey(record.protocol)}, {QStringLiteral("url"), record.url}, {QStringLiteral("preferredVersion"), record.preferredVersion == WmsVersion::V111 ? QStringLiteral("1.1.1") : QStringLiteral("1.3.0")}, {QStringLiteral("allowHttp"), record.allowHttp}, {QStringLiteral("crsAliases"), aliases}};
        if (record.defaultServiceDpi > 0)
        {
            entry.insert(QStringLiteral("defaultServiceDpi"), record.defaultServiceDpi);
        }
        if (!record.signedImageTargetRoots.empty())
        {
            entry.insert(QStringLiteral("signedImageTargets"), EncodeSignedImageTargets(record.signedImageTargetRoots));
        }
        if (record.protocol == ConnectionProtocol::Xyz && (record.xyzMinZoom != 0 || record.xyzMaxZoom != 18))
        {
            entry.insert(QStringLiteral("xyzZoom"), QJsonArray{record.xyzMinZoom, record.xyzMaxZoom});
        }
        if (record.authProfile)
        {
            entry.insert(QStringLiteral("serviceAccess"), EncodeAuthProfile(*record.authProfile));
        }
        if (record.xyzProfile) { entry.insert(QStringLiteral("xyzProfile"), EncodeXyzProfile(*record.xyzProfile)); }
        array.append(entry);
    }
    return QJsonDocument(QJsonObject{{QStringLiteral("schemaVersion"), 1}, {QStringLiteral("connections"), array}}).toJson(QJsonDocument::Compact);
}
StoreResult Decode(const QByteArray& bytes, QVector<ConnectionRecord>& records)
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
    {
        return Failure(StoreCode::CorruptData, QStringLiteral("连接目录损坏，原文件不会被覆盖；可继续未保存的临时会话。"));
    }
    const auto object = document.object();
    if (!HasOnlyKeys(object, {QStringLiteral("schemaVersion"), QStringLiteral("connections")}) || !object.value(QStringLiteral("schemaVersion")).isDouble() || object.value(QStringLiteral("schemaVersion")).toDouble() != 1.0)
    {
        return Failure(StoreCode::UnsupportedSchema, QStringLiteral("连接目录版本或结构尚不支持，原文件保持不变。"));
    }
    if (!object.value(QStringLiteral("connections")).isArray() || object.value(QStringLiteral("connections")).toArray().size() > numConnections)
    {
        return Failure(StoreCode::CorruptData, QStringLiteral("连接目录记录结构或数量不合法，未载入部分记录。"));
    }
    for (const auto& value : object.value(QStringLiteral("connections")).toArray())
    {
        auto entry = value.toObject();
        const auto zoom = entry.take(QStringLiteral("xyzZoom"));
        const auto xyzOptions = entry.take(QStringLiteral("xyzProfile"));
        const auto access = entry.take(QStringLiteral("serviceAccess"));
        const auto dpi = entry.take(QStringLiteral("defaultServiceDpi"));
        const auto signedTargets = entry.take(QStringLiteral("signedImageTargets"));
        if (!value.isObject() || !HasOnlyKeys(entry, {QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("protocol"), QStringLiteral("url"), QStringLiteral("preferredVersion"), QStringLiteral("allowHttp"), QStringLiteral("crsAliases")}))
        {
            return Failure(StoreCode::UnsupportedSchema, QStringLiteral("连接记录包含尚不支持的结构，原文件保持不变。"));
        }
        for (const auto& key : {QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("protocol"), QStringLiteral("url"), QStringLiteral("preferredVersion")})
        {
            if (!entry.value(key).isString())
            {
                return Failure(StoreCode::CorruptData, QStringLiteral("连接字段类型不合法，未载入部分记录。"));
            }
        }
        if (!entry.value(QStringLiteral("allowHttp")).isBool() || !entry.value(QStringLiteral("crsAliases")).isArray())
        {
            return Failure(StoreCode::CorruptData, QStringLiteral("连接选项类型不合法，未载入部分记录。"));
        }
        ConnectionRecord record;
        if (!signedTargets.isUndefined() && !DecodeSignedImageTargets(signedTargets, record.signedImageTargetRoots))
        {
            return Failure(StoreCode::CorruptData, QStringLiteral("签名图像目标配置无效；不要保存查询或签名，原文件保持不变。"));
        }
        if (!xyzOptions.isUndefined())
        {
            XyzConnectionProfile profile;
            if (!xyzOptions.isObject() || !DecodeXyzProfile(xyzOptions.toObject(), profile))
            {
                return Failure(StoreCode::UnsupportedSchema, QStringLiteral("不能解释 XYZ 网格或模板配置，保留原文件。"));
            }
            record.xyzProfile = std::move(profile);
        }
        if (!access.isUndefined())
        {
            ConnectionAuthProfile profile;
            if (!access.isObject() || !DecodeAuthProfile(access.toObject(), profile))
            {
                return Failure(StoreCode::UnsupportedSchema, QStringLiteral("不能解释连接身份配置，未改写目录。"));
            }
            record.authProfile = std::move(profile);
        }
        record.id = QUuid(entry.value(QStringLiteral("id")).toString());
        if (!dpi.isUndefined())
        {
            record.defaultServiceDpi = dpi.toInt(-1);
            if (!dpi.isDouble() || record.defaultServiceDpi <= 0 || dpi.toDouble() != record.defaultServiceDpi)
            {
                return Failure(StoreCode::CorruptData, QStringLiteral("连接的制图 DPI 必须是正整数，原文件保持不变。"));
            }
        }
        record.name = entry.value(QStringLiteral("name")).toString();
        record.url = entry.value(QStringLiteral("url")).toString();
        const auto protocol = entry.value(QStringLiteral("protocol")).toString();
        bool knownProtocol = false;
        for (const auto candidate : {ConnectionProtocol::Wms, ConnectionProtocol::Wmts, ConnectionProtocol::Xyz, ConnectionProtocol::ArcGisRest})
        {
            if (ProtocolKey(candidate) == protocol)
            {
                record.protocol = candidate;
                knownProtocol = true;
            }
        }
        const auto version = entry.value(QStringLiteral("preferredVersion")).toString();
        if (!knownProtocol || (version != QStringLiteral("1.1.1") && version != QStringLiteral("1.3.0")))
        {
            return Failure(StoreCode::UnsupportedSchema, QStringLiteral("连接协议或首选版本尚不支持，原文件保持不变。"));
        }
        record.preferredVersion = version == QStringLiteral("1.1.1") ? WmsVersion::V111 : WmsVersion::V130;
        if (!zoom.isUndefined())
        {
            const auto interval = zoom.toArray();
            if (record.protocol != ConnectionProtocol::Xyz || interval.size() != 2 || interval.at(0).toInt(-1) < 0 || interval.at(1).toInt(-1) < interval.at(0).toInt(-1) || interval.at(1).toInt(-1) > 30)
            {
                return Failure(StoreCode::CorruptData, QStringLiteral("XYZ 瓦片级别不合法，原文件保持不变。"));
            }
            record.xyzMinZoom = interval.at(0).toInt();
            record.xyzMaxZoom = interval.at(1).toInt();
        }
        record.allowHttp = entry.value(QStringLiteral("allowHttp")).toBool();
        for (const auto& aliasValue : entry.value(QStringLiteral("crsAliases")).toArray())
        {
            const auto aliasObject = aliasValue.toObject();
            if (!aliasValue.isObject() || !HasOnlyKeys(aliasObject, {QStringLiteral("identifier"), QStringLiteral("dialect"), QStringLiteral("text")}) || !aliasObject.value(QStringLiteral("identifier")).isString() || !aliasObject.value(QStringLiteral("dialect")).isString() || !aliasObject.value(QStringLiteral("text")).isString())
            {
                return Failure(StoreCode::UnsupportedSchema, QStringLiteral("CRS映射结构不支持，原文件保持不变。"));
            }
            CrsAliasBinding alias;
            alias.identifier = aliasObject.value(QStringLiteral("identifier")).toString().toStdString();
            alias.definition.text = aliasObject.value(QStringLiteral("text")).toString().toStdString();
            const auto dialect = aliasObject.value(QStringLiteral("dialect")).toString();
            bool knownDialect = false;
            for (const auto candidate : {CrsDialect::Authority, CrsDialect::Wkt, CrsDialect::ProjJson, CrsDialect::Proj})
            {
                if (DialectKey(candidate) == dialect)
                {
                    alias.definition.dialect = candidate;
                    knownDialect = true;
                }
            }
            if (!knownDialect)
            {
                return Failure(StoreCode::UnsupportedSchema, QStringLiteral("CRS定义方言尚不支持，原文件保持不变。"));
            }
            record.crsAliases.push_back(std::move(alias));
        }
        records.push_back(std::move(record));
    }
    return HasUniqueRecords(records) ? StoreResult() : Failure(StoreCode::CorruptData, QStringLiteral("连接字段、身份或同根名称不合法，未载入部分记录。"));
}
StoreResult ReadFile(const QString& path, bool& exists, QByteArray& bytes)
{
    const QFileInfo info(path);
    exists = info.exists();
    if (!exists)
    {
        return info.isSymLink() ? Failure(StoreCode::IoError, QStringLiteral("连接目录无法读取。")) : StoreResult();
    }
    if (!info.isFile())
    {
        return Failure(StoreCode::IoError, QStringLiteral("连接目录不是可读取的普通文件。"));
    }
    if (info.size() > numFileBytes)
    {
        return Failure(StoreCode::FileTooLarge, QStringLiteral("连接目录超过8MiB，原文件保持不变。"));
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return Failure(StoreCode::IoError, QStringLiteral("连接目录无法读取，原文件保持不变。"));
    }
    bytes = file.read(numFileBytes + 1);
    if (file.error() != QFileDevice::NoError)
    {
        return Failure(StoreCode::IoError, QStringLiteral("读取连接目录失败，原文件保持不变。"));
    }
    return bytes.size() <= numFileBytes ? StoreResult() : Failure(StoreCode::FileTooLarge, QStringLiteral("连接目录超过8MiB，原文件保持不变。"));
}
} // namespace

ConnectionStore::ConnectionStore() : fileOperations(std::make_shared<detail::ConnectionFileOperations>())
{
}
ConnectionStore::~ConnectionStore() = default;
bool StoreResult::IsSuccess() const noexcept
{
    return code == StoreCode::Ok;
}
WmsConnectionSpec ConnectionRecord::ToWmsConnection() const
{
    WmsConnectionSpec result;
    result.url = url.toStdString();
    result.preferredVersion = preferredVersion;
    result.allowHttp = true;
    result.crsAliases = crsAliases;
    result.defaultGeoServerDpi = protocol == ConnectionProtocol::Wms ? defaultServiceDpi : 0;
    return result;
}
CrsDefinition ConnectionRecord::GetXyzCrsDefinition() const
{
    return xyzProfile ? xyzProfile->crs : CrsDefinition{CrsDialect::Authority, "EPSG:3857"};
}
XyzSourceSpec ConnectionRecord::ToXyzSource(std::shared_ptr<const CrsSnapshot> crs, std::shared_ptr<ConnectionAuthentication> identity) const
{
    XyzSourceSpec spec;
    spec.name = name.toStdString();
    spec.urlTemplate = url.toStdString();
    spec.crs = std::move(crs);
    spec.minZoom = static_cast<std::uint32_t>(xyzMinZoom);
    spec.maxZoom = static_cast<std::uint32_t>(xyzMaxZoom);
    spec.allowHttp = true;
    spec.authentication = std::move(identity);
    spec.format.clear();
    if (xyzProfile)
    {
        spec.format = xyzProfile->format;
        spec.grid = xyzProfile->grid;
        spec.servicePixelRatio = xyzProfile->servicePixelRatio;
        spec.subdomains = xyzProfile->subdomains;
        spec.constants = xyzProfile->constants;
        spec.attribution = xyzProfile->attribution;
        spec.attributionUrl = xyzProfile->attributionUrl;
    }
    return spec;
}
int GetConnectionRoot(const ConnectionProtocol protocol) noexcept
{
    switch (protocol)
    {
    case ConnectionProtocol::Wms:
    case ConnectionProtocol::Wmts: return 0;
    case ConnectionProtocol::Xyz: return 1;
    case ConnectionProtocol::ArcGisRest: return 2;
    }
    return -1;
}
QString GetConnectionProtocolName(const ConnectionProtocol protocol)
{
    switch (protocol)
    {
    case ConnectionProtocol::Wms: return QStringLiteral("WMS");
    case ConnectionProtocol::Wmts: return QStringLiteral("WMTS");
    case ConnectionProtocol::Xyz: return QStringLiteral("XYZ");
    case ConnectionProtocol::ArcGisRest: return QStringLiteral("ArcGIS REST");
    }
    return QStringLiteral("未知协议");
}
StoreResult ConnectionStore::Load(const QString& inputPath)
{
    if (inputPath.isEmpty())
    {
        return Failure(StoreCode::InvalidInput, QStringLiteral("必须明确指定连接目录文件。"));
    }
    const auto resolvedPath = QDir::cleanPath(QFileInfo(inputPath).absoluteFilePath());
    const bool reuseLock = path == resolvedPath && lock && lock->isLocked();
    std::unique_ptr<QLockFile> candidateLock;
    bool conflict = false;
    if (!reuseLock && QFileInfo(resolvedPath).absoluteDir().exists())
    {
        candidateLock.reset(new QLockFile(resolvedPath + QStringLiteral(".lock")));
        candidateLock->setStaleLockTime(0);
        conflict = !candidateLock->tryLock(0);
    }
    bool exists = false;
    QByteArray bytes;
    auto result = ReadFile(resolvedPath, exists, bytes);
    QVector<ConnectionRecord> candidate;
    if (result.IsSuccess() && exists)
    {
        result = Decode(bytes, candidate);
    }
    path = resolvedPath;
    if (!reuseLock)
    {
        lock = std::move(candidateLock);
    }
    baselineExists = exists;
    baselineHash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    blockedSave = conflict ? StoreCode::Conflict : result.IsSuccess() ? StoreCode::Ok : StoreCode::ReadOnly;
    if (!result.IsSuccess())
    {
        return result;
    }
    connections = std::move(candidate);
    dirty = false;
    return conflict ? Failure(StoreCode::Conflict, QStringLiteral("另一实例持有连接目录写锁；当前只读，不会自动夺锁。")) : StoreResult{StoreCode::Ok, QString(), exists};
}
StoreResult ConnectionStore::Save()
{
    if (path.isEmpty())
    {
        return Failure(StoreCode::InvalidInput, QStringLiteral("尚未指定连接目录，修改仅在当前会话中。"));
    }
    if (blockedSave != StoreCode::Ok)
    {
        return Failure(blockedSave, QStringLiteral("连接目录处于只读或冲突状态，修改仅在当前会话中。"));
    }
    if (!lock || !lock->isLocked())
    {
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        {
            return Failure(StoreCode::IoError, QStringLiteral("无法创建连接目录，修改仅在当前会话中。"));
        }
        lock.reset(new QLockFile(path + QStringLiteral(".lock")));
        lock->setStaleLockTime(0);
        if (!lock->tryLock(0))
        {
            blockedSave = StoreCode::Conflict;
            return Failure(StoreCode::Conflict, QStringLiteral("连接目录写锁冲突，不会覆盖其他实例的配置。"));
        }
    }
    bool exists = false;
    QByteArray current;
    const auto read = ReadFile(path, exists, current);
    if (!read.IsSuccess() || exists != baselineExists || QCryptographicHash::hash(current, QCryptographicHash::Sha256) != baselineHash)
    {
        blockedSave = StoreCode::Conflict;
        return Failure(StoreCode::Conflict, QStringLiteral("连接目录已发生外部变化，原文件保持不变；修改仅在当前会话中。"));
    }
    const auto bytes = Encode(connections);
    if (bytes.size() > numFileBytes)
    {
        return Failure(StoreCode::FileTooLarge, QStringLiteral("连接目录超过8MiB，修改仅在当前会话中。"));
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!fileOperations->Open(file) || fileOperations->Write(file, bytes) != bytes.size() || !fileOperations->Commit(file))
    {
        file.cancelWriting();
        return Failure(StoreCode::IoError, QStringLiteral("保存连接目录失败，原文件保持不变；修改仅在当前会话中。"));
    }
    baselineExists = true;
    baselineHash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    dirty = false;
    return {StoreCode::Ok, QString(), true};
}
const QVector<ConnectionRecord>& ConnectionStore::GetConnections() const noexcept
{
    return connections;
}
bool ConnectionStore::IsDirty() const noexcept
{
    return dirty;
}
StoreResult ConnectionStore::ValidateConnectionName(const ConnectionRecord& connection) const
{
    const auto name = connection.name.trimmed();
    const auto original = std::find_if(connections.begin(), connections.end(), [&](const ConnectionRecord& candidate)
    {
        return candidate.id == connection.id;
    });
    if (original != connections.end() && original->name.trimmed() == name)
    {
        return {};
    }
    const auto duplicate = std::find_if(connections.begin(), connections.end(), [&](const ConnectionRecord& candidate)
    {
        return candidate.id != connection.id && candidate.name.trimmed() == name;
    });
    return duplicate == connections.end() ? StoreResult() : Failure(StoreCode::InvalidInput, QStringLiteral("已有同名连接，请使用其它连接名称；不同服务类型也不能重名。"));
}
StoreResult ConnectionStore::AddConnection(const ConnectionRecord& connection)
{
    if (connections.size() >= numConnections || !IsValidRecord(connection))
    {
        return Failure(StoreCode::InvalidInput, QStringLiteral("连接字段不合法或数量已达1024；本批次仅接受不含已知秘密的匿名地址。"));
    }
    const auto nameValidation = ValidateConnectionName(connection);
    if (!nameValidation.IsSuccess())
    {
        return nameValidation;
    }
    auto candidate = connections;
    candidate.push_back(connection);
    if (!HasUniqueRecords(candidate))
    {
        return Failure(StoreCode::InvalidInput, QStringLiteral("连接身份或同根名称重复，未替换已有连接。"));
    }
    if (Encode(candidate).size() > numFileBytes)
    {
        return Failure(StoreCode::FileTooLarge, QStringLiteral("连接目录超过8MiB，未改变已有记录。"));
    }
    connections = std::move(candidate);
    dirty = true;
    return {};
}
StoreResult ConnectionStore::UpdateConnection(const ConnectionRecord& connection)
{
    const auto nameValidation = ValidateConnectionName(connection);
    if (!nameValidation.IsSuccess())
    {
        return nameValidation;
    }
    auto candidate = connections;
    const auto found = std::find_if(candidate.begin(), candidate.end(), [&](const ConnectionRecord& value)
    {
        return value.id == connection.id;
    });
    if (found == candidate.end())
    {
        return Failure(StoreCode::NotFound, QStringLiteral("待修改连接已不存在。"));
    }
    *found = connection;
    if (!HasUniqueRecords(candidate))
    {
        return Failure(StoreCode::InvalidInput, QStringLiteral("连接字段、身份或同根名称不合法，未改变已有记录。"));
    }
    if (Encode(candidate).size() > numFileBytes)
    {
        return Failure(StoreCode::FileTooLarge, QStringLiteral("连接目录超过8MiB，未改变已有记录。"));
    }
    connections = std::move(candidate);
    dirty = true;
    return {};
}
StoreResult ConnectionStore::RemoveConnection(const QUuid& id)
{
    const auto found = std::find_if(connections.begin(), connections.end(), [&](const ConnectionRecord& value)
    {
        return value.id == id;
    });
    if (found == connections.end())
    {
        return Failure(StoreCode::NotFound, QStringLiteral("待移除连接已不存在。"));
    }
    connections.erase(found);
    dirty = true;
    return {};
}
namespace detail
{
bool ConnectionFileOperations::Open(QSaveFile& file)
{
    return file.open(QIODevice::WriteOnly);
}
qint64 ConnectionFileOperations::Write(QSaveFile& file, const QByteArray& bytes)
{
    return file.write(bytes);
}
bool ConnectionFileOperations::Commit(QSaveFile& file)
{
    return file.commit();
}
void ConnectionStoreAccess::SetFileOperations(ConnectionStore& store, std::shared_ptr<ConnectionFileOperations> operations)
{
    store.fileOperations = operations ? std::move(operations) : std::make_shared<ConnectionFileOperations>();
}
} // namespace detail
} // namespace app
} // namespace mapweaver
