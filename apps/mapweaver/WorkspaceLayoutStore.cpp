#include "WorkspaceLayoutStore.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>

namespace mapweaver
{
namespace app
{
namespace
{
constexpr qint64 maxLayoutBytes = 64 * 1024;
constexpr qint64 maxFileBytes = 2 * maxLayoutBytes;

StoreResult ReadLayoutFile(const QString& path, QByteArray& bytes, bool& exists)
{
    bytes.clear();
    exists = QFileInfo::exists(path);
    if (!exists)
    {
        return {};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return {StoreCode::IoError, QStringLiteral("不能读取工作台布局"), false};
    }
    bytes = file.read(maxFileBytes + 1);
    if (bytes.size() > maxFileBytes || !file.atEnd())
    {
        return {StoreCode::FileTooLarge, QStringLiteral("工作台布局文件超过上限"), false};
    }
    return file.error() == QFileDevice::NoError ? StoreResult{} : StoreResult{StoreCode::IoError, QStringLiteral("读取工作台布局失败"), false};
}
}

StoreResult WorkspaceLayoutStore::Load(const QString& configPath)
{
    path = configPath.isEmpty() ? QString() : configPath + QStringLiteral(".layout.json");
    protectedFile = true;
    layout.clear();
    original.clear();
    existed = false;
    if (path.isEmpty())
    {
        return {StoreCode::InvalidInput, QStringLiteral("未指定工作台配置位置"), false};
    }
    const auto read = ReadLayoutFile(path, original, existed);
    if (!read.IsSuccess())
    {
        return read;
    }
    if (existed)
    {
        const auto document = QJsonDocument::fromJson(original);
        if (!document.isObject() || !document.object().value(QStringLiteral("schemaVersion")).isDouble())
        {
            return {StoreCode::CorruptData, QStringLiteral("工作台布局格式无效，已保留原文件"), false};
        }
        const auto object = document.object();
        if (object.value(QStringLiteral("schemaVersion")).toDouble() != 1.0)
        {
            return {StoreCode::UnsupportedSchema, QStringLiteral("工作台布局版本未知，已保留原文件"), false};
        }
        const auto decoded = QByteArray::fromBase64Encoding(object.value(QStringLiteral("state")).toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded || decoded.decoded.isEmpty() || decoded.decoded.size() > maxLayoutBytes)
        {
            return {StoreCode::CorruptData, QStringLiteral("工作台布局不可读，已保留原文件"), false};
        }
        layout = decoded.decoded;
    }
    protectedFile = false;
    return {StoreCode::Ok, {}, existed};
}

const QByteArray& WorkspaceLayoutStore::GetLayout() const noexcept
{
    return layout;
}

void WorkspaceLayoutStore::ProtectInvalidState() noexcept
{
    protectedFile = true;
}

StoreResult WorkspaceLayoutStore::Save(const QByteArray& value)
{
    if (protectedFile || path.isEmpty())
    {
        return {StoreCode::ReadOnly, QStringLiteral("工作台布局文件受保护，已保留原件"), false};
    }
    if (value.isEmpty() || value.size() > maxLayoutBytes)
    {
        return {StoreCode::InvalidInput, QStringLiteral("工作台布局无法保存"), false};
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
    {
        return {StoreCode::IoError, QStringLiteral("不能创建工作台布局目录"), false};
    }
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(0))
    {
        return {StoreCode::Conflict, QStringLiteral("工作台布局正由其他窗口保存"), false};
    }
    QByteArray current;
    bool exists = false;
    const auto checked = ReadLayoutFile(path, current, exists);
    if (!checked.IsSuccess() || exists != existed || current != original)
    {
        return {StoreCode::Conflict, QStringLiteral("工作台布局在外部发生变化，未覆盖"), false};
    }
    const QJsonObject object{{QStringLiteral("schemaVersion"), 1}, {QStringLiteral("state"), QString::fromLatin1(value.toBase64())}};
    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
    {
        return {StoreCode::IoError, QStringLiteral("工作台布局写入失败，原文件保持"), false};
    }
    existed = true;
    original = bytes;
    layout = value;
    return {StoreCode::Ok, {}, true};
}
}
}
