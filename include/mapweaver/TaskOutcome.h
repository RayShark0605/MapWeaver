#pragma once

#include <mapweaver/Result.h>

#include <cstdint>
#include <memory>

namespace mapweaver
{
class WmsSourceSnapshot;
class WmtsSourceSnapshot;
class ArcGisSourceSnapshot;
class ConnectionAuthentication;
class CrsSnapshot;
class FrameSnapshot;
class IdentifySnapshot;
class BoundsSnapshot;
class CrsCatalogSnapshot;
class CrsMetadataSnapshot;
class ViewBoundsSnapshot;
namespace detail
{
class RuntimeState;
}

/** @brief 工作状态；终态不等价于通知已执行、已经呈现或后台已经静止。 */
enum class TaskState
{
    Queued,
    Running,
    Succeeded,
    Partial,
    Failed,
    Canceled,
    TimedOut
};
/** @brief 结果的明确类别；None只用于尚未形成合法终态的默认值。 */
enum class TaskOutcomeKind
{
    None,
    WmsSource,
    Crs,
    Frame,
    Bounds,
    CrsCatalog,
    CrsMetadata,
    ViewBounds,
    Identify,
    WmtsSource,
    ArcGisSource,
    Authentication
};

/**
 * @brief 可独立复制的终态记录，包含类别和真实工作完成状态，不借用后台缓冲。
 * @details GetOutcome成功表示取得该记录，不代表GetCompletionStatus成功。
 * 各类快照按类型持有；类型不符返回WrongResultKind，正确类型失败返回实际原因。
 * 只读快照可在会话关闭后保留，不因此取得新的发布资格。普通同步分配仍可能抛出。
 */
class TaskOutcome
{
public:
    TaskOutcome(); ///< 构造None/NotReady无值记录，不表示任何业务成功。
    /** @brief 点选的保留快照；有逐层结果时包括失败/部分结果，整体状态另由 GetCompletionStatus 判断。 */
    Result<std::shared_ptr<const IdentifySnapshot>> GetIdentify() const;
    TaskOutcomeKind GetKind() const noexcept;
    const Status& GetCompletionStatus() const noexcept; ///< 返回借用，寿命不超过本记录。
    Result<std::shared_ptr<const WmsSourceSnapshot>> GetWmsSource() const;
    Result<std::shared_ptr<const WmtsSourceSnapshot>> GetWmtsSource() const; ///< 仅 WMTS 发现成功时返回其只读目录。
    Result<std::shared_ptr<const ArcGisSourceSnapshot>> GetArcGisSource() const; ///< 只对 ArcGIS 发现任务有效。
    Result<std::shared_ptr<ConnectionAuthentication>> GetAuthentication() const; ///< 成功签发/交换后取得受限身份，不取得原始秘密。
    Result<std::shared_ptr<const CrsSnapshot>> GetCrs() const;
    Result<std::shared_ptr<const FrameSnapshot>> GetFrame() const;
    Result<std::shared_ptr<const BoundsSnapshot>> GetBounds() const;
    Result<std::shared_ptr<const ViewBoundsSnapshot>> GetViewBounds() const;
    Result<std::shared_ptr<const CrsCatalogSnapshot>> GetCrsCatalog() const;
    Result<std::shared_ptr<const CrsMetadataSnapshot>> GetCrsMetadata() const;

  private:
    friend class detail::RuntimeState;
    TaskOutcomeKind kind = TaskOutcomeKind::None;
    Status completionStatus;
    std::shared_ptr<const WmsSourceSnapshot> wmsSource;
    std::shared_ptr<const WmtsSourceSnapshot> wmtsSource;
    std::shared_ptr<const ArcGisSourceSnapshot> arcGisSource;
    std::shared_ptr<ConnectionAuthentication> authentication;
    std::shared_ptr<const CrsSnapshot> crs;
    std::shared_ptr<const FrameSnapshot> frame;
    std::shared_ptr<const IdentifySnapshot> identify;
    std::shared_ptr<const BoundsSnapshot> bounds;
    std::shared_ptr<const ViewBoundsSnapshot> viewBounds;
    std::shared_ptr<const CrsCatalogSnapshot> crsCatalog;
    std::shared_ptr<const CrsMetadataSnapshot> crsMetadata;
};
} // namespace mapweaver
