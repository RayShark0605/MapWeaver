#include "SceneExecution.h"
#include "../wmts/WmtsProvider.h"
#include "../arcgis/ArcGisProvider.h"
#include "../http/HttpTransport.h"
#include "../wms/FeatureInfo.h"
#include "../wms/GetMapRequest.h"
#include <algorithm>
#include <cmath>

namespace mapweaver
{
namespace detail
{
namespace
{
Status Problem(StatusCode code, const char* message)
{
    return Status::Error(code, OperationStage::Processing, message);
}
WorkResult Failed(const Status& status)
{
    return WorkResult::Failure(TaskOutcomeKind::Identify, status);
}
}
struct IdentifyJob
{
    explicit IdentifyJob(BudgetLedger ledger)
        : ledger(std::move(ledger))
    {
    }
    BudgetLedger ledger;
    BudgetLimits limits;
    ResourceLocations locations;
    std::shared_ptr<const ResourceBundle> resources;
    IdentifySpec spec;
    std::shared_ptr<IdentifySnapshot> snapshot = std::make_shared<IdentifySnapshot>();
    std::size_t next = 0;
    Status Retain(const std::uint64_t bytes)
    {
        const auto reserved = ledger.TryReserve(bytes);
        if (reserved.IsSuccess())
        {
            snapshot->retained.push_back(std::make_shared<AllocationLease>(*reserved.GetValue()));
        }
        return reserved.GetStatus();
    }
};
namespace
{
Result<HttpRequest> Locate(IdentifyJob& job, const FrameRecord& frame, const std::size_t index, IdentifyLayerResult& output, const WorkContext& context)
{
    using Request = Result<HttpRequest>;
    const auto& geometry = frame.geometries[index];
    if (!geometry)
    {
        return Request::Failure(Problem(StatusCode::UnsupportedInput, "没有可用于本次点选的原图请求"));
    }
    const auto& original = frame.metadata.layers[index];
    if (!original.processing || !original.processing->hasCoverage || original.processing->coverageKind == CoverageKind::NoCoverage)
    {
        return Request::Failure(original.status.IsSuccess() ? Problem(StatusCode::OutsideDomain, "此位置没有可供查询的已显示原图") : original.status);
    }
    const DirectGridPlan* grid = &geometry->direct;
    const RasterRequestTile* binding = nullptr;
    auto column = job.spec.column;
    auto row = job.spec.row;
    if (geometry->raster)
    {
        if (!job.resources)
        {
            const auto loaded = ResourceBundle::Open(job.locations, job.ledger, &context);
            if (!loaded.IsSuccess())
            {
                return Request::Failure(loaded.GetStatus());
            }
            job.resources = *loaded.GetValue();
        }
        const auto& processing = *frame.metadata.layers[index].processing;
        if (job.resources->GetDatabaseHash() != processing.operation.databaseHash)
        {
            return Request::Failure(Problem(StatusCode::ResourceIntegrityMismatch, "点选资源与原图坐标资源不一致"));
        }
        const auto restored = ProjectionOperation::Restore(geometry->pipeline, job.resources, job.ledger, context);
        if (!restored.IsSuccess())
        {
            return Request::Failure(restored.GetStatus());
        }
        RasterWarpPlan plan;
        plan.operation = *restored.GetValue();
        plan.sourceMapping = processing.operation.sourceDisplayMapping;
        plan.target = frame.metadata.view;
        plan.request = geometry->raster->mosaic;
        const auto point = TransformRasterPoint(plan, true, {{column + 0.5, row + 0.5}}, context);
        if (!point.IsSuccess())
        {
            return Request::Failure(point.GetStatus());
        }
        const auto& pixel = *point.GetValue();
        if (!(pixel[0] >= 0 && pixel[0] < plan.request.requestGrid.numColumns && pixel[1] >= 0 && pixel[1] < plan.request.requestGrid.numRows))
        {
            return Request::Failure(Problem(StatusCode::OutsideDomain, "点击在原图可查询范围之外"));
        }
        column = static_cast<std::uint32_t>(std::floor(pixel[0]));
        row = static_cast<std::uint32_t>(std::floor(pixel[1]));
        const auto& tiles = geometry->raster->tiles;
        const auto found = std::find_if(tiles.begin(), tiles.end(), [&](const WmsRasterTile& tile)
                                        {
                                            return column >= tile.columnOffset && column - tile.columnOffset < tile.grid.requestGrid.numColumns && row >= tile.rowOffset && row - tile.rowOffset < tile.grid.requestGrid.numRows;
                                        });
        if (found == tiles.end())
        {
            return Request::Failure(Problem(StatusCode::UnprovenGeometry, "该位置不能归属到真实源片"));
        }
        const auto ordinal = static_cast<std::size_t>(found - tiles.begin());
        if (ordinal >= processing.requests.size() || !processing.requests[ordinal].status.IsSuccess())
        {
            return Request::Failure(ordinal < processing.requests.size() ? processing.requests[ordinal].status : Problem(StatusCode::UnprovenGeometry, "没有该原始瓦片的取图回执"));
        }
        grid = &found->grid;
        binding = &*found;
        column -= found->columnOffset;
        row -= found->rowOffset;
    }
    else
    {
        if (grid->swapDimensions)
        {
            std::swap(column, row);
        }
        if (grid->reverseColumns)
        {
            column = grid->requestGrid.numColumns - 1 - column;
        }
        if (grid->reverseRows)
        {
            row = grid->requestGrid.numRows - 1 - row;
        }
    }
    const auto arcRequest = [&]() -> Request
    {
        // 瓦片/原片只负责验证此处真的有本帧数据。MapServer 的 mapExtent、imageDisplay 描述看到的视口，不是瓦片大小。
        const auto& view = frame.metadata.view;
        const auto display = DescribeViewRectangle(*view.crs, view);
        const auto center = GetPixelCenter(view.grid, job.spec.column, job.spec.row);
        const auto axes = view.crs->GetDefaultDisplayMapping();
        if (!display.IsSuccess() || !center.IsSuccess() || !axes.IsSuccess())
        {
            return Request::Failure(Problem(StatusCode::UnprovenGeometry, "当前视图不能表达为服务点选所需的矩形显示上下文"));
        }
        std::array<double, 2> native{};
        native[view.displayMapping.xAxisIndex] = (*center.GetValue())[0] * view.displayMapping.xSign;
        native[view.displayMapping.yAxisIndex] = (*center.GetValue())[1] * view.displayMapping.ySign;
        const std::array<double, 2> xy{{native[axes.GetValue()->xAxisIndex] * axes.GetValue()->xSign, native[axes.GetValue()->yAxisIndex] * axes.GetValue()->ySign}};
        const auto& definition = view.crs->GetDefinition();
        const auto colon = definition.text.find(':');
        const auto code = colon == std::string::npos ? std::string() : definition.text.substr(colon + 1);
        const auto authority = ArcAsciiLower(definition.text.substr(0, colon));
        const auto sr = definition.dialect == CrsDialect::Authority && (authority == "epsg" || authority == "esri") && !code.empty() && code.find_first_not_of("0123456789") == std::string::npos ? code : "{\"wkt\":" + servicejson::Tree::Quote(view.crs->GetCanonicalWkt()) + "}";
        return ArcGisProvider::IdentifyRequest(*output.source, xy, *display.GetValue(), sr, job.spec.tolerancePixels);
    };
    const auto request = output.source->GetKind() == LayerSourceKind::ArcGisRest ? arcRequest() : binding && output.source->GetKind() == LayerSourceKind::Wmts ? WmtsProvider::Request(*output.source, *binding, &output.infoFormat, column, row) : BuildFeatureInfoRequest(*output.source, *grid, output.infoFormat, column, row);
    if (request.IsSuccess())
    {
        output.sourceGrid = grid->requestGrid;
        output.sourceColumn = column;
        output.sourceRow = row;
        output.hasRequest = true;
    }
    return request;
}
WorkResult Advance(const std::shared_ptr<IdentifyJob>& job, const WorkContext& context);
WorkResult Consume(const std::shared_ptr<IdentifyJob>& job, const Result<HttpResponse>& response, const WorkContext& context)
{
    if (context.IsStopRequested())
    {
        return Failed(context.GetStopStatus());
    }
    auto& layer = job->snapshot->layers.back();
    layer.status = !response.IsSuccess() ? response.GetStatus() : layer.source->GetKind() == LayerSourceKind::ArcGisRest ? ArcGisProvider::ReadIdentify(*response.GetValue(), layer, job->ledger, context, job->limits) : InterpretFeatureInfo(*response.GetValue(), layer, job->ledger, context, job->limits);
    if (!layer.status.IsSuccess())
    {
        layer.content = IdentifyContent::Failed;
        layer.records.clear();
        layer.text.clear();
    }
    std::uint64_t bytes = 1024 + layer.text.capacity() + layer.records.capacity() * sizeof(IdentifyRecord);
    for (const auto& record : layer.records)
    {
        bytes += record.id.capacity() + record.fields.capacity() * sizeof(IdentifyField);
        for (const auto& field : record.fields)
        {
            bytes += field.name.capacity() + field.value.capacity();
        }
    }
    const auto charge = job->Retain(bytes);
    if (!charge.IsSuccess())
    {
        return Failed(charge);
    }
    if (job->spec.mode == IdentifyMode::FirstHit && (layer.content == IdentifyContent::Features || layer.content == IdentifyContent::Text))
    {
        job->next = 0;
    }
    return Advance(job, context);
}
WorkResult Advance(const std::shared_ptr<IdentifyJob>& job, const WorkContext& context)
{
    const auto& frame = FrameFactory::Read(*job->spec.frame);
    while (job->next)
    {
        if (context.IsStopRequested())
        {
            return Failed(context.GetStopStatus());
        }
        job->next--;
        const auto index = job->next;
        const auto& layer = frame.metadata.layers[index];
        if (!layer.isVisible || (job->spec.mode == IdentifyMode::CurrentLayer && layer.source->GetInstanceId() != job->spec.instanceId))
        {
            continue;
        }
        const auto* selection = layer.source->GetWmsSelection();
        const auto* wmts = layer.source->GetWmtsSelection();
        const auto* arcGis = layer.source->GetArcGisSelection();
        const bool queryable = arcGis ? arcGis->source->CanIdentify() : wmts ? WmtsProvider::HasInfoBinding(*layer.source) : selection && selection->source->HasFeatureInfoGet() && selection->source->GetLayers()[selection->layerId - 1].queryable;
        if (!queryable && job->spec.mode != IdentifyMode::CurrentLayer)
        {
            continue;
        }
        IdentifyLayerResult output;
        output.source = layer.source;
        if (arcGis && queryable)
        {
            output.infoFormat = job->spec.infoFormat.empty() || job->spec.infoFormat == "application/json" ? "application/json" : "";
        }
        else if (queryable)
        {
            output.infoFormat = wmts ? SelectInfoFormat(WmtsProvider::GetQueryableInfoFormats(*layer.source), job->spec.infoFormat) : SelectInfoFormat(selection->source->GetFeatureInfoFormats(), job->spec.infoFormat);
        }
        if (!queryable || output.infoFormat.empty())
        {
            output.status = Problem(StatusCode::UnsupportedInput, "该图层未提供可查询的 GET 操作或兼容格式");
            job->snapshot->layers.push_back(std::move(output));
            continue;
        }
        const auto request = Locate(*job, frame, index, output, context);
        output.status = request.GetStatus();
        job->snapshot->layers.push_back(std::move(output));
        if (!request.IsSuccess())
        {
            continue;
        }
        WorkResult result;
        result.kind = TaskOutcomeKind::Identify;
        result.completionStatus = Status::Ok();
        result.continueNetwork = [job, prepared = *request.GetValue()](HttpTransport& transport, const WorkContext& network, std::function<void(WorkResult)> done)
        {
            auto request = prepared;
            request.stop = network.stop;
            request.deadline = network.deadline;
            return transport.Start(std::move(request), [job, done](Result<HttpResponse> response)
                                   {
                                       WorkResult next;
                                       next.kind = TaskOutcomeKind::Identify;
                                       next.completionStatus = Status::Ok();
                                       next.continueCpu = [job, response](const WorkContext& cpu)
                                       {
                                           return Consume(job, response, cpu);
                                       };
                                       done(std::move(next));
                                   })
                .GetStatus();
        };
        return result;
    }
    if (context.IsStopRequested())
    {
        return Failed(context.GetStopStatus());
    }
    const auto& layers = job->snapshot->layers;
    if (layers.empty())
    {
        return Failed(Problem(StatusCode::UnsupportedInput, "没有可查询的可见地图图层"));
    }
    const auto failures = std::count_if(layers.begin(), layers.end(), [](const IdentifyLayerResult& result)
                                        {
                                            return !result.status.IsSuccess();
                                        });
    WorkResult result;
    result.kind = TaskOutcomeKind::Identify;
    result.completionStatus = !failures ? Status::Ok() : static_cast<std::size_t>(failures) == layers.size() ? layers.front().status
                                                                                                             : Problem(StatusCode::PartialResult, "部分图层点选失败；其余返回值仍可查看");
    result.identify = job->snapshot;
    return result;
}
}
Result<std::shared_ptr<TaskHandle>> RuntimeState::Identify(const std::uint64_t sessionId, const IdentifySpec& spec)
{
    using Output = Result<std::shared_ptr<TaskHandle>>;
    if (!spec.frame || spec.infoFormat.size() > 65536 || (spec.mode != IdentifyMode::CurrentLayer && spec.mode != IdentifyMode::AllLayers && spec.mode != IdentifyMode::FirstHit && spec.mode != IdentifyMode::LayerSelection))
    {
        return Output::Failure(Problem(StatusCode::InvalidArgument, "点选输入无效"));
    }
    const auto& metadata = spec.frame->GetMetadata();
    if (metadata.sessionId != sessionId || spec.column >= metadata.view.grid.numColumns || spec.row >= metadata.view.grid.numRows)
    {
        return Output::Failure(Problem(StatusCode::InvalidArgument, "非本会话帧或点击超出像素网格"));
    }
    if (spec.mode == IdentifyMode::CurrentLayer && std::none_of(metadata.layers.begin(), metadata.layers.end(), [&](const FrameLayerResult& layer)
                                                                {
                                                                    return layer.isVisible && layer.source->GetInstanceId() == spec.instanceId;
                                                                }))
    {
        return Output::Failure(Problem(StatusCode::InvalidArgument, "请先选择要查询的可见图层"));
    }
    const auto job = std::make_shared<IdentifyJob>(ledger);
    const auto size = spec.mode == IdentifyMode::CurrentLayer ? 1 : metadata.layers.size();
    const auto charged = job->Retain(8192 + spec.infoFormat.size() + size * 512);
    if (!charged.IsSuccess())
    {
        return Output::Failure(charged);
    }
    job->snapshot->layers.reserve(size);
    job->spec = spec;
    job->next = metadata.layers.size();
    job->locations = options.resourceLocations;
    job->limits = options.budgetLimits;
    job->snapshot->sessionId = sessionId;
    job->snapshot->generation = metadata.generation;
    job->snapshot->frameTaskId = metadata.taskId;
    job->snapshot->revision = metadata.revision;
    job->snapshot->column = spec.column;
    job->snapshot->row = spec.row;
    job->snapshot->view = metadata.view;
    WorkRequest request;
    request.kind = TaskOutcomeKind::Identify;
    request.identifyFrame = spec.frame;
    for (const auto& layer : metadata.layers)
    {
        if (layer.isVisible && layer.source && (spec.mode != IdentifyMode::CurrentLayer || layer.source->GetInstanceId() == spec.instanceId) && LayerSourceAccess::Read(*layer.source).authentication)
        {
            request.resourceIdentities.push_back(LayerSourceAccess::Read(*layer.source).authentication);
        }
    }
    request.priority = WorkPriority::Interactive;
    request.execute = [job](const WorkContext& context)
    {
        return Advance(job, context);
    };
    return Submit(sessionId, std::move(request));
}
}
}
