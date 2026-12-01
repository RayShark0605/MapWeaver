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
using Sample = std::array<double, 3>;

double SrgbByte(const double linear)
{
    const double bounded = std::max(0.0, std::min(1.0, linear));
    return 255.0 * (bounded < 0.0031308 ? 12.92 * bounded : 1.055 * std::pow(bounded, 1.0 / 2.4) - 0.055);
}
double DecodeByte(const double code)
{
    const auto value = code / 255;
    return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}
class JpegMaps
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
        const auto projection = AwaitPublicTask(session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"})).GetCrs();
        if (!projection.IsSuccess())
        {
            return false;
        }
        crs = *projection.GetValue();
        base = origin + "/jpeg-icc-fixture";
        return true;
    }
    ~JpegMaps()
    {
        if (runtime)
        {
            runtime->Close();
        }
    }
    Source Tile(const std::string& name, const std::uint32_t width, const std::uint32_t height) const
    {
        XyzSourceSpec spec;
        spec.urlTemplate = base + "/xyz/{z}/{x}/{y}/" + name + ".jpg";
        spec.crs = crs;
        spec.name = name;
        spec.format = "image/jpeg";
        spec.grid.kind = XyzGridKind::Regional;
        spec.grid.origin = {{0, static_cast<double>(height)}};
        spec.grid.tileWidth = width;
        spec.grid.tileHeight = height;
        spec.grid.levels = {{0, 1, 1, 1}};
        spec.grid.hasDisplayBounds = true;
        spec.grid.displayBounds = {{0, 0, static_cast<double>(width), static_cast<double>(height)}};
        const auto bound = runtime->CreateLayerSource(spec);
        return bound.IsSuccess() ? *bound.GetValue() : Source{};
    }
    Frame Draw(const std::vector<Source>& sources, const std::uint32_t width, const std::uint32_t height) const
    {
        SceneSpec scene;
        scene.view.crs = crs;
        scene.view.displayMapping = *crs->GetDefaultDisplayMapping().GetValue();
        scene.view.grid = {width, height, {{0, 1, 0, static_cast<double>(height), 0, -1}}};
        scene.outputs.rgbaFloat32 = true;
        for (const auto& source : sources)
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
bool TileState(const Frame& frame, const Source& source, const bool icc, const int orientation, const StatusCode status)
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
    const bool success = status == StatusCode::Ok;
    if (found == layers.end() || !found->processing || found->processing->requests.size() != 1 || found->acquired != success || found->containsStaticPreview)
    {
        return false;
    }
    const auto& request = found->processing->requests.front();
    if (!request.hasXyzAddress || request.xyzZoom != 0 || request.xyzColumn != 0 || request.xyzRowFromTop != 0 || request.isStaticPreview || request.usedIccProfile != icc || request.exifOrientation != orientation || request.status.GetCode() != status)
    {
        std::cerr << "JPEG ICC tile metadata or status differs" << std::endl;
        return false;
    }
    return !success || (found->assumedSrgb != icc && request.encodedWidth == source->GetXyzSpec()->grid.tileWidth && request.encodedHeight == source->GetXyzSpec()->grid.tileHeight);
}
bool Pixel(const Frame& frame, const std::uint32_t x, const std::uint32_t y, const Sample& expected)
{
    const auto linear = frame->GetPixels(PixelFormat::RgbaFloat32LinearPremultiplied);
    const auto display = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!linear.IsSuccess() || !display.IsSuccess() || x >= linear.GetValue()->width || y >= linear.GetValue()->height || x >= display.GetValue()->width || y >= display.GetValue()->height)
    {
        return false;
    }
    std::array<float, 4> values{};
    std::memcpy(values.data(), static_cast<const std::uint8_t*>(linear.GetValue()->data) + linear.GetValue()->rowStride * y + 16 * x, sizeof(values));
    const auto encoded = static_cast<const std::uint8_t*>(display.GetValue()->data) + display.GetValue()->rowStride * y + 4 * x;
    for (std::size_t index = 0; index < expected.size(); index++)
    {
        if (std::abs(values[index] - expected[index]) > 0.010 || std::abs(encoded[index] - SrgbByte(expected[index])) > 4)
        {
            std::cerr << "JPEG ICC map sample differs at " << x << ',' << y << " channel=" << index << " linear=" << values[index] << std::endl;
            return false;
        }
    }
    return values[3] == 1.0f && encoded[3] == 255;
}
bool Good(const Frame& frame, const Source& source, const bool icc, const int orientation, const bool clipping)
{
    return frame && frame->GetMetadata().completeness == FrameCompleteness::Complete && frame->GetMetadata().colorClipped == clipping && TileState(frame, source, icc, orientation, StatusCode::Ok);
}
} // namespace

int RunJpegIccConsumer(const std::string& directory, const std::string& origin)
{
    using namespace mapweaver;
    JpegMaps maps;
    if (!maps.Open(directory, origin))
    {
        return 239;
    }
    const auto color = maps.Tile("color", 32, 16);
    const auto wide = maps.Draw({color}, 32, 16);
    const auto oriented = maps.Refresh();
    const auto untagged = maps.Refresh();
    const Sample untaggedSample{{DecodeByte(23), DecodeByte(38), DecodeByte(59)}};
    if (!Good(wide, color, true, 0, true) || !Pixel(wide, 5, 5, {{1.22494, -0.04206, -0.01964}}) || !Pixel(wide, 20, 5, {{96.0 / 255, 96.0 / 255, 96.0 / 255}}))
    {
        return 240;
    }
    if (!oriented || oriented->GetMetadata().completeness != FrameCompleteness::Complete || !TileState(oriented, color, true, 6, StatusCode::Ok) || !Pixel(oriented, 5, 5, {{.076964, .151494, .232008}}) || !Pixel(oriented, 20, 5, {{.777324, .176121, .152303}}))
    {
        return 241;
    }
    if (!Good(untagged, color, false, 0, false) || !Pixel(untagged, 5, 5, untaggedSample))
    {
        return 242;
    }
    const auto gray = maps.Tile("gray", 4, 3);
    const auto grayscale = maps.Draw({gray}, 4, 3);
    const Sample gray119{{119.0 / 255, 119.0 / 255, 119.0 / 255}};
    if (!Good(grayscale, gray, true, 0, false) || !Pixel(grayscale, 2, 1, gray119))
    {
        return 243;
    }
    const auto native = maps.Tile("native", 32, 24);
    const auto nativeTagged = maps.Draw({native}, 32, 24);
    const auto nativeUntagged = maps.Refresh();
    const Sample untagged119{{DecodeByte(119), DecodeByte(119), DecodeByte(119)}};
    if (!Good(nativeTagged, native, true, 0, false) || !Pixel(nativeTagged, 16, 12, gray119) || !Good(nativeUntagged, native, false, 0, false) || !Pixel(nativeUntagged, 16, 12, untagged119))
    {
        return 244;
    }
    const auto lower = maps.Tile("reference", 32, 16);
    for (const std::string bad : {"invalid", "twelve-bit"})
    {
        const auto rejected = maps.Tile(bad, 32, 16);
        const auto partial = maps.Draw({lower, rejected}, 32, 16);
        const auto reason = bad == "invalid" ? StatusCode::InvalidImage : StatusCode::UnsupportedInput;
        if (!partial || partial->GetMetadata().completeness != FrameCompleteness::Partial || !TileState(partial, lower, false, 0, StatusCode::Ok) || !TileState(partial, rejected, false, 0, reason) || !Pixel(partial, 5, 5, untaggedSample))
        {
            return 245;
        }
    }
    return 0;
}
