#pragma once

#include "ConnectionStore.h"
#include <QByteArray>

namespace mapweaver
{
namespace app
{
/** @brief 单个窗口对应的面板布局文件。只在 GUI 线程使用，不保存地图、连接内容或系统设置。 */
class WorkspaceLayoutStore final
{
public:
    /** @brief 读取指定连接配置旁的布局。缺文件不创建；坏格式/未知版本保持只读。 */
    StoreResult Load(const QString& configPath);
    const QByteArray& GetLayout() const noexcept;
    void ProtectInvalidState() noexcept; ///< Qt 不认识已读布局时也禁止退出覆盖原件。
    /** @brief 原子保存有界的 Qt 布局字节；与载入基线冲突则保留外部文件。 */
    StoreResult Save(const QByteArray& layout);

private:
    QString path;
    QByteArray original;
    QByteArray layout;
    bool existed = false;
    bool protectedFile = true;
};
}
}
