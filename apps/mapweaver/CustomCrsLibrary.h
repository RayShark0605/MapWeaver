#pragma once
#include "CustomCrsStore.h"
#include <mapweaver/MapSession.h>
#include <vector>
namespace mapweaver
{
namespace app
{
/**
 * @brief 单个Runtime/窗口拥有期的自定义库及真实解释缓存，仅在GUI线程使用。
 * @details 同id+定义修订可复用；不同条目即使WKT相同也不共享未知工程参考。
 * 保存/删除不修改已加载来源或活动画布持有的旧快照；重启不恢复旧进程身份。
 */
class CustomCrsLibrary
{
  public:
    explicit CustomCrsLibrary(std::shared_ptr<MapSession> session);
    StoreResult Load(const QString& configPath);
    StoreResult Save(const QVector<CustomCrsRecord>& records);
    const QVector<CustomCrsRecord>& GetRecords() const noexcept;
    std::shared_ptr<MapSession> GetSession() const;
    std::shared_ptr<const CrsSnapshot> FindResolved(const CustomCrsRecord& record) const;
    void RememberResolved(const CustomCrsRecord& record, std::shared_ptr<const CrsSnapshot> crs);

  private:
    struct Cached
    {
        CustomCrsRecord record;
        std::shared_ptr<const CrsSnapshot> crs;
    };
    CustomCrsStore store;
    std::shared_ptr<MapSession> session;
    std::vector<Cached> cache;
};
}
}
