#include <mapweaver/Runtime.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <set>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& task);

namespace
{
using namespace mapweaver;
using Source = std::shared_ptr<const LayerSource>;
using Frame = std::shared_ptr<const FrameSnapshot>;
using Grid = std::array<double, 6>;
using Color = std::array<unsigned char, 4>;
const Color blue{{32, 72, 108, 255}}, yellow{{240, 192, 63, 255}}, green{{67, 166, 97, 255}}, red{{197, 52, 92, 255}}, orange{{226, 103, 54, 255}};
constexpr double radians = 0.01745329251994329577;
constexpr double radius = 6378137.0;

double Latitude(const double y)
{
    return std::atan(std::sinh(y / radius)) / radians;
}
bool Near(const double first, const double second)
{
    return std::abs(first - second) <= 1e-10 * std::max(1.0, std::max(std::abs(first), std::abs(second)));
}
bool CheckPixels(const Frame& frame, const bool geographic, const bool updated)
{
    if (!frame)
    {
        return false;
    }
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!pixels.IsSuccess() || pixels.GetValue()->width != 32 || pixels.GetValue()->height != 24)
    {
        return false;
    }
    const auto& output = *pixels.GetValue();
    const auto& transform = frame->GetMetadata().view.grid.transform;
    unsigned tested[4]{};
    for (unsigned row = 0; row < output.height; row++)
    {
        for (unsigned column = 0; column < output.width; column++)
        {
            const double centerX = transform[0] + (column + 0.5) * transform[1];
            const double centerY = transform[3] + (row + 0.5) * transform[5];
            const double x = geographic ? centerX * radians * radius : centerX;
            const double y = geographic ? radius * std::asinh(std::tan(centerY * radians)) : centerY;
            // 只比较独立几何图案内部；重投影的服务采样格点可能跨在边线上。
            if (x < 1 || x > 31 || y < 1 || y > 23 || std::abs(x - 6) < 1 || std::abs(x - 15) < 1 || std::abs(x - 19) < 1 || std::abs(x - 26) < 1 ||
                std::abs(y - 9) < 1 || std::abs(y - 10) < 1 || std::abs(y - 12) < 1 || std::abs(y - 15) < 1)
            {
                continue;
            }
            const int source = x >= 6 && x < 26 && y >= 10 && y < 15 ? 3 : x >= 15 && y >= 9 ? 2 : x < 19 && y >= 12 ? 1 : 0;
            const auto& expected = source == 3 ? (updated ? orange : red) : source == 2 ? green : source == 1 ? yellow : blue;
            const auto* actual = static_cast<const unsigned char*>(output.data) + row * output.rowStride + column * 4;
            if (!std::equal(expected.begin(), expected.end(), actual))
            {
                std::cerr << "mixed map pixel differed at (" << column << "," << row << "), source zone " << source << std::endl;
                return false;
            }
            tested[source]++;
        }
    }
    return std::all_of(tested, tested + 4, [](unsigned count) { return count >= 8; });
}
bool CheckLayers(const Frame& frame, const SceneSpec& scene, bool geographic)
{
    if (!frame)
    {
        return false;
    }
    const auto& info = frame->GetMetadata();
    if (info.completeness != FrameCompleteness::Complete || info.numVisibleLayers != 4 || info.numSucceededLayers != 4 || info.numContributingLayers != 4 || info.layers.size() != 4 || info.view.crs != scene.view.crs || info.view.grid.transform != scene.view.grid.transform)
    {
        return false;
    }
    std::set<std::uint64_t> identities;
    for (std::size_t index = 0; index < scene.layers.size(); index++)
    {
        const auto& layer = info.layers[index];
        if (layer.source != scene.layers[index].source || !layer.acquired || !layer.status.IsSuccess() || !identities.insert(layer.source->GetInstanceId()).second || !layer.processing || layer.processing->requests.size() != 1)
        {
            return false;
        }
        const auto& processing = *layer.processing;
        if (geographic && (processing.path != LayerProcessingPath::Warp || processing.operation.identity.empty() || !processing.operation.sourceCrs || processing.operation.sourceCrs->GetCanonicalWkt() != layer.source->GetCrs()->GetCanonicalWkt() || !processing.operation.targetCrs || processing.operation.targetCrs->GetCanonicalWkt() != scene.view.crs->GetCanonicalWkt()))
        {
            std::cerr << "mixed source operation differed at layer " << index << std::endl;
            return false;
        }
        const auto& request = processing.requests.front();
        if (!request.status.IsSuccess() || !request.grid.numColumns || !request.grid.numRows || request.grid.numColumns != request.encodedWidth || request.grid.numRows != request.encodedHeight)
        {
            return false;
        }
        if (index < 2 && (request.grid.numColumns != 32 || request.grid.numRows != 24 || !Near(request.grid.transform[0], 0) || !Near(request.grid.transform[1], 1) || !Near(request.grid.transform[3], 24) || !Near(request.grid.transform[5], -1)))
        {
            return false;
        }
        if ((index == 0 && (!request.hasXyzAddress || request.xyzZoom || request.xyzColumn || request.xyzRowFromTop)) || (index == 2 && (!request.hasExportIntent || !request.hasExplicitResponseCrs)))
        {
            return false;
        }
        if (index >= 2)
        {
            const auto& transform = request.grid.transform;
            const double right = transform[0] + request.grid.numColumns * transform[1];
            const double bottom = transform[3] + request.grid.numRows * transform[5];
            if (transform[1] <= 0 || transform[5] >= 0 || transform[2] || transform[4] || transform[0] > 0.01 || transform[3] < 23.99 || right < 31.99 || bottom > 0.01)
            {
                return false; // 请求记录是覆盖实际地图的米制源格网，不是 4326 画布的度数。
            }
        }
    }
    return true;
}
Frame ReadFrame(const Result<std::shared_ptr<TaskHandle>>& read)
{
    const auto outcome = AwaitPublicTask(read);
    const auto frame = outcome.GetFrame();
    if (!frame.IsSuccess())
    {
        std::cerr << "mixed map did not publish: " << outcome.GetCompletionStatus().GetDiagnostic() << std::endl;
        return {};
    }
    return *frame.GetValue();
}
}
int RunMixedServicesConsumer(const std::string& directory, const std::string& origin)
{
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = directory;
    const auto created = Runtime::Create(options);
    if (!created.IsSuccess())
    {
        return 1;
    }
    const auto runtime = *created.GetValue();
    const auto opened = runtime->CreateMapSession();
    if (!opened.IsSuccess())
    {
        return 2;
    }
    const auto session = *opened.GetValue();
    const auto root = origin + "/mixed-crs-fixture";
    const auto metric = AwaitPublicTask(session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"})).GetCrs();
    const auto geographic = AwaitPublicTask(session->ResolveCrs({CrsDialect::Authority, "EPSG:4326"})).GetCrs();
    if (!metric.IsSuccess() || !geographic.IsSuccess())
    {
        return 3;
    }
    XyzSourceSpec tile;
    tile.name = "ground";
    tile.urlTemplate = root + "/xyz/{z}/{x}/{y}.png";
    tile.crs = *metric.GetValue();
    tile.grid.kind = XyzGridKind::Regional;
    tile.grid.origin = {{0, 24}};
    tile.grid.tileWidth = 32;
    tile.grid.tileHeight = 24;
    tile.grid.levels = {{0, 1.0, 1, 1}};
    tile.grid.hasDisplayBounds = true;
    tile.grid.displayBounds = {{0, 0, 32, 24}};
    const auto base = runtime->CreateLayerSource(tile);
    const auto wmtsCatalog = AwaitPublicTask(session->DiscoverWmts({root + "/wmts.xml", WmtsCapabilitiesBinding::Document, false})).GetWmtsSource();
    const auto arcCatalog = AwaitPublicTask(session->DiscoverArcGis({root + "/arc/rest/services/Mixed/MapServer"})).GetArcGisSource();
    WmsConnectionSpec connection;
    connection.url = root + "/wms?SERVICE=WMS";
    const auto wmsCatalog = AwaitPublicTask(session->DiscoverWms(connection)).GetWmsSource();
    if (!base.IsSuccess() || !wmtsCatalog.IsSuccess() || !arcCatalog.IsSuccess() || !wmsCatalog.IsSuccess())
    {
        return 4;
    }
    WmtsLayerSelection mask;
    mask.source = *wmtsCatalog.GetValue();
    mask.layer = "mask";
    mask.style = "base";
    mask.format = "image/png";
    mask.matrixSet = "local";
    mask.binding = WmtsTileBinding::Kvp;
    ArcGisLayerSelection arc;
    arc.source = *arcCatalog.GetValue();
    arc.mode = ArcGisRenderMode::DynamicExport;
    arc.format = "png32";
    WmsLayerSelection overlay;
    overlay.source = *wmsCatalog.GetValue();
    const auto& layers = overlay.source->GetLayers();
    const auto named = std::find_if(layers.begin(), layers.end(), [](const WmsLayerInfo& layer) { return layer.name == "overlay"; });
    if (named == layers.end())
    {
        return 5;
    }
    overlay.layerId = named->layerId;
    overlay.crsIdentifier = "EPSG:3857";
    overlay.format = "image/png";
    const auto wmts = runtime->CreateLayerSource(mask), rendered = runtime->CreateLayerSource(arc), wms = runtime->CreateLayerSource(overlay);
    if (!wmts.IsSuccess() || !rendered.IsSuccess() || !wms.IsSuccess())
    {
        return 6;
    }
    SceneSpec scene;
    scene.view.crs = *metric.GetValue();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid = {32, 24, {{0, 1, 0, 24, 0, -1}}};
    scene.layers = {{*base.GetValue(), true, SamplingPolicy::NearestNeighbor}, {*wmts.GetValue(), true, SamplingPolicy::NearestNeighbor}, {*rendered.GetValue(), true, SamplingPolicy::NearestNeighbor}, {*wms.GetValue(), true, SamplingPolicy::NearestNeighbor}};
    const SceneSpec originalScene = scene;
    const auto first = ReadFrame(session->ApplyScene(scene));
    if (!CheckLayers(first, scene, false) || !CheckPixels(first, false, false))
    {
        return 7;
    }
    scene.view.crs = *geographic.GetValue();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    const double right = 32.0 / (radius * radians), top = Latitude(24);
    scene.view.grid = {32, 24, {{0, right / 32, 0, top, 0, -top / 24}}};
    const auto switched = ReadFrame(session->ApplyScene(scene));
    if (!CheckLayers(switched, scene, true) || !CheckPixels(switched, true, false) || switched->GetMetadata().generation <= first->GetMetadata().generation)
    {
        return 8;
    }
    const auto refreshed = ReadFrame(session->Refresh());
    if (!CheckLayers(refreshed, scene, true) || !CheckPixels(refreshed, true, true) || refreshed->GetMetadata().generation <= switched->GetMetadata().generation)
    {
        return 9;
    }
    runtime->Close();
    if (!CheckLayers(first, originalScene, false) || !CheckPixels(first, false, false) || !CheckLayers(switched, scene, true) || !CheckPixels(switched, true, false) || !CheckPixels(refreshed, true, true))
    {
        return 10;
    }
    std::cout << "Four original source instances contributed in EPSG:3857, EPSG:4326 and refresh; native source grids and old immutable pixels retained." << std::endl;
    return 0;
}
