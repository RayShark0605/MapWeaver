#include "WmsSource.h"
#include "../http/HttpTransport.h"
#include "../http/ConnectionAuth.h"
#include <limits>

namespace mapweaver
{
namespace detail
{
Result<std::shared_ptr<TaskHandle>> RuntimeState::DiscoverWms(const std::uint64_t sessionId, const WmsConnectionSpec& connection)
{
    using Output = Result<std::shared_ptr<TaskHandle>>;
    const auto invalid = [](const StatusCode code)
    {
        return Output::Failure(Status::Error(code, OperationStage::Admission, "WMS discovery input was not admitted"));
    };
    if (connection.url.size() > 65536 || connection.crsAliases.size() > options.budgetLimits.numPlanUnits)
    {
        return invalid(StatusCode::ResourceExhausted);
    }
    std::uint64_t numInputBytes = connection.url.size();
    for (const auto& alias : connection.crsAliases)
    {
        if (alias.identifier.size() > 65536 || alias.definition.text.size() > 65536)
        {
            return invalid(StatusCode::InvalidArgument);
        }
        numInputBytes += alias.identifier.size() + alias.definition.text.size();
        if (numInputBytes > options.budgetLimits.numMetadataBytes)
        {
            return invalid(StatusCode::ResourceExhausted);
        }
    }
    const auto reserved = ledger.TryReserve(1024 * 1024 + numInputBytes * 8 + connection.crsAliases.size() * 4096 + options.resourceLocations.resourceDirectory.size() * 4);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    if (!ConnectionAuthAccess::BelongsTo(connection.authentication, ownerIdentity))
    {
        return invalid(StatusCode::InvalidArgument);
    }
    if (connection.authentication && connection.authentication->IsRevoked())
    {
        return invalid(StatusCode::CredentialRevoked);
    }
    const auto validation = ValidateWmsConnection(connection, options.budgetLimits);
    if (!validation.IsSuccess())
    {
        return Output::Failure(validation);
    }
    std::uint64_t sourceId = 0;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (closing)
        {
            return invalid(StatusCode::Closed);
        }
        if (lastSourceId == std::numeric_limits<std::uint64_t>::max())
        {
            return invalid(StatusCode::IdentityExhausted);
        }
        lastSourceId++;
        sourceId = lastSourceId;
    }
    WorkRequest request;
    request.kind = TaskOutcomeKind::WmsSource;
    if (connection.authentication)
    {
        request.resourceIdentities.push_back(connection.authentication);
    }
    request.execute = [connection, sourceId, inputLease = *reserved.GetValue(), locations = options.resourceLocations, limits = options.budgetLimits, identity = ownerIdentity, workLedger = ledger](const WorkContext& context)
    {
        const auto trust = HttpTrustStore::Open(locations, workLedger);
        if (!trust.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::WmsSource, trust.GetStatus());
        }
        const auto url = BuildCapabilitiesUrl(connection);
        if (!url.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::WmsSource, url.GetStatus());
        }
        if (context.IsStopRequested())
        {
            return WorkResult::Failure(TaskOutcomeKind::WmsSource, context.GetStopStatus());
        }
        WorkResult next;
        next.kind = TaskOutcomeKind::WmsSource;
        next.completionStatus = Status::Ok();
        next.continueNetwork = [connection, sourceId, inputLease, locations, limits, identity, workLedger, trust = *trust.GetValue(), url = *url.GetValue()](HttpTransport& transport, const WorkContext& networkContext, std::function<void(WorkResult)> completion)
        {
            HttpRequest http;
            http.url = url;
            http.allowHttp = connection.allowHttp;
            http.sourceId = sourceId;
            http.authentication = connection.authentication;
            http.trustStore = trust;
            http.stop = networkContext.stop;
            http.deadline = networkContext.deadline;
            http.numBodyBytes = limits.numMetadataBytes;
            const auto started = transport.Start(std::move(http), [connection, sourceId, inputLease, locations, limits, identity, workLedger, trust, completion](Result<HttpResponse> response)
                                                 {
                                                     if (!response.IsSuccess())
                                                     {
                                                         completion(WorkResult::Failure(TaskOutcomeKind::WmsSource, response.GetStatus()));
                                                         return;
                                                     }
                                                     WorkResult parse;
                                                     parse.kind = TaskOutcomeKind::WmsSource;
                                                     parse.completionStatus = Status::Ok();
                                                     parse.continueCpu = [connection, sourceId, inputLease, locations, limits, identity, workLedger, trust, response = *response.GetValue()](const WorkContext& cpuContext)
                                                     {
                                                         if (!response.body)
                                                         {
                                                             return WorkResult::Failure(TaskOutcomeKind::WmsSource, Status::Error(StatusCode::UnexpectedResponse, OperationStage::Processing, std::string()));
                                                         }
                                                         const auto document = ParseCapabilities(response.body->GetData(), response.body->GetNumBytes(), workLedger, cpuContext, limits);
                                                         if (!document.IsSuccess())
                                                         {
                                                             return WorkResult::Failure(TaskOutcomeKind::WmsSource, document.GetStatus());
                                                         }
                                                         const auto source = WmsSourceFactory::Build(connection, *document.GetValue(), response.effectiveUrl, sourceId, locations, trust, workLedger, identity, cpuContext, limits);
                                                         if (!source.IsSuccess())
                                                         {
                                                             return WorkResult::Failure(TaskOutcomeKind::WmsSource, source.GetStatus());
                                                         }
                                                         WorkResult result;
                                                         result.kind = TaskOutcomeKind::WmsSource;
                                                         result.completionStatus = Status::Ok();
                                                         result.wmsSource = *source.GetValue();
                                                         return result;
                                                     };
                                                     completion(std::move(parse));
                                                 });
            return started.GetStatus();
        };
        return next;
    };
    return Submit(sessionId, std::move(request));
}

Result<std::shared_ptr<const LayerSource>> RuntimeState::CreateLayerSource(const WmsLayerSelection& selection)
{
    const std::lock_guard<std::mutex> lock(mutex);
    if (closing)
    {
        return Result<std::shared_ptr<const LayerSource>>::Failure(Status::Error(StatusCode::Closed, OperationStage::Admission, std::string()));
    }
    if (lastInstanceId == std::numeric_limits<std::uint64_t>::max())
    {
        return Result<std::shared_ptr<const LayerSource>>::Failure(Status::Error(StatusCode::IdentityExhausted, OperationStage::Admission, std::string()));
    }
    const auto created = WmsSourceFactory::CreateLayer(selection, ownerIdentity, lastInstanceId + 1, ledger);
    if (created.IsSuccess())
    {
        lastInstanceId++;
    }
    return created;
}
} // namespace detail
} // namespace mapweaver
