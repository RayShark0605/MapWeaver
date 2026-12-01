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
constexpr std::uint32_t width = 17;
constexpr std::uint32_t height = 9;
const Color ground{{33, 71, 107, 255}};
const Color clear{{0, 0, 0, 0}};
const Color redMarker{{198, 48, 83, 255}};
const Color greenCorner{{61, 177, 109, 255}};
const Color gifBackground{{230, 181, 65, 255}};
const Color palette[] = {{{30, 75, 142, 255}}, {{183, 108, 50, 255}}, {{71, 157, 88, 255}}, {{156, 61, 135, 255}}};
const Color rgb565[] = {{{255, 0, 8, 255}}, {{49, 182, 197, 255}}, {{107, 32, 206, 255}}, {{156, 130, 0, 255}}};
const Color rgb555[] = {{{255, 0, 8, 255}}, {{49, 189, 197, 255}}, {{107, 66, 206, 255}}, {{156, 132, 0, 255}}};
// 直线光 sRGB 叠加 alpha 127/255 至 (33,71,107)，独立计算后再舍入到字节。
const Color blended127[] = {{{32, 73, 126, 255}}, {{135, 92, 84, 255}}, {{56, 123, 98, 255}}, {{116, 66, 122, 255}}};

int PaletteIndex(const int x, const int y)
{
    const int left = y < 4 ? 0 : 2;
    if (x < 5)
    {
        return left;
    }
    if (x < 11)
    {
        return ((x - 5) % 2) ? left : 3 - left;
    }
    return x == 13 ? left : left + 1;
}
Color Expected(const std::string& name, const int x, const int y, const bool overGround)
{
    const auto& transparent = overGround ? ground : clear;
    if (name == "ground.png")
    {
        return ground;
    }
    if (name == "animated.gif" || name == "single-loop.gif" || name == "local-only.gif")
    {
        if (x < 4 || x >= 13 || y < 2 || y >= 7)
        {
            return name == "local-only.gif" ? transparent : gifBackground;
        }
        if (x >= 9)
        {
            return transparent;
        }
        return x < 6 && y == 6 ? greenCorner : redMarker;
    }
    if (name == "holes4.bmp" || name == "holes8.bmp")
    {
        if ((y == 8 && x < 2) || (y == 6 && x < 3))
        {
            return palette[0];
        }
        if (y == 7 && x >= 5 && x < 9)
        {
            return palette[(x % 2) ? 2 : 3];
        }
        return transparent;
    }
    const auto index = PaletteIndex(x, y);
    if (name == "masks16.bmp")
    {
        return rgb565[index];
    }
    if (name == "rgb16.bmp")
    {
        return rgb555[index];
    }
    if (name == "index1.bmp")
    {
        return palette[index % 2];
    }
    if (name == "alpha32.bmp")
    {
        if (x >= 11)
        {
            return transparent;
        }
        if (x >= 5)
        {
            if (overGround)
            {
                return blended127[index];
            }
            auto color = palette[index];
            color[3] = 127;
            return color;
        }
    }
    return palette[index];
}
bool Pixels(const Frame& frame, const std::string& name, const bool overGround)
{
    if (!frame)
    {
        return false;
    }
    const auto answer = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!answer.IsSuccess())
    {
        return false;
    }
    const auto& plane = *answer.GetValue();
    if (plane.width != width || plane.height != height || plane.rowStride < 4 * width || plane.numBytes < plane.rowStride * (height - 1) + 4 * width)
    {
        return false;
    }
    for (std::uint32_t y = 0; y < height; y++)
    {
        const auto row = static_cast<const std::uint8_t*>(plane.data) + y * plane.rowStride;
        for (std::uint32_t x = 0; x < width; x++)
        {
            const auto color = Expected(name, static_cast<int>(x), static_cast<int>(y), overGround);
            const auto pixel = row + x * 4;
            for (std::size_t channel = 0; channel < color.size(); channel++)
            {
                // 完全透明时不对宿主的最终输出强加隐藏颜色；有底图时四通道均检查。
                if ((channel == 3 || color[3]) && std::abs(static_cast<int>(pixel[channel]) - color[channel]) > (channel == 3 ? 0 : 1))
                {
                    std::cerr << "Wrong fixture pixel " << name << ' ' << x << ',' << y << " channel=" << channel << " wanted=" << color[channel] << " actual=" << int(pixel[channel]) << std::endl;
                    return false;
                }
            }
        }
    }
    return true;
}

class Maps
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
        base = origin + "/gif-bmp-fixture";
        return true;
    }
    ~Maps()
    {
        if (runtime)
        {
            runtime->Close();
        }
    }
    Source Xyz(const std::string& name) const
    {
        XyzSourceSpec grid;
        grid.urlTemplate = base + "/xyz/{z}/{x}/{y}/" + name;
        grid.name = name;
        grid.format = name == "ground.png" ? "image/png" : name.substr(name.size() - 3) == "gif" ? "image/gif"
                                                                                                 : "image/bmp";
        grid.crs = crs;
        grid.grid.kind = XyzGridKind::Regional;
        grid.grid.origin = {{0, height}};
        grid.grid.tileWidth = width;
        grid.grid.tileHeight = height;
        grid.grid.levels = {{0, 1, 1, 1}};
        grid.grid.hasDisplayBounds = true;
        grid.grid.displayBounds = {{0, 0, width, height}};
        const auto source = runtime->CreateLayerSource(grid);
        return source.IsSuccess() ? *source.GetValue() : Source{};
    }
    Frame Draw(const std::vector<Source>& layers, const bool refresh = false) const
    {
        SceneSpec scene;
        scene.view.crs = crs;
        scene.view.displayMapping = *crs->GetDefaultDisplayMapping().GetValue();
        scene.view.grid = {width, height, {{0, 1, 0, height, 0, -1}}};
        for (const auto& source : layers)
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
    std::shared_ptr<Runtime> runtime;
    std::shared_ptr<MapSession> session;
    std::shared_ptr<const CrsSnapshot> crs;
    std::string base;
};
bool Request(const Frame& frame, const Source& source, const std::string& name, const StatusCode expected)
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
    const bool ok = expected == StatusCode::Ok;
    const bool preview = ok && name == "animated.gif";
    if (found == layers.end() || !found->processing || found->processing->requests.size() != 1 || found->acquired != ok || found->containsStaticPreview != preview)
    {
        return false;
    }
    const auto& request = found->processing->requests.front();
    if (request.status.GetCode() != expected)
    {
        std::cerr << "Fixture state " << name << ": " << int(request.status.GetCode()) << " expected=" << int(expected) << std::endl;
        return false;
    }
    return request.isStaticPreview == preview && (!ok || (request.encodedWidth == width && request.encodedHeight == height));
}
bool Good(const Frame& frame, const Source& source, const std::string& name, const bool overGround = false)
{
    const bool valid = frame && frame->GetMetadata().completeness == FrameCompleteness::Complete && Request(frame, source, name, StatusCode::Ok) && Pixels(frame, name, overGround);
    if (!valid)
    {
        std::cerr << "Unverified fixture: " << name << std::endl;
    }
    return valid;
}
bool Bad(const Maps& maps, const Source& lower, const Source& source, const std::string& name, const StatusCode reason)
{
    const auto partial = maps.Draw({lower, source});
    const bool valid = partial && partial->GetMetadata().completeness == FrameCompleteness::Partial && Request(partial, lower, "ground.png", StatusCode::Ok) && Request(partial, source, name, reason) && Pixels(partial, "ground.png", true);
    if (!valid)
    {
        std::cerr << "Unverified fixture rejection: " << name << std::endl;
    }
    return valid;
}
} // namespace

int RunGifBmpConsumer(const std::string& directory, const std::string& origin)
{
    using namespace mapweaver;
    Maps maps;
    if (!maps.Open(directory, origin))
    {
        return 223;
    }
    const auto lower = maps.Xyz("ground.png");
    for (const std::string name : {"static87.gif", "animated.gif", "single-loop.gif", "local-only.gif", "core.bmp", "index1.bmp", "index2.bmp", "index4.bmp", "index8.bmp", "rgb16.bmp", "rgb24.bmp", "top-down.bmp", "reserved.bmp", "masks16.bmp", "alpha32.bmp", "rle4.bmp", "rle8.bmp", "holes4.bmp", "holes8.bmp"})
    {
        const auto source = maps.Xyz(name);
        if (!Good(maps.Draw({source}), source, name))
        {
            return 224;
        }
        if (name == "animated.gif" || name == "local-only.gif" || name == "alpha32.bmp" || name == "holes4.bmp" || name == "holes8.bmp")
        {
            const auto combined = maps.Draw({lower, source});
            if (!Good(combined, source, name, true) || !Request(combined, lower, "ground.png", StatusCode::Ok))
            {
                return 225;
            }
            if (name == "animated.gif" && !Good(maps.Draw({lower, source}, true), source, name, true))
            {
                return 226;
            }
        }
    }
    for (const std::string name : {"late-outside.gif", "no-trailer.gif", "linked.bmp", "overlap.bmp", "overrun.bmp"})
    {
        if (!Bad(maps, lower, maps.Xyz(name), name, name == "linked.bmp" ? StatusCode::UnsupportedInput : StatusCode::InvalidImage))
        {
            return 227;
        }
    }
    const auto read = AwaitPublicTask(maps.session->DiscoverWms({maps.base + "/wms"})).GetWmsSource();
    if (!read.IsSuccess())
    {
        return 228;
    }
    const auto& layers = (*read.GetValue())->GetLayers();
    const auto named = std::find_if(layers.begin(), layers.end(), [](const auto& layer)
                                    {
                                        return layer.name == "rendered";
                                    });
    if (named == layers.end())
    {
        return 229;
    }
    for (const bool gif : {true, false})
    {
        WmsLayerSelection selection;
        selection.source = *read.GetValue();
        selection.layerId = named->layerId;
        selection.format = gif ? "image/gif" : "image/bmp";
        selection.crsIdentifier = "EPSG:3857";
        const auto source = maps.runtime->CreateLayerSource(selection);
        if (!source.IsSuccess() || !Good(maps.Draw({*source.GetValue()}), *source.GetValue(), gif ? "static87.gif" : "top-down.bmp"))
        {
            return 230;
        }
        if (gif && !Good(maps.Draw({*source.GetValue()}, true), *source.GetValue(), "animated.gif"))
        {
            return 231;
        }
    }
    const auto wmts = AwaitPublicTask(maps.session->DiscoverWmts({maps.base + "/wmts.xml", WmtsCapabilitiesBinding::Document, false})).GetWmtsSource();
    if (!wmts.IsSuccess())
    {
        return 232;
    }
    for (const bool gif : {true, false})
    {
        WmtsLayerSelection selection;
        selection.source = *wmts.GetValue();
        selection.layer = "color";
        selection.style = "base";
        selection.matrixSet = "metres";
        selection.binding = gif ? WmtsTileBinding::Rest : WmtsTileBinding::Kvp;
        selection.format = gif ? "image/gif" : "image/bmp";
        const auto source = maps.runtime->CreateLayerSource(selection);
        if (!source.IsSuccess() || !Good(maps.Draw({*source.GetValue()}), *source.GetValue(), gif ? "local-only.gif" : "rle8.bmp"))
        {
            return 233;
        }
    }
    for (const std::string type : {"MapServer", "ImageServer"})
    {
        const auto catalog = AwaitPublicTask(maps.session->DiscoverArcGis({maps.base + "/arcgis/rest/services/Palettes/" + type})).GetArcGisSource();
        if (!catalog.IsSuccess())
        {
            return 234;
        }
        for (const bool gif : {false, true})
        {
            const std::string format = gif ? "gif" : "bmp";
            if (!(*catalog.GetValue())->CanUseExportFormat(format))
            {
                return 235;
            }
            ArcGisLayerSelection selection;
            selection.source = *catalog.GetValue();
            selection.mode = ArcGisRenderMode::DynamicExport;
            selection.format = format;
            const auto source = maps.runtime->CreateLayerSource(selection);
            if (!source.IsSuccess() || !Good(maps.Draw({*source.GetValue()}), *source.GetValue(), gif ? "animated.gif" : "reserved.bmp"))
            {
                return 236;
            }
        }
    }
    for (const std::string name : {"MixedGif", "MixedBmp"})
    {
        const auto catalog = AwaitPublicTask(maps.session->DiscoverArcGis({maps.base + "/arcgis/rest/services/" + name + "/MapServer"})).GetArcGisSource();
        if (!catalog.IsSuccess())
        {
            return 237;
        }
        ArcGisLayerSelection selected;
        selected.source = *catalog.GetValue();
        selected.mode = ArcGisRenderMode::CachedTiles;
        const auto source = maps.runtime->CreateLayerSource(selected);
        if (!source.IsSuccess() || !Bad(maps, lower, *source.GetValue(), name, StatusCode::UnexpectedResponse))
        {
            return 238;
        }
    }
    return 0;
}
