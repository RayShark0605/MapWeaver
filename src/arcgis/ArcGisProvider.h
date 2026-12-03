#pragma once

#include "../runtime/LayerSourceRecord.h"
#include "../http/HttpRequest.h"
#include "../resources/ResourceBundle.h"
#include "../service/ServiceJson.h"
#include <mapweaver/Identify.h>

namespace mapweaver
{
namespace detail
{
/** @brief 一次真实目录/服务读取，归属当前 Runtime；实际影像引用只在一次出图任务内保留，不放此记录。 */
struct ArcGisCatalogRecord
{
    explicit ArcGisCatalogRecord(BudgetLedger ledger) : ledger(std::move(ledger))
    {
    }
    BudgetLedger ledger;
    AllocationLease lease;
    BudgetLimits limits;
    std::shared_ptr<const void> ownerIdentity;
    std::shared_ptr<const HttpTrustStore> trust;
    ArcGisConnectionSpec connection;
    std::string serviceUrl, title, spatialParameter, spatialReferenceJson;
    ArcGisResourceKind kind = ArcGisResourceKind::Other;
    std::vector<ArcGisDirectoryEntry> entries;
    std::vector<ArcGisMapLayerInfo> layers;
    std::vector<std::string> formats;
    std::shared_ptr<const CrsSnapshot> crs;
    std::array<double, 4> bounds{}, cacheBounds{};
    ArcGisTileInfo tiles;
    ArcGisTimeInfo time;
    std::vector<TileMatrix> levels;
    std::uint32_t maxWidth = 0, maxHeight = 0;
    bool canExport = false, canIdentify = false;
    std::uint64_t sourceId = 0;
};
struct ArcGisExportAnswer
{
    std::shared_ptr<const RasterRequestPlan> sourcePlan;
    std::shared_ptr<const CrsSnapshot> actualCrs;
    HttpRequest image;
    bool hasResponseCrs = false;
    std::string spatialParameter;
};
using ArcGisParams = std::vector<std::pair<std::string, std::string>>;
using ArcGisBox = std::array<double, 4>;
using ArcGisCrsResult = Result<std::shared_ptr<const CrsSnapshot>>;
struct CrsBatch;
/** @brief 协议解析、来源绑定和请求构造；不拥有 GUI、账户或独立传输线程。 */
class ArcGisProvider
{
public:
    static Result<std::shared_ptr<const ArcGisSourceSnapshot>> Parse(const ArcGisConnectionSpec& connection, const HttpResponse& response, const ResourceLocations& locations, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, std::shared_ptr<const void> identity, std::shared_ptr<const HttpTrustStore> trust, std::uint64_t sourceId, CoordinateOperationPolicy policy);
    static Result<std::shared_ptr<const LayerSource>> Bind(const ArcGisLayerSelection& selection, const std::shared_ptr<const void>& identity, std::uint64_t instanceId, BudgetLedger ledger);
    static Result<HttpRequest> TileRequest(const LayerSource& source, const RasterRequestTile& tile);
    static Result<HttpRequest> ExportRequest(const LayerSource& source, const DirectGridPlan& intent);
    /** @param exceedsResponseLimit 仅当本次 JSON 自身或它声明的图像尺寸越限时为真。共享账本不足仍是整个任务的失败。 */
    static Result<ArcGisExportAnswer> ReadExport(const LayerSource& source, const HttpResponse& response, const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context, bool& exceedsResponseLimit);
    static Result<HttpRequest> IdentifyRequest(const LayerSource& source, const std::array<double, 2>& point, const DirectGridPlan& display, const std::string& sr, std::uint32_t tolerance);
    static Status ReadIdentify(const HttpResponse& response, IdentifyLayerResult& layer, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
};
Status ArcGisError(StatusCode code, const char* message);
std::string ArcAsciiLower(std::string value);
std::string ArcMediaType(const std::string& format);
bool ArcSupportsFormat(const std::string& format);
bool ArcGisResourceSelectionValid(const std::string& audience, const std::vector<ResourceAccessScope>& scopes, ArcGisTokenPlacement placement, bool allowExchangeOnly);
bool ArcInterval(const ArcGisBox& bounds);
bool ArcReadBox(const servicejson::Tree& tree, const servicejson::Node& object, ArcGisBox& bounds);
std::string ArcNumber(double value);
std::string ArcBoundsText(const ArcGisBox& bounds);
std::string ArcEncode(const std::string& text);
/** @brief 在已验证链接上添加一层资源路径及操作参数；保留匿名部署参数字节，不在返回的 href 上继承参数。 */
Result<std::string> ArcUrl(const std::string& base, const std::string& encodedSuffix, const ArcGisParams& parameters, bool allowHttp);
Status ArcReadJson(const HttpResponse& response, servicejson::Tree& tree, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits, bool* exceededInputLimit = nullptr);
ArcGisCrsResult ArcResolveCrs(const servicejson::Tree& tree, const servicejson::Node& reference, CrsBatch& batch, std::string& parameter);
}
}
