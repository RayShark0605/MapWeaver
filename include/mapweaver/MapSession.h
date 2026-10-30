#pragma once

#include <mapweaver/Notification.h>
#include <mapweaver/NotificationBinding.h>
#include <mapweaver/INotificationContext.h>
#include <mapweaver/TaskHandle.h>
#include <mapweaver/CrsDefinition.h>
#include <mapweaver/WmsConnectionSpec.h>
#include <mapweaver/SceneSpec.h>
#include <mapweaver/LayerBoundsSpec.h>
#include <mapweaver/ViewBoundsSpec.h>
#include <mapweaver/CrsCatalog.h>

namespace mapweaver
{
namespace detail
{
class RuntimeState;
struct SessionRecord;
} // namespace detail

/** @brief 会话当前意图的一致观察值；这里的工作数量不代替关闭屏障或最终呈现证据。 */
struct SessionState
{
    std::uint64_t sessionId = 0;
    std::uint64_t generation = 0;
    std::uint64_t currentTaskId = 0;
    std::uint32_t numActiveTasks = 0;
    bool isOpen = false;
};

/**
 * @brief 独立地图会话；控制提交在统一入场点线性化，通知在会话内串行。
 * @details 非阻塞重入关闭、取消、查询或新绑定合法；不得在自己的回调中等待自身静止。
 * 最后门面引用析构请求关闭，不join、不停止宿主事件循环；无Qt依赖。
 */
class MapSession
{
public:
    MapSession(const MapSession&) = delete;
    MapSession& operator=(const MapSession&) = delete;
    ~MapSession();
    SessionState GetState() const;
    /** @return 只接纳明确上下文和非空handler，不内联重放旧结果；故障不自动关会话。 */
    Result<std::shared_ptr<NotificationBinding>> BindNotifications(std::shared_ptr<INotificationContext> context, NotificationHandler handler);
    /** @return 为最后已接收完整场景建立新获取意图；尚无场景NoScene，关闭Closed。 */
    Result<std::shared_ptr<TaskHandle>> Refresh();
    /**
     * @brief 原子接收完整场景，逐可见实例获取/解释图像并生成只读终态帧。
     * @param sceneSpec 本Runtime的目标与来源，向量从底到顶；成功入场后复制持有。
     * @return 入场任务或同步拒绝；拒绝不换代、不取消旧意图，需warp时不暗改来源。
     * @details 后台失败保持真实终态；Partial可取得合法新帧但不是完整成功，失败不回旧帧。
     */
    Result<std::shared_ptr<TaskHandle>> ApplyScene(const SceneSpec& sceneSpec);
    /**
     * @brief 有界入场后在后台解释显式二维CRS，不联网、不修改地图场景代。
     * @param definition 拥有完整方言/文本的输入；成功入场后由核心复制持有。
     * @return 取得任务只表示入场成功；通过GetOutcome/GetCrs查询真实结果与失败原因。
     * @details 使用Runtime配置的固定资源；必要高度/历元不自动补值，取消/关闭沿统一任务契约。
     */
    Result<std::shared_ptr<TaskHandle>> ResolveCrs(const CrsDefinition& definition);
    /** @brief 后台查询固定数据库的轻量水平目录；不联网、不改变地图代。 */
    Result<std::shared_ptr<TaskHandle>> ListCrs(const CrsCatalogQuery& query);
    /** @brief 后台读取完整CRS详情；实际二维准入由结果的GetResolvedCrs独立表达。 */
    Result<std::shared_ptr<TaskHandle>> InspectCrs(const CrsDefinition& definition);
    /** @brief 异步解释全部来源的目标范围；不发GetMap、不换地图代，失败不偷偷漏项。 */
    Result<std::shared_ptr<TaskHandle>> ResolveLayerBounds(const LayerBoundsSpec& spec);
    /** @brief 异步转换已有视野的完整边界；不发GetMap、不换地图代，停止/错误不发布部分范围。 */
    Result<std::shared_ptr<TaskHandle>> ResolveViewBounds(const ViewBoundsSpec& spec);
    /**
     * @brief 异步获取并解释WMS能力及候选CRS；不改变地图代、不自动GetMap。
     * @param connectionSpec 匿名入口及显式策略，成功入场后核心复制持有。
     * @return 入场任务或同步拒绝；实际成功/失败由GetOutcome/GetWmsSource查询。
     * @details 与其他发现独立；新快照不改写已加载来源。网络及CPU阶段沿同一总期限。
     */
    Result<std::shared_ptr<TaskHandle>> DiscoverWms(const WmsConnectionSpec& connectionSpec);
    std::shared_ptr<CloseHandle> Close(); ///< 幂等撤销并返回独立观察句柄。

private:
    friend class detail::RuntimeState;
    MapSession(std::shared_ptr<detail::RuntimeState> runtime, std::shared_ptr<detail::SessionRecord> record);
    std::shared_ptr<detail::RuntimeState> runtime;
    std::shared_ptr<detail::SessionRecord> record;
};
} // namespace mapweaver
