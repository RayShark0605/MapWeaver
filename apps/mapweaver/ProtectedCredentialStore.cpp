#include "ProtectedCredentialStore.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dpapi.h>
#endif

namespace mapweaver
{
namespace app
{
namespace
{
constexpr qsizetype MaxSecretBytes = 2 * 65536 + 128; // 同一 OAuth 授权的 access 和 refresh 必须共同原子轮换。
constexpr qsizetype MaxFileBytes = 256 * 1024;
const QByteArray FileTag("MWCR\x01", 5);
Status StorageError(const StatusCode code, const char* diagnostic)
{
    return Status::Error(code, OperationStage::Processing, diagnostic);
}
bool ValidInput(const QUuid& id, const QByteArray& binding)
{
    return !id.isNull() && !binding.isEmpty() && binding.size() <= 65536;
}
#ifdef _WIN32
struct ProtectedBlob
{
    DATA_BLOB bytes{};
    ~ProtectedBlob()
    {
        if (bytes.pbData)
        {
            SecureZeroMemory(bytes.pbData, bytes.cbData);
            LocalFree(bytes.pbData);
        }
    }
};
QByteArray BindingDigest(const QUuid& id, const QByteArray& binding)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArrayLiteral("MapWeaver/Credential/1"));
    hash.addData(id.toRfc4122());
    hash.addData(binding);
    return hash.result();
}
DATA_BLOB AsBlob(const QByteArray& data)
{
    // DPAPI 的输入结构没有 const，但接口不写入输入数据。
    return {static_cast<DWORD>(data.size()), reinterpret_cast<BYTE*>(const_cast<char*>(data.constData()))};
}
#endif
}
ProtectedCredentialStore::ProtectedCredentialStore(const QString& connectionFile)
    : directory(connectionFile.isEmpty() ? QString() : QFileInfo(connectionFile).absoluteFilePath() + QStringLiteral(".credentials"))
{
}
QString ProtectedCredentialStore::EntryPath(const QUuid& id) const
{
    return QDir(directory).filePath(id.toString(QUuid::WithoutBraces) + QStringLiteral(".bin"));
}
bool ProtectedCredentialStore::IsSupported() noexcept
{
#ifdef _WIN32
    return true;
#else
    return false;
#endif
}
Status ProtectedCredentialStore::Remember(const QUuid& id, const QByteArray& binding, const QByteArray& secret, const QByteArray* expectedRevision, QByteArray* savedRevision) const
{
    if (directory.isEmpty() || !ValidInput(id, binding) || secret.isEmpty() || secret.size() > MaxSecretBytes)
    {
        return StorageError(StatusCode::InvalidArgument, "凭据标识、作用范围或长度无效");
    }
#ifdef _WIN32
    const auto digest = BindingDigest(id, binding);
    auto input = AsBlob(secret);
    auto entropy = AsBlob(digest);
    ProtectedBlob encrypted;
    if (!CryptProtectData(&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &encrypted.bytes) || encrypted.bytes.cbData == 0 || encrypted.bytes.cbData > MaxFileBytes - FileTag.size())
    {
        return StorageError(StatusCode::UnsupportedInput, "当前用户的凭据保护不可用；没有保存明文");
    }
    if (!QDir().mkpath(directory))
    {
        return StorageError(StatusCode::MissingResource, "无法创建受保护凭据目录");
    }
    const auto path = EntryPath(id);
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(0))
    {
        return StorageError(StatusCode::NotReady, "凭据条目正在使用，未覆盖");
    }
    if (expectedRevision)
    {
        QFile previous(path);
        if (expectedRevision->size() != 32 || !previous.open(QIODevice::ReadOnly) || previous.size() > MaxFileBytes || previous.read(FileTag.size()) != FileTag)
        {
            return StorageError(StatusCode::CredentialRevoked, "保存的 OAuth 授权已移除或更改，未覆盖");
        }
        const auto ciphertext = previous.read(MaxFileBytes + 1);
        if (ciphertext.isEmpty() || !previous.atEnd() || previous.error() != QFileDevice::NoError || QCryptographicHash::hash(ciphertext, QCryptographicHash::Sha256) != *expectedRevision)
        {
            return StorageError(StatusCode::CredentialRevoked, "保存的 OAuth 授权已被替换，未覆盖");
        }
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(FileTag) != FileTag.size() || file.write(reinterpret_cast<const char*>(encrypted.bytes.pbData), encrypted.bytes.cbData) != encrypted.bytes.cbData || !file.commit())
    {
        return StorageError(StatusCode::MissingResource, "无法原子保存受保护凭据");
    }
    if (savedRevision)
    {
        *savedRevision = QCryptographicHash::hash(QByteArrayView(reinterpret_cast<const char*>(encrypted.bytes.pbData), encrypted.bytes.cbData), QCryptographicHash::Sha256);
    }
    return Status::Ok();
#else
    return StorageError(StatusCode::UnsupportedInput, "此平台尚无可用的凭据保护后端；请只在本次会话使用");
#endif
}
Result<QByteArray> ProtectedCredentialStore::Recall(const QUuid& id, const QByteArray& binding, QByteArray* revision) const
{
    using Output = Result<QByteArray>;
    if (directory.isEmpty() || !ValidInput(id, binding))
    {
        return Output::Failure(StorageError(StatusCode::InvalidArgument, "凭据标识或作用范围无效"));
    }
#ifdef _WIN32
    QFile file(EntryPath(id));
    if (!file.open(QIODevice::ReadOnly))
    {
        return Output::Failure(StorageError(StatusCode::MissingResource, "没有可读取的受保护凭据"));
    }
    if (file.size() <= FileTag.size() || file.size() > MaxFileBytes || file.read(FileTag.size()) != FileTag)
    {
        return Output::Failure(StorageError(StatusCode::UnsupportedInput, "凭据条目版本或大小异常；未修改原文件"));
    }
    const auto encrypted = file.read(MaxFileBytes + 1);
    if (file.error() != QFileDevice::NoError || encrypted.isEmpty() || encrypted.size() > MaxFileBytes - FileTag.size() || !file.atEnd())
    {
        return Output::Failure(StorageError(StatusCode::UnexpectedResponse, "无法读取完整的受保护凭据"));
    }
    const auto digest = BindingDigest(id, binding);
    auto input = AsBlob(encrypted);
    auto entropy = AsBlob(digest);
    ProtectedBlob decrypted;
    if (!CryptUnprotectData(&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &decrypted.bytes) || decrypted.bytes.cbData == 0 || decrypted.bytes.cbData > MaxSecretBytes)
    {
        return Output::Failure(StorageError(StatusCode::UnsupportedInput, "凭据无法用当前用户及授权范围解密；请重新输入"));
    }
    if (revision) { *revision = QCryptographicHash::hash(encrypted, QCryptographicHash::Sha256); }
    return Output::Success(QByteArray(reinterpret_cast<const char*>(decrypted.bytes.pbData), decrypted.bytes.cbData));
#else
    return Output::Failure(StorageError(StatusCode::UnsupportedInput, "此平台尚无可用的凭据保护后端"));
#endif
}
Status ProtectedCredentialStore::Forget(const QUuid& id) const
{
    if (directory.isEmpty() || id.isNull())
    {
        return StorageError(StatusCode::InvalidArgument, "凭据条目标识无效");
    }
    const auto path = EntryPath(id);
    if (!QFileInfo::exists(directory))
    {
        return Status::Ok();
    }
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(0))
    {
        return StorageError(StatusCode::NotReady, "凭据条目正在使用，未删除");
    }
    return !QFileInfo::exists(path) || QFile::remove(path) ? Status::Ok() : StorageError(StatusCode::MissingResource, "未能删除此受保护凭据");
}
}
}
