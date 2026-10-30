#include "MapController.h"
#include "ConnectionStore.h"
#include "QtNotificationContext.h"
#include "ServiceBrowserModel.h"
#include "ViewGeometry.h"
#include "wms/WmsSourceBounds.h"
#include <QPointer>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <limits>
#include <mapweaver/BoundsSnapshot.h>
#include <mapweaver/ViewBoundsSnapshot.h>

namespace mapweaver
{
namespace app
{
namespace
{
Status MapError(const StatusCode code, const char* diagnostic)
{
    return Status::Error(code, OperationStage::Validation, diagnostic);
}
bool ValidExtent(const std::array<double, 4>& extent)
{
    return std::all_of(extent.begin(), extent.end(), [](const double value)
                       {
                           return std::isfinite(value);
                       }) &&
           extent[0] < extent[2] && extent[1] < extent[3];
}
Result<QSize> PhysicalSize(const QSize& logical, const double ratio)
{
    if (!std::isfinite(ratio) || ratio <= 0.0 || logical.width() < 0 || logical.height() < 0)
    {
        return Result<QSize>::Failure(MapError(StatusCode::InvalidArgument, "视口尺寸或设备像素比无效"));
    }
    const auto width = std::floor(logical.width() * ratio + 0.5);
    const auto height = std::floor(logical.height() * ratio + 0.5);
    if (width > std::numeric_limits<int>::max() || height > std::numeric_limits<int>::max())
    {
        return Result<QSize>::Failure(MapError(StatusCode::InvalidArgument, "物理视口尺寸无法表达"));
    }
    return Result<QSize>::Success(QSize(static_cast<int>(width), static_cast<int>(height)));
}
Result<std::array<double, 2>> GeographicHalfExtents(const CrsSnapshot& crs, const DisplayAxisMapping& mapping)
{
    using Output = Result<std::array<double, 2>>;
    const auto canonical = crs.GetDefaultDisplayMapping();
    if (!canonical.IsSuccess())
    {
        return Output::Failure(canonical.GetStatus());
    }
    const auto& axes = crs.GetAxes();
    if (axes.size() != 2 || mapping.xAxisIndex > 1 || mapping.yAxisIndex > 1 || mapping.xAxisIndex == mapping.yAxisIndex)
    {
        return Output::Failure(MapError(StatusCode::InvalidArgument, "地理显示轴映射无效"));
    }
    const auto pi = std::acos(-1.0);
    return Output::Success({{(mapping.xAxisIndex == canonical.GetValue()->xAxisIndex ? pi : pi / 2.0) / axes[mapping.xAxisIndex].unitToSi, (mapping.yAxisIndex == canonical.GetValue()->xAxisIndex ? pi : pi / 2.0) / axes[mapping.yAxisIndex].unitToSi}});
}
Result<ViewSpec> ExtentView(const std::shared_ptr<const CrsSnapshot>& crs, const DisplayAxisMapping& mapping, const std::array<double, 4>& extent, const QSize& size)
{
    if (!crs || !ValidExtent(extent))
    {
        return Result<ViewSpec>::Failure(MapError(StatusCode::InvalidArgument, "请提供合法CRS及有限的显示平面范围"));
    }
    if (size.width() <= 0 || size.height() <= 0)
    {
        return Result<ViewSpec>::Failure(MapError(StatusCode::NotReady, "地图视口尚无正的物理尺寸"));
    }
    auto step = std::max((extent[2] - extent[0]) / size.width(), (extent[3] - extent[1]) / size.height());
    const auto centerX = extent[0] / 2.0 + extent[2] / 2.0;
    const auto centerY = extent[1] / 2.0 + extent[3] / 2.0;
    if (!std::isfinite(step) || step <= 0.0)
    {
        return Result<ViewSpec>::Failure(MapError(StatusCode::InvalidArgument, "范围在当前物理网格下无法有限表达"));
    }
    ViewSpec view;
    view.crs = crs;
    view.displayMapping = mapping;
    view.grid.numColumns = static_cast<std::uint32_t>(size.width());
    view.grid.numRows = static_cast<std::uint32_t>(size.height());
    if (crs->GetKind() == CrsKind::Geographic)
    {
        const auto domain = GeographicHalfExtents(*crs, mapping);
        if (!domain.IsSuccess())
        {
            return Result<ViewSpec>::Failure(domain.GetStatus());
        }
        const auto& halfExtents = *domain.GetValue();
        if (extent[0] < -halfExtents[0] || extent[2] > halfExtents[0] || extent[1] < -halfExtents[1] || extent[3] > halfExtents[1])
        {
            return Result<ViewSpec>::Failure(MapError(StatusCode::OutsideDomain, "明确输入的范围超出地理坐标有效域"));
        }
        const auto availableX = 2.0 * std::min(halfExtents[0] - centerX, halfExtents[0] + centerX);
        const auto availableY = 2.0 * std::min(halfExtents[1] - centerY, halfExtents[1] + centerY);
        bool fitted = false;
        // 只减少绘图物理矩形并由现有控件居中留白；不裁掉输入范围、不扩张合法地理域。
        // 奇数视口可能要同时减少两轴像素数，才可用同一步长完整覆盖全球边界。
        for (int attempt = 0; attempt < 64; attempt++)
        {
            const auto columns = std::min(static_cast<double>(view.grid.numColumns), std::floor(availableX / step));
            const auto rows = std::min(static_cast<double>(view.grid.numRows), std::floor(availableY / step));
            if (columns < 1.0 || rows < 1.0)
            {
                break;
            }
            view.grid.numColumns = static_cast<std::uint32_t>(columns);
            view.grid.numRows = static_cast<std::uint32_t>(rows);
            const auto requiredStep = std::max((extent[2] - extent[0]) / columns, (extent[3] - extent[1]) / rows);
            if (requiredStep <= step)
            {
                fitted = true;
                break;
            }
            step = requiredStep;
        }
        if (!fitted)
        {
            return Result<ViewSpec>::Failure(MapError(StatusCode::InvalidArgument, "当前像素视口无法在地理域内等比例完整容纳该范围"));
        }
    }
    const auto originX = centerX - step * view.grid.numColumns / 2.0;
    const auto originY = centerY + step * view.grid.numRows / 2.0;
    view.grid.transform = {{originX, detail::GetExpressibleStep(originX, step, view.grid.numColumns), 0.0, originY, 0.0, detail::GetExpressibleStep(originY, -step, view.grid.numRows)}};
    if (!std::isfinite(step) || step <= 0.0 || !std::all_of(view.grid.transform.begin(), view.grid.transform.end(), [](const double value)
                                                            {
                                                                return std::isfinite(value);
                                                            }) ||
        view.grid.transform[1] <= 0.0 || view.grid.transform[5] >= 0.0)
    {
        return Result<ViewSpec>::Failure(MapError(StatusCode::InvalidArgument, "范围在当前物理网格下无法有限表达"));
    }
    return Result<ViewSpec>::Success(std::move(view));
}
Result<std::array<double, 4>> SourceExtent(const LayerSource& source)
{
    const auto extent = mapweaver::detail::GetWmsSourceDisplayBounds(source);
    return extent.GetStatus().GetCode() == StatusCode::NotReady ? Result<std::array<double, 4>>::Failure(MapError(StatusCode::NotReady, "该来源请求CRS没有可直接使用的有限范围，请明确输入地图范围")) : extent;
}
bool SameConnectionInput(const ConnectionRecord& record, const WmsConnectionSpec& original)
{
    if (record.protocol != ConnectionProtocol::Wms || record.url.toUtf8().toStdString() != original.url || record.preferredVersion != original.preferredVersion || record.allowHttp != original.allowHttp || record.crsAliases.size() != original.crsAliases.size())
    {
        return false;
    }
    for (std::size_t index = 0; index < record.crsAliases.size(); index++)
    {
        const auto& first = record.crsAliases[index];
        const auto& second = original.crsAliases[index];
        if (first.identifier != second.identifier || first.definition.dialect != second.definition.dialect || first.definition.text != second.definition.text)
        {
            return false;
        }
    }
    return true;
}
} // namespace

struct MapController::Private
{
    struct Receiver
    {
        MapController* controller = nullptr; // 仅GUI线程读写，核心handler只持此状态的weak_ptr。
    };
    struct Discovery
    {
        QUuid connectionId;
        std::uint64_t revision = 0;
        WmsConnectionSpec input;
        std::shared_ptr<TaskHandle> task;
    };
    std::shared_ptr<Runtime> runtime;
    std::shared_ptr<MapSession> session;
    QPointer<ServiceBrowserModel> browser;
    QObject* dispatcher = nullptr;
    std::shared_ptr<QtNotificationContext> notificationContext;
    std::shared_ptr<NotificationBinding> binding;
    std::shared_ptr<CloseHandle> bindingClose;
    std::shared_ptr<Receiver> receiver = std::make_shared<Receiver>();
    QTimer* pollTimer = nullptr;
    QTimer* wheelTimer = nullptr;
    std::vector<Discovery> discoveries;
    std::shared_ptr<TaskHandle> mapTask;
    std::shared_ptr<const FrameSnapshot> frame;
    SceneSpec scene;
    std::shared_ptr<const CrsSnapshot> canvasCrs;
    std::shared_ptr<const CrsSnapshot> requestedCrs;
    std::shared_ptr<TaskHandle> canvasCrsTask;
    std::uint64_t nextCrsRevision = 0;
    std::uint64_t pendingCrsRevision = 0;
    std::uint64_t canvasTargetRevision = 0;
    std::shared_ptr<TaskHandle> initialBoundsTask;
    SceneSpec initialScene;
    ViewSpec target;
    std::shared_ptr<TaskHandle> boundsTask;
    std::uint64_t boundsRevision = 0;
    MapWorkState stateBeforeBounds = MapWorkState::NoView;
    QSize physicalSize;
    double devicePixelRatio = 1.0;
    double acceptedDevicePixelRatio = 1.0;
    std::uint64_t generation = 0;
    std::uint64_t taskId = 0;
    std::uint64_t targetRevision = 0;
    bool hasView = false;
    bool closing = false;
    bool presentationCanceled = false;
    bool pendingNavigation = false;
    bool navigationTransition = false;
    bool viewportPending = false;
    MapWorkState workState = MapWorkState::NoView;
    Status lastStatus = Status::Ok();
    Status completionStatus = Status::Ok();
};

MapController::MapController(std::shared_ptr<Runtime> runtime, std::shared_ptr<MapSession> session, ServiceBrowserModel* browser, QObject* parent)
    : QObject(parent), state(new Private())
{
    state->runtime = std::move(runtime);
    state->session = std::move(session);
    state->browser = browser;
    state->receiver->controller = this;
    state->dispatcher = new QObject(this);
    state->notificationContext = std::make_shared<QtNotificationContext>(state->dispatcher);
    state->pollTimer = new QTimer(this);
    state->pollTimer->setInterval(20);
    connect(state->pollTimer, &QTimer::timeout, this, &MapController::PollOutcomes);
    state->wheelTimer = new QTimer(this);
    state->wheelTimer->setSingleShot(true);
    state->wheelTimer->setTimerType(Qt::PreciseTimer);
    state->wheelTimer->setInterval(75);
    connect(state->wheelTimer, &QTimer::timeout, this, [this]
            {
                CommitNavigation();
            });
    if (!state->runtime || !state->session)
    {
        state->lastStatus = MapError(StatusCode::InvalidArgument, "地图控制器需要合法运行时和会话");
        state->closing = true;
        return;
    }
    const std::weak_ptr<Private::Receiver> weakReceiver(state->receiver);
    const auto bound = state->session->BindNotifications(state->notificationContext, [weakReceiver](const Notification&)
                                                         {
                                                             if (const auto receiver = weakReceiver.lock())
                                                             {
                                                                 if (receiver->controller)
                                                                 {
                                                                     receiver->controller->PollOutcomes();
                                                                 }
                                                             }
                                                         });
    if (bound.IsSuccess())
    {
        state->binding = *bound.GetValue();
    }
    else
    {
        state->lastStatus = bound.GetStatus(); // 定时终态查询仍可用，不伪称通知已绑定。
    }
}
MapController::~MapController()
{
    PrepareClose();
}
Status MapController::Reject(const Status& status)
{
    DiscardNavigation();
    state->lastStatus = status;
    if (state->hasView)
    {
        state->target = state->scene.view;
    }
    emit StateChanged();
    return status;
}
void MapController::DiscardBounds()
{
    if (state->initialBoundsTask)
    {
        state->initialBoundsTask->Cancel();
        state->initialBoundsTask.reset();
        state->initialScene = SceneSpec();
        state->workState = MapWorkState::NoView;
    }
    if (state->boundsTask)
    {
        state->boundsTask->Cancel();
        state->boundsTask.reset();
        if (state->boundsRevision == state->targetRevision)
        {
            state->workState = state->stateBeforeBounds;
        }
    }
}
void MapController::DiscardCanvasCrs()
{
    const auto revision = state->pendingCrsRevision;
    if (!revision)
    {
        return;
    }
    if (state->canvasCrsTask)
    {
        state->canvasCrsTask->Cancel();
        state->canvasCrsTask.reset();
    }
    state->pendingCrsRevision = 0;
    state->requestedCrs.reset();
    QTimer::singleShot(0, this, [this, revision]
                       {
                           emit CanvasCrsChangeFinished(revision, MapError(StatusCode::Canceled, "画布CRS请求已被取消或新的操作取代"));
                       });
}
void MapController::DiscardNavigation()
{
    DiscardCanvasCrs();
    DiscardBounds();
    state->wheelTimer->stop();
    state->pendingNavigation = false;
    state->navigationTransition = false;
    if (state->hasView)
    {
        state->target = state->scene.view;
    }
    emit NavigationCanceled();
}
Status MapController::SetViewport(const QSize& logicalSize, const double devicePixelRatio)
{
    if (state->closing)
    {
        return Reject(MapError(StatusCode::Closed, "地图正在关闭"));
    }
    const auto physical = PhysicalSize(logicalSize, devicePixelRatio);
    if (!physical.IsSuccess())
    {
        return Reject(physical.GetStatus());
    }
    if (state->physicalSize == *physical.GetValue() && state->devicePixelRatio == devicePixelRatio)
    {
        return Status::Ok();
    }
    const auto latestTarget = state->hasView ? state->target : ViewSpec();
    DiscardNavigation();
    state->viewportPending = state->hasView;
    state->physicalSize = *physical.GetValue();
    state->devicePixelRatio = devicePixelRatio;
    if (!state->hasView || state->physicalSize.isEmpty())
    {
        emit StateChanged();
        return Status::Ok();
    }
    auto view = latestTarget;
    const auto oldGrid = view.grid;
    const auto factor = state->acceptedDevicePixelRatio / devicePixelRatio;
    const auto centerX = oldGrid.transform[0] + oldGrid.numColumns * oldGrid.transform[1] / 2.0 + oldGrid.numRows * oldGrid.transform[2] / 2.0;
    const auto centerY = oldGrid.transform[3] + oldGrid.numColumns * oldGrid.transform[4] / 2.0 + oldGrid.numRows * oldGrid.transform[5] / 2.0;
    view.grid.numColumns = static_cast<std::uint32_t>(state->physicalSize.width());
    view.grid.numRows = static_cast<std::uint32_t>(state->physicalSize.height());
    for (const auto index : {1, 2, 4, 5})
    {
        view.grid.transform[static_cast<std::size_t>(index)] *= factor;
    }
    if (view.crs->GetKind() == CrsKind::Geographic)
    {
        const auto domain = GeographicHalfExtents(*view.crs, view.displayMapping);
        if (!domain.IsSuccess())
        {
            return Reject(domain.GetStatus());
        }
        const auto& halfExtents = *domain.GetValue();
        const auto availableX = std::max(0.0, 2.0 * std::min(halfExtents[0] - centerX, halfExtents[0] + centerX));
        const auto availableY = std::max(0.0, 2.0 * std::min(halfExtents[1] - centerY, halfExtents[1] + centerY));
        const auto& affine = view.grid.transform;
        const bool normal = affine[2] == 0.0 && affine[4] == 0.0;
        const bool swapped = affine[1] == 0.0 && affine[5] == 0.0;
        if (normal || swapped)
        {
            const auto columns = std::min(static_cast<double>(view.grid.numColumns), std::floor((normal ? availableX : availableY) / std::abs(normal ? affine[1] : affine[4])));
            const auto rows = std::min(static_cast<double>(view.grid.numRows), std::floor((normal ? availableY : availableX) / std::abs(normal ? affine[5] : affine[2])));
            if (columns < 1.0 || rows < 1.0)
            {
                return Reject(MapError(StatusCode::OutsideDomain, "当前中心与比例在地理域内没有可显示的完整像素"));
            }
            view.grid.numColumns = static_cast<std::uint32_t>(columns);
            view.grid.numRows = static_cast<std::uint32_t>(rows);
        }
    }
    view.grid.transform[0] = centerX - view.grid.numColumns * view.grid.transform[1] / 2.0 - view.grid.numRows * view.grid.transform[2] / 2.0;
    view.grid.transform[3] = centerY - view.grid.numColumns * view.grid.transform[4] / 2.0 - view.grid.numRows * view.grid.transform[5] / 2.0;
    detail::MakeGridExpressible(view.grid);
    return ApplyView(view);
}
Result<ViewSpec> MapController::MakeView(std::shared_ptr<const CrsSnapshot> crs, const std::array<double, 4>& extent) const
{
    if (!crs)
    {
        return Result<ViewSpec>::Failure(MapError(StatusCode::InvalidCrs, "尚无已解析的地图CRS"));
    }
    const auto mapping = crs->GetDefaultDisplayMapping();
    return mapping.IsSuccess() ? ExtentView(crs, *mapping.GetValue(), extent, state->physicalSize) : Result<ViewSpec>::Failure(mapping.GetStatus());
}
Status MapController::Submit(SceneSpec scene, const double viewDevicePixelRatio, const bool navigation, const bool acceptsViewport)
{
    if (!navigation)
    {
        DiscardNavigation();
    }
    if (state->closing)
    {
        return Reject(MapError(StatusCode::Closed, "地图正在关闭"));
    }
    if (state->physicalSize.isEmpty())
    {
        return Reject(MapError(StatusCode::NotReady, "地图视口尚无正的物理尺寸"));
    }
    if (state->targetRevision == std::numeric_limits<std::uint64_t>::max())
    {
        return Reject(MapError(StatusCode::IdentityExhausted, "地图目标修订已耗尽"));
    }
    scene.outputs.whiteBackground = true;
    scene.outputs.rgba8 = true;
    const auto submitted = state->session->ApplyScene(scene);
    if (!submitted.IsSuccess())
    {
        return Reject(submitted.GetStatus());
    }
    const auto accepted = state->session->GetState();
    state->mapTask = *submitted.GetValue();
    state->taskId = accepted.currentTaskId;
    state->generation = accepted.generation;
    state->scene = std::move(scene);
    state->target = state->scene.view;
    state->hasView = true;
    state->canvasCrs = state->scene.view.crs;
    state->acceptedDevicePixelRatio = viewDevicePixelRatio;
    state->targetRevision++;
    state->workState = MapWorkState::Loading;
    state->presentationCanceled = false;
    state->pendingNavigation = false;
    state->navigationTransition = navigation;
    if (acceptsViewport)
    {
        state->viewportPending = false;
    }
    state->completionStatus = Status::Ok();
    state->lastStatus = Status::Ok();
    state->pollTimer->start();
    emit SceneChanged();
    emit StateChanged();
    return Status::Ok();
}
Status MapController::AddLayer(const WmsLayerSelection& selection)
{
    if (state->closing)
    {
        return Reject(MapError(StatusCode::Closed, "地图正在关闭"));
    }
    const auto source = state->runtime->CreateLayerSource(selection);
    if (!source.IsSuccess())
    {
        return Reject(source.GetStatus());
    }
    if (state->initialBoundsTask)
    {
        return Reject(MapError(StatusCode::NotReady, "首个图层的目标范围仍在解释，请稍后再加入图层"));
    }
    const bool initializesView = !state->hasView;
    if (!state->hasView && state->canvasCrs && state->canvasCrs != (*source.GetValue())->GetCrs())
    {
        // 缺少声明范围是可明确补录的输入状态，仍须同步交给窗口的高级范围入口。
        // 只有存在真实来源范围时才提交后续目标转换，不把异步错误泛化为手工补录。
        const auto extent = SourceExtent(**source.GetValue());
        if (!extent.IsSuccess())
        {
            return Reject(extent.GetStatus());
        }
        DiscardNavigation();
        LayerBoundsSpec spec;
        spec.sources.push_back(*source.GetValue());
        spec.targetCrs = state->canvasCrs;
        spec.displayMapping = *state->canvasCrs->GetDefaultDisplayMapping().GetValue();
        const auto bounds = state->session->ResolveLayerBounds(spec);
        if (!bounds.IsSuccess())
        {
            return Reject(bounds.GetStatus());
        }
        state->initialBoundsTask = *bounds.GetValue();
        state->initialScene.layers.push_back({*source.GetValue(), true});
        state->workState = MapWorkState::Loading;
        state->pollTimer->start();
        emit StateChanged();
        return Status::Ok();
    }
    auto candidate = state->scene;
    if (!state->hasView)
    {
        const auto extent = SourceExtent(**source.GetValue());
        if (!extent.IsSuccess())
        {
            return Reject(extent.GetStatus());
        }
        const auto view = MakeView((*source.GetValue())->GetCrs(), *extent.GetValue());
        if (!view.IsSuccess())
        {
            return Reject(view.GetStatus());
        }
        candidate.view = *view.GetValue();
    }
    candidate.layers.push_back({*source.GetValue(), true});
    return Submit(std::move(candidate), state->hasView ? state->acceptedDevicePixelRatio : state->devicePixelRatio, false, initializesView);
}
std::shared_ptr<const CrsSnapshot> MapController::GetCanvasCrs() const
{
    return state->canvasCrs;
}
Result<std::uint64_t> MapController::RequestCanvasCrs(std::shared_ptr<const CrsSnapshot> crs)
{
    using Output = Result<std::uint64_t>;
    if (state->closing || !crs)
    {
        return Output::Failure(MapError(state->closing ? StatusCode::Closed : StatusCode::InvalidCrs, "不能设置此画布CRS"));
    }
    const auto mapping = crs->GetDefaultDisplayMapping();
    if (!mapping.IsSuccess())
    {
        return Output::Failure(mapping.GetStatus());
    }
    if (state->nextCrsRevision == std::numeric_limits<std::uint64_t>::max())
    {
        return Output::Failure(MapError(StatusCode::IdentityExhausted, "画布CRS请求修订已耗尽"));
    }
    const auto currentView = state->target;
    DiscardNavigation();
    state->nextCrsRevision++;
    const auto revision = state->nextCrsRevision;
    state->pendingCrsRevision = revision;
    state->requestedCrs = crs;
    state->canvasTargetRevision = state->targetRevision;
    if (!state->hasView || crs == state->canvasCrs)
    {
        QTimer::singleShot(0, this, [this, revision, crs]
                           {
                               if (state->closing || state->pendingCrsRevision != revision)
                               {
                                   return;
                               }
                               state->pendingCrsRevision = 0;
                               state->requestedCrs.reset();
                               state->canvasCrs = crs;
                               emit StateChanged();
                               emit CanvasCrsChangeFinished(revision, Status::Ok());
                           });
        return Output::Success(revision);
    }
    ViewBoundsSpec spec;
    spec.sourceView = currentView;
    spec.targetCrs = crs;
    spec.targetDisplayMapping = *mapping.GetValue();
    const auto started = state->session->ResolveViewBounds(spec);
    if (!started.IsSuccess())
    {
        state->pendingCrsRevision = 0;
        state->requestedCrs.reset();
        return Output::Failure(started.GetStatus());
    }
    state->canvasCrsTask = *started.GetValue();
    state->pollTimer->start();
    return Output::Success(revision);
}
Status MapController::CancelCanvasCrsChange(const std::uint64_t revision)
{
    if (revision && state->pendingCrsRevision == revision)
    {
        DiscardCanvasCrs();
    }
    return Status::Ok();
}
Status MapController::ApplyView(const ViewSpec& view)
{
    auto candidate = state->scene;
    candidate.view = view;
    return Submit(std::move(candidate), state->devicePixelRatio, false, true);
}
Status MapController::Refresh()
{
    DiscardNavigation();
    if (state->closing)
    {
        return Reject(MapError(StatusCode::Closed, "地图正在关闭"));
    }
    if (!state->hasView)
    {
        return Reject(MapError(StatusCode::NoScene, "尚未接收地图场景"));
    }
    if (state->physicalSize.isEmpty())
    {
        return Reject(MapError(StatusCode::NotReady, "地图视口尚无正的物理尺寸"));
    }
    if (state->targetRevision == std::numeric_limits<std::uint64_t>::max())
    {
        return Reject(MapError(StatusCode::IdentityExhausted, "地图目标修订已耗尽"));
    }
    const auto refreshed = state->session->Refresh();
    if (!refreshed.IsSuccess())
    {
        return Reject(refreshed.GetStatus());
    }
    const auto accepted = state->session->GetState();
    state->mapTask = *refreshed.GetValue();
    state->generation = accepted.generation;
    state->taskId = accepted.currentTaskId;
    state->target = state->scene.view;
    state->targetRevision++;
    state->lastStatus = Status::Ok();
    state->completionStatus = Status::Ok();
    state->workState = MapWorkState::Loading;
    state->presentationCanceled = false;
    state->pollTimer->start();
    emit StateChanged();
    return Status::Ok();
}
Status MapController::Cancel()
{
    DiscardNavigation();
    if (state->closing)
    {
        return Reject(MapError(StatusCode::Closed, "地图正在关闭"));
    }
    if (state->mapTask)
    {
        const auto result = state->mapTask->Cancel();
        if (!result.IsSuccess())
        {
            return Reject(result);
        }
        state->presentationCanceled = true;
        state->pollTimer->start();
    }
    emit StateChanged();
    return Status::Ok();
}
Status MapController::SetLayerVisible(const std::uint64_t instanceId, const bool visible)
{
    auto candidate = state->scene;
    const auto found = std::find_if(candidate.layers.begin(), candidate.layers.end(), [&](const SceneLayer& layer)
                                    {
                                        return layer.source->GetInstanceId() == instanceId;
                                    });
    if (found == candidate.layers.end())
    {
        return Reject(MapError(StatusCode::InvalidArgument, "地图中没有该来源实例"));
    }
    found->isVisible = visible;
    return Submit(std::move(candidate), state->acceptedDevicePixelRatio);
}
Status MapController::MoveLayer(const std::uint64_t instanceId, const std::size_t bottomToTopIndex)
{
    auto candidate = state->scene;
    const auto found = std::find_if(candidate.layers.begin(), candidate.layers.end(), [&](const SceneLayer& layer)
                                    {
                                        return layer.source->GetInstanceId() == instanceId;
                                    });
    if (found == candidate.layers.end() || bottomToTopIndex >= candidate.layers.size())
    {
        return Reject(MapError(StatusCode::InvalidArgument, "来源实例或合成顺序无效"));
    }
    const auto layer = *found;
    candidate.layers.erase(found);
    candidate.layers.insert(candidate.layers.begin() + static_cast<std::ptrdiff_t>(bottomToTopIndex), layer);
    return Submit(std::move(candidate), state->acceptedDevicePixelRatio);
}
Status MapController::RemoveLayer(const std::uint64_t instanceId)
{
    auto candidate = state->scene;
    const auto found = std::find_if(candidate.layers.begin(), candidate.layers.end(), [&](const SceneLayer& layer)
                                    {
                                        return layer.source->GetInstanceId() == instanceId;
                                    });
    if (found == candidate.layers.end())
    {
        return Reject(MapError(StatusCode::InvalidArgument, "地图中没有该来源实例"));
    }
    candidate.layers.erase(found);
    return Submit(std::move(candidate), state->acceptedDevicePixelRatio);
}
Status MapController::RequestBounds(const std::vector<std::shared_ptr<const LayerSource>>& sources)
{
    if (state->closing)
    {
        return Reject(MapError(StatusCode::Closed, "地图正在关闭"));
    }
    if (!state->hasView || sources.empty())
    {
        return Reject(MapError(StatusCode::NoScene, "地图中尚无图层或目标"));
    }
    // 这里只检查声明是否存在；坐标关系和非线性范围转换全部交核心，不按显隐漏项。
    for (const auto& source : sources)
    {
        const auto extent = SourceExtent(*source);
        if (!extent.IsSuccess())
        {
            return Reject(extent.GetStatus());
        }
    }
    DiscardNavigation();
    LayerBoundsSpec spec;
    spec.sources = sources;
    spec.targetCrs = state->scene.view.crs;
    spec.displayMapping = state->scene.view.displayMapping;
    const auto submitted = state->session->ResolveLayerBounds(spec);
    if (!submitted.IsSuccess())
    {
        return Reject(submitted.GetStatus());
    }
    state->boundsTask = *submitted.GetValue();
    state->boundsRevision = state->targetRevision;
    state->stateBeforeBounds = state->workState;
    state->workState = MapWorkState::Loading;
    state->lastStatus = Status::Ok();
    state->pollTimer->start();
    emit StateChanged();
    return Status::Ok();
}
Status MapController::FitLayer(const std::uint64_t instanceId)
{
    const auto found = std::find_if(state->scene.layers.begin(), state->scene.layers.end(), [instanceId](const SceneLayer& layer)
    {
        return layer.source->GetInstanceId() == instanceId;
    });
    if (found == state->scene.layers.end())
    {
        return Reject(MapError(StatusCode::NoScene, "地图中尚无该图层"));
    }
    return RequestBounds({found->source});
}
Status MapController::FitAllLayers()
{
    std::vector<std::shared_ptr<const LayerSource>> sources;
    for (const auto& layer : state->scene.layers)
    {
        sources.push_back(layer.source);
    }
    return RequestBounds(sources);
}
Status MapController::PreviewNavigation(const ViewSpec& view)
{
    if (state->closing)
    {
        return Reject(MapError(StatusCode::Closed, "地图正在关闭"));
    }
    if (!state->hasView || state->physicalSize.isEmpty() || state->viewportPending)
    {
        return Reject(MapError(StatusCode::NotReady, "没有可导航的合法视图和物理尺寸"));
    }
    const auto& mapping = state->scene.view.displayMapping;
    const auto& nextMapping = view.displayMapping;
    if (view.crs != state->scene.view.crs || mapping.xAxisIndex != nextMapping.xAxisIndex || mapping.yAxisIndex != nextMapping.yAxisIndex || mapping.xSign != nextMapping.xSign || mapping.ySign != nextMapping.ySign)
    {
        return Reject(MapError(StatusCode::UnprovenCrsRelation, "导航预览不能改变目标CRS或显示轴映射"));
    }
    const auto& grid = view.grid;
    const auto determinant = grid.transform[1] * grid.transform[5] - grid.transform[2] * grid.transform[4];
    if (grid.numColumns != state->scene.view.grid.numColumns || grid.numRows != state->scene.view.grid.numRows || !grid.numColumns || !grid.numRows || !std::all_of(grid.transform.begin(), grid.transform.end(), [](const double value)
                                                                                                                                                                    {
                                                                                                                                                                        return std::isfinite(value);
                                                                                                                                                                    }) ||
        !std::isfinite(determinant) || determinant == 0.0)
    {
        return Reject(MapError(StatusCode::InvalidArgument, "导航预览网格无效；尺寸变化须使用正式视口入口"));
    }
    if (state->targetRevision == std::numeric_limits<std::uint64_t>::max())
    {
        return Reject(MapError(StatusCode::IdentityExhausted, "地图目标修订已耗尽"));
    }
    DiscardCanvasCrs();
    // 新导航意图先撤销辅助范围；不让旧范围保存的呈现状态覆盖新地图任务。
    DiscardBounds();
    state->target = view;
    state->targetRevision++;
    state->pendingNavigation = true;
    state->navigationTransition = true;
    state->lastStatus = Status::Ok();
    emit StateChanged();
    return Status::Ok();
}
Status MapController::QueueWheelNavigation(const ViewSpec& view)
{
    const auto result = PreviewNavigation(view);
    if (result.IsSuccess())
    {
        state->wheelTimer->start();
    }
    return result;
}
void MapController::BeginNavigationGesture()
{
    state->wheelTimer->stop();
}
Status MapController::CommitNavigation()
{
    state->wheelTimer->stop();
    if (!state->pendingNavigation)
    {
        return Status::Ok();
    }
    auto candidate = state->scene;
    candidate.view = state->target;
    return Submit(std::move(candidate), state->acceptedDevicePixelRatio, true);
}
bool MapController::CanPreviewFrame() const noexcept
{
    if (state->closing || state->viewportPending || !state->navigationTransition || !state->frame || !state->hasView || state->frame->GetMetadata().completeness == FrameCompleteness::Empty)
    {
        return false;
    }
    const auto& metadata = state->frame->GetMetadata();
    const auto& mapping = metadata.view.displayMapping;
    const auto& targetMapping = state->target.displayMapping;
    if (metadata.view.crs != state->target.crs || mapping.xAxisIndex != targetMapping.xAxisIndex || mapping.yAxisIndex != targetMapping.yAxisIndex || mapping.xSign != targetMapping.xSign || mapping.ySign != targetMapping.ySign || metadata.layers.size() != state->scene.layers.size())
    {
        return false;
    }
    for (std::size_t index = 0; index < metadata.layers.size(); index++)
    {
        if (metadata.layers[index].source != state->scene.layers[index].source || metadata.layers[index].isVisible != state->scene.layers[index].isVisible
            || (metadata.layers[index].processing && metadata.layers[index].processing->requestedPolicy != state->scene.layers[index].samplingPolicy))
        {
            return false;
        }
    }
    return true;
}
void MapController::UpdateConnections(const QVector<ConnectionRecord>& connections)
{
    if (state->closing || !state->browser)
    {
        return;
    }
    state->browser->SetConnections(connections);
    for (auto iterator = state->discoveries.begin(); iterator != state->discoveries.end();)
    {
        const auto connection = state->browser->FindConnection(iterator->connectionId);
        if (!connection || !SameConnectionInput(*connection, iterator->input))
        {
            iterator->task->Cancel();
            iterator = state->discoveries.erase(iterator);
        }
        else
        {
            iterator++;
        }
    }
}
Status MapController::DiscoverConnection(const QUuid& connectionId)
{
    if (state->closing || !state->browser)
    {
        return MapError(StatusCode::Closed, "服务浏览器已关闭");
    }
    const auto record = state->browser->FindConnection(connectionId);
    if (!record)
    {
        return MapError(StatusCode::InvalidArgument, "请选择一个保存连接");
    }
    const auto input = record->ToWmsConnection();
    const auto revision = state->browser->BeginDiscovery(connectionId);
    if (!revision.IsSuccess())
    {
        return revision.GetStatus();
    }
    for (auto iterator = state->discoveries.begin(); iterator != state->discoveries.end();)
    {
        if (iterator->connectionId == connectionId)
        {
            iterator->task->Cancel();
            iterator = state->discoveries.erase(iterator);
        }
        else
        {
            iterator++;
        }
    }
    const auto discovered = state->session->DiscoverWms(input);
    if (!discovered.IsSuccess())
    {
        state->browser->SetFailure(connectionId, *revision.GetValue(), discovered.GetStatus());
        return discovered.GetStatus(); // 发现有独立身份；其拒绝不能撤销待提交的地图导航。
    }
    state->discoveries.push_back({connectionId, *revision.GetValue(), input, *discovered.GetValue()});
    state->pollTimer->start();
    emit StateChanged();
    return Status::Ok();
}
bool MapController::IsDiscovering(const QUuid& connectionId) const
{
    return std::any_of(state->discoveries.begin(), state->discoveries.end(), [&](const auto& discovery)
                       {
                           return discovery.connectionId == connectionId;
                       });
}
Status MapController::CancelDiscovery(const QUuid& connectionId)
{
    const auto found = std::find_if(state->discoveries.begin(), state->discoveries.end(), [&](const auto& discovery)
                                    {
                                        return discovery.connectionId == connectionId;
                                    });
    if (state->closing || found == state->discoveries.end())
    {
        return MapError(state->closing ? StatusCode::Closed : StatusCode::NotReady, "此连接当前没有可停止的读取");
    }
    found->task->Cancel();
    const auto revision = found->revision;
    state->discoveries.erase(found);
    state->browser->SetFailure(connectionId, revision, MapError(StatusCode::Canceled, "已停止读取连接；可重新连接"));
    emit StateChanged();
    return Status::Ok();
}
void MapController::PollOutcomes()
{
    if (state->closing)
    {
        return;
    }
    bool changed = false;
    for (auto iterator = state->discoveries.begin(); iterator != state->discoveries.end();)
    {
        const auto outcome = iterator->task->GetOutcome();
        if (!outcome.IsSuccess())
        {
            iterator++;
            continue;
        }
        if (state->browser)
        {
            const auto source = outcome.GetValue()->GetWmsSource();
            if (source.IsSuccess())
            {
                state->browser->SetSource(iterator->connectionId, iterator->revision, *source.GetValue());
            }
            else
            {
                state->browser->SetFailure(iterator->connectionId, iterator->revision, source.GetStatus());
            }
        }
        iterator = state->discoveries.erase(iterator);
        changed = true;
    }
    if (state->mapTask)
    {
        const auto outcome = state->mapTask->GetOutcome();
        if (outcome.IsSuccess())
        {
            const auto frame = outcome.GetValue()->GetFrame();
            state->completionStatus = outcome.GetValue()->GetCompletionStatus();
            if (state->presentationCanceled)
            {
                state->workState = MapWorkState::Canceled; // 查询得到的核心终态仍原样保留，不重新授予GUI发布。
            }
            else if (frame.IsSuccess() && (*frame.GetValue())->GetMetadata().sessionId == state->session->GetState().sessionId && (*frame.GetValue())->GetMetadata().taskId == state->taskId && (*frame.GetValue())->GetMetadata().generation == state->generation)
            {
                state->frame = *frame.GetValue();
                const auto completeness = state->frame->GetMetadata().completeness;
                state->workState = completeness == FrameCompleteness::Empty ? MapWorkState::Empty : completeness == FrameCompleteness::Partial ? MapWorkState::Partial
                                                                                                                                               : MapWorkState::Ready;
                if (!state->pendingNavigation)
                {
                    state->navigationTransition = false;
                }
            }
            else
            {
                if (frame.IsSuccess())
                {
                    state->completionStatus = MapError(StatusCode::InternalError, "地图帧身份不属于当前已接收任务");
                }
                state->workState = state->completionStatus.GetCode() == StatusCode::Canceled ? MapWorkState::Canceled : MapWorkState::Failed;
            }
            if (state->boundsTask)
            {
                state->stateBeforeBounds = state->workState;
                state->workState = MapWorkState::Loading;
            }
            state->mapTask.reset();
            changed = true;
        }
    }
    if (state->boundsTask)
    {
        const auto outcome = state->boundsTask->GetOutcome();
        if (outcome.IsSuccess())
        {
            const auto revision = state->boundsRevision;
            state->boundsTask.reset();
            if (revision == state->targetRevision)
            {
                state->workState = state->stateBeforeBounds;
                const auto bounds = outcome.GetValue()->GetBounds();
                if (bounds.IsSuccess())
                {
                    const auto view = ExtentView(state->scene.view.crs, state->scene.view.displayMapping, (*bounds.GetValue())->GetExtent(), state->physicalSize);
                    if (view.IsSuccess())
                    {
                        ApplyView(*view.GetValue());
                    }
                    else
                    {
                        Reject(view.GetStatus());
                    }
                }
                else
                {
                    Reject(bounds.GetStatus());
                }
            }
            changed = true;
        }
    }
    if (state->initialBoundsTask)
    {
        const auto outcome = state->initialBoundsTask->GetOutcome();
        if (outcome.IsSuccess())
        {
            auto candidate = state->initialScene;
            state->initialScene = SceneSpec();
            state->initialBoundsTask.reset();
            const auto bounds = outcome.GetValue()->GetBounds();
            const auto view = bounds.IsSuccess() ? MakeView(state->canvasCrs, (*bounds.GetValue())->GetExtent()) : Result<ViewSpec>::Failure(bounds.GetStatus());
            if (view.IsSuccess())
            {
                candidate.view = *view.GetValue();
                Submit(std::move(candidate), state->devicePixelRatio, false, true);
            }
            else
            {
                state->workState = MapWorkState::Failed;
                Reject(view.GetStatus());
            }
            changed = true;
        }
    }
    if (state->canvasCrsTask)
    {
        const auto outcome = state->canvasCrsTask->GetOutcome();
        if (outcome.IsSuccess())
        {
            const auto revision = state->pendingCrsRevision;
            const auto requested = state->requestedCrs;
            const auto targetRevision = state->canvasTargetRevision;
            state->canvasCrsTask.reset();
            state->pendingCrsRevision = 0;
            state->requestedCrs.reset();
            Status completion = MapError(StatusCode::Canceled, "新的地图意图已取代此CRS请求");
            if (revision && targetRevision == state->targetRevision)
            {
                const auto bounds = outcome.GetValue()->GetViewBounds();
                const auto view = bounds.IsSuccess() ? MakeView(requested, (*bounds.GetValue())->GetExtent()) : Result<ViewSpec>::Failure(bounds.GetStatus());
                completion = view.IsSuccess() ? ApplyView(*view.GetValue()) : Reject(view.GetStatus());
            }
            emit CanvasCrsChangeFinished(revision, completion);
            changed = true;
        }
    }
    if (!state->mapTask && !state->boundsTask && !state->initialBoundsTask && !state->canvasCrsTask && state->discoveries.empty())
    {
        state->pollTimer->stop();
    }
    if (changed)
    {
        emit StateChanged();
    }
}
void MapController::PrepareClose()
{
    if (!state)
    {
        return;
    }
    DiscardCanvasCrs();
    DiscardBounds();
    state->closing = true;
    state->workState = MapWorkState::Closing;
    state->receiver->controller = nullptr;
    state->pollTimer->stop();
    state->wheelTimer->stop();
    state->pendingNavigation = false;
    state->navigationTransition = false;
    emit NavigationCanceled();
    if (state->mapTask)
    {
        state->mapTask->Cancel();
        state->mapTask.reset();
    }
    for (const auto& discovery : state->discoveries)
    {
        discovery.task->Cancel();
    }
    if (state->boundsTask)
    {
        state->boundsTask->Cancel();
        state->boundsTask.reset();
    }
    state->discoveries.clear();
    if (state->binding && !state->bindingClose)
    {
        state->bindingClose = state->binding->Close();
    }
    state->notificationContext->Deactivate();
}
const SceneSpec* MapController::GetScene() const noexcept
{
    return state->hasView ? &state->scene : nullptr;
}
const ViewSpec* MapController::GetTargetView() const noexcept
{
    return state->hasView ? &state->target : nullptr;
}
std::shared_ptr<const FrameSnapshot> MapController::GetFrame() const
{
    return state->frame;
}
MapWorkState MapController::GetWorkState() const noexcept
{
    return state->workState;
}
std::uint64_t MapController::GetGeneration() const noexcept
{
    return state->generation;
}
std::uint64_t MapController::GetTargetRevision() const noexcept
{
    return state->targetRevision;
}
bool MapController::IsFrameCurrent() const noexcept
{
    return state->frame && state->frame->GetMetadata().generation == state->generation && state->frame->GetMetadata().taskId == state->taskId && !state->closing && !state->presentationCanceled && !state->pendingNavigation && !state->viewportPending;
}
QString MapController::GetStatusText() const
{
    QString text;
    switch (state->workState)
    {
    case MapWorkState::NoView:
        text = QStringLiteral("尚未载入地图");
        break;
    case MapWorkState::Loading:
        text = QStringLiteral("正在更新地图");
        break;
    case MapWorkState::Ready:
        text = QStringLiteral("地图已完成");
        break;
    case MapWorkState::Partial:
        text = QStringLiteral("部分地图可用；存在来源失败");
        break;
    case MapWorkState::Empty:
        text = QStringLiteral("当前没有可见图层");
        break;
    case MapWorkState::Failed:
        text = QStringLiteral("地图更新失败");
        break;
    case MapWorkState::Canceled:
        text = QStringLiteral("本次地图显示已取消");
        break;
    case MapWorkState::Closing:
        text = QStringLiteral("正在关闭地图工作");
        break;
    }
    if (state->frame && !IsFrameCurrent())
    {
        text += QStringLiteral(" · 旧图（原代 %1）").arg(state->frame->GetMetadata().generation);
    }
    if (state->frame)
    {
        bool isBallpark = false;
        bool usedFallback = false;
        for (const auto& layer : state->frame->GetMetadata().layers)
        {
            // 部分分片失败仍可能贡献真实像素，质量提示不能以整层完整成功为前提。
            if (layer.processing && layer.processing->hasCoverage && layer.processing->coverageKind != CoverageKind::NoCoverage)
            {
                isBallpark = isBallpark || layer.processing->operation.isBallpark;
                usedFallback = usedFallback || layer.processing->operation.usedFallback;
            }
        }
        if (isBallpark)
        {
            text += IsFrameCurrent() ? QStringLiteral(" · 近似重投影（精度未知）") : QStringLiteral(" · 旧图近似重投影（精度未知）");
        }
        else if (usedFallback)
        {
            text += IsFrameCurrent() ? QStringLiteral(" · 使用可用替代坐标变换") : QStringLiteral(" · 旧图使用可用替代坐标变换");
        }
    }
    if (state->pendingNavigation)
    {
        text = QStringLiteral("导航预览（目标修订 %1） · ").arg(state->targetRevision) + text;
    }
    if (!state->lastStatus.IsSuccess())
    {
        text += QStringLiteral(" · 操作未接纳：") + QString::fromStdString(state->lastStatus.GetDiagnostic());
    }
    else if (!state->completionStatus.IsSuccess())
    {
        text += QStringLiteral(" · ") + QString::fromStdString(state->completionStatus.GetDiagnostic());
    }
    if (state->hasView)
    {
        text += QStringLiteral(" · 地图目标：%1").arg(QString::fromStdString(state->scene.view.crs->GetDefinition().text).left(160));
    }
    return text;
}
const Status& MapController::GetLastStatus() const noexcept
{
    return state->lastStatus;
}
const Status& MapController::GetWorkStatus() const noexcept
{
    return state->completionStatus;
}
QSize MapController::GetPhysicalSize() const noexcept
{
    return state->physicalSize;
}
bool MapController::CanNavigate() const noexcept
{
    return state->hasView && !state->closing && !state->viewportPending && !state->physicalSize.isEmpty() && (!state->frame || state->frame->GetMetadata().view.crs == state->target.crs);
}
bool MapController::HasPendingNavigation() const noexcept
{
    return state->pendingNavigation;
}
} // namespace app
} // namespace mapweaver
