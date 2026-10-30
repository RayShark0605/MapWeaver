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
    std::shared_ptr<RasterWarpPlan> warpPlan;
    HttpRequest warpRequest;
    std::shared_ptr<const WmsRasterPlan> rasterRequests;
    std::shared_ptr<RgbaImage> mosaic;
    std::size_t nextTile = 0;
    std::size_t numAcquiredTiles = 0;
    Status sourceFailure = Status::Ok();
    std::shared_ptr<LayerProcessingSnapshot> processing;
    FrameMetadata metadata;
    std::size_t nextItem = 0;
};
struct FrameRecord
{
    AllocationLease lease;
    FrameMetadata metadata;
    std::shared_ptr<const PixelPlanes> planes;
};
class FrameFactory
{
public:
    static std::shared_ptr<const FrameSnapshot> Create(FrameMetadata metadata, AllocationLease lease, std::shared_ptr<const PixelPlanes> planes);
};
WorkResult ExecuteScene(const std::shared_ptr<SceneJob>& job, const WorkContext& context);
} // namespace detail
} // namespace mapweaver
