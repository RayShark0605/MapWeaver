#include "RuntimeState.h"
#include "../crs/ProjectionOperation.h"
#include "../wms/WmsSource.h"
#include "../wms/WmsSourceBounds.h"
#include <mapweaver/BoundsSnapshot.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace mapweaver
{
namespace detail
{
struct BoundsRecord
{
    AllocationLease lease;
    LayerBoundsSpec spec;
    std::vector<LayerBoundsResult> layers;
    std::array<double, 4> extent{{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()}};
    std::string databaseHash;
};
class BoundsFactory
{
public:
    static std::shared_ptr<const BoundsSnapshot> Create(std::shared_ptr<const BoundsRecord> record)
    {
        return std::shared_ptr<const BoundsSnapshot>(new BoundsSnapshot(std::move(record)));
    }
};
namespace
{
bool ValidMapping(const DisplayAxisMapping& mapping)
{
    return mapping.xAxisIndex < 2 && mapping.yAxisIndex < 2 && mapping.xAxisIndex != mapping.yAxisIndex
        && (mapping.xSign == 1 || mapping.xSign == -1) && (mapping.ySign == 1 || mapping.ySign == -1);
}
Status BoundsError(const StatusCode code)
{
    return Status::Error(code, OperationStage::Processing, "All source bounds must have a finite, interpretable target extent");
}
std::array<double, 4> DisplayToNative(const std::array<double, 4>& display, const DisplayAxisMapping& mapping)
{
    std::array<double, 4> native{};
    native[mapping.xAxisIndex] = mapping.xSign > 0 ? display[0] : -display[2];
    native[mapping.xAxisIndex + 2] = mapping.xSign > 0 ? display[2] : -display[0];
    native[mapping.yAxisIndex] = mapping.ySign > 0 ? display[1] : -display[3];
    native[mapping.yAxisIndex + 2] = mapping.ySign > 0 ? display[3] : -display[1];
    return native;
}
std::array<double, 4> NativeToDisplay(const std::array<double, 4>& native, const DisplayAxisMapping& mapping)
{
    return {{mapping.xSign > 0 ? native[mapping.xAxisIndex] : -native[mapping.xAxisIndex + 2],
        mapping.ySign > 0 ? native[mapping.yAxisIndex] : -native[mapping.yAxisIndex + 2],
        mapping.xSign > 0 ? native[mapping.xAxisIndex + 2] : -native[mapping.xAxisIndex],
        mapping.ySign > 0 ? native[mapping.yAxisIndex + 2] : -native[mapping.yAxisIndex]}};
}
WorkResult ExecuteBounds(const std::shared_ptr<BoundsRecord>& record, const ResourceLocations& locations, BudgetLedger ledger, const WorkContext& context, const CoordinateOperationPolicy policy)
{
    const auto resources = ResourceBundle::Open(locations, ledger, &context);
    if (!resources.IsSuccess())
    {
        return WorkResult::Failure(TaskOutcomeKind::Bounds, resources.GetStatus());
    }
    record->databaseHash = (*resources.GetValue())->GetDatabaseHash();
    for (const auto& source : record->spec.sources)
    {
        if (context.IsStopRequested())
        {
            return WorkResult::Failure(TaskOutcomeKind::Bounds, context.GetStopStatus());
        }
        const auto extent = GetWmsSourceDisplayBounds(*source);
        if (!extent.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::Bounds, extent.GetStatus());
        }
        const auto sourceMapping = source->GetCrs()->GetDefaultDisplayMapping();
        if (!sourceMapping.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::Bounds, sourceMapping.GetStatus());
        }
        const auto input = DisplayToNative(*extent.GetValue(), *sourceMapping.GetValue());
        const auto operation = ProjectionOperation::Create(*source->GetCrs(), *record->spec.targetCrs, *resources.GetValue(), ledger, context, policy);
        if (!operation.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::Bounds, operation.GetStatus());
        }
        const auto transformed = (*operation.GetValue())->TransformBounds(input, context);
        if (!transformed.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::Bounds, transformed.GetStatus());
        }
        std::vector<std::array<double, 4>> nativePieces{*transformed.GetValue()};
        const auto& target = *record->spec.targetCrs;
        if (target.GetKind() == CrsKind::Geographic)
        {
            const auto mapping = target.GetDefaultDisplayMapping();
            if (!mapping.IsSuccess())
            {
                return WorkResult::Failure(TaskOutcomeKind::Bounds, mapping.GetStatus());
            }
            const auto longitudeAxis = mapping.GetValue()->xAxisIndex;
            if (nativePieces[0][longitudeAxis + 2] < nativePieces[0][longitudeAxis])
            {
                const double halfPeriod = std::acos(-1.0) / target.GetAxes()[longitudeAxis].unitToSi;
                auto second = nativePieces[0];
                nativePieces[0][longitudeAxis + 2] = halfPeriod;
                second[longitudeAxis] = -halfPeriod;
                nativePieces.push_back(second);
            }
        }
        LayerBoundsResult result;
        result.source = source;
        result.operation.sourceCrs = source->GetCrs();
        result.operation.targetCrs = record->spec.targetCrs;
        result.operation.sourceDisplayMapping = *sourceMapping.GetValue();
        result.operation.targetDisplayMapping = record->spec.displayMapping;
        (*operation.GetValue())->FillDescription(result.operation);
        for (const auto& native : nativePieces)
        {
            const auto display = NativeToDisplay(native, record->spec.displayMapping);
            if (!(display[0] < display[2] && display[1] < display[3]))
            {
                return WorkResult::Failure(TaskOutcomeKind::Bounds, BoundsError(StatusCode::UnprovenGeometry));
            }
            result.pieces.push_back(display);
            record->extent[0] = std::min(record->extent[0], display[0]);
            record->extent[1] = std::min(record->extent[1], display[1]);
            record->extent[2] = std::max(record->extent[2], display[2]);
            record->extent[3] = std::max(record->extent[3], display[3]);
        }
        record->layers.push_back(std::move(result));
    }
    if (context.IsStopRequested())
    {
        return WorkResult::Failure(TaskOutcomeKind::Bounds, context.GetStopStatus());
    }
    WorkResult result;
    result.kind = TaskOutcomeKind::Bounds;
    result.completionStatus = Status::Ok();
    result.bounds = BoundsFactory::Create(record);
    return result;
}
}
Result<std::shared_ptr<TaskHandle>> RuntimeState::ResolveLayerBounds(const std::uint64_t sessionId, const LayerBoundsSpec& spec)
{
    using Output = Result<std::shared_ptr<TaskHandle>>;
    if (spec.sources.empty() || !spec.targetCrs || !ValidMapping(spec.displayMapping)
        || CrsResolver::ShareRecord(*spec.targetCrs)->ownerIdentity != ownerIdentity)
    {
        return Output::Failure(BoundsError(StatusCode::InvalidArgument));
    }
    if (spec.sources.size() > options.budgetLimits.numPlanUnits)
    {
        return Output::Failure(BoundsError(StatusCode::ResourceExhausted));
    }
    for (const auto& source : spec.sources)
    {
        if (!source || !source->GetSelection().source || WmsSourceFactory::Read(*source->GetSelection().source).ownerIdentity != ownerIdentity)
        {
            return Output::Failure(BoundsError(StatusCode::InvalidArgument));
        }
    }
    const auto reserved = ledger.TryReserve(4096 + spec.sources.size() * 1024);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto record = std::make_shared<BoundsRecord>();
    record->lease = *reserved.GetValue();
    record->spec = spec;
    record->layers.reserve(spec.sources.size());
    WorkRequest request;
    request.kind = TaskOutcomeKind::Bounds;
    request.execute = [record, locations = options.resourceLocations, workLedger = ledger, policy = options.coordinateOperationPolicy](const WorkContext& context)
    {
        return ExecuteBounds(record, locations, workLedger, context, policy);
    };
    return Submit(sessionId, std::move(request));
}
}
BoundsSnapshot::BoundsSnapshot(std::shared_ptr<const detail::BoundsRecord> record) : record(std::move(record))
{
}
const LayerBoundsSpec& BoundsSnapshot::GetSpec() const noexcept
{
    return record->spec;
}
const std::vector<LayerBoundsResult>& BoundsSnapshot::GetLayers() const noexcept
{
    return record->layers;
}
const std::array<double, 4>& BoundsSnapshot::GetExtent() const noexcept
{
    return record->extent;
}
const std::string& BoundsSnapshot::GetDatabaseHash() const noexcept
{
    return record->databaseHash;
}
}
