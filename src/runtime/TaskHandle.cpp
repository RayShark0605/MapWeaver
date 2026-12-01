#include <mapweaver/TaskHandle.h>
#include "RuntimeState.h"

namespace mapweaver
{
TaskOutcome::TaskOutcome()
    : completionStatus(Status::Error(StatusCode::NotReady, OperationStage::Processing, std::string()))
{
}
TaskOutcomeKind TaskOutcome::GetKind() const noexcept
{
    return kind;
}
const Status& TaskOutcome::GetCompletionStatus() const noexcept
{
    return completionStatus;
}

namespace
{
template <typename TSnapshot>
Result<std::shared_ptr<TSnapshot>> ReadOutcome(const TaskOutcomeKind actual, const TaskOutcomeKind expected, const Status& status, const std::shared_ptr<TSnapshot>& value)
{
    if (actual != expected)
    {
        return Result<std::shared_ptr<TSnapshot>>::Failure(Status::Error(StatusCode::WrongResultKind, OperationStage::Validation, std::string()));
    }
    if (value)
    {
        return Result<std::shared_ptr<TSnapshot>>::Success(value);
    }
    return Result<std::shared_ptr<TSnapshot>>::Failure(status.IsSuccess() ? Status::Error(StatusCode::InternalError, OperationStage::Processing, std::string()) : status);
}
} // namespace

Result<std::shared_ptr<const WmsSourceSnapshot>> TaskOutcome::GetWmsSource() const
{
    return ReadOutcome(kind, TaskOutcomeKind::WmsSource, completionStatus, wmsSource);
}
Result<std::shared_ptr<const WmtsSourceSnapshot>> TaskOutcome::GetWmtsSource() const
{
    return ReadOutcome(kind, TaskOutcomeKind::WmtsSource, completionStatus, wmtsSource);
}
Result<std::shared_ptr<const ArcGisSourceSnapshot>> TaskOutcome::GetArcGisSource() const
{
    return ReadOutcome(kind, TaskOutcomeKind::ArcGisSource, completionStatus, arcGisSource);
}
Result<std::shared_ptr<ConnectionAuthentication>> TaskOutcome::GetAuthentication() const
{
    return ReadOutcome(kind, TaskOutcomeKind::Authentication, completionStatus, authentication);
}
Result<std::shared_ptr<const CrsSnapshot>> TaskOutcome::GetCrs() const
{
    return ReadOutcome(kind, TaskOutcomeKind::Crs, completionStatus, crs);
}
Result<std::shared_ptr<const FrameSnapshot>> TaskOutcome::GetFrame() const
{
    return ReadOutcome(kind, TaskOutcomeKind::Frame, completionStatus, frame);
}
Result<std::shared_ptr<const IdentifySnapshot>> TaskOutcome::GetIdentify() const
{
    return ReadOutcome(kind, TaskOutcomeKind::Identify, completionStatus, identify);
}
Result<std::shared_ptr<const BoundsSnapshot>> TaskOutcome::GetBounds() const
{
    return ReadOutcome(kind, TaskOutcomeKind::Bounds, completionStatus, bounds);
}
Result<std::shared_ptr<const ViewBoundsSnapshot>> TaskOutcome::GetViewBounds() const
{
    return ReadOutcome(kind, TaskOutcomeKind::ViewBounds, completionStatus, viewBounds);
}
Result<std::shared_ptr<const CrsCatalogSnapshot>> TaskOutcome::GetCrsCatalog() const
{
    return ReadOutcome(kind, TaskOutcomeKind::CrsCatalog, completionStatus, crsCatalog);
}
Result<std::shared_ptr<const CrsMetadataSnapshot>> TaskOutcome::GetCrsMetadata() const
{
    return ReadOutcome(kind, TaskOutcomeKind::CrsMetadata, completionStatus, crsMetadata);
}
Result<std::shared_ptr<const BoundsSnapshot>> TaskHandle::GetBounds() const
{
    const auto outcome = GetOutcome();
    return outcome.IsSuccess() ? outcome.GetValue()->GetBounds() : Result<std::shared_ptr<const BoundsSnapshot>>::Failure(outcome.GetStatus());
}
TaskHandle::TaskHandle(std::shared_ptr<detail::RuntimeState> runtime, std::shared_ptr<detail::TaskRecord> record)
    : runtime(std::move(runtime)), record(std::move(record))
{
}
Status TaskHandle::Cancel()
{
    return runtime->Cancel(record);
}
TaskState TaskHandle::GetState() const
{
    return runtime->GetTaskState(record);
}
Result<TaskOutcome> TaskHandle::GetOutcome() const
{
    return runtime->GetOutcome(record);
}
} // namespace mapweaver
