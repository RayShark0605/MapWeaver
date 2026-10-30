#pragma once

#include <mapweaver/RuntimeOptions.h>
#include <mapweaver/MapSession.h>
#include <mapweaver/LayerSource.h>

namespace mapweaver
{
namespace detail
{
class RuntimeState;
}

/**
 * @brief 非GUI C++14运行时，拥有控制执行域、受限CPU槽和独立异步收尾责任。
 * @details 创建不联网/下载/搜索资源；静态核心不提供热卸载。多个Runtime各有预算。
 * 最后门面析构先关闭子范围，由进程内独立收尾拥有者join，不在调用线程join或detach。
 * 进程退出会等待尚未收束的核心线程；无法合作停止的工作不得伪报静止。
 * 宿主不得依赖强引用环触发最后门面析构；handler强持所属门面时须显式Close解除绑定。
 */
class Runtime
{
public:
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
    /** @return 合法配置的句柄或失败；普通同步标准库分配失败仍可能抛出bad_alloc。 */
    static Result<std::shared_ptr<Runtime>> Create(const RuntimeOptions& options);
    ~Runtime();
    Result<std::shared_ptr<MapSession>> CreateMapSession(); ///< 创建无场景空会话，不绑定单一连接。
    /** @brief 有界校验并原子更新后续HTTP请求的代理；不联网、不清场景或取消在途任务。 */
    Status SetProxyOptions(const ProxyOptions& options);
    /** @return 当前代理值的独立副本，包括会话认证；关闭后仍可查询，调用者不得泄漏秘密。 */
    ProxyOptions GetProxyOptions() const;
    /**
     * @brief 校验本Runtime的完整能力选择并建立独立来源实例，不联网/查库/改地图目标。
     * @param selection 本Runtime成功发现的快照及真实图层/样式/格式/请求CRS。
     * @return 不可变来源或明确失败；关闭Runtime、外来/不完整/本批未支持选择拒绝。
     * @details 同组合每次成功创建不同实例；可在任意合法线程保留/释放，持续计量。
     */
    Result<std::shared_ptr<const LayerSource>> CreateLayerSource(const WmsLayerSelection& selection);
    std::shared_ptr<CloseHandle> Close(); ///< 幂等关闭，不等待宿主队列，不同步join。

private:
    explicit Runtime(std::shared_ptr<detail::RuntimeState> state);
    std::shared_ptr<detail::RuntimeState> state;
};
} // namespace mapweaver
