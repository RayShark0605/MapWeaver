#include "SceneExecution.h"
#include "../crs/CrsResolver.h"
#include "../http/HttpTransport.h"
#include "../wms/WmsSource.h"
#include "../wms/GetMapRequest.h"
#include <algorithm>
#include <set>

namespace mapweaver
{
namespace detail
{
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
    auto& layerResult = job->metadata.layers[item.metadataIndex];
    if (!response.IsSuccess())
    {
        layerResult.status = response.GetStatus();
    }
    else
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
        if (!http.body || contentType != "image/png")
        {
            layerResult.status = Status::Error(contentType == "text/xml" || contentType == "application/xml" || contentType == "application/vnd.ogc.se_xml" ? StatusCode::ServiceException : StatusCode::UnexpectedResponse, OperationStage::Processing, "The map response does not contain the selected PNG representation");
        }
        else
        {
            const auto decoded = DecodePng(http.body->GetData(), http.body->GetNumBytes(), item.grid.requestGrid.numColumns, item.grid.requestGrid.numRows, job->ledger, context, job->limits);
            if (!decoded.IsSuccess())
            {
                layerResult.status = decoded.GetStatus();
            }
            else
            {
                const auto image = *decoded.GetValue();
                layerResult.status = CompositeImage(*job->image, *image, item.grid, context);
                if (layerResult.status.IsSuccess())
                {
                    layerResult.acquired = true;
                    layerResult.assumedSrgb = image->assumedSrgb;
                    layerResult.encodedWidth = image->width;
                    layerResult.encodedHeight = image->height;
                    job->metadata.numSucceededLayers++;
                    if (job->scene->items.size() == 1 && job->scene->spec.outputs.rgba8)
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
        }
    }
    if (IsGlobalFailure(layerResult.status))
    {
        return WorkResult::Failure(TaskOutcomeKind::Frame, layerResult.status);
    }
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
    if (job->nextItem < job->scene->items.size())
    {
        result.continueNetwork = [job](HttpTransport& transport, const WorkContext& networkContext, std::function<void(WorkResult)> completion)
        {
            auto request = job->scene->items[job->nextItem].request;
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
    if (!job->scene->items.empty() && job->metadata.numSucceededLayers == 0)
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
            if (!layer.isVisible)
            {
                continue;
            }
            const auto plan = PlanDirectGrid(*layer.source->GetCrs(), sceneSpec.view);
            if (!plan.IsSuccess())
            {
                return Output::Failure(plan.GetStatus());
            }
            const auto request = BuildGetMapRequest(*layer.source, *plan.GetValue());
            if (!request.IsSuccess())
            {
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
