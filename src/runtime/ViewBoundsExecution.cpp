#include "RuntimeState.h"
#include "../crs/ProjectionOperation.h"
#include "../crs/DirectGridPlan.h"
#include <mapweaver/ViewBoundsSnapshot.h>
#include <algorithm>
#include <cmath>
#include <limits>
namespace mapweaver
{
namespace detail
{
struct ViewBoundsRecord
{
    AllocationLease lease;
    ViewBoundsSpec spec;
    std::array<double, 4> extent{};
    std::vector<std::array<double, 4>> pieces;
    std::string databaseHash;
    CoordinateOperationDescription operation;
};
class ViewBoundsFactory
{
  public:
    static std::shared_ptr<const ViewBoundsSnapshot> Create(std::shared_ptr<const ViewBoundsRecord> record)
    {
        return std::shared_ptr<const ViewBoundsSnapshot>(new ViewBoundsSnapshot(std::move(record)));
    }
};
namespace
{
bool ValidViewMapping(const DisplayAxisMapping& mapping)
{
    return mapping.xAxisIndex < 2 && mapping.yAxisIndex < 2 && mapping.xAxisIndex != mapping.yAxisIndex && (mapping.xSign == 1 || mapping.xSign == -1) && (mapping.ySign == 1 || mapping.ySign == -1);
}
WorkResult ExecuteViewBounds(const std::shared_ptr<ViewBoundsRecord>& record, const ResourceLocations& locations, BudgetLedger ledger, const WorkContext& context, const CoordinateOperationPolicy policy)
{
    const auto resources = ResourceBundle::Open(locations, ledger, &context);
    if (!resources.IsSuccess())
    {
        return WorkResult::Failure(TaskOutcomeKind::ViewBounds, resources.GetStatus());
    }
    record->databaseHash = (*resources.GetValue())->GetDatabaseHash();
    const auto& spec = record->spec;
    const auto& grid = spec.sourceView.grid;
    std::array<double, 4> display{{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()}};
    for (const double column : {0.0, static_cast<double>(grid.numColumns)})
    {
        for (const double row : {0.0, static_cast<double>(grid.numRows)})
        {
            const double x = grid.transform[0] + column * grid.transform[1] + row * grid.transform[2];
            const double y = grid.transform[3] + column * grid.transform[4] + row * grid.transform[5];
            display[0] = std::min(display[0], x);
            display[1] = std::min(display[1], y);
            display[2] = std::max(display[2], x);
            display[3] = std::max(display[3], y);
        }
    }
    const auto& sourceMapping = spec.sourceView.displayMapping;
    std::array<double, 4> native{};
    native[sourceMapping.xAxisIndex] = sourceMapping.xSign > 0 ? display[0] : -display[2];
    native[sourceMapping.xAxisIndex + 2] = sourceMapping.xSign > 0 ? display[2] : -display[0];
    native[sourceMapping.yAxisIndex] = sourceMapping.ySign > 0 ? display[1] : -display[3];
    native[sourceMapping.yAxisIndex + 2] = sourceMapping.ySign > 0 ? display[3] : -display[1];
    const auto operation = ProjectionOperation::Create(*spec.sourceView.crs, *spec.targetCrs, *resources.GetValue(), ledger, context, policy);
    if (!operation.IsSuccess())
    {
        return WorkResult::Failure(TaskOutcomeKind::ViewBounds, operation.GetStatus());
    }
    record->operation.sourceCrs = spec.sourceView.crs;
    record->operation.targetCrs = spec.targetCrs;
    record->operation.sourceDisplayMapping = spec.sourceView.displayMapping;
    record->operation.targetDisplayMapping = spec.targetDisplayMapping;
    (*operation.GetValue())->FillDescription(record->operation);
    const auto transformed = (*operation.GetValue())->TransformBounds(native, context);
    if (!transformed.IsSuccess())
    {
        return WorkResult::Failure(TaskOutcomeKind::ViewBounds, transformed.GetStatus());
    }
    std::vector<std::array<double, 4>> nativePieces{*transformed.GetValue()};
    if (spec.targetCrs->GetKind() == CrsKind::Geographic)
    {
        const auto canonicalMapping = spec.targetCrs->GetDefaultDisplayMapping();
        if (!canonicalMapping.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::ViewBounds, canonicalMapping.GetStatus());
        }
        const auto longitudeAxis = canonicalMapping.GetValue()->xAxisIndex;
        if (nativePieces[0][longitudeAxis + 2] < nativePieces[0][longitudeAxis])
        {
            const double halfPeriod = std::acos(-1.0) / spec.targetCrs->GetAxes()[longitudeAxis].unitToSi;
            auto second = nativePieces[0];
            nativePieces[0][longitudeAxis + 2] = halfPeriod;
            second[longitudeAxis] = -halfPeriod;
            nativePieces.push_back(second);
        }
    }
    record->extent = {{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()}};
    const auto& targetMapping = spec.targetDisplayMapping;
    for (const auto& piece : nativePieces)
    {
        const std::array<double, 4> output{{targetMapping.xSign > 0 ? piece[targetMapping.xAxisIndex] : -piece[targetMapping.xAxisIndex + 2],
                                            targetMapping.ySign > 0 ? piece[targetMapping.yAxisIndex] : -piece[targetMapping.yAxisIndex + 2],
                                            targetMapping.xSign > 0 ? piece[targetMapping.xAxisIndex + 2] : -piece[targetMapping.xAxisIndex],
                                            targetMapping.ySign > 0 ? piece[targetMapping.yAxisIndex + 2] : -piece[targetMapping.yAxisIndex]}};
        if (!std::all_of(output.begin(), output.end(), [](const double value)
                         {
                             return std::isfinite(value);
                         }) ||
            output[0] >= output[2] || output[1] >= output[3])
        {
            return WorkResult::Failure(TaskOutcomeKind::ViewBounds, Status::Error(StatusCode::UnprovenGeometry, OperationStage::Processing, "View boundary has no finite continuous target extent"));
        }
        record->pieces.push_back(output);
        record->extent[0] = std::min(record->extent[0], output[0]);
        record->extent[1] = std::min(record->extent[1], output[1]);
        record->extent[2] = std::max(record->extent[2], output[2]);
        record->extent[3] = std::max(record->extent[3], output[3]);
    }
    if (context.IsStopRequested())
    {
        return WorkResult::Failure(TaskOutcomeKind::ViewBounds, context.GetStopStatus());
    }
    WorkResult result;
    result.kind = TaskOutcomeKind::ViewBounds;
    result.completionStatus = Status::Ok();
    result.viewBounds = ViewBoundsFactory::Create(record);
    return result;
}
}
Result<std::shared_ptr<TaskHandle>> RuntimeState::ResolveViewBounds(const std::uint64_t sessionId, const ViewBoundsSpec& spec)
{
    using Output = Result<std::shared_ptr<TaskHandle>>;
    if (!spec.sourceView.crs || !spec.targetCrs || !ValidViewMapping(spec.sourceView.displayMapping) || !ValidViewMapping(spec.targetDisplayMapping) || CrsResolver::ShareRecord(*spec.sourceView.crs)->ownerIdentity != ownerIdentity || CrsResolver::ShareRecord(*spec.targetCrs)->ownerIdentity != ownerIdentity)
    {
        return Output::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "View bounds require valid mappings and same-Runtime CRS snapshots"));
    }
    const auto gridStatus = ValidatePixelGrid(spec.sourceView.grid);
    if (!gridStatus.IsSuccess())
    {
        return Output::Failure(gridStatus);
    }
    const auto reserved = ledger.TryReserve(8192);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto record = std::make_shared<ViewBoundsRecord>();
    record->lease = *reserved.GetValue();
    record->spec = spec;
    WorkRequest request;
    request.kind = TaskOutcomeKind::ViewBounds;
    request.execute = [record, locations = options.resourceLocations, workLedger = ledger, policy = options.coordinateOperationPolicy](const WorkContext& context)
    {
        return ExecuteViewBounds(record, locations, workLedger, context, policy);
    };
    return Submit(sessionId, std::move(request));
}
}
ViewBoundsSnapshot::ViewBoundsSnapshot(std::shared_ptr<const detail::ViewBoundsRecord> record)
    : record(std::move(record))
{
}
const ViewBoundsSpec& ViewBoundsSnapshot::GetSpec() const noexcept
{
    return record->spec;
}
const std::array<double, 4>& ViewBoundsSnapshot::GetExtent() const noexcept
{
    return record->extent;
}
const std::vector<std::array<double, 4>>& ViewBoundsSnapshot::GetPieces() const noexcept
{
    return record->pieces;
}
const std::string& ViewBoundsSnapshot::GetDatabaseHash() const noexcept
{
    return record->databaseHash;
}
const CoordinateOperationDescription& ViewBoundsSnapshot::GetOperation() const noexcept
{
    return record->operation;
}
}
