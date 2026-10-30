#include "RuntimeState.h"
#include "../crs/CrsResolver.h"
namespace mapweaver
{
namespace detail
{
Result<std::shared_ptr<TaskHandle>> RuntimeState::ListCrs(const std::uint64_t sessionId, const CrsCatalogQuery& query)
{
    if (query.authority.size() > 65536 || query.authority.find('\0') != std::string::npos)
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "Invalid CRS authority filter"));
    }
    const auto reserved = ledger.TryReserve(4096 + query.authority.size() * 2);
    if (!reserved.IsSuccess())
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(reserved.GetStatus());
    }
    WorkRequest request;
    request.kind = TaskOutcomeKind::CrsCatalog;
    request.execute = [query, locations = options.resourceLocations, limits = options.budgetLimits, workLedger = ledger, identity = ownerIdentity, inputLease = *reserved.GetValue()](const WorkContext& context)
    {
        const auto catalog = CrsResolver::List(query, locations, workLedger, identity, context, limits);
        if (!catalog.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::CrsCatalog, catalog.GetStatus());
        }
        WorkResult result;
        result.kind = TaskOutcomeKind::CrsCatalog;
        result.completionStatus = Status::Ok();
        result.crsCatalog = *catalog.GetValue();
        return result;
    };
    return Submit(sessionId, std::move(request));
}
Result<std::shared_ptr<TaskHandle>> RuntimeState::InspectCrs(const std::uint64_t sessionId, const CrsDefinition& definition)
{
    if (definition.text.empty() || definition.text.size() > 65536)
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "CRS definition length is invalid"));
    }
    if (definition.text.size() > options.budgetLimits.numMetadataBytes)
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Admission, "CRS definition exceeds metadata budget"));
    }
    const auto reserved = ledger.TryReserve(4096 + definition.text.size() * 2);
    if (!reserved.IsSuccess())
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(reserved.GetStatus());
    }
    WorkRequest request;
    request.kind = TaskOutcomeKind::CrsMetadata;
    request.execute = [definition, locations = options.resourceLocations, limits = options.budgetLimits, workLedger = ledger, identity = ownerIdentity, inputLease = *reserved.GetValue()](const WorkContext& context)
    {
        const auto metadata = CrsResolver::Inspect(definition, locations, workLedger, identity, context, limits);
        if (!metadata.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::CrsMetadata, metadata.GetStatus());
        }
        WorkResult result;
        result.kind = TaskOutcomeKind::CrsMetadata;
        result.completionStatus = Status::Ok();
        result.crsMetadata = *metadata.GetValue();
        return result;
    };
    return Submit(sessionId, std::move(request));
}
}
}
