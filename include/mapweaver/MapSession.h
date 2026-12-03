#pragma once
#include <mapweaver/ArcGisToken.h>
#include <mapweaver/WmtsSourceSnapshot.h>
#include <mapweaver/ArcGisSourceSnapshot.h>

#include <mapweaver/Notification.h>
#include <mapweaver/NotificationBinding.h>
#include <mapweaver/INotificationContext.h>
#include <mapweaver/TaskHandle.h>
#include <mapweaver/ArcGisOAuth.h>
#include <mapweaver/CrsDefinition.h>
#include <mapweaver/WmsConnectionSpec.h>
#include <mapweaver/SceneSpec.h>
#include <mapweaver/Identify.h>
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
    /** @brief 创建 S256 事务、绑定回环并受理异步换码。不会主动打开浏览器或更改地图。
     * @return 已在监听的登录对象或立即失败；任务终态给出有范围和有效期的身份，不返回秘密。 */
    Result<std::shared_ptr<ArcGisOAuthLogin>> BeginArcGisOAuth(const ArcGisOAuthRegistration& registration);
    /** @brief 仅向原登记换码端点刷新此运行时的 OAuth 身份；不打开浏览器、自动重试或重放。
     * @details 同一会话对此身份正在进行的续期复用同一任务。成功终态返回原身份，新令牌供其既有图层使用；
     * 不足以确认是否已轮换时不再次发送旧刷新令牌。已撤销、无刷新材料或其他运行时的身份不能续期。 */
    Result<std::shared_ptr<TaskHandle>> RefreshArcGisOAuth(const std::shared_ptr<ConnectionAuthentication>& identity);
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
     * @param connectionSpec 服务入口、请求策略及可选连接身份；成功入场后核心复制持有。
     * @return 入场任务或同步拒绝；实际成功/失败由GetOutcome/GetWmsSource查询。
     * @details 与其他发现独立；新快照不改写已加载来源。网络及CPU阶段沿同一总期限。
     */
    Result<std::shared_ptr<TaskHandle>> DiscoverWms(const WmsConnectionSpec& connectionSpec);
    /** @brief 读取 WMTS 1.0.0 能力。不修改地图代；取消及关闭与其他后台发现任务相同。 */
    Result<std::shared_ptr<TaskHandle>> DiscoverWmts(const WmtsConnectionSpec& connectionSpec);
    /** @brief 异步读取一个 ArcGIS 目录或服务；不切换场景、不自动加入图层，终态用 GetArcGisSource 读取。 */
    Result<std::shared_ptr<TaskHandle>> DiscoverArcGis(const ArcGisConnectionSpec& connectionSpec);
    /** @brief 向明确配置的 Server/Portal 端点一次性提交表单；不自动重试或跟随 POST 跳转。 */
    Result<std::shared_ptr<TaskHandle>> AcquireArcGisToken(const ArcGisTokenRequest& request, const std::string& username, const std::string& password);
    Result<std::shared_ptr<TaskHandle>> ExchangeArcGisToken(const ArcGisFederationRequest& request, const std::shared_ptr<ConnectionAuthentication>& portal);
    /**
     * @brief 按当前已出图帧异步查询可识别的 WMS、WMTS 或 ArcGIS 图层，不改地图代；一次点选内的子查询不互相撤销。
     * @param spec 原帧、物理像素、范围与可选服务格式；不接受其他会话/旧帧。
     * @return 准入任务或拒绝。用 GetOutcome/GetIdentify 读结果；新准入点击、换代和关闭撤销旧结果的当前资格。
     */
    Result<std::shared_ptr<TaskHandle>> Identify(const IdentifySpec& spec);
    std::shared_ptr<CloseHandle> Close(); ///< 幂等撤销并返回独立观察句柄。

private:
    friend class detail::RuntimeState;
    MapSession(std::shared_ptr<detail::RuntimeState> runtime, std::shared_ptr<detail::SessionRecord> record);
    std::shared_ptr<detail::RuntimeState> runtime;
    std::shared_ptr<detail::SessionRecord> record;
};
} // namespace mapweaver
