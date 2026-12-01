#include "ArcGisProvider.h"
#include "../http/HttpTransport.h"
#include "../http/SignedImageReference.h"
#include "../runtime/RuntimeState.h"
#include <limits>

namespace mapweaver
{
namespace detail
{
Result<std::shared_ptr<TaskHandle>> RuntimeState::DiscoverArcGis(const std::uint64_t sessionId, const ArcGisConnectionSpec& connection)
{
    using Output = Result<std::shared_ptr<TaskHandle>>;
    if (!connection.defaultMapDpi)
    {
        return Output::Failure(ArcGisError(StatusCode::InvalidArgument, "MapServer 连接的默认制图 DPI 必须为正数"));
    }
    if (connection.url.empty() || connection.url.size() > 65536)
    {
        return Output::Failure(ArcGisError(StatusCode::InvalidArgument, "ArcGIS 能力地址为空或过长"));
    }
    const auto targets = ValidateSignedImageTargets(connection.signedImageTargetRoots);
    if (!targets.IsSuccess())
    {
        return Output::Failure(targets);
    }
    const auto anchor = ValidateSignedImageConnectionOrigin(connection.signedImageConnectionOrigin);
    if (!anchor.IsSuccess())
    {
        return Output::Failure(anchor);
    }
    const auto address = ArcUrl(connection.url, {}, {{"f", "json"}}, connection.allowHttp);
    if (!address.IsSuccess())
    {
        return Output::Failure(address.GetStatus());
    }
    const auto reserved = ledger.TryReserve(256 + connection.url.size() + connection.signedImageConnectionOrigin.size() + GetSignedImageTargetBytes(connection.signedImageTargetRoots));
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto spec = std::make_shared<const ArcGisConnectionSpec>(connection);
    return ReadServiceCatalog(sessionId, TaskOutcomeKind::ArcGisSource, *address.GetValue(), connection.allowHttp, connection.authentication, [spec, lease = *reserved.GetValue(), locations = options.resourceLocations, limits = options.budgetLimits, identity = ownerIdentity, policy = options.coordinateOperationPolicy, workLedger = ledger](const HttpResponse& response, const std::shared_ptr<const HttpTrustStore>& trust, const std::uint64_t sourceId, const WorkContext& cpu)
    {
        const auto catalog = ArcGisProvider::Parse(*spec, response, locations, workLedger, cpu, limits, identity, trust, sourceId, policy);
        if (!catalog.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::ArcGisSource, catalog.GetStatus());
        }
        WorkResult result;
        result.kind = TaskOutcomeKind::ArcGisSource;
        result.completionStatus = Status::Ok();
        result.arcGisSource = *catalog.GetValue();
        return result;
    });
}
Result<std::shared_ptr<const LayerSource>> RuntimeState::CreateLayerSource(const ArcGisLayerSelection& selection)
{
    using Output = Result<std::shared_ptr<const LayerSource>>;
    std::uint64_t id;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (closing || lastInstanceId == std::numeric_limits<std::uint64_t>::max())
        {
            return Output::Failure(ArcGisError(closing ? StatusCode::Closed : StatusCode::IdentityExhausted, "无法创建 ArcGIS 来源实例"));
        }
        lastInstanceId++;
        id = lastInstanceId;
    }
    return ArcGisProvider::Bind(selection, ownerIdentity, id, ledger);
}
}
}
