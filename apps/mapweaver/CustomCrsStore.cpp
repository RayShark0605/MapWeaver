#include "CustomCrsStoreIo.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSet>
namespace mapweaver
{
namespace app
{
namespace
{
constexpr qint64 maxFileBytes = 8 * 1024 * 1024;
StoreResult CrsStoreError(const StoreCode code, const QString& message)
{
    return {code, message, false};
}
StoreResult ReadCrsFile(const QString& path, bool& exists, QByteArray& bytes)
{
    const QFileInfo info(path);
    exists = info.exists();
    if (info.isSymLink() || (exists && !info.isFile()))
    {
        return CrsStoreError(StoreCode::IoError, QStringLiteral("坐标系库不是普通文件，原内容保持不变。"));
    }
    if (!exists)
    {
        return {};
    }
    if (info.size() > maxFileBytes)
    {
        return CrsStoreError(StoreCode::FileTooLarge, QStringLiteral("坐标系库超过8MiB限额，原文件保持不变。"));
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return CrsStoreError(StoreCode::IoError, QStringLiteral("无法读取坐标系库。"));
    }
    bytes = file.read(maxFileBytes + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() > maxFileBytes)
    {
        return CrsStoreError(StoreCode::IoError, QStringLiteral("坐标系库读取失败，原内容保持不变。"));
    }
    return {};
}
QByteArray EncodeCrs(const QVector<CustomCrsRecord>& records)
{
    QJsonArray values;
    for (const auto& record : records)
    {
        values.append(QJsonObject{{QStringLiteral("id"), record.id.toString(QUuid::WithoutBraces)}, {QStringLiteral("revision"), record.revision.toString(QUuid::WithoutBraces)}, {QStringLiteral("name"), record.name}, {QStringLiteral("dialect"), static_cast<int>(record.definition.dialect)}, {QStringLiteral("definition"), QString::fromStdString(record.definition.text)}});
    }
    return QJsonDocument(QJsonObject{{QStringLiteral("schemaVersion"), 1}, {QStringLiteral("records"), values}}).toJson(QJsonDocument::Compact);
}
StoreResult DecodeCrs(const QByteArray& bytes, QVector<CustomCrsRecord>& records)
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject() || QString::fromUtf8(bytes).toUtf8() != bytes)
    {
        return CrsStoreError(StoreCode::CorruptData, QStringLiteral("坐标系库损坏，不会覆盖原文件。"));
    }
    const auto object = document.object();
    if (object.keys() != QStringList{QStringLiteral("records"), QStringLiteral("schemaVersion")} || object.value(QStringLiteral("schemaVersion")).toDouble(-1) != 1.0)
    {
        return CrsStoreError(StoreCode::UnsupportedSchema, QStringLiteral("坐标系库版本或结构尚不支持，不会覆盖原文件。"));
    }
    if (!object.value(QStringLiteral("records")).isArray() || object.value(QStringLiteral("records")).toArray().size() > 1024)
    {
        return CrsStoreError(StoreCode::CorruptData, QStringLiteral("坐标系库条目无效或超过限额。"));
    }
    for (const auto& value : object.value(QStringLiteral("records")).toArray())
    {
        if (!value.isObject())
        {
            return CrsStoreError(StoreCode::CorruptData, QStringLiteral("坐标系库条目不是对象。"));
        }
        const auto entry = value.toObject();
        if (entry.keys() != QStringList{QStringLiteral("definition"), QStringLiteral("dialect"), QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("revision")})
        {
            return CrsStoreError(StoreCode::UnsupportedSchema, QStringLiteral("坐标系条目结构尚不支持。"));
        }
        for (const auto& key : {QStringLiteral("id"), QStringLiteral("revision"), QStringLiteral("name"), QStringLiteral("definition")})
        {
            if (!entry.value(key).isString())
            {
                return CrsStoreError(StoreCode::CorruptData, QStringLiteral("坐标系条目文本字段非法。"));
            }
        }
        const auto dialect = entry.value(QStringLiteral("dialect"));
        if (!dialect.isDouble() || dialect.toDouble() != dialect.toInt(-1))
        {
            return CrsStoreError(StoreCode::CorruptData, QStringLiteral("坐标系定义类型非法。"));
        }
        records.push_back({QUuid(entry.value(QStringLiteral("id")).toString()), QUuid(entry.value(QStringLiteral("revision")).toString()), entry.value(QStringLiteral("name")).toString(), {static_cast<CrsDialect>(dialect.toInt()), entry.value(QStringLiteral("definition")).toString().toUtf8().toStdString()}});
    }
    return CustomCrsStore::ValidateRecords(records).IsSuccess() ? StoreResult() : CrsStoreError(StoreCode::CorruptData, QStringLiteral("坐标系库含非法值或重复身份。"));
}
}
CustomCrsStore::CustomCrsStore()
    : fileOperations(std::make_shared<detail::ConnectionFileOperations>())
{
}
QString CustomCrsStore::GetPathForConnectionConfig(const QString& configPath)
{
    return configPath.isEmpty() ? QString() : QFileInfo(configPath).absoluteFilePath() + QStringLiteral(".crs.json");
}
StoreResult CustomCrsStore::ValidateRecords(const QVector<CustomCrsRecord>& input)
{
    if (input.size() > 1024)
    {
        return CrsStoreError(StoreCode::InvalidInput, QStringLiteral("自定义坐标系最多1024条。"));
    }
    QSet<QUuid> identities;
    for (const auto& record : input)
    {
        const auto bytes = QByteArray::fromStdString(record.definition.text);
        const auto name = record.name.toUtf8();
        const auto dialect = record.definition.dialect;
        if (record.id.isNull() || record.revision.isNull() || identities.contains(record.id) || record.name.trimmed().isEmpty() || name.size() > 65536 || record.name.contains(QChar(0)) || record.name != QString::fromUtf8(name) || bytes.isEmpty() || bytes.size() > 65536 || bytes.contains('\0') || QString::fromUtf8(bytes).toUtf8() != bytes || (dialect != CrsDialect::Authority && dialect != CrsDialect::Wkt && dialect != CrsDialect::ProjJson && dialect != CrsDialect::Proj))
        {
            return CrsStoreError(StoreCode::InvalidInput, QStringLiteral("坐标系名称、身份或定义非法；名称及定义各最多64KiB UTF-8，不会截断。"));
        }
        identities.insert(record.id);
    }
    return {};
}
StoreResult CustomCrsStore::Load(const QString& configPath)
{
    path = GetPathForConnectionConfig(configPath);
    blockedSave = StoreCode::ReadOnly;
    if (path.isEmpty())
    {
        return CrsStoreError(StoreCode::InvalidInput, QStringLiteral("尚未指定坐标系库位置。"));
    }
    QByteArray bytes;
    const auto read = ReadCrsFile(path, baselineExists, bytes);
    if (!read.IsSuccess())
    {
        return read;
    }
    QVector<CustomCrsRecord> candidate;
    const auto decoded = baselineExists ? DecodeCrs(bytes, candidate) : StoreResult();
    if (!decoded.IsSuccess())
    {
        return decoded;
    }
    baselineHash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    records = std::move(candidate);
    blockedSave = StoreCode::Ok;
    return {StoreCode::Ok, {}, baselineExists};
}
StoreResult CustomCrsStore::Save(const QVector<CustomCrsRecord>& candidate)
{
    const auto valid = ValidateRecords(candidate);
    if (!valid.IsSuccess())
    {
        return valid;
    }
    if (path.isEmpty() || blockedSave != StoreCode::Ok)
    {
        return CrsStoreError(StoreCode::ReadOnly, QStringLiteral("坐标系库只读或尚未正确载入，原文件保持不变。"));
    }
    const auto bytes = EncodeCrs(candidate);
    if (bytes.size() > maxFileBytes)
    {
        return CrsStoreError(StoreCode::FileTooLarge, QStringLiteral("编码后的坐标系库超过8MiB。"));
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
    {
        return CrsStoreError(StoreCode::IoError, QStringLiteral("无法创建坐标系库目录。"));
    }
    QLockFile lock(path + QStringLiteral(".lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0))
    {
        return CrsStoreError(StoreCode::Conflict, QStringLiteral("坐标系库被其他写者锁定，请稍后重试。"));
    }
    bool exists = false;
    QByteArray current;
    const auto read = ReadCrsFile(path, exists, current);
    if (!read.IsSuccess())
    {
        return read;
    }
    if (exists != baselineExists || QCryptographicHash::hash(current, QCryptographicHash::Sha256) != baselineHash)
    {
        blockedSave = StoreCode::Conflict;
        return CrsStoreError(StoreCode::Conflict, QStringLiteral("坐标系库已被其他操作修改；草稿保留，原文件不会被覆盖。"));
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!fileOperations->Open(file) || fileOperations->Write(file, bytes) != bytes.size())
    {
        file.cancelWriting();
        return CrsStoreError(StoreCode::IoError, QStringLiteral("写入坐标系库失败；草稿保留，原文件不变。"));
    }
    if (!fileOperations->Commit(file))
    {
        return CrsStoreError(StoreCode::IoError, QStringLiteral("原子保存坐标系库失败；草稿保留，原文件不变。"));
    }
    records = candidate;
    baselineExists = true;
    baselineHash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    return {StoreCode::Ok, {}, true};
}
const QVector<CustomCrsRecord>& CustomCrsStore::GetRecords() const noexcept
{
    return records;
}
void detail::CustomCrsStoreAccess::SetFileOperations(CustomCrsStore& store, std::shared_ptr<ConnectionFileOperations> operations)
{
    store.fileOperations = operations ? std::move(operations) : std::make_shared<ConnectionFileOperations>();
}
}
}
