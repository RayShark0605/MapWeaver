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
using Sample = std::array<double, 4>;
constexpr double opacity = 128.0 / 255.0;

double DecodeByte(const int value)
{
    const auto encoded = value / 255.0;
    return encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4);
}

int DisplayByte(const double value)
{
    const auto bounded = std::min(1.0, std::max(0.0, value));
    const auto encoded = bounded <= 0.0031308 ? bounded * 12.92 : 1.055 * std::pow(bounded, 1.0 / 2.4) - 0.055;
    return static_cast<int>(std::floor(encoded * 255 + 0.5));
}

// 由 Display-P3 与 sRGB 的 D65 原色矩阵之比计算的红色向量，不从产品或 Little CMS 输出取真值。
const Sample wide{{1.22494 * opacity, -0.04206 * opacity, -0.01964 * opacity, opacity}};
const Sample wideGreen{{-0.22494, 1.04206, -0.07864, 1}};
const Sample opaqueRed{{1.22494, -0.04206, -0.01964, 1}};
const Sample srgbRed{{opacity, 0, 0, opacity}};
const Sample plain{{DecodeByte(32), DecodeByte(64), DecodeByte(96), 1}};
const Sample transparent{{0, 0, 0, 0}};
const Sample blended{{wide[0] + (1 - opacity) * plain[0], wide[1] + (1 - opacity) * plain[1], wide[2] + (1 - opacity) * plain[2], 1}};

class IccScene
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
        const auto backend = Runtime::Create(options);
        if (!backend.IsSuccess())
        {
            return false;
        }
        runtime = *backend.GetValue();
        const auto created = runtime->CreateMapSession();
        if (!created.IsSuccess())
        {
            return false;
        }
        session = *created.GetValue();
        const auto projected = AwaitPublicTask(session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"})).GetCrs();
        if (!projected.IsSuccess())
        {
            return false;
        }
        crs = *projected.GetValue();
        base = origin + "/icc-fixture";
        return true;
    }
    ~IccScene()
    {
        if (runtime)
        {
            runtime->Close();
        }
    }
    Source Regional(const std::string& route, const std::uint32_t columns = 1) const
    {
        XyzSourceSpec definition;
        definition.name = route;
        definition.urlTemplate = base + "/tiles/" + route + "/{z}/{x}/{y}";
        // 两种明确的测试样本混在同一矩阵时允许按实际 MIME 选择；XYZ 协议旧预设仍然只允许 PNG。
        definition.format = columns == 2 ? "" : (route == "plain-only" || route.compare(0, 4, "png-") == 0) ? "image/png"
                                                                                                            : "image/webp";
        definition.crs = crs;
        definition.grid.kind = XyzGridKind::Regional;
        definition.grid.origin = {{0, 24}};
        definition.grid.tileWidth = 32;
        definition.grid.tileHeight = 24;
        definition.grid.levels = {{0, 1, columns, 1}};
        definition.grid.hasDisplayBounds = true;
        definition.grid.displayBounds = {{0, 0, 32.0 * columns, 24}};
        const auto selected = runtime->CreateLayerSource(definition);
        return selected.IsSuccess() ? *selected.GetValue() : Source{};
    }
    TaskOutcome Render(const std::vector<Source>& sources, const std::uint32_t width) const
    {
        SceneSpec spec;
        spec.view.crs = crs;
        spec.view.displayMapping = *crs->GetDefaultDisplayMapping().GetValue();
        spec.view.grid = {width, 24, {{0, 1, 0, 24, 0, -1}}};
        spec.outputs.rgbaFloat32 = true;
        spec.outputs.whiteBackground = true;
        for (const auto& source : sources)
        {
            spec.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
        }
        return AwaitPublicTask(session->ApplyScene(spec));
    }
};

enum class Pattern
{
    Wide,
    Plain,
    PlainFirst,
    WideFirst,
    Composited,
    Preview,
    PngPoster,
    Green,
    Red16,
    Gray16,
    PrimarySrgb
};

Sample Expected(const Pattern pattern, const std::uint32_t column, const std::uint32_t row)
{
    switch (pattern)
    {
    case Pattern::Plain:
        return plain;
    case Pattern::PlainFirst:
        return column < 32 ? plain : wide;
    case Pattern::WideFirst:
        return column >= 32 ? plain : wide;
    case Pattern::Composited:
        return blended;
    case Pattern::Preview:
        return column >= 8 && column < 24 && row >= 6 && row < 18 ? wide : transparent;
    case Pattern::PngPoster:
    case Pattern::Wide:
        return wide;
    case Pattern::Green:
        return wideGreen;
    case Pattern::Red16:
        return opaqueRed;
    case Pattern::PrimarySrgb:
        return srgbRed;
    case Pattern::Gray16:
    {
        const auto gray = (32768 + (column & 1)) / 65535.0;
        return {{gray, gray, gray, 1}};
    }
    }
    return transparent;
}

bool CheckPlanes(const Frame& frame, const std::uint32_t width, const Pattern pattern)
{
    const auto linear = frame->GetPixels(PixelFormat::RgbaFloat32LinearPremultiplied);
    const auto rgba = frame->GetPixels(PixelFormat::Rgba8Srgb);
    const auto white = frame->GetWhiteBackgroundPixels();
    if (!linear.IsSuccess() || !rgba.IsSuccess() || !white.IsSuccess())
    {
        return false;
    }
    for (const auto* plane : {linear.GetValue(), rgba.GetValue(), white.GetValue()})
    {
        const auto pixelBytes = plane->format == PixelFormat::RgbaFloat32LinearPremultiplied ? 16u : 4u;
        if (plane->width != width || plane->height != 24 || plane->rowStride < width * pixelBytes || plane->numBytes < 23 * plane->rowStride + width * pixelBytes)
        {
            return false;
        }
    }
    for (std::uint32_t row = 0; row < 24; row++)
    {
        for (std::uint32_t column = 0; column < width; column++)
        {
            const auto expected = Expected(pattern, column, row);
            std::array<float, 4> values{};
            const auto* floatBytes = static_cast<const std::uint8_t*>(linear.GetValue()->data) + row * linear.GetValue()->rowStride + column * sizeof(values);
            std::memcpy(values.data(), floatBytes, sizeof(values));
            const auto* display = static_cast<const std::uint8_t*>(rgba.GetValue()->data) + row * rgba.GetValue()->rowStride + column * 4;
            const auto* onWhite = static_cast<const std::uint8_t*>(white.GetValue()->data) + row * white.GetValue()->rowStride + column * 4;
            for (std::size_t channel = 0; channel < 4; channel++)
            {
                const auto wantedByte = channel == 3 ? static_cast<int>(std::floor(expected[3] * 255 + 0.5)) : expected[3] > 0 ? DisplayByte(expected[channel] / expected[3])
                                                                                                                               : 0;
                const auto wantedWhite = channel == 3 ? 255 : DisplayByte(expected[channel] + 1.0 - expected[3]);
                if (!std::isfinite(values[channel]) || std::abs(values[channel] - expected[channel]) > (channel == 3 ? 0.000001 : 0.0005) || std::abs(display[channel] - wantedByte) > 1 || std::abs(onWhite[channel] - wantedWhite) > 1)
                {
                    std::cerr << "ICC output mismatch at " << column << "," << row << " ch=" << channel << " F32=" << values[channel] << " RGBA8=" << static_cast<int>(display[channel]) << " white=" << static_cast<int>(onWhite[channel]) << "\n";
                    return false;
                }
            }
            if (pattern == Pattern::Gray16 && (column & 1) != 0)
            {
                float earlier = 0;
                std::memcpy(&earlier, floatBytes - sizeof(values), sizeof(earlier));
                if (std::abs(values[0] - earlier - 1.0 / 65535) > 0.0000002)
                {
                    return false;
                }
            }
            if (expected[0] > expected[3] && expected[1] < 0 && !(values[0] > values[3] && values[1] < 0 && values[2] < 0))
            {
                return false;
            }
        }
    }
    return true;
}

bool Observe(const TaskOutcome& outcome, const Source& source, const Pattern pattern, const LayerProcessingPath path, const std::uint32_t columns = 1)
{
    const auto result = outcome.GetFrame();
    if (!result.IsSuccess())
    {
        std::cerr << "ICC scene did not publish: " << static_cast<int>(outcome.GetCompletionStatus().GetCode()) << "\n";
        return false;
    }
    const auto& frame = *result.GetValue();
    const auto& info = frame->GetMetadata();
    const auto found = std::find_if(info.layers.begin(), info.layers.end(), [&](const FrameLayerResult& layer)
                                    {
                                        return layer.source == source;
                                    });
    const bool clipped = pattern != Pattern::Plain && pattern != Pattern::Composited && pattern != Pattern::Gray16 && pattern != Pattern::PrimarySrgb;
    const bool preview = pattern == Pattern::Preview || pattern == Pattern::PngPoster;
    if (info.completeness != FrameCompleteness::Complete || info.colorClipped != clipped || found == info.layers.end() || !found->acquired || !found->processing || found->processing->path != path || found->processing->requests.size() != columns || found->containsStaticPreview != preview)
    {
        std::cerr << "ICC metadata did not match selected source, processing path, clipping or preview\n";
        return false;
    }
    for (const auto& request : found->processing->requests)
    {
        const bool withIcc = pattern == Pattern::PlainFirst ? request.xyzColumn == 1 : pattern == Pattern::WideFirst ? request.xyzColumn == 0
                                                                                                                     : pattern != Pattern::Plain && pattern != Pattern::PrimarySrgb;
        if (!request.status.IsSuccess() || request.encodedWidth != 32 || request.encodedHeight != 24 || request.isStaticPreview != preview || request.usedIccProfile != withIcc)
        {
            return false;
        }
    }
    return CheckPlanes(frame, 32 * columns, pattern);
}
} // namespace

int RunIccConsumer(const std::string& directory, const std::string& base)
{
    using namespace mapweaver;
    IccScene test;
    if (!test.Open(directory, base))
    {
        return 211;
    }
    const auto capabilities = AwaitPublicTask(test.session->DiscoverWms({test.base + "/wms"})).GetWmsSource();
    if (!capabilities.IsSuccess())
    {
        return 212;
    }
    const auto& catalog = *capabilities.GetValue();
    const auto found = std::find_if(catalog->GetLayers().begin(), catalog->GetLayers().end(), [](const WmsLayerInfo& layer)
                                    {
                                        return layer.name == "p3";
                                    });
    if (found == catalog->GetLayers().end())
    {
        return 213;
    }
    WmsLayerSelection selection;
    selection.source = catalog;
    selection.layerId = found->layerId;
    selection.format = "image/webp";
    selection.crsIdentifier = "EPSG:3857";
    const auto wms = test.runtime->CreateLayerSource(selection);
    if (!wms.IsSuccess())
    {
        return 214;
    }
    const auto original = test.Render({*wms.GetValue()}, 32);
    if (!Observe(original, *wms.GetValue(), Pattern::Wide, LayerProcessingPath::Direct))
    {
        return 215;
    }
    const auto refreshed = AwaitPublicTask(test.session->Refresh());
    if (!Observe(refreshed, *wms.GetValue(), Pattern::Wide, LayerProcessingPath::Direct) || (*refreshed.GetFrame().GetValue())->GetMetadata().taskId == (*original.GetFrame().GetValue())->GetMetadata().taskId)
    {
        return 216;
    }
    const auto warp = test.Regional("warp");
    const auto bottom = test.Regional("plain-only");
    const auto animation = test.Regional("animation");
    if (!warp || !bottom || !animation)
    {
        return 217;
    }
    if (!Observe(test.Render({warp}, 32), warp, Pattern::Wide, LayerProcessingPath::Warp))
    {
        return 218;
    }
    for (const bool iccFirst : {false, true})
    {
        const auto mosaic = test.Regional(iccFirst ? "icc-first" : "plain-first", 2);
        if (!mosaic || !Observe(test.Render({mosaic}, 64), mosaic, iccFirst ? Pattern::WideFirst : Pattern::PlainFirst, LayerProcessingPath::Warp, 2))
        {
            return 219;
        }
    }
    if (!Observe(test.Render({bottom, *wms.GetValue()}, 32), *wms.GetValue(), Pattern::Composited, LayerProcessingPath::Direct))
    {
        return 220;
    }
    if (!Observe(test.Render({animation}, 32), animation, Pattern::Preview, LayerProcessingPath::Warp))
    {
        return 221;
    }
    const auto mismatched = test.Regional("gray-profile");
    if (!mismatched)
    {
        return 222;
    }
    const auto rejected = test.Render({mismatched}, 32);
    if (rejected.GetFrame().IsSuccess() || rejected.GetCompletionStatus().GetCode() != StatusCode::InvalidImage)
    {
        return 223;
    }
    if (!Observe(test.Render({bottom}, 32), bottom, Pattern::Plain, LayerProcessingPath::Warp) || !Observe(original, *wms.GetValue(), Pattern::Wide, LayerProcessingPath::Direct))
    {
        return 224;
    }
    const auto pngCatalog = AwaitPublicTask(test.session->DiscoverWms({test.base + "/png-wms"})).GetWmsSource();
    if (!pngCatalog.IsSuccess())
    {
        return 225;
    }
    for (const bool green : {false, true})
    {
        WmsLayerSelection selected;
        selected.source = *pngCatalog.GetValue();
        const auto& layers = selected.source->GetLayers();
        const auto layer = std::find_if(layers.begin(), layers.end(), [&](const WmsLayerInfo& item)
                                        {
                                            return item.name == (green ? "green-p3" : "red-p3");
                                        });
        if (layer == layers.end())
        {
            return 226;
        }
        selected.layerId = layer->layerId;
        selected.crsIdentifier = "EPSG:3857";
        selected.format = "image/png";
        const auto bound = test.runtime->CreateLayerSource(selected);
        if (!bound.IsSuccess() || !Observe(test.Render({*bound.GetValue()}, 32), *bound.GetValue(), green ? Pattern::Green : Pattern::Wide, LayerProcessingPath::Direct))
        {
            return 227;
        }
    }
    const std::array<std::pair<std::string, Pattern>, 4> pngCases{{{"png-gray-16", Pattern::Gray16}, {"png-rgb-16", Pattern::Red16}, {"png-preview", Pattern::PngPoster}, {"png-priority", Pattern::PrimarySrgb}}};
    for (const auto& item : pngCases)
    {
        const auto bound = test.Regional(item.first);
        if (!bound || !Observe(test.Render({bound}, 32), bound, item.second, LayerProcessingPath::Warp))
        {
            return 228;
        }
    }
    const auto brokenPng = test.Regional("png-bad-primary");
    if (!brokenPng)
    {
        return 229;
    }
    const auto failed = test.Render({brokenPng}, 32);
    if (failed.GetFrame().IsSuccess() || failed.GetCompletionStatus().GetCode() != StatusCode::InvalidImage)
    {
        return 230;
    }
    return 0;
}
