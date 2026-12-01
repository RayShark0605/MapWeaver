#pragma once

#include <mapweaver/Result.h>
#include <QByteArray>
#include <QString>
#include <QUuid>

namespace mapweaver
{
namespace app
{
/** @brief 只处理官方桌面的显式“记住/忘记”；构造不访问系统凭据、不读目录、不创建文件。
 * @details Windows 使用当前用户 DPAPI，文件与连接目录相邻，只按给定随机 ID 寻址。
 * binding 必须是同一身份授权配置的非秘密、稳定表示；改变目标或机制后不能解出旧条目。
 * 不抵御已能以相同用户执行代码的程序。没有可用保护后端时绝不以明文保存。 */
class ProtectedCredentialStore final
{
public:
    explicit ProtectedCredentialStore(const QString& connectionFile);
    static bool IsSupported() noexcept;
    /** @brief 原子保护保存。提供 expectedRevision 时须仍为同一密文版本；条目被忘记或替换后不得重建旧授权。 */
    Status Remember(const QUuid& id, const QByteArray& binding, const QByteArray& secret, const QByteArray* expectedRevision = nullptr, QByteArray* savedRevision = nullptr) const;
    Result<QByteArray> Recall(const QUuid& id, const QByteArray& binding, QByteArray* revision = nullptr) const; ///< 可返回与解密内容相同的密文版本；不枚举，不打印明文。
    Status Forget(const QUuid& id) const; ///< 条目已不存在视为成功；不删除目录或其他条目。

private:
    QString EntryPath(const QUuid& id) const;
    QString directory;
};
}
}
