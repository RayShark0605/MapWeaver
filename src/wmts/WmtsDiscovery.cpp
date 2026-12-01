#include "WmtsProvider.h"
#include "../http/HttpTransport.h"
#include "../runtime/RuntimeState.h"
#include <limits>

namespace mapweaver
{
namespace detail
{
Result<std::shared_ptr<TaskHandle>> RuntimeState::DiscoverWmts(const std::uint64_t sessionId, const WmtsConnectionSpec& connection)
{
    using Output = Result<std::shared_ptr<TaskHandle>>;
    if (connection.url.empty() || connection.url.size() > 65536)
    {
        return Output::Failure(WmtsProblem(StatusCode::InvalidArgument, "WMTS 能力地址为空或过长"));
    }
    const auto address = WmtsCapabilitiesUrl(connection);
    if (!address.IsSuccess())
    {
        return Output::Failure(address.GetStatus());
    }
    return ReadServiceCatalog(sessionId, TaskOutcomeKind::WmtsSource, *address.GetValue(), connection.allowHttp, connection.authentication, [connection, locations = options.resourceLocations, limits = options.budgetLimits, identity = ownerIdentity, policy = options.coordinateOperationPolicy, workLedger = ledger](const HttpResponse& response, const std::shared_ptr<const HttpTrustStore>& trust, const std::uint64_t sourceId, const WorkContext& cpu)
    {
        const auto catalog = WmtsProvider::Parse(connection, response, locations, workLedger, cpu, limits, identity, trust, sourceId, policy);
        if (!catalog.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::WmtsSource, catalog.GetStatus());
        }
        WorkResult result;
        result.kind = TaskOutcomeKind::WmtsSource;
        result.completionStatus = Status::Ok();
        result.wmtsSource = *catalog.GetValue();
        return result;
    });
}
Result<std::shared_ptr<const LayerSource>> RuntimeState::CreateLayerSource(const WmtsLayerSelection& selection)
{
    using Output = Result<std::shared_ptr<const LayerSource>>;
    std::uint64_t id;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (closing || lastInstanceId == std::numeric_limits<std::uint64_t>::max())
        {
            return Output::Failure(WmtsProblem(closing ? StatusCode::Closed : StatusCode::IdentityExhausted, "无法创建 WMTS 来源实例"));
        }
        lastInstanceId++;
        id = lastInstanceId;
    }
    return WmtsProvider::Bind(selection, ownerIdentity, id, ledger);
}
}
}
