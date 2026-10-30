#include "SceneExecution.h"
#include "../image/PngFormat.h"
#include "../crs/CrsResolver.h"
#include "../http/HttpTransport.h"
#include "../wms/WmsSource.h"
#include "../wms/GetMapRequest.h"
#include "../resources/Sha256.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace mapweaver
{
namespace detail
{
class ProcessingFactory
{
public:
    static Result<std::shared_ptr<LayerProcessingSnapshot>> Create(BudgetLedger ledger, const std::size_t numRequests)
    {
        const auto reserved = ledger.TryReserve(4096 + numRequests * 1024);
        if (!reserved.IsSuccess())
        {
            return Result<std::shared_ptr<LayerProcessingSnapshot>>::Failure(reserved.GetStatus());
        }
        const auto result = std::make_shared<LayerProcessingSnapshot>();
        result->owner = std::make_shared<AllocationLease>(*reserved.GetValue());
        return Result<std::shared_ptr<LayerProcessingSnapshot>>::Success(result);
    }
};
namespace
{
Status SceneError(const StatusCode code)
{
    return Status::Error(code, OperationStage::Admission, "Scene input could not be admitted without changing its meaning");
}
bool IsGlobalFailure(const Status& status)
{
    // 独立来源的正文/解码限额或传输阶段到期可形成Partial；真实任务停止在上下文门控。
    // 共享计划/工作缓冲/最终输出的分配失败从其产生位置直接结束整个任务。
    return status.GetCode() == StatusCode::Canceled || status.GetCode() == StatusCode::InternalError;
}
WorkResult NextSceneItem(const std::shared_ptr<SceneJob>& job, const WorkContext& context);
WorkResult ConsumeResponse(const std::shared_ptr<SceneJob>& job, const Result<HttpResponse>& response, const WorkContext& context)
{
    if (context.IsStopRequested())
    {
        return WorkResult::Failure(TaskOutcomeKind::Frame, context.GetStopStatus());
    }
    const auto& item = job->scene->items[job->nextItem];
    const auto& grid = item.requiresWarp ? job->rasterRequests->tiles[job->nextTile].grid : item.grid;
    auto& layerResult = job->metadata.layers[item.metadataIndex];
    auto& requestResult = job->processing->requests[item.requiresWarp ? job->nextTile : 0];
    Result<std::shared_ptr<const RgbaImage>> decoded = Result<std::shared_ptr<const RgbaImage>>::Failure(response.IsSuccess() ? Status::Error(StatusCode::NotReady, OperationStage::Processing, {}) : response.GetStatus());
    if (response.IsSuccess())
    {
        const auto& http = *response.GetValue();
        auto contentType = http.contentType.substr(0, http.contentType.find(';'));
        const auto first = contentType.find_first_not_of(" \t");
        const auto last = contentType.find_last_not_of(" \t");
        contentType = first == std::string::npos ? std::string() : contentType.substr(first, last - first + 1);
        std::transform(contentType.begin(), contentType.end(), contentType.begin(), [](const unsigned char value)
        {
            return static_cast<char>(value >= 'A' && value <= 'Z' ? value + 'a' - 'A' : value);
        });
        if (!http.body || http.body->GetNumBytes() == 0)
        {
            decoded = Result<std::shared_ptr<const RgbaImage>>::Failure(Status::Error(StatusCode::UnexpectedResponse, OperationStage::Processing, "地图服务返回空响应（0字节），没有图像数据。可刷新地图重试，若仍为空请检查服务。"));
        }
        else
        {
            decoded = !IsPngMediaType(http.contentType)
                ? Result<std::shared_ptr<const RgbaImage>>::Failure(Status::Error(contentType == "text/xml" || contentType == "application/xml" || contentType == "application/vnd.ogc.se_xml" ? StatusCode::ServiceException : StatusCode::UnexpectedResponse, OperationStage::Processing, "The map response does not contain the selected PNG representation"))
                : DecodePng(http.body->GetData(), http.body->GetNumBytes(), grid.requestGrid.numColumns, grid.requestGrid.numRows, job->ledger, context, job->limits);
        }
    }
    requestResult.status = decoded.GetStatus();
    if (decoded.IsSuccess())
    {
        requestResult.encodedWidth = (*decoded.GetValue())->width;
        requestResult.encodedHeight = (*decoded.GetValue())->height;
    }
    else if (job->sourceFailure.IsSuccess())
    {
        job->sourceFailure = decoded.GetStatus();
    }
    if (!decoded.IsSuccess() && IsGlobalFailure(decoded.GetStatus()))
    {
        return WorkResult::Failure(TaskOutcomeKind::Frame, decoded.GetStatus());
    }
    std::shared_ptr<const RgbaImage> image = decoded.IsSuccess() ? *decoded.GetValue() : nullptr;
    if (item.requiresWarp && job->rasterRequests->tiles.size() > 1)
    {
        if (image)
        {
            const auto& tile = job->rasterRequests->tiles[job->nextTile];
            for (std::uint32_t row = 0; row < image->height; row++)
            {
                if (context.IsStopRequested())
                {
                    return WorkResult::Failure(TaskOutcomeKind::Frame, context.GetStopStatus());
                }
                const auto destination = static_cast<std::size_t>(row + tile.rowOffset) * job->mosaic->width + tile.columnOffset;
                std::copy_n(image->pixels.data() + static_cast<std::size_t>(row) * image->width * 4, static_cast<std::size_t>(image->width) * 4, job->mosaic->pixels.data() + destination * 4);
                std::fill_n(job->mosaic->validity.data() + destination, image->width, static_cast<std::uint8_t>(1));
            }
            job->mosaic->assumedSrgb = job->mosaic->assumedSrgb || image->assumedSrgb;
            job->numAcquiredTiles++;
        }
        job->nextTile++;
        if (job->nextTile < job->rasterRequests->tiles.size())
        {
            return NextSceneItem(job, context);
        }
        image = job->numAcquiredTiles != 0 ? job->mosaic : nullptr;
    }
    layerResult.status = job->sourceFailure;
    if (image)
    {
        Status processed = Status::Ok();
        if (item.requiresWarp)
        {
            RasterWarpSummary summary;
            const auto warped = WarpRasterImage(*image, *job->warpPlan, job->scene->spec.layers[item.metadataIndex].samplingPolicy, job->ledger, context, job->limits, &summary);
            if (!warped.IsSuccess() && warped.GetStatus().GetCode() == StatusCode::ResourceExhausted)
            {
                return WorkResult::Failure(TaskOutcomeKind::Frame, warped.GetStatus());
            }
            processed = warped.IsSuccess() ? CompositeLinearImage(*job->image, **warped.GetValue(), context) : warped.GetStatus();
            if (processed.IsSuccess())
            {
                job->processing->numNearestPixels = summary.numNearestPixels;
                job->processing->numBilinearPixels = summary.numBilinearPixels;
                job->processing->numAreaPixels = summary.numAreaPixels;
                job->processing->hasCoverage = true;
                const auto numPixels = static_cast<std::uint64_t>(job->image->width) * job->image->height;
                job->processing->coverageKind = summary.numCoveredPixels == 0 ? CoverageKind::NoCoverage
                    : summary.numFullCoveragePixels == numPixels ? CoverageKind::FullCoverage : CoverageKind::PartialCoverage;
            }
        }
        else
        {
            processed = CompositeImage(*job->image, *image, item.grid, context);
            job->processing->hasCoverage = processed.IsSuccess();
            job->processing->coverageKind = CoverageKind::FullCoverage;
        }
        if (!processed.IsSuccess())
        {
            layerResult.status = processed;
        }
        else
        {
            layerResult.acquired = job->sourceFailure.IsSuccess();
            layerResult.assumedSrgb = image->assumedSrgb;
            if (job->processing->requests.size() == 1)
            {
                layerResult.encodedWidth = image->width;
                layerResult.encodedHeight = image->height;
            }
            job->metadata.numSucceededLayers += layerResult.acquired ? 1 : 0;
            job->metadata.numContributingLayers += job->processing->hasCoverage && job->processing->coverageKind != CoverageKind::NoCoverage ? 1 : 0;
            if (!item.requiresWarp && job->scene->items.size() == 1 && job->scene->spec.outputs.rgba8)
            {
                if (item.grid.swapDimensions || item.grid.reverseColumns || item.grid.reverseRows)
                {
                    const auto reordered = ReorderImage(*image, job->image->width, job->image->height, item.grid, job->ledger, context);
                    if (!reordered.IsSuccess())
                    {
                        return WorkResult::Failure(TaskOutcomeKind::Frame, reordered.GetStatus());
                    }
                    job->exact = *reordered.GetValue();
                }
                else
                {
                    job->exact = image;
                }
            }
        }
    }
    if (IsGlobalFailure(layerResult.status))
    {
        return WorkResult::Failure(TaskOutcomeKind::Frame, layerResult.status);
    }
    job->processing.reset();
    job->warpPlan.reset();
    job->rasterRequests.reset();
    job->mosaic.reset();
    job->warpRequest = {};
    job->nextTile = 0;
    job->numAcquiredTiles = 0;
    job->sourceFailure = Status::Ok();
    job->nextItem++;
    return NextSceneItem(job, context);
}
WorkResult NextSceneItem(const std::shared_ptr<SceneJob>& job, const WorkContext& context)
{
    if (context.IsStopRequested())
    {
        return WorkResult::Failure(TaskOutcomeKind::Frame, context.GetStopStatus());
    }
    WorkResult result;
    result.kind = TaskOutcomeKind::Frame;
    result.completionStatus = Status::Ok();
    while (job->nextItem < job->scene->items.size() && job->scene->items[job->nextItem].requiresWarp && !job->warpPlan)
    {
        if (context.IsStopRequested())
        {
            return WorkResult::Failure(TaskOutcomeKind::Frame, context.GetStopStatus());
        }
        const auto& item = job->scene->items[job->nextItem];
        const auto& layer = job->scene->spec.layers[item.metadataIndex];
        auto& layerResult = job->metadata.layers[item.metadataIndex];
        if (!job->resources)
        {
            const auto opened = ResourceBundle::Open(job->resourceLocations, job->ledger, &context);
            if (!opened.IsSuccess())
            {
                return WorkResult::Failure(TaskOutcomeKind::Frame, opened.GetStatus());
            }
            job->resources = *opened.GetValue();
        }
        const auto planned = PlanRasterWarp(*layer.source->GetCrs(), job->scene->spec.view, job->resources, job->ledger, context, job->limits);
        if (!planned.IsSuccess())
        {
            if (context.IsStopRequested() || IsGlobalFailure(planned.GetStatus()) || planned.GetStatus().GetCode() == StatusCode::ResourceExhausted)
            {
                return WorkResult::Failure(TaskOutcomeKind::Frame, planned.GetStatus());
            }
            layerResult.status = planned.GetStatus();
            job->nextItem++;
            continue;
        }
        const auto requests = PlanWmsRaster(*layer.source, (*planned.GetValue())->request, job->ledger, context, job->limits);
        if (!requests.IsSuccess())
        {
            if (context.IsStopRequested() || IsGlobalFailure(requests.GetStatus()) || requests.GetStatus().GetCode() == StatusCode::ResourceExhausted)
            {
                return WorkResult::Failure(TaskOutcomeKind::Frame, requests.GetStatus());
            }
            layerResult.status = requests.GetStatus();
            job->nextItem++;
            continue;
        }
        job->warpPlan = *planned.GetValue();
        job->rasterRequests = *requests.GetValue();
        job->warpPlan->request = job->rasterRequests->mosaic;
        if (job->rasterRequests->tiles.size() > 1)
        {
            const auto& grid = job->rasterRequests->mosaic.requestGrid;
            const auto numPixels = static_cast<std::uint64_t>(grid.numColumns) * grid.numRows;
            const auto reserved = job->ledger.TryReserve(4096 + numPixels * 5);
            if (!reserved.IsSuccess())
            {
                return WorkResult::Failure(TaskOutcomeKind::Frame, reserved.GetStatus());
            }
            job->mosaic = std::make_shared<RgbaImage>();
            job->mosaic->lease = *reserved.GetValue();
            job->mosaic->width = grid.numColumns;
            job->mosaic->height = grid.numRows;
            job->mosaic->pixels.resize(static_cast<std::size_t>(numPixels) * 4);
            job->mosaic->validity.resize(static_cast<std::size_t>(numPixels));
        }
    }
    if (job->nextItem < job->scene->items.size() && !job->processing)
    {
        const auto& item = job->scene->items[job->nextItem];
        const auto& layer = job->scene->spec.layers[item.metadataIndex];
        const auto created = ProcessingFactory::Create(job->ledger, item.requiresWarp ? job->rasterRequests->tiles.size() : 1);
        if (!created.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::Frame, created.GetStatus());
        }
        job->processing = *created.GetValue();
        job->metadata.layers[item.metadataIndex].processing = job->processing;
        auto& processing = *job->processing;
        processing.requestedPolicy = layer.samplingPolicy;
        processing.path = item.requiresWarp ? LayerProcessingPath::Warp : LayerProcessingPath::Direct;
        processing.operation.sourceCrs = layer.source->GetCrs();
        processing.operation.targetCrs = job->scene->spec.view.crs;
        processing.operation.sourceDisplayMapping = *layer.source->GetCrs()->GetDefaultDisplayMapping().GetValue();
        processing.operation.targetDisplayMapping = job->scene->spec.view.displayMapping;
        processing.operation.databaseHash = layer.source->GetCrs()->GetDatabaseHash();
        if (item.requiresWarp)
        {
            processing.operation.identity = job->warpPlan->operation->GetIdentity();
            const double accuracy = job->warpPlan->operation->GetAccuracyMetres();
            processing.operation.hasAccuracy = std::isfinite(accuracy) && accuracy >= 0;
            processing.operation.accuracyMetres = processing.operation.hasAccuracy ? accuracy : 0;
        }
        else
        {
            Sha256 digest;
            const auto& sourceText = layer.source->GetCrs()->GetCanonicalWkt();
            const auto& targetText = job->scene->spec.view.crs->GetCanonicalWkt();
            digest.Update(reinterpret_cast<const unsigned char*>(sourceText.data()), sourceText.size());
            digest.Update(reinterpret_cast<const unsigned char*>("\0"), 1);
            digest.Update(reinterpret_cast<const unsigned char*>(targetText.data()), targetText.size());
            processing.operation.identity = digest.Finish();
            processing.operation.hasAccuracy = true;
        }
        if (item.requiresWarp)
        {
            for (const auto& tile : job->rasterRequests->tiles)
            {
                SourceRequestResult requestResult;
                requestResult.grid = tile.grid.requestGrid;
                processing.requests.push_back(std::move(requestResult));
            }
        }
        else
        {
            SourceRequestResult requestResult;
            requestResult.grid = item.grid.requestGrid;
            processing.requests.push_back(std::move(requestResult));
        }
    }
    if (job->nextItem < job->scene->items.size())
    {
        result.continueNetwork = [job](HttpTransport& transport, const WorkContext& networkContext, std::function<void(WorkResult)> completion)
        {
            const auto& item = job->scene->items[job->nextItem];
            const auto built = item.requiresWarp ? BuildGetMapRequest(*job->scene->spec.layers[item.metadataIndex].source, job->rasterRequests->tiles[job->nextTile].grid) : Result<HttpRequest>::Success(item.request);
            if (!built.IsSuccess())
            {
                return built.GetStatus();
            }
            auto request = *built.GetValue();
            request.stop = networkContext.stop;
            request.deadline = networkContext.deadline;
            const auto started = transport.Start(std::move(request), [job, completion](Result<HttpResponse> response)
            {
                WorkResult next;
                next.kind = TaskOutcomeKind::Frame;
                next.completionStatus = Status::Ok();
                next.continueCpu = [job, response](const WorkContext& cpuContext)
                {
                    return ConsumeResponse(job, response, cpuContext);
                };
                completion(std::move(next));
            });
            return started.GetStatus();
        };
        return result;
    }
    if (!job->scene->items.empty() && job->metadata.numSucceededLayers == 0 && job->metadata.numContributingLayers == 0)
    {
        const auto found = std::find_if(job->metadata.layers.begin(), job->metadata.layers.end(), [](const FrameLayerResult& layer)
        {
            return layer.isVisible && !layer.status.IsSuccess();
        });
        return WorkResult::Failure(TaskOutcomeKind::Frame, found->status);
    }
    job->metadata.completeness = job->scene->items.empty() ? FrameCompleteness::Empty : job->metadata.numSucceededLayers == job->scene->items.size() ? FrameCompleteness::Complete : FrameCompleteness::Partial;
    const auto planes = BuildPixelPlanes(job->image, job->scene->spec.outputs, job->exact, job->ledger, context);
    if (!planes.IsSuccess())
    {
        return WorkResult::Failure(TaskOutcomeKind::Frame, planes.GetStatus());
    }
    job->metadata.colorClipped = (*planes.GetValue())->colorClipped;
    const bool partial = job->metadata.completeness == FrameCompleteness::Partial;
    result.frame = FrameFactory::Create(std::move(job->metadata), job->metadataLease, *planes.GetValue());
    result.completionStatus = partial ? Status::Error(StatusCode::PartialResult, OperationStage::Processing, "The new frame contains independent source failures") : Status::Ok();
    job->image.reset();
    job->exact.reset();
    return result;
}
} // namespace

WorkResult ExecuteScene(const std::shared_ptr<SceneJob>& job, const WorkContext& context)
{
    const auto& scene = job->scene->spec;
    const auto metadataReservation = job->ledger.TryReserve(4096 + scene.layers.size() * 1024);
    if (!metadataReservation.IsSuccess())
    {
        return WorkResult::Failure(TaskOutcomeKind::Frame, metadataReservation.GetStatus());
    }
    job->metadataLease = *metadataReservation.GetValue();
    job->metadata.view = scene.view;
    job->metadata.numVisibleLayers = static_cast<std::uint32_t>(job->scene->items.size());
    job->metadata.layers.reserve(scene.layers.size());
    for (const auto& layer : scene.layers)
    {
        FrameLayerResult metadata;
        metadata.source = layer.source;
        metadata.isVisible = layer.isVisible;
        job->metadata.layers.push_back(std::move(metadata));
    }
    const auto image = MakeLinearImage(scene.view.grid.numColumns, scene.view.grid.numRows, job->ledger, job->limits);
    if (!image.IsSuccess())
    {
        return WorkResult::Failure(TaskOutcomeKind::Frame, image.GetStatus());
    }
    job->image = *image.GetValue();
    return NextSceneItem(job, context);
}
Result<std::shared_ptr<TaskHandle>> RuntimeState::ApplyScene(const std::uint64_t sessionId, const SceneSpec& sceneSpec, const bool refresh)
{
    using Output = Result<std::shared_ptr<TaskHandle>>;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        const auto found = std::find_if(sessions.begin(), sessions.end(), [sessionId](const std::shared_ptr<SessionRecord>& session)
        {
            return session->value.sessionId == sessionId;
        });
        if (closing || found == sessions.end() || (*found)->closing)
        {
            return Output::Failure(Status::Error(StatusCode::Closed, OperationStage::Admission, std::string()));
        }
        if (refresh && !(*found)->scene)
        {
            return Output::Failure(Status::Error(StatusCode::NoScene, OperationStage::Admission, std::string()));
        }
    }
    const auto reserved = ledger.TryReserve(4096);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto job = std::make_shared<SceneJob>(ledger, options.budgetLimits);
    job->resourceLocations = options.resourceLocations;
    job->lease = *reserved.GetValue();
    job->isRefresh = refresh;
    if (!refresh)
    {
        if (!sceneSpec.view.crs || sceneSpec.view.crs->record->ownerIdentity != ownerIdentity || !ValidatePixelGrid(sceneSpec.view.grid).IsSuccess() || (!sceneSpec.outputs.rgba8 && !sceneSpec.outputs.rgbaFloat32 && !sceneSpec.outputs.whiteBackground))
        {
            return Output::Failure(SceneError(StatusCode::InvalidArgument));
        }
        const auto& mapping = sceneSpec.view.displayMapping;
        if (mapping.xAxisIndex > 1 || mapping.yAxisIndex > 1 || mapping.xAxisIndex == mapping.yAxisIndex || (mapping.xSign != -1 && mapping.xSign != 1) || (mapping.ySign != -1 && mapping.ySign != 1))
        {
            return Output::Failure(SceneError(StatusCode::InvalidArgument));
        }
        const auto& grid = sceneSpec.view.grid;
        if (sceneSpec.layers.size() > options.budgetLimits.numPlanUnits || grid.numColumns > options.budgetLimits.numImageSidePixels || grid.numRows > options.budgetLimits.numImageSidePixels || static_cast<std::uint64_t>(grid.numColumns) * grid.numRows > options.budgetLimits.numImagePixels)
        {
            return Output::Failure(SceneError(StatusCode::ResourceExhausted));
        }
        const auto planReservation = ledger.TryReserve(4096 + sceneSpec.layers.size() * 2048);
        if (!planReservation.IsSuccess())
        {
            return Output::Failure(planReservation.GetStatus());
        }
        const auto prepared = std::make_shared<PreparedScene>();
        prepared->lease = *planReservation.GetValue();
        prepared->spec = sceneSpec;
        prepared->items.reserve(sceneSpec.layers.size());
        std::set<std::uint64_t> instances;
        for (std::size_t index = 0; index < sceneSpec.layers.size(); index++)
        {
            const auto& layer = sceneSpec.layers[index];
            if (!layer.source || !layer.source->GetSelection().source || WmsSourceFactory::Read(*layer.source->GetSelection().source).ownerIdentity != ownerIdentity || !instances.insert(layer.source->GetInstanceId()).second)
            {
                return Output::Failure(SceneError(StatusCode::InvalidArgument));
            }
            if (layer.samplingPolicy != SamplingPolicy::Automatic && layer.samplingPolicy != SamplingPolicy::NearestNeighbor)
            {
                return Output::Failure(SceneError(StatusCode::InvalidArgument));
            }
            if (!layer.isVisible)
            {
                continue;
            }
            const auto plan = PlanDirectGrid(*layer.source->GetCrs(), sceneSpec.view);
            if (!plan.IsSuccess())
            {
                const auto reason = plan.GetStatus().GetCode();
                const bool unknownLocal = layer.source->GetCrs()->GetKind() == CrsKind::Engineering || sceneSpec.view.crs->GetKind() == CrsKind::Engineering;
                if (reason == StatusCode::RequiresClientWarp || (reason == StatusCode::UnprovenCrsRelation && !unknownLocal))
                {
                    prepared->items.push_back({index, {}, {}, true});
                    continue;
                }
                return Output::Failure(plan.GetStatus());
            }
            const auto request = BuildGetMapRequest(*layer.source, *plan.GetValue());
            if (!request.IsSuccess())
            {
                if (request.GetStatus().GetCode() == StatusCode::UnsupportedInput)
                {
                    prepared->items.push_back({index, {}, {}, true});
                    continue;
                }
                return Output::Failure(request.GetStatus());
            }
            prepared->items.push_back({index, *plan.GetValue(), *request.GetValue()});
        }
        job->scene = prepared;
    }
    WorkRequest request;
    request.kind = TaskOutcomeKind::Frame;
    request.replacesMapIntent = true;
    request.sceneJob = job;
    request.execute = [job](const WorkContext& context)
    {
        return ExecuteScene(job, context);
    };
    return Submit(sessionId, std::move(request));
}
} // namespace detail
} // namespace mapweaver
