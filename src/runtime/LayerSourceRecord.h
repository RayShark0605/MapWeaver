#pragma once

#include <mapweaver/LayerSource.h>
#include "../budget/BudgetLedger.h"
#include "../raster/TileMatrix.h"

namespace mapweaver
{
namespace detail
{
struct XyzTemplatePlan;
/** @brief 实例的归属不通过某一协议的能力文档推断。 */
struct LayerSourceRecord
{
    AllocationLease lease;
    std::shared_ptr<const void> ownerIdentity;
    std::shared_ptr<ConnectionAuthentication> authentication;
    std::shared_ptr<const CrsSnapshot> crs;
    std::uint64_t instanceId = 0;
    std::uint64_t sourceId = 0;
    WmsLayerSelection selection;
    std::vector<std::pair<std::string, std::string>> wmsDimensionParameters; ///< 已验证的请求键/值；与 selection 中保留的显式意图区分。
    std::shared_ptr<const XyzSourceSpec> xyz;
    std::shared_ptr<const XyzTemplatePlan> xyzTemplate;
    std::shared_ptr<const WmtsLayerSelection> wmts;
    std::shared_ptr<const ArcGisLayerSelection> arcGis;
    std::string arcGisTitle, arcGisMediaType;
    std::size_t wmtsLayerIndex = 0;
    std::array<double, 4> tileBounds{};
    std::vector<TileMatrix> levels;
};
class LayerSourceAccess
{
public:
    static const LayerSourceRecord& Read(const LayerSource& source) noexcept;
    static std::shared_ptr<const LayerSource> Create(std::shared_ptr<const LayerSourceRecord> record);
};
}
}
