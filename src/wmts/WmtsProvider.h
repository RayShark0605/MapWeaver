#pragma once

#include "../runtime/LayerSourceRecord.h"
#include "../http/HttpRequest.h"
#include "../resources/ResourceBundle.h"
#include <mapweaver/CoordinateOperationPolicy.h>

namespace mapweaver
{
namespace detail
{
/** @brief 经过有界 XML 解析的服务目录；操作地址按当次能力响应的有效地址解析。 */
struct WmtsResource
{
    bool info = false;
    std::string format;
    std::string urlTemplate;
    std::uint64_t id = 0;
    std::vector<std::string> variables; ///< 已知占位符，ASCII 小写；不在公开元数据中传播 URL。
    std::string fixedStyle, fixedMatrixSet; ///< 只有可唯一证实的已有声明标识才设置。
    std::vector<std::pair<std::string, std::string>> fixedDimensions;
    bool eligible = false;
};
enum class WmtsDomainKind
{
    Literal,
    Time,
    Elevation
};
/** @brief 仅目录内部的维度解释线索；公开的每个 Value 仍保留为服务原文，不当作 WMS 逗号列表。 */
struct WmtsDimensionRules
{
    WmtsDomainKind kind = WmtsDomainKind::Literal;
    bool current = false;
};
struct WmtsCatalogRecord
{
    explicit WmtsCatalogRecord(BudgetLedger ledger) : ledger(std::move(ledger))
    {
    }
    BudgetLedger ledger;
    AllocationLease lease;
    std::shared_ptr<const void> ownerIdentity;
    std::shared_ptr<const HttpTrustStore> trust;
    BudgetLimits limits;
    WmtsConnectionSpec connection;
    std::string baseUrl, tileKvp, infoKvp;
    std::uint64_t sourceId = 0;
    std::vector<WmtsLayerInfo> layers;
    std::vector<std::vector<WmtsDimensionRules>> dimensionRules;
    std::vector<WmtsMatrixSetInfo> sets;
    std::vector<std::vector<WmtsResource>> resources;
};
class WmtsProvider
{
public:
    static Result<std::shared_ptr<const WmtsSourceSnapshot>> Parse(const WmtsConnectionSpec& connection, const HttpResponse& response, const ResourceLocations& locations, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, std::shared_ptr<const void> identity, std::shared_ptr<const HttpTrustStore> trust, std::uint64_t sourceId, CoordinateOperationPolicy policy);
    static Result<std::shared_ptr<const LayerSource>> Bind(const WmtsLayerSelection& selection, const std::shared_ptr<const void>& identity, std::uint64_t instanceId, BudgetLedger ledger);
    static Result<HttpRequest> Request(const LayerSource& source, const RasterRequestTile& tile, const std::string* infoFormat = nullptr, std::uint32_t column = 0, std::uint32_t row = 0);
    static bool HasInfoBinding(const LayerSource& source);
    static std::vector<std::string> GetQueryableInfoFormats(const LayerSource& source);
};
Result<std::string> WmtsCapabilitiesUrl(const WmtsConnectionSpec& connection);
Status WmtsProblem(StatusCode code, const char* message);
}
}
