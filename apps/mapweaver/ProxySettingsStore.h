#pragma once

#include "ConnectionStore.h"
#include <mapweaver/ProxyOptions.h>

namespace mapweaver
{
namespace app
{
/**
 * @brief 正式桌面代理设置的独立JSON存储，只在所属GUI线程使用，不读取全局QSettings。
 * @details 文件与显式连接目录相邻，并按连接文件名隔离；Load不创建目录，缺省为System。
 * Save原子保存普通参数，永不写入password；未知/损坏文件及外部修改不会被覆盖。
 * 此对象不修改Runtime或系统代理。内存值可能包含会话密码，调用者不得输出这些值。
 */
class ProxySettingsStore
{
public:
    ProxySettingsStore();
    /** @brief 读取指定连接文件对应的代理设置；失败使用System并返回不含路径/秘密的诊断。 */
    StoreResult Load(const QString& connectionConfigPath);
    /** @brief 只保存普通参数；失败保留原文件，不能据此撤销已经应用到Runtime的配置。 */
    StoreResult Save(const ProxyOptions& options);
    /** @return 本对象的内存值；引用到下次Load、Save或析构前有效，不得并发访问。 */
    const ProxyOptions& GetOptions() const noexcept;
    /** @brief 返回与连接文件相邻的独立绝对文件名；空输入返回空，不触及文件系统。 */
    static QString GetPathForConnectionConfig(const QString& connectionConfigPath);
    /** @brief GUI存储/编辑共享的有界值校验，不联网、不校验代理服务器是否可达。 */
    static StoreResult ValidateOptions(const ProxyOptions& options);

private:
    ProxyOptions options;
    QString path;
    QByteArray baselineHash;
    bool baselineExists = false;
    StoreCode blockedSave = StoreCode::ReadOnly;
};
} // namespace app
} // namespace mapweaver
