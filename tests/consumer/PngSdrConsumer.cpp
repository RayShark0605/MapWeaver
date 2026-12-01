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

Frame Draw(MapSession& session, const std::vector<Source>& layers, const bool refresh = false)
{
    SceneSpec scene;
    scene.outputs.rgbaFloat32 = true;
    scene.view.crs = layers.front()->GetCrs();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid = {4, 2, {{0, 1, 0, 2, 0, -1}}};
    for (const auto& layer : layers)
    {
        scene.layers.push_back({layer, true, SamplingPolicy::NearestNeighbor});
    }
    const auto result = AwaitPublicTask(refresh ? session.Refresh() : session.ApplyScene(scene)).GetFrame();
    if (!result.IsSuccess())
    {
        std::cerr << "PNG SDR scene: " << static_cast<int>(result.GetStatus().GetCode()) << " " << result.GetStatus().GetDiagnostic() << '\n';
    }
    return result.IsSuccess() ? *result.GetValue() : Frame{};
}

Source Tile(Runtime& runtime, const Source& wms, const std::string& root, const std::string& name)
{
    XyzSourceSpec spec;
    spec.name = name;
    spec.crs = wms->GetCrs();
    spec.urlTemplate = root + "/xyz/{z}/{x}/{y}/" + name;
    spec.format = "image/png";
    spec.grid.kind = XyzGridKind::Regional;
    spec.grid.origin = {{0,2}};
    spec.grid.tileWidth = 4;
    spec.grid.tileHeight = 2;
    spec.grid.levels = {{0,1,1,1}};
    spec.grid.hasDisplayBounds = true;
    spec.grid.displayBounds = {{0,0,4,2}};
    const auto bound = runtime.CreateLayerSource(spec);
    return bound.IsSuccess() ? *bound.GetValue() : Source{};
}

double SrgbLinear(const double code)
{
    return code <= 0.04045 ? code / 12.92 : std::pow((code + 0.055) / 1.055, 2.4);
}

int DisplayByte(const double color)
{
    const double unit = std::max(0.0, std::min(1.0, color));
    return static_cast<int>(std::floor(0.5 + 255.0 * (unit <= 0.0031308 ? 12.92 * unit : 1.055 * std::pow(unit, 1.0 / 2.4) - 0.055)));
}

Sample Expected(const std::string& name, const std::size_t column)
{
    const double alpha = 128.0 / 255.0;
    if (name == "gamma16" || name == "gray-gamma" || name == "untagged16")
    {
        const double opacity = 32768.0 / 65535.0;
        const double encoded = (32768.0 + column % 2) / 65535.0;
        const double value = opacity * (name == "untagged16" ? SrgbLinear(encoded) : encoded * encoded);
        return {{value, value, value, opacity}};
    }
    if (name == "linear709" || name == "srgb-priority")
    {
        return {{alpha * (name == "linear709" ? 128.0 / 255.0 : SrgbLinear(128.0 / 255.0)), 0, 0, alpha}};
    }
    // 由明示 xy 构成 RGB→XYZ 并对白点做 Bradford 相对适应，再乘 XYZ→sRGB；不由产品 CMM 产生真值。
    if (name == "d50")
    {
        return {{alpha * 1.10479923596, alpha * 0.00525956511, alpha * 0.00959008109, alpha}};
    }
    if (name == "linear2020")
    {
        return {{alpha * 1.66049100211, alpha * -0.12455047452, alpha * -0.01815076335, alpha}};
    }
    const double red = (name == "p3-refresh" || name == "palette-p3" ? SrgbLinear(128.0 / 255.0) : 1.0) * alpha;
    return {{red * 1.22494017628, red * -0.04205695471, red * -0.01963755459, alpha}};
}

bool CheckPixels(const Frame& frame, const std::string& scene)
{
    const auto f32 = frame->GetPixels(PixelFormat::RgbaFloat32LinearPremultiplied);
    const auto rgb = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!f32.IsSuccess() || !rgb.IsSuccess())
    {
        return false;
    }
    const auto& linear = *f32.GetValue();
    const auto& rgba = *rgb.GetValue();
    if (linear.width != 4 || rgba.width != 4 || linear.height != 2 || rgba.height != 2 || linear.rowStride < 64 || rgba.rowStride < 16)
    {
        return false;
    }
    for (std::size_t row = 0; row < 2; row++)
    {
        float previous = 0.0f;
        for (std::size_t column = 0; column < 4; column++)
        {
            const auto expected = Expected(scene, column);
            const auto* pixels = static_cast<const std::uint8_t*>(rgba.data) + row * rgba.rowStride + column * 4;
            std::array<float,4> actual;
            std::memcpy(actual.data(), static_cast<const std::uint8_t*>(linear.data) + row * linear.rowStride + column * sizeof(actual), sizeof(actual));
            for (std::size_t channel = 0; channel < 4; channel++)
            {
                const int encoded = channel < 3 ? DisplayByte(expected[channel] / expected[3]) : static_cast<int>(std::lround(255.0 * expected[3]));
                if (!std::isfinite(actual[channel]) || std::abs(expected[channel] - actual[channel]) > (channel == 3 ? 0.000001 : 0.0005) || std::abs(pixels[channel] - encoded) > 1)
                {
                    std::cerr << scene << " pixel=" << column << "," << row << " channel=" << channel << " actual=" << actual[channel] << "/" << static_cast<int>(pixels[channel]) << " expected=" << expected[channel] << "/" << encoded << '\n';
                    return false;
                }
            }
            if ((scene == "gamma16" || scene == "gray-gamma" || scene == "untagged16") && (column & 1) && (!(actual[0] > previous) || std::abs(actual[0] - previous - (expected[0] - Expected(scene, column - 1)[0])) > 0.0000001))
            {
                return false;
            }
            previous = actual[0];
        }
    }
    return true;
}

bool CheckLayer(const Frame& frame, const Source& source, const LayerProcessingPath path, const bool assumed, const StatusCode status)
{
    const auto& layers = frame->GetMetadata().layers;
    const auto entry = std::find_if(layers.begin(), layers.end(), [&](const FrameLayerResult& layer)
    {
        return layer.source == source;
    });
    if (entry == layers.end() || entry->acquired != (status == StatusCode::Ok) || (entry->acquired && entry->assumedSrgb != assumed) || !entry->processing || entry->processing->path != path || entry->processing->requests.size() != 1)
    {
        if (entry != layers.end())
        {
            std::cerr << "PNG SDR metadata: " << entry->acquired << " assumed=" << entry->assumedSrgb << " processing=" << bool(entry->processing) << " status=" << static_cast<int>(entry->status.GetCode()) << '\n';
        }
        return false;
    }
    const auto& request = entry->processing->requests.front();
    return request.status.GetCode() == status && !request.usedIccProfile && !request.isStaticPreview;
}

int Failed(const std::string& stage)
{
    std::cerr << "PNG declared SDR failed: " << stage << '\n';
    return 243;
}
}

int RunPngSdrConsumer(const std::string& directory, const std::string& origin)
{
    using namespace mapweaver;
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = directory;
    const auto created = Runtime::Create(options);
    if (!created.IsSuccess())
    {
        return Failed("runtime");
    }
    const auto runtime = *created.GetValue();
    const auto opened = runtime->CreateMapSession();
    if (!opened.IsSuccess())
    {
        return Failed("session");
    }
    const auto root = origin + "/png-sdr-fixture";
    const auto session = *opened.GetValue();
    const auto discovered = AwaitPublicTask(session->DiscoverWms({root + "/wms"})).GetWmsSource();
    if (!discovered.IsSuccess())
    {
        return Failed("capabilities");
    }
    const auto catalog = *discovered.GetValue();
    const auto& layers = catalog->GetLayers();
    const auto named = std::find_if(layers.begin(), layers.end(), [](const WmsLayerInfo& layer)
    {
        return layer.name == "p3";
    });
    if (named == layers.end())
    {
        return Failed("layer");
    }
    WmsLayerSelection selection;
    selection.source = catalog;
    selection.layerId = named->layerId;
    selection.crsIdentifier = "EPSG:3857";
    selection.format = "image/png";
    const auto bound = runtime->CreateLayerSource(selection);
    if (!bound.IsSuccess())
    {
        return Failed("WMS source");
    }
    const auto wms = *bound.GetValue();
    const auto first = Draw(*session, {wms});
    if (!first || !CheckLayer(first, wms, LayerProcessingPath::Direct, false, StatusCode::Ok) || !CheckPixels(first, "p3") || !first->GetMetadata().colorClipped)
    {
        return Failed("WMS Display P3");
    }
    const auto second = Draw(*session, {wms}, true);
    if (!second || !CheckLayer(second, wms, LayerProcessingPath::Direct, false, StatusCode::Ok) || !CheckPixels(second, "p3-refresh") || !CheckPixels(first, "p3"))
    {
        return Failed("WMS Display P3 refresh");
    }
    for (const std::string name : {"gamma16","d50","linear709","linear2020","gray-gamma","untagged16","srgb-priority","palette-p3"})
    {
        const auto source = Tile(*runtime, wms, root, name);
        const auto frame = source ? Draw(*session, {source}) : Frame{};
        if (!frame || !CheckLayer(frame, source, LayerProcessingPath::Warp, name == "untagged16", StatusCode::Ok) || !CheckPixels(frame, name))
        {
            return Failed(name);
        }
    }
    std::vector<Source> mixed{wms};
    for (const std::string name : {"incomplete-gamma","incomplete-chrm","degenerate","hdr-primary","limited","zero-gamma"})
    {
        const auto source = Tile(*runtime, wms, root, name);
        if (!source)
        {
            return Failed(name + " source");
        }
        mixed.push_back(source);
    }
    const auto partial = Draw(*session, mixed);
    if (!partial || partial->GetMetadata().completeness != FrameCompleteness::Partial || !CheckPixels(partial, "p3") || !CheckLayer(partial, wms, LayerProcessingPath::Direct, false, StatusCode::Ok))
    {
        return Failed("partial does not retain valid lower map");
    }
    for (std::size_t index = 1; index < mixed.size(); index++)
    {
        const auto expected = index == 3 || index == 6 ? StatusCode::InvalidImage : StatusCode::UnsupportedInput;
        if (!CheckLayer(partial, mixed[index], LayerProcessingPath::Warp, false, expected))
        {
            return Failed("bad declaration " + std::to_string(index));
        }
    }
    runtime->Close();
    return 0;
}
