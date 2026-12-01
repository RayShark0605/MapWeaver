#include "CatalogDiscovery.h"
#include "../http/ConnectionAuth.h"
#include "../http/HttpTransport.h"
#include <limits>

namespace mapweaver
{
namespace detail
{
WorkResult FetchThen(const TaskOutcomeKind kind, HttpRequest request, std::function<WorkResult(const Result<HttpResponse>&, const WorkContext&)> consume)
{
    WorkResult network;
    network.kind = kind;
    network.completionStatus = Status::Ok();
    network.continueNetwork = [kind, request = std::move(request), consume = std::move(consume)](HttpTransport& transport, const WorkContext& networkContext, std::function<void(WorkResult)> complete) mutable
    {
        request.stop = networkContext.stop;
        request.deadline = networkContext.deadline;
        return transport.Start(std::move(request), [kind, consume = std::move(consume), complete = std::move(complete)](Result<HttpResponse> response)
        {
            WorkResult parse;
            parse.kind = kind;
            parse.completionStatus = Status::Ok();
            parse.continueCpu = [consume, response = std::move(response)](const WorkContext& cpu) { return consume(response, cpu); };
            complete(std::move(parse));
        }).GetStatus();
    };
    return network;
}
Result<std::shared_ptr<TaskHandle>> RuntimeState::ReadServiceCatalog(const std::uint64_t sessionId, const TaskOutcomeKind kind, const std::string& url, const bool allowHttp, const std::shared_ptr<ConnectionAuthentication>& authentication, CatalogConsumer consume)
{
    using Output = Result<std::shared_ptr<TaskHandle>>;
    if (!ConnectionAuthAccess::BelongsTo(authentication, ownerIdentity) || (authentication && authentication->IsRevoked()))
    {
        return Output::Failure(Status::Error(authentication && authentication->IsRevoked() ? StatusCode::CredentialRevoked : StatusCode::InvalidArgument, OperationStage::Admission, "此连接身份已撤销或不属于当前运行时"));
    }
    const auto reserved = ledger.TryReserve(8192 + 12 * url.size());
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    std::uint64_t sourceId;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (closing || lastSourceId == std::numeric_limits<std::uint64_t>::max())
        {
            return Output::Failure(Status::Error(closing ? StatusCode::Closed : StatusCode::IdentityExhausted, OperationStage::Admission, "无法创建服务目录读取任务"));
        }
        lastSourceId++;
        sourceId = lastSourceId;
    }
    WorkRequest request;
    request.kind = kind;
    if (authentication)
    {
        request.resourceIdentities.push_back(authentication);
    }
    request.execute = [kind, sourceId, url, allowHttp, authentication, lease = *reserved.GetValue(), consume = std::move(consume), locations = options.resourceLocations, limit = options.budgetLimits.numMetadataBytes, workLedger = ledger](const WorkContext& context)
    {
        const auto trust = HttpTrustStore::Open(locations, workLedger);
        if (!trust.IsSuccess() || context.IsStopRequested())
        {
            return WorkResult::Failure(kind, context.IsStopRequested() ? context.GetStopStatus() : trust.GetStatus());
        }
        HttpRequest http;
        http.constructionLease = lease;
        http.url = url;
        http.allowHttp = allowHttp;
        http.sourceId = sourceId;
        http.authentication = authentication;
        http.trustStore = *trust.GetValue();
        http.numBodyBytes = limit;
        return FetchThen(kind, std::move(http), [kind, sourceId, trust = *trust.GetValue(), consume, lease](const Result<HttpResponse>& response, const WorkContext& cpu)
        {
            return response.IsSuccess() ? consume(*response.GetValue(), trust, sourceId, cpu) : WorkResult::Failure(kind, response.GetStatus());
        });
    };
    return Submit(sessionId, std::move(request));
}
}
}
