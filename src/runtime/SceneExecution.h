#pragma once

#include "RuntimeState.h"
#include "../image/Compositor.h"
#include "../http/HttpRequest.h"
#include "../warp/RasterWarp.h"
#include "../wms/WmsRasterPlan.h"
#include <mapweaver/FrameSnapshot.h>

namespace mapweaver
{
namespace detail
{
struct SceneItem
{
    std::size_t metadataIndex = 0;
    DirectGridPlan grid;
    HttpRequest request;
    bool requiresWarp = false;
};
struct PreparedScene
{
    AllocationLease lease;
    SceneSpec spec;
    std::vector<SceneItem> items;
};
/** @brief 原图网格与已决定的管线值，不让帧永久占用每层的大型投影工作预留。 */
struct IdentifyGeometry
{
    AllocationLease lease;
    DirectGridPlan direct;
    std::string pipeline;
    std::shared_ptr<const WmsRasterPlan> raster;
};
struct SceneJob
{
    SceneJob(BudgetLedger ledger, const BudgetLimits& limits) : ledger(std::move(ledger)), limits(limits)
    {
    }
    AllocationLease lease;
    AllocationLease metadataLease;
    BudgetLedger ledger;
    BudgetLimits limits;
    CoordinateOperationPolicy coordinateOperationPolicy = CoordinateOperationPolicy::Strict;
    bool isRefresh = false;
    std::shared_ptr<const PreparedScene> scene;
    std::shared_ptr<LinearImage> image;
    std::shared_ptr<const RgbaImage> exact;
    ResourceLocations resourceLocations;
    std::shared_ptr<const ResourceBundle> resources;
    std::shared_ptr<const HttpTrustStore> tileTrust;
    std::shared_ptr<const CrsSnapshot> exportCrs;
    DirectGridPlan exportIntent;
    HttpRequest exportImage;
    bool explicitExportCrs = false;
    std::shared_ptr<RasterWarpPlan> warpPlan;
    HttpRequest warpRequest;
    std::shared_ptr<const WmsRasterPlan> rasterRequests;
    std::shared_ptr<RgbaImage> mosaic;
    std::shared_ptr<LinearImage> linearMosaic; ///< 仅遇到已转换的源片才提升整个拼接平面；所有片在同一线性光预乘域进入重投影。
    std::size_t nextTile = 0;
    std::size_t numAcquiredTiles = 0;
    Status sourceFailure = Status::Ok();
    std::shared_ptr<LayerProcessingSnapshot> processing;
    FrameMetadata metadata;
    std::vector<std::shared_ptr<const IdentifyGeometry>> geometries;
    std::size_t nextItem = 0;
};
struct FrameRecord
{
    AllocationLease lease;
    FrameMetadata metadata;
    std::vector<std::shared_ptr<const IdentifyGeometry>> geometries;
    std::shared_ptr<const PixelPlanes> planes;
};
class FrameFactory
{
public:
    static const FrameRecord& Read(const FrameSnapshot& frame) noexcept;
    static std::shared_ptr<const FrameSnapshot> Create(FrameMetadata metadata, AllocationLease lease, std::shared_ptr<const PixelPlanes> planes, std::vector<std::shared_ptr<const IdentifyGeometry>> geometries);
};
WorkResult ExecuteScene(const std::shared_ptr<SceneJob>& job, const WorkContext& context);
} // namespace detail
} // namespace mapweaver
