#pragma once

#include "CapabilitiesParser.h"
#include <mapweaver/LayerSource.h>
#include <mapweaver/LayerProcessingSnapshot.h>
#include "../http/HttpRequest.h"
#include "../runtime/LayerSourceRecord.h"

namespace mapweaver
{
namespace detail
{
struct WmsSourceRecord
{
    explicit WmsSourceRecord(BudgetLedger ledger)
        : ledger(std::move(ledger))
    {
    }
    BudgetLedger ledger;
    AllocationLease lease;
    std::shared_ptr<const void> ownerIdentity;
    WmsConnectionSpec connection;
    std::shared_ptr<const WmsDocument> document;
    std::string mapUrl;
    std::string infoUrl;
    std::vector<WmsCrsCandidate> candidates;
    std::vector<WmsDiagnostic> diagnostics;
    std::shared_ptr<const HttpTrustStore> trust;
    BudgetLimits limits;
    std::uint64_t sourceId = 0;
};
class WmsSourceFactory
{
public:
    static Result<std::shared_ptr<const WmsSourceSnapshot>> Build(const WmsConnectionSpec& connection, std::shared_ptr<const WmsDocument> document, const std::string& effectiveUrl, std::uint64_t sourceId, const ResourceLocations& locations, std::shared_ptr<const HttpTrustStore> trust, BudgetLedger ledger, std::shared_ptr<const void> identity, const WorkContext& context, const BudgetLimits& limits);
    static Result<std::shared_ptr<const LayerSource>> CreateLayer(const WmsLayerSelection& selection, const std::shared_ptr<const void>& identity, std::uint64_t instanceId, BudgetLedger ledger);
    static const WmsSourceRecord& Read(const WmsSourceSnapshot& source);
};
Status ValidateWmsConnection(const WmsConnectionSpec& connection, const BudgetLimits& limits);
Result<std::string> BuildCapabilitiesUrl(const WmsConnectionSpec& connection);
// KVP合并保持非协议参数的原始编码；已有协议值必须与本次请求一致，不覆盖冲突。
Result<std::string> MergeWmsQuery(const std::string& url, bool allowHttp, const std::vector<std::pair<std::string, std::string>>& parameters, bool endpointOnly = false);
bool HasUsableDimensionDefault(const WmsDimension& dimension);
/** @brief 只解释原片最终 HTTP 响应中与本图层维度和单位吻合的服务报告。 */
Result<std::shared_ptr<const std::vector<WmsReportedDimension>>> ReadWmsReportedDimensions(const std::vector<WmsDimension>& dimensions, const std::vector<std::string>& warnings, BudgetLedger ledger);
std::string GetDimensionParameterName(const std::string& name);
} // namespace detail
} // namespace mapweaver
