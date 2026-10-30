#pragma once
#include "ConnectionStore.h"
#include <mapweaver/CrsDefinition.h>
namespace mapweaver
{
namespace app
{
namespace detail
{
class CustomCrsStoreAccess;
}
/** @brief 命名定义的持久值；定义修订变化产生新解释，改名不改修订或已加载来源。 */
struct CustomCrsRecord
{
    QUuid id;
    QUuid revision;
    QString name;
    CrsDefinition definition;
};
/**
 * @brief 应用自定义CRS库的有界原子存储，不修改PROJ数据库，仅在GUI线程使用。
 * @details schemaVersion=1；最多1024条、8MiB文件，名称/定义分别最多64KiB UTF-8。
 * Load不创建文件；未知/损坏、写锁或外改不覆盖，Save失败不发布新的已保存目录。
 * 这里只验证结构；能否解释须由管理窗口通过正式核心校验，不按定义文本合并身份。
 */
class CustomCrsStore
{
  public:
    CustomCrsStore();
    StoreResult Load(const QString& configPath);
    StoreResult Save(const QVector<CustomCrsRecord>& records);
    const QVector<CustomCrsRecord>& GetRecords() const noexcept;
    static QString GetPathForConnectionConfig(const QString& configPath);
    static StoreResult ValidateRecords(const QVector<CustomCrsRecord>& records);

  private:
    friend class detail::CustomCrsStoreAccess;
    QString path;
    QVector<CustomCrsRecord> records;
    QByteArray baselineHash;
    bool baselineExists = false;
    StoreCode blockedSave = StoreCode::ReadOnly;
    std::shared_ptr<detail::ConnectionFileOperations> fileOperations;
};
}
}
