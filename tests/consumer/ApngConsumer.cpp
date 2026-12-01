#include <mapweaver/Runtime.h>
#include <algorithm>
#include <array>
#include <cstdlib>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);

namespace
{
using namespace mapweaver;
using Source = std::shared_ptr<const LayerSource>;
using Frame = std::shared_ptr<const FrameSnapshot>;
using Color = std::array<int, 4>;
const Color included{{203, 39, 62, 255}};
const Color poster{{22, 88, 194, 255}};
const Color regular{{49, 170, 51, 255}};
const Color ground{{33, 71, 107, 255}};

class ApngMaps
{
  public:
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
        const auto resolved = AwaitPublicTask(session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"})).GetCrs();
        if (!resolved.IsSuccess())
        {
            return false;
        }
        crs = *resolved.GetValue();
        base = origin + "/apng-fixture";
        return true;
    }
    ~ApngMaps()
    {
        if (runtime)
        {
            runtime->Close();
        }
    }
    Source Tile(const std::string& path, const std::string& format) const
    {
        XyzSourceSpec tile;
        tile.name = path;
        tile.urlTemplate = base + "/xyz/{z}/{x}/{y}/" + path;
        tile.format = format;
        tile.crs = crs;
        tile.grid.kind = XyzGridKind::Regional;
        tile.grid.origin = {{0, 24}};
        tile.grid.tileWidth = 32;
        tile.grid.tileHeight = 24;
        tile.grid.levels = {{0, 1, 1, 1}};
        tile.grid.hasDisplayBounds = true;
        tile.grid.displayBounds = {{0, 0, 32, 24}};
        const auto source = runtime->CreateLayerSource(tile);
        return source.IsSuccess() ? *source.GetValue() : Source{};
    }
    Frame Draw(const std::vector<Source>& layers) const
    {
        SceneSpec scene;
        scene.view.crs = crs;
        scene.view.displayMapping = *crs->GetDefaultDisplayMapping().GetValue();
        scene.view.grid = {32, 24, {{0, 1, 0, 24, 0, -1}}};
        for (const auto& source : layers)
        {
            if (!source)
            {
                return {};
            }
            scene.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
        }
        const auto result = AwaitPublicTask(session->ApplyScene(scene)).GetFrame();
        return result.IsSuccess() ? *result.GetValue() : Frame{};
    }
    Frame Refresh() const
    {
        const auto result = AwaitPublicTask(session->Refresh()).GetFrame();
        return result.IsSuccess() ? *result.GetValue() : Frame{};
    }
    std::shared_ptr<Runtime> runtime;
    std::shared_ptr<MapSession> session;
    std::shared_ptr<const CrsSnapshot> crs;
    std::string base;
};
bool WholeCanvas(const Frame& frame, const Color& expected)
{
    if (!frame)
    {
        return false;
    }
    const auto output = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!output.IsSuccess())
    {
        return false;
    }
    const auto& plane = *output.GetValue();
    if (plane.width != 32 || plane.height != 24 || plane.rowStride < 128 || plane.numBytes < plane.rowStride * 23 + 128)
    {
        return false;
    }
    for (std::size_t row = 0; row < plane.height; row++)
    {
        const auto pixels = static_cast<const std::uint8_t*>(plane.data) + plane.rowStride * row;
        for (std::size_t column = 0; column < plane.width; column++)
        {
            for (std::size_t channel = 0; channel < expected.size(); channel++)
            {
                if (std::abs(static_cast<int>(pixels[column * 4 + channel]) - expected[channel]) > (channel == 3 ? 0 : 1))
                {
                    return false;
                }
            }
        }
    }
    return true;
}
bool LayerState(const Frame& frame, const Source& source, const bool acquired, const bool preview, const StatusCode code)
{
    if (!frame || !source)
    {
        return false;
    }
    const auto& layers = frame->GetMetadata().layers;
    const auto found = std::find_if(layers.begin(), layers.end(), [&](const FrameLayerResult& layer)
                                    {
                                        return layer.source == source;
                                    });
    if (found == layers.end() || found->acquired != acquired || found->containsStaticPreview != preview || !found->processing || found->processing->requests.size() != 1)
    {
        return false;
    }
    const auto& request = found->processing->requests.front();
    return request.status.GetCode() == code && request.isStaticPreview == preview && (!acquired || (request.encodedWidth == 32 && request.encodedHeight == 24));
}
bool Complete(const Frame& frame, const Source& source, const Color& expected, const bool preview)
{
    return frame && frame->GetMetadata().completeness == FrameCompleteness::Complete && LayerState(frame, source, true, preview, StatusCode::Ok) && WholeCanvas(frame, expected);
}
bool Rejected(const ApngMaps& test, const Source& underlay, const Source& rejected, const StatusCode code)
{
    const auto frame = test.Draw({underlay, rejected});
    return frame && frame->GetMetadata().completeness == FrameCompleteness::Partial && LayerState(frame, underlay, true, false, StatusCode::Ok) &&
           LayerState(frame, rejected, false, false, code) && WholeCanvas(frame, ground);
}
} // namespace

int RunApngConsumer(const std::string& directory, const std::string& origin)
{
    using namespace mapweaver;
    ApngMaps test;
    if (!test.Open(directory, origin))
    {
        return 212;
    }
    const auto tiled = test.Tile("default.png", "image/png");
    const auto first = test.Draw({tiled});
    const auto second = test.Refresh();
    const auto third = test.Refresh();
    if (!Complete(first, tiled, included, true) || !Complete(second, tiled, poster, true) || !Complete(third, tiled, regular, false))
    {
        return 213;
    }

    const auto explicitApng = test.Tile("explicit.apng", "image/apng");
    const auto wrapped = test.Tile("wrapped.png", "image/apng");
    const auto ordinarySelection = test.Tile("png-accepts-apng.apng", "image/png");
    if (!Complete(test.Draw({explicitApng}), explicitApng, included, true) || !Complete(test.Draw({wrapped}), wrapped, poster, true) || !Complete(test.Draw({ordinarySelection}), ordinarySelection, poster, true))
    {
        return 214;
    }
    const auto underlay = test.Tile("ground.png", "image/png");
    if (!Rejected(test, underlay, test.Tile("claimed.apng", "image/png"), StatusCode::UnexpectedResponse) ||
        !Rejected(test, underlay, test.Tile("plain.png", "image/apng"), StatusCode::UnexpectedResponse) ||
        !Rejected(test, underlay, test.Tile("bad.apng", "image/apng"), StatusCode::InvalidImage))
    {
        return 215;
    }

    const auto read = AwaitPublicTask(test.session->DiscoverWms({test.base + "/wms"})).GetWmsSource();
    if (!read.IsSuccess())
    {
        return 216;
    }
    const auto catalog = *read.GetValue();
    const auto& layers = catalog->GetLayers();
    const auto named = std::find_if(layers.begin(), layers.end(), [](const auto& layer)
                                    {
                                        return layer.name == "dated";
                                    });
    if (named == layers.end())
    {
        return 217;
    }
    WmsLayerSelection selection;
    selection.source = catalog;
    selection.layerId = named->layerId;
    selection.crsIdentifier = "EPSG:3857";
    selection.format = "image/apng";
    selection.dimensions.emplace_back("time", "2025-01-02");
    const auto bound = test.runtime->CreateLayerSource(selection);
    if (!bound.IsSuccess())
    {
        return 218;
    }
    const auto source = *bound.GetValue();
    const auto map = test.Draw({source});
    const auto refreshed = test.Refresh();
    if (!Complete(map, source, poster, true) || !Complete(refreshed, source, poster, true))
    {
        return 219;
    }
    IdentifySpec click;
    click.frame = refreshed;
    click.instanceId = source->GetInstanceId();
    click.column = 17;
    click.row = 8;
    const auto identified = AwaitPublicTask(test.session->Identify(click)).GetIdentify();
    if (!identified.IsSuccess() || (*identified.GetValue())->layers.size() != 1 || (*identified.GetValue())->layers[0].records.size() != 1 || (*identified.GetValue())->layers[0].records[0].id != "poster-2025-01-02")
    {
        return 220;
    }
    const auto arc = AwaitPublicTask(test.session->DiscoverArcGis({test.base + "/arcgis/rest/services/StrictMixed/MapServer"})).GetArcGisSource();
    if (!arc.IsSuccess())
    {
        return 221;
    }
    ArcGisLayerSelection mixed;
    mixed.source = *arc.GetValue();
    mixed.mode = ArcGisRenderMode::CachedTiles;
    const auto cached = test.runtime->CreateLayerSource(mixed);
    return cached.IsSuccess() && Rejected(test, underlay, *cached.GetValue(), StatusCode::UnexpectedResponse) ? 0 : 222;
}
