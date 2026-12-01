#pragma once

#include "resources/DatabaseVfs.h"
#include <memory>
#include <proj.h>

namespace mapweaver
{
namespace detail
{
/** @brief 由 Runtime 已核验的不可变 proj.db 字节建立一次 GTiff 工作线程专用的只读上下文。
 * @details 借用指针仅有效于本对象寿命内的同线程同步读。先销毁 PJ_CONTEXT，再注销内存 VFS，
 * 不改变宿主的 GDAL/PROJ 全局查找路径、缓存、默认网络状态或别的 Runtime。 */
class GtiffResourceContext final
{
  public:
    explicit GtiffResourceContext(const std::shared_ptr<const ResourceBundle>& bundle);
    ~GtiffResourceContext();
    GtiffResourceContext(const GtiffResourceContext&) = delete;
    GtiffResourceContext& operator=(const GtiffResourceContext&) = delete;
    PJ_CONTEXT* Get() const noexcept
    {
        return context;
    }

  private:
    std::unique_ptr<DatabaseVfs> database;
    PJ_CONTEXT* context = nullptr;
};
}
}
