#include <mapweaver/Runtime.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);

namespace
{
using namespace mapweaver;
using Source = std::shared_ptr<const LayerSource>;
using Frame = std::shared_ptr<const FrameSnapshot>;
using Color = std::array<int, 4>;
const Color area{{42, 113, 168, 255}}, point{{106, 63, 187, 255}}, firstPage{{186, 72, 101, 255}}, ground{{33, 71, 107, 255}};
const Color palette[] = {{{36, 94, 159, 255}}, {{192, 93, 41, 255}}, {{68, 165, 93, 255}}, {{155, 66, 145, 255}}};

class TiffMaps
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
        const auto sessionResult = runtime->CreateMapSession();
        if (!sessionResult.IsSuccess())
        {
            return false;
        }
        session = *sessionResult.GetValue();
        const auto projection = AwaitPublicTask(session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"})).GetCrs();
        if (!projection.IsSuccess())
        {
            return false;
        }
        crs = *projection.GetValue();
        root = origin + "/gtiff-fixture";
        return true;
    }
    ~TiffMaps()
    {
        if (runtime)
        {
            runtime->Close();
        }
    }
    Source Tile(const std::string& name) const
    {
        const bool png = name == "ground";
        XyzSourceSpec tile;
        tile.crs = crs;
        tile.name = name;
        tile.urlTemplate = root + "/xyz/{z}/{x}/{y}/" + name + (png ? ".png" : ".tif");
        tile.format = png ? "image/png" : "image/tiff";
        tile.grid.kind = XyzGridKind::Regional;
        tile.grid.origin = {{0, 24}};
        tile.grid.tileWidth = 32;
        tile.grid.tileHeight = 24;
        tile.grid.levels = {{0, 1, 1, 1}};
        tile.grid.hasDisplayBounds = true;
        tile.grid.displayBounds = {{0, 0, 32, 24}};
        const auto result = runtime->CreateLayerSource(tile);
        return result.IsSuccess() ? *result.GetValue() : Source{};
    }
    Frame Draw(const std::vector<Source>& sources, const bool refresh = false) const
    {
        SceneSpec scene;
        scene.view.crs = crs;
        scene.view.displayMapping = *crs->GetDefaultDisplayMapping().GetValue();
        scene.view.grid = {32, 24, {{0, 1, 0, 24, 0, -1}}};
        scene.outputs.rgbaFloat32 = true;
        for (const auto& source : sources)
        {
            if (!source)
            {
                return {};
            }
            scene.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
        }
        const auto task = refresh ? session->Refresh() : session->ApplyScene(scene);
        if (!task.IsSuccess())
        {
            std::cerr << "TIFF scene was not admitted: " << static_cast<int>(task.GetStatus().GetCode()) << std::endl;
            return {};
        }
        const auto outcome = AwaitPublicTask(task);
        const auto frame = outcome.GetFrame();
        if (!frame.IsSuccess())
        {
            std::cerr << "TIFF scene could not publish: " << static_cast<int>(outcome.GetCompletionStatus().GetCode()) << " " << outcome.GetCompletionStatus().GetDiagnostic() << std::endl;
            return {};
        }
        return *frame.GetValue();
    }
    std::shared_ptr<Runtime> runtime;
    std::shared_ptr<MapSession> session;
    std::shared_ptr<const CrsSnapshot> crs;
    std::string root;
};

const SourceRequestResult* Request(const Frame& frame, const Source& source, const StatusCode code, const bool preview)
{
    if (!frame || !source)
    {
        return nullptr;
    }
    const auto& layers = frame->GetMetadata().layers;
    const auto found = std::find_if(layers.begin(), layers.end(), [&](const FrameLayerResult& layer)
                                    {
                                        return layer.source == source;
                                    });
    if (found == layers.end() || found->containsStaticPreview != preview || found->acquired != (code == StatusCode::Ok) || !found->processing || found->processing->requests.size() != 1)
    {
        std::cerr << "TIFF layer state differs: expected acquired=" << (code == StatusCode::Ok) << " preview=" << preview;
        if (found != layers.end())
        {
            std::cerr << " observed acquired=" << found->acquired << " preview=" << found->containsStaticPreview << " status=" << static_cast<int>(found->status.GetCode());
        }
        std::cerr << std::endl;
        return nullptr;
    }
    const auto& request = found->processing->requests.front();
    if (request.status.GetCode() != code || request.isStaticPreview != preview)
    {
        std::cerr << "TIFF request outcome differs: " << int(request.status.GetCode()) << " instead of " << int(code) << std::endl;
        return nullptr;
    }
    return &request;
}
bool Meta(const Frame& frame, const Source& source, const bool declared, const bool pointModel, const double offset, const bool preview = false, const unsigned bits = 8, const unsigned width = 32, const unsigned height = 24)
{
    if (!frame || frame->GetMetadata().completeness != FrameCompleteness::Complete)
    {
        return false;
    }
    const auto* const request = Request(frame, source, StatusCode::Ok, preview);
    if (!request || !request->tiff || request->encodedWidth != width || request->encodedHeight != height || request->tiff->bitsPerSample != bits || request->tiff->hasEmbeddedRegistration != declared || request->tiff->rasterPixelIsPoint != pointModel)
    {
        return false;
    }
    return !declared || std::abs(request->tiff->maximumRegistrationOffsetPixels - offset) < 1e-7;
}
bool Match(const PixelBufferView& plane, const int x, const int y, const Color& expected, const int tolerance = 1)
{
    if (plane.width != 32 || plane.height != 24 || plane.numBytes < plane.rowStride * 23 + 128)
    {
        return false;
    }
    const auto pixel = static_cast<const std::uint8_t*>(plane.data) + plane.rowStride * y + 4 * x;
    for (std::size_t channel = 0; channel < expected.size(); channel++)
    {
        if (std::abs(static_cast<int>(pixel[channel]) - expected[channel]) > (channel == 3 ? 0 : tolerance))
        {
            return false;
        }
    }
    return true;
}
bool Canvas(const Frame& frame, const std::string& name)
{
    if (!frame)
    {
        return false;
    }
    const auto display = frame->GetPixels(PixelFormat::Rgba8Srgb);
    const auto linear = frame->GetPixels(PixelFormat::RgbaFloat32LinearPremultiplied);
    if (!display.IsSuccess() || !linear.IsSuccess())
    {
        return false;
    }
    const auto& plane = *display.GetValue();
    if (name == "jpeg0" || name == "jpeg100")
    {
        return Match(plane, 6, 12, name == "jpeg0" ? Color{{186, 61, 39, 255}} : Color{{184, 56, 45, 255}}, 5) && Match(plane, 25, 12, name == "jpeg0" ? Color{{38, 174, 128, 255}} : Color{{44, 161, 93, 255}}, 5);
    }
    for (int y = 0; y < 24; y++)
    {
        for (int x = 0; x < 32; x++)
        {
            auto expected = name == "ground" ? ground : name == "multi" ? firstPage
                                                    : name == "point"   ? point
                                                                        : area;
            if (name == "palette")
            {
                expected = palette[(x / 8 + y / 8) % 4];
            }
            if (name == "expanded")
            {
                expected = Color{{35 + (7 * x + 2 * y) % 134, 50 + (5 * x + 11 * y) % 150, 74 + (9 * x + y) % 110, 255}};
            }
            if (name == "gray16")
            {
                const auto encoded = (251 + (1477 * x + 1973 * y) % 65000) / 65535.0;
                const auto reference = encoded <= .04045 ? encoded / 12.92 : std::pow((encoded + .055) / 1.055, 2.4);
                const auto gray = static_cast<int>(std::round(encoded * 255.0));
                expected = Color{{gray, gray, gray, 255}};
                std::array<float, 4> samples{};
                std::memcpy(samples.data(), static_cast<const std::uint8_t*>(linear.GetValue()->data) + y * linear.GetValue()->rowStride + 16 * x, sizeof(samples));
                if (std::abs(samples[0] - reference) > 0.00002 || std::abs(samples[1] - reference) > 0.00002 || std::abs(samples[2] - reference) > 0.00002 || samples[3] != 1.0f)
                {
                    std::cerr << "TIFF 16-bit linear sample at " << x << ',' << y << ": " << samples[0] << " expected " << reference << std::endl;
                    return false;
                }
            }
            if (!Match(plane, x, y, expected))
            {
                std::cerr << "TIFF pixel differs: " << name << ' ' << x << ',' << y << std::endl;
                return false;
            }
        }
    }
    return true;
}
double DecodeSrgb(const double encoded)
{
    return encoded <= .04045 ? encoded / 12.92 : std::pow((encoded + .055) / 1.055, 2.4);
}
double EncodeSrgb(const double linear)
{
    return linear <= .0031308 ? linear * 12.92 : 1.055 * std::pow(linear, 1.0 / 2.4) - .055;
}
bool Transparency(const Frame& frame, const Source& source, const bool masked, const bool hasBottom)
{
    if (!Meta(frame, source, false, false, 0))
    {
        return false;
    }
    const auto request = Request(frame, source, StatusCode::Ok, false);
    const auto& metadata = *request->tiff;
    if (metadata.hasIndependentMask != masked || metadata.associatedAlpha == masked || metadata.numBands != (masked ? 1u : 4u))
    {
        std::cerr << "TIFF independent mask, associated alpha or band count differs" << std::endl;
        return false;
    }
    for (std::size_t band = 0; band < metadata.hasNoData.size(); band++)
    {
        const bool declared = masked && band == 0;
        if (metadata.hasNoData[band] != declared || (declared && metadata.noData[band] != 101))
        {
            std::cerr << "TIFF source NoData metadata differs on band " << band << std::endl;
            return false;
        }
    }
    const auto output = frame->GetPixels(PixelFormat::Rgba8Srgb);
    const auto working = frame->GetPixels(PixelFormat::RgbaFloat32LinearPremultiplied);
    if (!output.IsSuccess() || !working.IsSuccess() || working.GetValue()->width != 32 || working.GetValue()->height != 24)
    {
        return false;
    }
    for (int y = 0; y < 24; y++)
    {
        for (int x = 0; x < 32; x++)
        {
            // 透明、真正有效的黑色、命中 NoData 数值但具有独立有效 mask 的灰像元分别验证。
            const Color sourcePixel = masked ? (x < 8 ? Color{{0, 0, 0, 255}} : x < 16 ? Color{{199, 199, 199, 0}}
                                                                            : x < 24   ? Color{{101, 101, 101, 255}}
                                                                                       : Color{{211, 211, 211, 0}})
                                             : (x < 8 ? Color{{0, 0, 0, 255}} : x < 16 ? Color{{255, 0, 255, 128}}
                                                                            : x < 24   ? Color{{0, 255, 0, 64}}
                                                                                       : Color{{0, 0, 0, 0}});
            const auto opacity = sourcePixel[3] / 255.0;
            const auto resultAlpha = hasBottom ? 1.0 : opacity;
            std::array<float, 4> values{};
            std::memcpy(values.data(), static_cast<const std::uint8_t*>(working.GetValue()->data) + y * working.GetValue()->rowStride + 16 * x, sizeof(values));
            const auto* encoded = static_cast<const std::uint8_t*>(output.GetValue()->data) + y * output.GetValue()->rowStride + 4 * x;
            if (std::abs(values[3] - resultAlpha) > .000002 || encoded[3] != std::lround(resultAlpha * 255))
            {
                return false;
            }
            for (std::size_t channel = 0; channel < 3; channel++)
            {
                const auto linear = opacity * DecodeSrgb(sourcePixel[channel] / 255.0) + (hasBottom ? (1.0 - opacity) * DecodeSrgb(ground[channel] / 255.0) : 0);
                if (std::abs(values[channel] - linear) > .00002 || (resultAlpha > 0 && std::abs(static_cast<int>(encoded[channel]) - std::lround(255 * EncodeSrgb(linear / resultAlpha))) > 1))
                {
                    std::cerr << "TIFF mask/alpha mismatch at " << x << ',' << y << std::endl;
                    return false;
                }
            }
        }
    }
    return true;
}
bool Partial(const Frame& frame, const Source& lower, const Source& top, const StatusCode code)
{
    if (!frame || frame->GetMetadata().completeness != FrameCompleteness::Partial)
    {
        return false;
    }
    const auto bottom = Request(frame, lower, StatusCode::Ok, false);
    const auto failure = Request(frame, top, code, false);
    return bottom && !bottom->tiff && failure && !failure->tiff && Canvas(frame, "ground");
}
bool CheckImageServer(const TiffMaps& maps, const Source& lower)
{
    const auto address = maps.root + "/arcgis/rest/services/Geo/Calibrated/ImageServer";
    const auto catalog = AwaitPublicTask(maps.session->DiscoverArcGis({address + "?case=match"})).GetArcGisSource();
    if (!catalog.IsSuccess())
    {
        return false;
    }
    ArcGisLayerSelection selected;
    selected.source = *catalog.GetValue();
    selected.mode = ArcGisRenderMode::DynamicExport;
    selected.format = "tiff";
    if (selected.source->CanUseCompressionQuality("tiff") || !selected.source->CanUseCompressionQuality("tiff", ArcGisTiffCompression::Jpeg))
    {
        return false;
    }
    selected.compressionQuality = 75;
    if (maps.runtime->CreateLayerSource(selected).IsSuccess())
    {
        return false;
    } // 未申请 TIFF JPEG 压缩时不让质量参数变成无声空操作。
    selected.compressionQuality = -1;
    for (const auto codec : {ArcGisTiffCompression::ServiceDefault, ArcGisTiffCompression::None, ArcGisTiffCompression::Lz77})
    {
        selected.tiffCompression = codec;
        const auto source = maps.runtime->CreateLayerSource(selected);
        if (!source.IsSuccess())
        {
            return false;
        }
        const auto frame = maps.Draw({*source.GetValue()});
        if (!Meta(frame, *source.GetValue(), true, true, 0, false, 8, 34, 24) || !Canvas(frame, "expanded"))
        {
            return false;
        }
        const auto* const request = Request(frame, *source.GetValue(), StatusCode::Ok, false);
        if (!request->hasExportIntent || request->grid.transform != std::array<double, 6>{{-1, 1, 0, 24, 0, -1}} || request->exportIntent.transform != std::array<double, 6>{{0, 1, 0, 24, 0, -1}} || request->exportIntent.numColumns != 32 || request->grid.numColumns != 34)
        {
            return false;
        }
    }
    for (const int quality : {0, 100})
    {
        selected.tiffCompression = ArcGisTiffCompression::Jpeg;
        selected.compressionQuality = quality;
        const auto source = maps.runtime->CreateLayerSource(selected);
        if (!source.IsSuccess())
        {
            return false;
        }
        const auto frame = maps.Draw({*source.GetValue()});
        if (!Meta(frame, *source.GetValue(), true, false, 0, false, 8, 64, 32) || !Canvas(frame, quality ? "jpeg100" : "jpeg0"))
        {
            return false;
        }
    }
    const auto wrongCatalog = AwaitPublicTask(maps.session->DiscoverArcGis({address + "?case=wrong"})).GetArcGisSource();
    if (!wrongCatalog.IsSuccess())
    {
        return false;
    }
    selected.source = *wrongCatalog.GetValue();
    selected.tiffCompression = ArcGisTiffCompression::ServiceDefault;
    selected.compressionQuality = -1;
    const auto refused = maps.runtime->CreateLayerSource(selected);
    return refused.IsSuccess() && Partial(maps.Draw({lower, *refused.GetValue()}), lower, *refused.GetValue(), StatusCode::UnprovenGeometry);
}
} // namespace

int RunGtiffConsumer(const std::string& directory, const std::string& origin)
{
    using namespace mapweaver;
    TiffMaps maps;
    if (!maps.Open(directory, origin))
    {
        return 247;
    }
    const auto lower = maps.Tile("ground");
    const auto native = maps.Tile("native");
    const auto first = maps.Draw({lower, native});
    if (!Meta(first, native, true, false, 0) || !Canvas(first, "area"))
    {
        return 248;
    }
    const auto shifted = maps.Draw({lower, native}, true);
    if (!Partial(shifted, lower, native, StatusCode::UnprovenGeometry))
    {
        return 249;
    }
    const auto fixed = maps.Draw({lower, native}, true);
    if (!Meta(fixed, native, true, true, 0, true) || !Canvas(fixed, "multi") || !Canvas(first, "area"))
    {
        return 250;
    }
    for (const std::string name : {"plain", "near", "west-half", "over", "wrong-crs"})
    {
        const auto source = maps.Tile(name);
        const auto frame = maps.Draw({lower, source});
        if (name == "plain" || name == "near")
        {
            if (!Meta(frame, source, name == "near", name == "near", .0005) || !Canvas(frame, "area"))
            {
                return 251;
            }
        }
        else if (!Partial(frame, lower, source, name == "wrong-crs" ? StatusCode::UnprovenCrsRelation : StatusCode::UnprovenGeometry))
        {
            return 252;
        }
    }
    for (const bool masked : {true, false})
    {
        const auto tile = maps.Tile(masked ? "mask" : "associated");
        if (!Transparency(maps.Draw({tile}), tile, masked, false) || !Transparency(maps.Draw({lower, tile}), tile, masked, true))
        {
            return 240;
        }
    }
    const auto read = AwaitPublicTask(maps.session->DiscoverWms({maps.root + "/wms"})).GetWmsSource();
    if (!read.IsSuccess())
    {
        return 253;
    }
    const auto& layers = (*read.GetValue())->GetLayers();
    const auto found = std::find_if(layers.begin(), layers.end(), [](const auto& layer)
                                    {
                                        return layer.name == "registered";
                                    });
    if (found == layers.end())
    {
        return 254;
    }
    WmsLayerSelection selection;
    selection.source = *read.GetValue();
    selection.layerId = found->layerId;
    selection.format = "image/tiff";
    selection.crsIdentifier = "EPSG:3857";
    const auto source = maps.runtime->CreateLayerSource(selection);
    if (!source.IsSuccess())
    {
        return 255;
    }
    const auto wms = maps.Draw({*source.GetValue()});
    const auto refreshed = maps.Draw({*source.GetValue()}, true);
    if (!Meta(wms, *source.GetValue(), true, false, 0) || !Canvas(wms, "area") || !Meta(refreshed, *source.GetValue(), true, true, 0) || !Canvas(refreshed, "point"))
    {
        return 246;
    }
    IdentifySpec identify;
    identify.frame = refreshed;
    identify.column = 11;
    identify.row = 9;
    identify.instanceId = (*source.GetValue())->GetInstanceId();
    const auto hit = AwaitPublicTask(maps.session->Identify(identify)).GetIdentify();
    if (!hit.IsSuccess() || (*hit.GetValue())->layers.size() != 1 || (*hit.GetValue())->layers.front().records.size() != 1 || (*hit.GetValue())->layers.front().records[0].id != "registered:11:9")
    {
        return 241;
    }
    const auto wmts = AwaitPublicTask(maps.session->DiscoverWmts({maps.root + "/wmts.xml", WmtsCapabilitiesBinding::Document, false})).GetWmtsSource();
    if (!wmts.IsSuccess())
    {
        return 242;
    }
    for (const auto binding : {WmtsTileBinding::Kvp, WmtsTileBinding::Rest})
    {
        WmtsLayerSelection choice;
        choice.source = *wmts.GetValue();
        choice.layer = "raster";
        choice.style = "base";
        choice.format = "image/tiff";
        choice.matrixSet = "metres";
        choice.binding = binding;
        const auto tile = maps.runtime->CreateLayerSource(choice);
        if (!tile.IsSuccess())
        {
            return 243;
        }
        const auto frame = maps.Draw({*tile.GetValue()});
        const bool colored = binding == WmtsTileBinding::Kvp;
        if (!Meta(frame, *tile.GetValue(), colored, colored, 0, false, colored ? 8 : 16) || !Canvas(frame, colored ? "palette" : "gray16"))
        {
            return 244;
        }
    }
    return CheckImageServer(maps, lower) ? 0 : 245;
}
