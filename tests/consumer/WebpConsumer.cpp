#include <mapweaver/Runtime.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);

namespace
{
using namespace mapweaver;
using Source = std::shared_ptr<const LayerSource>;
using Frame = std::shared_ptr<const FrameSnapshot>;
using Color = std::array<int, 4>;
const Color clear{{0, 0, 0, 0}};
const Color ground{{33, 71, 107, 255}};
const Color marker{{198, 48, 83, 255}};
const Color translucent{{40, 188, 96, 128}};
// 在直线光 sRGB 中按 128/255 与 127/255 做 source-over，再转回 sRGB。不是字节加权平均。
const Color overGround{{37, 145, 102, 255}};

class MapCase
{
public:
    std::shared_ptr<Runtime> runtime;
    std::shared_ptr<MapSession> session;
    std::shared_ptr<const CrsSnapshot> crs;
    std::string base;

    bool Open(const std::string& directory, const std::string& origin)
    {
        RuntimeOptions options;
        options.resourceLocations.resourceDirectory = directory;
        const auto created = Runtime::Create(options);
        if (!created.IsSuccess())
        {
            return false;
        }
        runtime = *created.GetValue();
        const auto opened = runtime->CreateMapSession();
        if (!opened.IsSuccess())
        {
            return false;
        }
        session = *opened.GetValue();
        const auto projection = AwaitPublicTask(session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"})).GetCrs();
        if (!projection.IsSuccess())
        {
            return false;
        }
        crs = *projection.GetValue();
        base = origin + "/webp-fixture";
        return true;
    }
    ~MapCase()
    {
        if (runtime)
        {
            runtime->Close();
        }
    }
    Source Xyz(const std::string& name, const bool png = false, const std::uint32_t columns = 1) const
    {
        XyzSourceSpec spec;
        spec.name = name;
        spec.urlTemplate = base + "/xyz/{z}/{x}/{y}/" + name + (png ? ".png" : ".webp");
        spec.format = png ? "image/png" : "image/webp";
        spec.crs = crs;
        spec.grid.kind = XyzGridKind::Regional;
        spec.grid.origin = {{0, 24}};
        spec.grid.tileWidth = 32;
        spec.grid.tileHeight = 24;
        spec.grid.levels = {{0, 1, columns, 1}};
        spec.grid.hasDisplayBounds = true;
        spec.grid.displayBounds = {{0, 0, 32.0 * columns, 24}};
        const auto created = runtime->CreateLayerSource(spec);
        return created.IsSuccess() ? *created.GetValue() : Source{};
    }
    Frame Draw(const std::vector<Source>& sources, const bool refresh = false, const std::uint32_t width = 32) const
    {
        SceneSpec scene;
        scene.view.crs = crs;
        scene.view.displayMapping = *crs->GetDefaultDisplayMapping().GetValue();
        scene.view.grid = {width, 24, {{0, 1, 0, 24, 0, -1}}};
        for (const auto& source : sources)
        {
            if (!source)
            {
                return {};
            }
            scene.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
        }
        const auto result = AwaitPublicTask(refresh ? session->Refresh() : session->ApplyScene(scene)).GetFrame();
        return result.IsSuccess() ? *result.GetValue() : Frame{};
    }
};

bool Sample(const PixelBufferView& plane, const int x, const int y, const Color& reference, const int tolerance = 1, const std::uint32_t width = 32)
{
    if (plane.width != width || plane.height != 24 || plane.rowStride < width * 4 || plane.numBytes < plane.rowStride * 23 + width * 4)
    {
        return false;
    }
    const auto pixel = static_cast<const std::uint8_t*>(plane.data) + y * plane.rowStride + x * 4;
    for (std::size_t channel = 0; channel < reference.size(); channel++)
    {
        if (std::abs(static_cast<int>(pixel[channel]) - reference[channel]) > (channel == 3 ? 0 : tolerance))
        {
            return false;
        }
    }
    return true;
}

const FrameLayerResult* FindResult(const Frame& frame, const Source& source)
{
    if (!frame)
    {
        return nullptr;
    }
    const auto& layers = frame->GetMetadata().layers;
    const auto found = std::find_if(layers.begin(), layers.end(), [&](const FrameLayerResult& layer) { return layer.source == source; });
    return found == layers.end() ? nullptr : &*found;
}
bool Observed(const Frame& frame, const Source& source, const bool preview)
{
    const auto layer = FindResult(frame, source);
    if (!layer || !layer->acquired || layer->containsStaticPreview != preview || !layer->status.IsSuccess() || !layer->processing || layer->processing->requests.size() != 1)
    {
        return false;
    }
    const auto& request = layer->processing->requests.front();
    return request.status.IsSuccess() && request.encodedWidth == 32 && request.encodedHeight == 24 && request.isStaticPreview == preview;
}
bool StaticPixels(const Frame& frame, const Source& source, const std::string& kind)
{
    if (!Observed(frame, source, false) || frame->GetMetadata().completeness != FrameCompleteness::Complete)
    {
        return false;
    }
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!pixels.IsSuccess())
    {
        return false;
    }
    const auto& plane = *pixels.GetValue();
    if (kind == "lossy" || kind == "lossy-alpha")
    {
        return Sample(plane, 4, 10, {{56, 132, 179, 255}}, 5) && Sample(plane, 21, 10, {{172, 74, 35, kind == "lossy" ? 255 : 128}}, 5);
    }
    const Color left = kind == "lossless" ? Color{{27, 97, 193, 255}} : Color{{102, 177, 42, 255}};
    const Color right{{158, 80, 38, 128}};
    for (int y = 0; y < 24; y++)
    {
        for (int x = 0; x < 32; x++)
        {
            if (!Sample(plane, x, y, x < 16 ? left : x < 28 ? right : clear))
            {
                return false;
            }
        }
    }
    return true;
}
bool HasExifHint(const Frame& frame, const Source& source, const int orientation, const bool preview, const bool usedIcc)
{
    if (!Observed(frame, source, preview))
    {
        return false;
    }
    const auto& request = FindResult(frame, source)->processing->requests.front();
    return request.exifOrientation == orientation && request.usedIccProfile == usedIcc && request.grid.numColumns == 32 && request.grid.numRows == 24;
}
bool AnimationPixels(const Frame& frame, const Source& source, const bool underlay)
{
    if (!Observed(frame, source, true) || frame->GetMetadata().completeness != FrameCompleteness::Complete)
    {
        return false;
    }
    const auto result = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!result.IsSuccess())
    {
        return false;
    }
    const auto& plane = *result.GetValue();
    for (int y = 0; y < 24; y++)
    {
        for (int x = 0; x < 32; x++)
        {
            const bool covered = x >= 8 && x < 24 && y >= 6 && y < 18;
            const auto& expected = covered ? (x < 16 ? marker : underlay ? overGround : translucent) : (underlay ? ground : clear);
            if (!Sample(plane, x, y, expected))
            {
                return false;
            }
        }
    }
    return true;
}
bool RejectedOverGround(const MapCase& test, const Source& base, const Source& top, const StatusCode expected)
{
    const auto frame = test.Draw({base, top});
    const auto failed = FindResult(frame, top);
    if (!Observed(frame, base, false) || !failed || frame->GetMetadata().completeness != FrameCompleteness::Partial ||
        failed->acquired || failed->containsStaticPreview || !failed->processing || failed->processing->requests.size() != 1)
    {
        return false;
    }
    const auto& request = failed->processing->requests.front();
    if (request.status.GetCode() != expected || request.isStaticPreview || request.exifOrientation || request.usedIccProfile)
    {
        std::cerr << "Unexpected failed-image status " << static_cast<int>(request.status.GetCode()) << ", expected " << static_cast<int>(expected) << std::endl;
        return false;
    }
    const auto output = frame->GetPixels(PixelFormat::Rgba8Srgb);
    return output.IsSuccess() && Sample(*output.GetValue(), 12, 12, ground);
}

bool PartialMosaic(const Frame& frame, const Source& top, const Source& base, const bool previewVisible)
{
    const auto mixed = FindResult(frame, top);
    const auto backdrop = FindResult(frame, base);
    if (!mixed || !backdrop || frame->GetMetadata().completeness != FrameCompleteness::Partial || !backdrop->acquired ||
        backdrop->containsStaticPreview || mixed->acquired || mixed->containsStaticPreview != previewVisible ||
        !mixed->processing || mixed->processing->requests.size() != 2)
    {
        return false;
    }
    std::array<bool, 2> visited{{false, false}};
    for (const auto& request : mixed->processing->requests)
    {
        if (!request.hasXyzAddress || request.xyzZoom != 0 || request.xyzRowFromTop != 0 || request.xyzColumn > 1 || visited[request.xyzColumn])
        {
            return false;
        }
        visited[request.xyzColumn] = true;
        const bool successful = previewVisible && request.xyzColumn == 0;
        if (request.isStaticPreview != successful || request.status.GetCode() != (successful ? StatusCode::Ok : StatusCode::InvalidImage))
        {
            return false;
        }
    }
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!pixels.IsSuccess())
    {
        return false;
    }
    for (int y = 0; y < 24; y++)
    {
        for (int x = 0; x < 64; x++)
        {
            const bool painted = previewVisible && x >= 8 && x < 24 && y >= 6 && y < 18;
            if (!Sample(*pixels.GetValue(), x, y, painted ? (x < 16 ? marker : overGround) : ground, 1, 64))
            {
                return false;
            }
        }
    }
    return true;
}
}

int RunWebpConsumer(const std::string& directory, const std::string& origin)
{
    using namespace mapweaver;
    MapCase test;
    if (!test.Open(directory, origin))
    {
        return 198;
    }
    const auto wms = AwaitPublicTask(test.session->DiscoverWms({test.base + "/wms"})).GetWmsSource();
    if (!wms.IsSuccess())
    {
        return 199;
    }
    for (const std::string name : {"lossless", "lossy", "lossy-alpha"})
    {
        const auto& layers = (*wms.GetValue())->GetLayers();
        const auto found = std::find_if(layers.begin(), layers.end(), [&](const auto& layer) { return layer.name == name; });
        if (found == layers.end())
        {
            return 200;
        }
        WmsLayerSelection selection;
        selection.source = *wms.GetValue();
        selection.layerId = found->layerId;
        selection.format = "image/webp";
        selection.crsIdentifier = "EPSG:3857";
        const auto created = test.runtime->CreateLayerSource(selection);
        if (!created.IsSuccess())
        {
            return 201;
        }
        const auto source = *created.GetValue();
        const auto original = test.Draw({source});
        if (!StaticPixels(original, source, name))
        {
            return 202;
        }
        if (name == "lossless" && (!StaticPixels(test.Draw({source}, true), source, "lossless-next") || !StaticPixels(original, source, name)))
        {
            return 203;
        }
    }
    const auto wmts = AwaitPublicTask(test.session->DiscoverWmts({test.base + "/wmts.xml", WmtsCapabilitiesBinding::Document, false})).GetWmtsSource();
    if (!wmts.IsSuccess())
    {
        return 204;
    }
    for (const auto binding : {WmtsTileBinding::Kvp, WmtsTileBinding::Rest})
    {
        WmtsLayerSelection selection;
        selection.source = *wmts.GetValue();
        selection.layer = "color";
        selection.style = "base";
        selection.format = "image/webp";
        selection.matrixSet = "metres";
        selection.binding = binding;
        const auto created = test.runtime->CreateLayerSource(selection);
        if (!created.IsSuccess() || !StaticPixels(test.Draw({*created.GetValue()}), *created.GetValue(), binding == WmtsTileBinding::Kvp ? "lossless" : "lossy-alpha"))
        {
            return 205;
        }
    }
    const auto base = test.Xyz("base", true);
    const auto animation = test.Xyz("animation");
    const auto first = test.Draw({animation});
    const auto composite = test.Draw({base, animation});
    if (!AnimationPixels(first, animation, false) || !AnimationPixels(composite, animation, true) || !Observed(composite, base, false) || !AnimationPixels(test.Draw({base, animation}, true), animation, true))
    {
        return 206;
    }
    const std::pair<std::string, int> staticExif[] = {{"oriented", 6}, {"exif-no-tag", 0}, {"exif-icc", 3}};
    for (const auto& item : staticExif)
    {
        const auto source = test.Xyz(item.first);
        const auto frame = test.Draw({source});
        if (!StaticPixels(frame, source, "lossless") || !HasExifHint(frame, source, item.second, false, item.first == "exif-icc"))
        {
            return 212;
        }
    }
    const auto previewSource = test.Xyz("exif-animation");
    const auto previewFrame = test.Draw({previewSource});
    if (!AnimationPixels(previewFrame, previewSource, false) || !HasExifHint(previewFrame, previewSource, 5, true, false))
    {
        return 213;
    }
    const std::vector<std::pair<std::string, StatusCode>> rejected{
        {"small", StatusCode::InvalidImage}, {"truncated", StatusCode::InvalidImage}, {"not-webp", StatusCode::InvalidImage},
        {"wrong-mime", StatusCode::UnexpectedResponse}, {"damaged-icc", StatusCode::InvalidImage}, {"exif-broken", StatusCode::InvalidImage},
        {"exif-conflict", StatusCode::InvalidImage}, {"exif-uncalibrated", StatusCode::UnsupportedInput}};
    for (const auto& entry : rejected)
    {
        if (!RejectedOverGround(test, base, test.Xyz(entry.first), entry.second))
        {
            std::cerr << "Unverified WebP case: " << entry.first << std::endl;
            return 207;
        }
    }
    const auto catalog = AwaitPublicTask(test.session->DiscoverArcGis({test.base + "/arcgis/rest/services/StrictMixed/MapServer"})).GetArcGisSource();
    if (!catalog.IsSuccess() || (*catalog.GetValue())->GetTileInfo().format != "MIXED")
    {
        return 208;
    }
    ArcGisLayerSelection cached;
    cached.source = *catalog.GetValue();
    cached.mode = ArcGisRenderMode::CachedTiles;
    const auto arc = test.runtime->CreateLayerSource(cached);
    if (!arc.IsSuccess() || !RejectedOverGround(test, base, *arc.GetValue(), StatusCode::UnexpectedResponse))
    {
        return 209;
    }
    const auto backdrop = test.Xyz("partial-ground", true, 2);
    const auto mixed = test.Xyz("partial", false, 2);
    const auto partial = test.Draw({backdrop, mixed}, false, 64);
    if (!PartialMosaic(partial, mixed, backdrop, true))
    {
        return 210;
    }
    const auto allTilesFailed = test.Draw({backdrop, mixed}, true, 64);
    if (!PartialMosaic(allTilesFailed, mixed, backdrop, false) || !PartialMosaic(partial, mixed, backdrop, true))
    {
        return 211;
    }
    return 0;
}
