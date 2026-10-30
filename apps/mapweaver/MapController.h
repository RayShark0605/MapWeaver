#pragma once

#include "ConnectionStore.h"
#include <mapweaver/Runtime.h>
#include <mapweaver/FrameSnapshot.h>
#include <QObject>
#include <QSize>

namespace mapweaver
{
namespace app
{
class ServiceBrowserModel;

/**
 * @brief 当前地图呈现/加载状态，合法旧帧和核心工作终态与此状态分开。
 * @details Canceled也包括核心已完成但尚未呈现时撤销GUI发布；不改核心终态或证明资源静止。
 */
enum class MapWorkState
{
    NoView,
    Loading,
    Ready,
    Partial,
    Empty,
    Failed,
    Canceled,
    Closing
};

/**
 * @brief 正式GUI地图控制器；所有来源、场景计算、图像和刷新均调用同一公开核心。
 * @details 仅在所属GUI线程操作。先由核心原子准入，再替换已接收场景和地图列表；
 * 拒绝保持原场景/目标，后台失败保留真实失败状态，不借旧图伪造新代。通知只触发有界
 * 查询，合并/失活时也定时查询实际任务终态。浏览器是GUI线程借用对象，不属于核心。
 */
class MapController final : public QObject
{
    Q_OBJECT
public:
    MapController(std::shared_ptr<Runtime> runtime, std::shared_ptr<MapSession> session, ServiceBrowserModel* browser = nullptr, QObject* parent = nullptr);
    ~MapController() override;
    /** @brief 设置实际逻辑尺寸及本窗口DPR；零尺寸只暂停提交，不发送图像任务。 */
    Status SetViewport(const QSize& logicalSize, double devicePixelRatio);
    /** @brief 将明确范围按像素比例拟合物理视口；必要时用较小网格居中留白，不扩地理域或裁掉输入范围。 */
    Result<ViewSpec> MakeView(std::shared_ptr<const CrsSnapshot> crs, const std::array<double, 4>& extent) const;
    Status AddLayer(const WmsLayerSelection& selection);
    Status ApplyView(const ViewSpec& view);
    /** @brief 独立于范围存在的画布CRS；空画布可预选，不虚构地理范围。 */
    std::shared_ptr<const CrsSnapshot> GetCanvasCrs() const;
    /** @brief 返回请求修订，不表示已应用；完成由之后的GUI事件轮次报告。 */
    Result<std::uint64_t> RequestCanvasCrs(std::shared_ptr<const CrsSnapshot> crs);
    /** @brief 仅撤销对应未应用请求，不撤回已成功接收的画布设置。 */
    Status CancelCanvasCrsChange(std::uint64_t revision);
    Status Refresh();
    Status Cancel();
    Status SetLayerVisible(std::uint64_t instanceId, bool visible);
    Status MoveLayer(std::uint64_t instanceId, std::size_t bottomToTopIndex);
    Status RemoveLayer(std::uint64_t instanceId);
    Status FitLayer(std::uint64_t instanceId);
    /** @brief 联合全部已加入图层，包括隐藏项；任一范围无法可靠解释就拒绝，不悄悄漏项。 */
    Status FitAllLayers();
    /** @brief 只改变GUI目标修订和完整旧帧预览；不向核心提交、不修改原始快照。 */
    Status PreviewNavigation(const ViewSpec& view);
    /** @brief 对最新导航目标启用唯一75ms精确定时器；连续滚轮仅提交最后目标。 */
    Status QueueWheelNavigation(const ViewSpec& view);
    void BeginNavigationGesture();         ///< 暂停滚轮待提交计时，保留当前目标作为拖动起点。
    Status CommitNavigation();             ///< 拖动释放或75ms到期时提交完整目标，拒绝回退已接收场景。
    bool CanPreviewFrame() const noexcept; ///< 仅同CRS/轴映射且来源身份一致的合法整帧。
    void UpdateConnections(const QVector<ConnectionRecord>& connections);
    Status DiscoverConnection(const QUuid& connectionId);
    bool IsDiscovering(const QUuid& connectionId) const; ///< 此连接是否仍持有GUI可发布的读取，不表示整个Runtime忙碌。
    /** @brief 仅撤销此连接读取/发布；不影响地图，不把Cancel返回当作后台静止。 */
    Status CancelDiscovery(const QUuid& connectionId);
    /** @brief 先撤GUI访问/新命令并取消所持任务；不等待，dispatcher仍由本对象持有。 */
    void PrepareClose();

    const SceneSpec* GetScene() const noexcept; ///< 已接收完整场景借用，下一次控制修改后应重新取得。
    const ViewSpec* GetTargetView() const noexcept;
    std::shared_ptr<const FrameSnapshot> GetFrame() const; ///< 保留合法原始帧，不改其元数据。
    MapWorkState GetWorkState() const noexcept;
    std::uint64_t GetGeneration() const noexcept;
    std::uint64_t GetTargetRevision() const noexcept;
    bool IsFrameCurrent() const noexcept;
    QString GetStatusText() const;                ///< 普通文本，包含旧图/失败/部分状态，不能当HTML。
    const Status& GetLastStatus() const noexcept; ///< 最近地图控制拒绝；独立发现错误由对应服务节点报告。
    const Status& GetWorkStatus() const noexcept; ///< 已查询到的任务完成状态；须结合工作终态读取，Loading不是成功。
    QSize GetPhysicalSize() const noexcept;
    bool CanNavigate() const noexcept;
    bool HasPendingNavigation() const noexcept;

signals:
    void SceneChanged();
    void StateChanged();
    void NavigationCanceled(); ///< 非导航命令/尺寸改变/拒绝时，控件结束旧手势，不由晚到帧触发。
    void CanvasCrsChangeFinished(std::uint64_t revision, const Status& status); ///< 真实范围解释及场景准入结果，不是最终地图帧成功。

  private:
    struct Private;
    std::unique_ptr<Private> state;
    Status Submit(SceneSpec scene, double viewDevicePixelRatio, bool navigation = false, bool acceptsViewport = false);
    void DiscardNavigation();
    void DiscardBounds();
    void DiscardCanvasCrs();
    Status Reject(const Status& status);
    Status RequestBounds(const std::vector<std::shared_ptr<const LayerSource>>& sources);
    void PollOutcomes();
};
} // namespace app
} // namespace mapweaver
