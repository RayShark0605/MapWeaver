#include "SceneExecution.h"
#include "../image/RasterFormat.h"
#include "../image/JpegDecoder.h"
#include "../image/WebpDecoder.h"
#include "../image/GifBmpDecoder.h"
#include "../image/TiffDecoder.h"
#include "../crs/CrsResolver.h"
#include "../http/HttpTransport.h"
#include "../wms/WmsSource.h"
#include "../wms/GetMapRequest.h"
#include "../wms/WmsRasterFormat.h"
#include "../xyz/XyzSource.h"
#include "../wmts/WmtsProvider.h"
#include "../arcgis/ArcGisProvider.h"
#include "../service/CatalogDiscovery.h"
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
WorkResult ReceiveExport(const std::shared_ptr<SceneJob>& job, const HttpTransferResult& response, const WorkContext& context)
{
    if (context.IsStopRequested())
    {
        return WorkResult::Failure(TaskOutcomeKind::Frame, context.GetStopStatus());
    }
    const auto index = job->scene->items[job->nextItem].metadataIndex;
    const auto& source = *job->scene->spec.layers[index].source;
    bool exceedsResponseLimit = response.exceededBodyLimit;
    const auto answer = response.IsSuccess() ? ArcGisProvider::ReadExport(source, *response.GetValue(), job->resources, job->ledger, context, exceedsResponseLimit) : Result<ArcGisExportAnswer>::Failure(response.GetStatus());
    auto status = answer.GetStatus();
    if (answer.IsSuccess())
    {
        const auto& actual = *answer.GetValue();
        if (actual.actualCrs->GetCanonicalWkt() != source.GetCrs()->GetCanonicalWkt())
        {
            const auto operation = ProjectionOperation::Create(*actual.actualCrs, *job->scene->spec.view.crs, job->resources, job->ledger, context, job->coordinateOperationPolicy);
            const auto mapping = actual.actualCrs->GetDefaultDisplayMapping();
            status = operation.IsSuccess() ? mapping.GetStatus() : operation.GetStatus();
            if (status.IsSuccess())
            {
                job->warpPlan->operation = *operation.GetValue();
                job->warpPlan->sourceMapping = *mapping.GetValue();
            }
        }
        if (status.IsSuccess())
        {
            job->exportCrs = actual.actualCrs;
            job->explicitExportCrs = actual.hasResponseCrs;
            job->exportImage = actual.image;
            job->rasterRequests = actual.sourcePlan;
            job->warpPlan->request = actual.sourcePlan->mosaic;
        }
    }
    if (!status.IsSuccess())
    {
        if (context.IsStopRequested() || IsGlobalFailure(status) || (status.GetCode() == StatusCode::ResourceExhausted && !exceedsResponseLimit))
        {
            return WorkResult::Failure(TaskOutcomeKind::Frame, context.IsStopRequested() ? context.GetStopStatus() : status);
        }
        job->metadata.layers[index].status = status;
        job->warpPlan.reset();
        job->nextItem++;
    }
    return NextSceneItem(job, context);
}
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
            const auto& format = job->scene->spec.layers[item.metadataIndex].source->GetFormat();
            const auto actual = GetRasterEncoding(http.contentType);
            const auto expected = GetRasterEncoding(format);
            const bool formatMismatch = layerResult.source->GetKind() == LayerSourceKind::Wms ? !GetWmsRasterFormat(format).Accepts(actual) : !format.empty() && actual != expected && !(IsPngFamily(actual) && IsPngFamily(expected));
            // ArcGIS 的 JPGPNG / MIXED 仅授权 PNG 或 JPEG；增加其他解码器不能扩张这两个操作配置。
            const bool unexpectedArcGisMixed = format.empty() && layerResult.source->GetKind() == LayerSourceKind::ArcGisRest && actual != RasterEncoding::Png && actual != RasterEncoding::Jpeg;
            if (job->scene->spec.layers[item.metadataIndex].source->GetKind() == LayerSourceKind::ArcGisRest && (contentType == "application/json" || contentType == "text/plain" || contentType == "text/json"))
            {
                servicejson::Tree body;
                const auto reason = ArcReadJson(http, body, job->ledger, context, job->limits);
                decoded = Result<std::shared_ptr<const RgbaImage>>::Failure(reason.IsSuccess() ? ArcGisError(StatusCode::UnexpectedResponse, "ArcGIS 图像操作返回了 JSON 而非图像") : reason);
            }
            else if (actual == RasterEncoding::Unknown || unexpectedArcGisMixed || formatMismatch)
            {
                decoded = Result<std::shared_ptr<const RgbaImage>>::Failure(Status::Error(contentType == "text/xml" || contentType == "application/xml" || contentType == "application/vnd.ogc.se_xml" ? StatusCode::ServiceException : StatusCode::UnexpectedResponse, OperationStage::Processing, "地图正文类型与已选择的图像配置不符"));
            }
            else
            {
                switch (actual)
                {
                case RasterEncoding::Png:
                case RasterEncoding::Apng:
                    decoded = DecodePng(http.body->GetData(), http.body->GetNumBytes(), grid.requestGrid.numColumns, grid.requestGrid.numRows, job->ledger, context, job->limits);
                    if (decoded.IsSuccess() && (actual == RasterEncoding::Apng || expected == RasterEncoding::Apng) && !(*decoded.GetValue())->isStaticPreview)
                    {
                        decoded = Result<std::shared_ptr<const RgbaImage>>::Failure(Status::Error(StatusCode::UnexpectedResponse, OperationStage::Processing, "请求或服务明确声明 APNG，但正文只是普通静态 PNG"));
                    }
                    break;
                case RasterEncoding::Jpeg:
                    decoded = DecodeJpeg(http.body->GetData(), http.body->GetNumBytes(), grid.requestGrid.numColumns, grid.requestGrid.numRows, job->ledger, context, job->limits);
                    break;
                case RasterEncoding::Webp:
                    decoded = DecodeWebp(http.body->GetData(), http.body->GetNumBytes(), grid.requestGrid.numColumns, grid.requestGrid.numRows, job->ledger, context, job->limits);
                    break;
                case RasterEncoding::Gif:
                    decoded = DecodeGif(http.body->GetData(), http.body->GetNumBytes(), grid.requestGrid.numColumns, grid.requestGrid.numRows, job->ledger, context, job->limits);
                    break;
                case RasterEncoding::Bmp:
                    decoded = DecodeBmp(http.body->GetData(), http.body->GetNumBytes(), grid.requestGrid.numColumns, grid.requestGrid.numRows, job->ledger, context, job->limits);
                    break;
                case RasterEncoding::Tiff:
                {
                    if (!job->resources)
                    {
                        const auto opened = ResourceBundle::Open(job->resourceLocations, job->ledger, &context);
                        if (!opened.IsSuccess())
                        {
                            decoded = Result<std::shared_ptr<const RgbaImage>>::Failure(opened.GetStatus());
                            break;
                        }
                        job->resources = *opened.GetValue();
                    }
                    const auto operationCrs = job->exportCrs ? job->exportCrs : layerResult.source->GetCrs();
                    decoded = DecodeTiff(http.body->GetData(), http.body->GetNumBytes(), grid.requestGrid, *operationCrs, job->resources, job->ledger, context, job->limits);
                    break;
                }
                default:
                    decoded = Result<std::shared_ptr<const RgbaImage>>::Failure(Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, "尚未接入所选响应编码"));
                    break;
                }
            }
        }
    }
    requestResult.status = decoded.GetStatus();
    if (decoded.IsSuccess())
    {
        requestResult.encodedWidth = (*decoded.GetValue())->width;
        requestResult.encodedHeight = (*decoded.GetValue())->height;
        requestResult.exifOrientation = (*decoded.GetValue())->exifOrientation;
        requestResult.isStaticPreview = (*decoded.GetValue())->isStaticPreview;
        requestResult.usedIccProfile = (*decoded.GetValue())->usedIccProfile;
        requestResult.tiff = (*decoded.GetValue())->tiff;
        const auto* selection = layerResult.source->GetWmsSelection();
        if (selection && !response.GetValue()->wmsDimensionWarnings.empty())
        {
            const auto reports = ReadWmsReportedDimensions(selection->source->GetLayers()[static_cast<std::size_t>(selection->layerId - 1)].dimensions, response.GetValue()->wmsDimensionWarnings, job->ledger);
            if (!reports.IsSuccess())
            {
                return WorkResult::Failure(TaskOutcomeKind::Frame, reports.GetStatus());
            }
            requestResult.wmsReportedDimensions = *reports.GetValue();
        }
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
            if (!HasSourcePixelPlane(*image) || (!image->validity.empty() && image->validity.size() != static_cast<std::uint64_t>(image->width) * image->height))
            {
                return WorkResult::Failure(TaskOutcomeKind::Frame, Status::Error(StatusCode::InvalidImage, OperationStage::Processing, "源片的颜色平面与声明尺寸不一致"));
            }
            if (image->linear && !job->linearMosaic)
            {
                const auto created = MakeLinearImage(job->mosaic->width, job->mosaic->height, job->ledger, job->limits);
                if (!created.IsSuccess())
                {
                    return WorkResult::Failure(TaskOutcomeKind::Frame, created.GetStatus());
                }
                job->linearMosaic = *created.GetValue();
                for (std::size_t index = 0; index < job->mosaic->validity.size(); index++)
                {
                    if ((index & 4095) == 0 && context.IsStopRequested())
                    {
                        return WorkResult::Failure(TaskOutcomeKind::Frame, context.GetStopStatus());
                    }
                    if (job->mosaic->validity[index])
                    {
                        ReadSourceLinearPixel(*job->mosaic, index * 4, job->linearMosaic->pixels.data() + index * 4);
                    }
                }
                job->mosaic->linear = job->linearMosaic;
            }
            for (std::uint32_t row = 0; row < image->height; row++)
            {
                if (context.IsStopRequested())
                {
                    return WorkResult::Failure(TaskOutcomeKind::Frame, context.GetStopStatus());
                }
                const auto destination = static_cast<std::size_t>(row + tile.rowOffset) * job->mosaic->width + tile.columnOffset;
                const auto start = static_cast<std::size_t>(row) * image->width;
                if (job->linearMosaic && image->linear)
                {
                    std::copy_n(image->linear->pixels.data() + start * 4, static_cast<std::size_t>(image->width) * 4, job->linearMosaic->pixels.data() + destination * 4);
                }
                else if (job->linearMosaic)
                {
                    for (std::size_t col = 0; col < image->width; col++)
                    {
                        ReadSourceLinearPixel(*image, (start + col) * 4, job->linearMosaic->pixels.data() + (destination + col) * 4);
                    }
                }
                else
                {
                    std::copy_n(image->pixels.data() + start * 4, static_cast<std::size_t>(image->width) * 4, job->mosaic->pixels.data() + destination * 4);
                }
                if (image->validity.empty())
                {
                    std::fill_n(job->mosaic->validity.data() + destination, image->width, static_cast<std::uint8_t>(1));
                }
                else
                {
                    std::copy_n(image->validity.data() + start, image->width, job->mosaic->validity.data() + destination);
                }
            }
            job->mosaic->assumedSrgb = job->mosaic->assumedSrgb || image->assumedSrgb;
            job->mosaic->isStaticPreview = job->mosaic->isStaticPreview || image->isStaticPreview;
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
            if (processed.IsSuccess() && !image->validity.empty())
            {
                const auto valid = std::count_if(image->validity.begin(), image->validity.end(), [](std::uint8_t value) { return value != 0; });
                job->processing->coverageKind = valid == 0 ? CoverageKind::NoCoverage : static_cast<std::size_t>(valid) == image->validity.size() ? CoverageKind::FullCoverage : CoverageKind::PartialCoverage;
            }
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
            const bool contributed = job->processing->hasCoverage && job->processing->coverageKind != CoverageKind::NoCoverage;
            layerResult.containsStaticPreview = contributed && image->isStaticPreview;
            job->metadata.numContributingLayers += contributed ? 1 : 0;
            if (!image->linear && image->validity.empty() && !item.requiresWarp && job->scene->items.size() == 1 && job->scene->spec.outputs.rgba8)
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
    job->linearMosaic.reset();
    job->warpRequest = {};
    job->exportImage = {};
    job->exportCrs.reset();
    job->explicitExportCrs = false;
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
        const auto planned = PlanRasterWarp(*layer.source->GetCrs(), job->scene->spec.view, job->resources, job->ledger, context, job->limits, job->coordinateOperationPolicy);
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
        const bool tiled = layer.source->GetKind() != LayerSourceKind::Wms;
        const auto* arcGis = layer.source->GetArcGisSelection();
        if (arcGis && arcGis->mode == ArcGisRenderMode::DynamicExport)
        {
            // 同 CRS 的常规视图按真实视口请求；跨 CRS 时保留已选操作给出的源需求。
            job->exportIntent = item.grid.requestGrid.numColumns ? item.grid : (*planned.GetValue())->request;
            const auto request = ArcGisProvider::ExportRequest(*layer.source, job->exportIntent);
            if (!request.IsSuccess())
            {
                layerResult.status = request.GetStatus();
                job->nextItem++;
                continue;
            }
            job->warpPlan = *planned.GetValue();
            return FetchThen(TaskOutcomeKind::Frame, *request.GetValue(), [job](const HttpTransferResult& response, const WorkContext& cpu) { return ReceiveExport(job, response, cpu); });
        }
        // 同 CRS 且明确最近邻时不需要插值邻域，视口恰好结束在片界就不读取下一列。
        const auto& desired = item.grid.requestGrid.numColumns && layer.samplingPolicy == SamplingPolicy::NearestNeighbor ? item.grid : (*planned.GetValue())->request;
        const auto requests = tiled ? PlanMatrixTiles(LayerSourceAccess::Read(*layer.source).levels, desired, job->ledger, context, job->limits, job->scene->spec.view.displayPixelRatio) : PlanWmsRaster(*layer.source, (*planned.GetValue())->request, job->ledger, context, job->limits);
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
        if ((*requests.GetValue())->tiles.empty())
        {
            const auto created = ProcessingFactory::Create(job->ledger, 0);
            if (!created.IsSuccess())
            {
                return WorkResult::Failure(TaskOutcomeKind::Frame, created.GetStatus());
            }
            const auto& processing = *created.GetValue();
            processing->path = LayerProcessingPath::Warp;
            processing->requestedPolicy = layer.samplingPolicy;
            processing->hasCoverage = true;
            processing->coverageKind = CoverageKind::NoCoverage;
            processing->operation.sourceCrs = layer.source->GetCrs();
            processing->operation.targetCrs = job->scene->spec.view.crs;
            processing->operation.sourceDisplayMapping = (*planned.GetValue())->sourceMapping;
            processing->operation.targetDisplayMapping = job->scene->spec.view.displayMapping;
            (*planned.GetValue())->operation->FillDescription(processing->operation);
            layerResult.processing = processing;
            job->metadata.numSucceededLayers++;
            job->nextItem++;
            continue;
        }
        if (layer.source->GetKind() == LayerSourceKind::Xyz && !job->tileTrust)
        {
            const auto trust = HttpTrustStore::Open(job->resourceLocations, job->ledger);
            if (!trust.IsSuccess())
            {
                return WorkResult::Failure(TaskOutcomeKind::Frame, trust.GetStatus());
            }
            job->tileTrust = *trust.GetValue();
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
        const auto* selection = layer.source->GetWmsSelection();
        if ((selection && selection->source->HasFeatureInfoGet() && selection->source->GetLayers()[selection->layerId - 1].queryable) || (layer.source->GetKind() == LayerSourceKind::Wmts && WmtsProvider::HasInfoBinding(*layer.source)) || (layer.source->GetArcGisSelection() && layer.source->GetArcGisSelection()->source->CanIdentify()))
        {
            const auto geometry = std::make_shared<IdentifyGeometry>();
            geometry->direct = item.grid;
            if (item.requiresWarp)
            {
                const auto& pipeline = job->warpPlan->operation->GetPipeline();
                const auto reservedGeometry = job->ledger.TryReserve(1024 + pipeline.size());
                if (!reservedGeometry.IsSuccess())
                {
                    return WorkResult::Failure(TaskOutcomeKind::Frame, reservedGeometry.GetStatus());
                }
                geometry->lease = *reservedGeometry.GetValue();
                geometry->pipeline = pipeline;
                geometry->raster = job->rasterRequests;
            }
            job->geometries[item.metadataIndex] = geometry;
        }
        auto& processing = *job->processing;
        processing.requestedPolicy = layer.samplingPolicy;
        processing.path = item.requiresWarp ? LayerProcessingPath::Warp : LayerProcessingPath::Direct;
        processing.operation.sourceCrs = job->exportCrs ? job->exportCrs : layer.source->GetCrs();
        processing.operation.targetCrs = job->scene->spec.view.crs;
        processing.operation.sourceDisplayMapping = *processing.operation.sourceCrs->GetDefaultDisplayMapping().GetValue();
        processing.operation.targetDisplayMapping = job->scene->spec.view.displayMapping;
        processing.operation.databaseHash = layer.source->GetCrs()->GetDatabaseHash();
        if (item.requiresWarp)
        {
            job->warpPlan->operation->FillDescription(processing.operation);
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
                if (layer.source->GetXyzSpec())
                {
                    requestResult.hasXyzAddress = true;
                    requestResult.xyzZoom = LayerSourceAccess::Read(*layer.source).levels[tile.matrixIndex].xyzZoom;
                    requestResult.xyzColumn = tile.column;
                    requestResult.xyzRowFromTop = tile.row;
                }
                if (job->exportCrs)
                {
                    requestResult.hasExportIntent = true;
                    requestResult.exportIntent = job->exportIntent.requestGrid;
                    requestResult.hasExplicitResponseCrs = job->explicitExportCrs;
                }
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
        const auto& item = job->scene->items[job->nextItem];
        const auto& source = *job->scene->spec.layers[item.metadataIndex].source;
        const auto built = source.GetKind() == LayerSourceKind::Xyz ? BuildXyzRequest(source, job->rasterRequests->tiles[job->nextTile], job->tileTrust, job->ledger, job->limits)
            : source.GetKind() == LayerSourceKind::Wmts ? WmtsProvider::Request(source, job->rasterRequests->tiles[job->nextTile])
            : source.GetKind() == LayerSourceKind::ArcGisRest ? (job->exportCrs ? Result<HttpRequest>::Success(job->exportImage) : ArcGisProvider::TileRequest(source, job->rasterRequests->tiles[job->nextTile]))
            : item.requiresWarp ? BuildGetMapRequest(source, job->rasterRequests->tiles[job->nextTile].grid) : Result<HttpRequest>::Success(item.request);
        if (!built.IsSuccess())
        {
            const auto code = built.GetStatus().GetCode();
            if (code != StatusCode::InvalidArgument && code != StatusCode::InvalidCapabilities && code != StatusCode::UnsupportedInput)
            {
                return WorkResult::Failure(TaskOutcomeKind::Frame, built.GetStatus());
            }
            // 生成地址时已确定的单片错误不联网，仍按真实失败片合成。逐片调度避免连续失败时递归。
            result.continueCpu = [job, failure = Result<HttpResponse>::Failure(built.GetStatus())](const WorkContext& cpu)
            {
                return ConsumeResponse(job, failure, cpu);
            };
            return result;
        }
        return FetchThen(TaskOutcomeKind::Frame, *built.GetValue(), [job](const Result<HttpResponse>& response, const WorkContext& cpu)
        {
            return ConsumeResponse(job, response, cpu);
        });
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
    result.frame = FrameFactory::Create(std::move(job->metadata), job->metadataLease, *planes.GetValue(), std::move(job->geometries));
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
    job->geometries.resize(scene.layers.size());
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
    job->coordinateOperationPolicy = options.coordinateOperationPolicy;
    job->lease = *reserved.GetValue();
    job->isRefresh = refresh;
    if (!refresh)
    {
        if (!sceneSpec.view.crs || sceneSpec.view.crs->record->ownerIdentity != ownerIdentity || !std::isfinite(sceneSpec.view.displayPixelRatio) || sceneSpec.view.displayPixelRatio <= 0 || !ValidatePixelGrid(sceneSpec.view.grid).IsSuccess() || (!sceneSpec.outputs.rgba8 && !sceneSpec.outputs.rgbaFloat32 && !sceneSpec.outputs.whiteBackground))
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
            if (!layer.source || LayerSourceAccess::Read(*layer.source).ownerIdentity != ownerIdentity || !instances.insert(layer.source->GetInstanceId()).second)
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
            const auto* arcGis = layer.source->GetArcGisSelection();
            // 动态导出这里只描述请求视口；之后总按服务实际回图网格配准，不按直通图像处理。
            const auto plan = arcGis && arcGis->mode == ArcGisRenderMode::DynamicExport ? DescribeViewRectangle(*layer.source->GetCrs(), sceneSpec.view) : PlanDirectGrid(*layer.source->GetCrs(), sceneSpec.view);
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
            if (layer.source->GetKind() != LayerSourceKind::Wms)
            {
                // 即使 CRS 相同，服务固定瓦片网格也不一定等于视图网格。
                prepared->items.push_back({index, *plan.GetValue(), {}, true});
                continue;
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
