#include "ProxySettingsStore.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QUrl>
#include <algorithm>

namespace mapweaver
{
namespace app
{
namespace
{
constexpr qint64 numFileBytes = 512 * 1024;
constexpr std::size_t numTextBytes = 64 * 1024;

ProxyOptions DefaultOptions()
{
    ProxyOptions result;
    result.mode = ProxyMode::System;
    return result;
}
StoreResult Failure(const StoreCode code, const QString& diagnostic)
{
    return {code, diagnostic, false};
}
bool IsValidUtf8Text(const std::string& text, const std::size_t limit)
{
    if (text.size() > limit || text.find('\0') != std::string::npos)
    {
        return false;
    }
    const QByteArray bytes(text.data(), static_cast<qsizetype>(text.size()));
    return QString::fromUtf8(bytes).toUtf8() == bytes;
}
bool HasControlCharacters(const std::string& text)
{
    return std::any_of(text.cbegin(), text.cend(), [](const unsigned char character)
    {
        return character < 32 || character == 127;
    });
}
QString ModeKey(const ProxyMode mode)
{
    switch (mode)
    {
    case ProxyMode::Direct: return QStringLiteral("direct");
    case ProxyMode::System: return QStringLiteral("system");
    case ProxyMode::Custom: return QStringLiteral("custom");
    }
    return {};
}
QString TypeKey(const ProxyType type)
{
    switch (type)
    {
    case ProxyType::Http: return QStringLiteral("http");
    case ProxyType::Socks5: return QStringLiteral("socks5");
    }
    return {};
}
QByteArray Encode(const ProxyOptions& options)
{
    QJsonArray bypass;
    for (const auto& host : options.bypassHosts)
    {
        bypass.append(QString::fromStdString(host));
    }
    const QJsonObject object{{QStringLiteral("schemaVersion"), 1}, {QStringLiteral("mode"), ModeKey(options.mode)}, {QStringLiteral("type"), TypeKey(options.type)}, {QStringLiteral("host"), QString::fromStdString(options.host)}, {QStringLiteral("port"), options.port}, {QStringLiteral("username"), QString::fromStdString(options.username)}, {QStringLiteral("bypassHosts"), bypass}};
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}
StoreResult Decode(const QByteArray& bytes, ProxyOptions& options)
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
    {
        return Failure(StoreCode::CorruptData, QStringLiteral("代理设置文件损坏，已使用系统代理默认值；原文件不会被覆盖。"));
    }
    const auto object = document.object();
    QStringList expected{QStringLiteral("schemaVersion"), QStringLiteral("mode"), QStringLiteral("type"), QStringLiteral("host"), QStringLiteral("port"), QStringLiteral("username"), QStringLiteral("bypassHosts")};
    expected.sort();
    if (object.keys() != expected || !object.value(QStringLiteral("schemaVersion")).isDouble() || object.value(QStringLiteral("schemaVersion")).toDouble() != 1.0)
    {
        return Failure(StoreCode::UnsupportedSchema, QStringLiteral("代理设置版本或结构尚不支持，已使用系统代理默认值；原文件保持不变。"));
    }
    for (const auto& key : {QStringLiteral("mode"), QStringLiteral("type"), QStringLiteral("host"), QStringLiteral("username")})
    {
        if (!object.value(key).isString())
        {
            return Failure(StoreCode::CorruptData, QStringLiteral("代理设置字段类型不合法，已使用系统代理默认值。"));
        }
    }
    const auto mode = object.value(QStringLiteral("mode")).toString();
    if (mode == QStringLiteral("direct"))
    {
        options.mode = ProxyMode::Direct;
    }
    else if (mode == QStringLiteral("system"))
    {
        options.mode = ProxyMode::System;
    }
    else if (mode == QStringLiteral("custom"))
    {
        options.mode = ProxyMode::Custom;
    }
    else
    {
        return Failure(StoreCode::CorruptData, QStringLiteral("代理设置模式不合法，已使用系统代理默认值。"));
    }
    const auto type = object.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("http"))
    {
        options.type = ProxyType::Http;
    }
    else if (type == QStringLiteral("socks5"))
    {
        options.type = ProxyType::Socks5;
    }
    else
    {
        return Failure(StoreCode::CorruptData, QStringLiteral("代理设置类型不合法，已使用系统代理默认值。"));
    }
    const auto port = object.value(QStringLiteral("port"));
    if (!port.isDouble() || port.toInt(-1) < 0 || port.toInt(-1) > 65535 || port.toDouble() != port.toInt(-1) || !object.value(QStringLiteral("bypassHosts")).isArray() || object.value(QStringLiteral("bypassHosts")).toArray().size() > 256)
    {
        return Failure(StoreCode::CorruptData, QStringLiteral("代理端口或例外列表不合法，已使用系统代理默认值。"));
    }
    options.host = object.value(QStringLiteral("host")).toString().toUtf8().toStdString();
    options.port = static_cast<std::uint16_t>(port.toInt());
    options.username = object.value(QStringLiteral("username")).toString().toUtf8().toStdString();
    for (const auto& value : object.value(QStringLiteral("bypassHosts")).toArray())
    {
        if (!value.isString())
        {
            return Failure(StoreCode::CorruptData, QStringLiteral("代理例外列表包含非法字段，已使用系统代理默认值。"));
        }
        options.bypassHosts.push_back(value.toString().toUtf8().toStdString());
    }
    return ProxySettingsStore::ValidateOptions(options).IsSuccess() ? StoreResult() : Failure(StoreCode::CorruptData, QStringLiteral("代理设置值不合法，已使用系统代理默认值；原文件不会被覆盖。"));
}
StoreResult ReadFile(const QString& path, bool& exists, QByteArray& bytes)
{
    const QFileInfo info(path);
    exists = info.exists();
    if (info.isSymLink() || (exists && !info.isFile()))
    {
        return Failure(StoreCode::IoError, QStringLiteral("代理设置不是可读取的普通文件，原配置保持不变。"));
    }
    if (!exists)
    {
        return {};
    }
    if (info.size() > numFileBytes)
    {
        return Failure(StoreCode::FileTooLarge, QStringLiteral("代理设置文件超过限额，原配置保持不变。"));
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return Failure(StoreCode::IoError, QStringLiteral("代理设置无法读取，原配置保持不变。"));
    }
    bytes = file.read(numFileBytes + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() > numFileBytes)
    {
        return Failure(StoreCode::IoError, QStringLiteral("读取代理设置失败，原配置保持不变。"));
    }
    return {};
}
} // namespace

ProxySettingsStore::ProxySettingsStore() : options(DefaultOptions())
{
}
QString ProxySettingsStore::GetPathForConnectionConfig(const QString& connectionConfigPath)
{
    return connectionConfigPath.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(connectionConfigPath).absoluteFilePath()) + QStringLiteral(".proxy.json");
}
const ProxyOptions& ProxySettingsStore::GetOptions() const noexcept
{
    return options;
}
StoreResult ProxySettingsStore::ValidateOptions(const ProxyOptions& options)
{
    if (ModeKey(options.mode).isEmpty() || TypeKey(options.type).isEmpty())
    {
        return Failure(StoreCode::InvalidInput, QStringLiteral("请选择有效的代理模式与类型。"));
    }
    std::size_t total = options.host.size() + options.username.size() + options.password.size();
    if (!IsValidUtf8Text(options.host, 4096) || !IsValidUtf8Text(options.username, 16384) || !IsValidUtf8Text(options.password, 16384) || options.bypassHosts.size() > 256)
    {
        return Failure(StoreCode::InvalidInput, QStringLiteral("代理设置含非法文本或超过字段限额。"));
    }
    for (const auto& host : options.bypassHosts)
    {
        if (host.empty() || !IsValidUtf8Text(host, 4096) || HasControlCharacters(host) || host.find_first_of(" \t,;") != std::string::npos)
        {
            return Failure(StoreCode::InvalidInput, QStringLiteral("不代理的地址应逐项填写主机、IP或通配主机，不能包含空项或分隔符。"));
        }
        total += host.size();
    }
    if (total > numTextBytes || HasControlCharacters(options.host) || HasControlCharacters(options.username) || HasControlCharacters(options.password))
    {
        return Failure(StoreCode::InvalidInput, QStringLiteral("代理设置含控制字符或总文本超过64KiB。"));
    }
    if (options.host.find_first_of(" /\\@?#") != std::string::npos || (options.mode == ProxyMode::Custom && (options.host.empty() || options.port == 0)))
    {
        return Failure(StoreCode::InvalidInput, QStringLiteral("自定义代理需要主机名/IP与1至65535的端口；不要包含路径、查询或片段。"));
    }
    if (options.mode == ProxyMode::Custom)
    {
        const auto host = QString::fromStdString(options.host);
        const auto authority = host.contains(QLatin1Char(':')) && !host.startsWith(QLatin1Char('[')) ? QLatin1Char('[') + host + QLatin1Char(']') : host;
        const QUrl endpoint(QStringLiteral("http://") + authority + QLatin1Char(':') + QString::number(options.port) + QLatin1Char('/'), QUrl::StrictMode);
        if (options.host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._:[]") != std::string::npos || !endpoint.isValid() || endpoint.host().isEmpty())
        {
            return Failure(StoreCode::InvalidInput, QStringLiteral("自定义代理主机或IPv6地址不合法；国际化主机名需要规范化后使用。"));
        }
    }
    if (options.mode == ProxyMode::Custom && options.username.empty() && !options.password.empty())
    {
        return Failure(StoreCode::InvalidInput, QStringLiteral("填写代理密码时还需要用户名；无需认证时两项均留空。"));
    }
    return {};
}
StoreResult ProxySettingsStore::Load(const QString& connectionConfigPath)
{
    options = DefaultOptions();
    path = GetPathForConnectionConfig(connectionConfigPath);
    blockedSave = StoreCode::ReadOnly;
    baselineExists = false;
    baselineHash.clear();
    if (path.isEmpty())
    {
        return Failure(StoreCode::InvalidInput, QStringLiteral("尚未明确指定代理设置对应的连接目录。"));
    }
    QByteArray bytes;
    auto result = ReadFile(path, baselineExists, bytes);
    auto candidate = DefaultOptions();
    if (result.IsSuccess() && baselineExists)
    {
        result = Decode(bytes, candidate);
    }
    baselineHash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    if (!result.IsSuccess())
    {
        return result;
    }
    options = std::move(candidate);
    blockedSave = StoreCode::Ok;
    return {StoreCode::Ok, QString(), baselineExists};
}
StoreResult ProxySettingsStore::Save(const ProxyOptions& inputOptions)
{
    const auto validation = ValidateOptions(inputOptions);
    if (!validation.IsSuccess())
    {
        return validation;
    }
    options = inputOptions;
    if (path.isEmpty() || blockedSave != StoreCode::Ok)
    {
        return Failure(StoreCode::ReadOnly, QStringLiteral("代理设置处于未指定、只读或损坏状态，原文件不会被覆盖。"));
    }
    const auto bytes = Encode(options);
    if (bytes.size() > numFileBytes)
    {
        return Failure(StoreCode::FileTooLarge, QStringLiteral("编码后的代理设置超过文件限额，原配置保持不变。"));
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
    {
        return Failure(StoreCode::IoError, QStringLiteral("无法创建代理设置目录。"));
    }
    QLockFile lock(path + QStringLiteral(".lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0))
    {
        return Failure(StoreCode::Conflict, QStringLiteral("代理设置写入冲突，不会覆盖其他实例的配置。"));
    }
    bool exists = false;
    QByteArray current;
    const auto read = ReadFile(path, exists, current);
    if (!read.IsSuccess())
    {
        return read;
    }
    if (exists != baselineExists || QCryptographicHash::hash(current, QCryptographicHash::Sha256) != baselineHash)
    {
        blockedSave = StoreCode::Conflict;
        return Failure(StoreCode::Conflict, QStringLiteral("代理设置已被其他操作修改，原文件不会被覆盖。"));
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
    {
        file.cancelWriting();
        return Failure(StoreCode::IoError, QStringLiteral("写入代理设置失败，原文件保持不变。"));
    }
    if (!file.commit())
    {
        return Failure(StoreCode::IoError, QStringLiteral("无法原子保存代理设置，原文件保持不变。"));
    }
    baselineExists = true;
    baselineHash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    return {StoreCode::Ok, QString(), true};
}
} // namespace app
} // namespace mapweaver
