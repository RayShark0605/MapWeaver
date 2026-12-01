#include <mapweaver/FrameSnapshot.h>
#include <mapweaver/Runtime.h>
#include <array>
#include <cmath>
#include <cstring>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);

/** 仅使用安装头文件和公开类型。四个非对称采样点覆盖源片边界，不依赖夹具的瓦片计算。 */
int RunXyzConsumer(const std::string& resourceDirectory, const std::string& url, const bool jpeg)
{
    using namespace mapweaver;
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = resourceDirectory;
    const auto runtime = Runtime::Create(options);
    if (!runtime.IsSuccess())
    {
        return 80;
    }
    const auto session = (*runtime.GetValue())->CreateMapSession();
    if (!session.IsSuccess())
    {
        return 81;
    }
    const auto crs = AwaitPublicTask((*session.GetValue())->ResolveCrs({CrsDialect::Authority, "EPSG:3857"})).GetCrs();
    if (!crs.IsSuccess())
    {
        return 82;
    }
    XyzSourceSpec spec;
    spec.crs = *crs.GetValue();
    spec.name = "SDK tiles";
    spec.urlTemplate = url;
    if (jpeg)
    {
        spec.format = "image/jpeg";
    }
    spec.minZoom = 1;
    spec.maxZoom = 1;
    const auto source = (*runtime.GetValue())->CreateLayerSource(spec);
    if (!source.IsSuccess() || (*source.GetValue())->GetKind() != LayerSourceKind::Xyz || (*source.GetValue())->GetWmsSelection() || !(*source.GetValue())->GetDisplayBounds().IsSuccess())
    {
        return 83;
    }
    SceneSpec scene;
    scene.layers.push_back({*source.GetValue(), true, SamplingPolicy::NearestNeighbor});
    scene.view.crs = spec.crs;
    scene.view.displayMapping = *spec.crs->GetDefaultDisplayMapping().GetValue();
    const double step = std::acos(-1.0) * 6378137.0 / 256;
    scene.view.grid = {2, 2, {{-step, step, 0, step, 0, -step}}};
    const auto original = AwaitPublicTask((*session.GetValue())->ApplyScene(scene)).GetFrame();
    const auto refreshed = AwaitPublicTask((*session.GetValue())->Refresh()).GetFrame();
    if (!original.IsSuccess() || !refreshed.IsSuccess())
    {
        return 84;
    }
    (*runtime.GetValue())->Close();
    for (const auto* frame : {original.GetValue(), refreshed.GetValue()})
    {
        const auto pixels = (*frame)->GetPixels(PixelFormat::Rgba8Srgb);
        if (!pixels.IsSuccess() || (*frame)->GetMetadata().completeness != FrameCompleteness::Complete)
        {
            return 85;
        }
        const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
        for (unsigned row = 0; row < 2; row++)
        {
            for (unsigned column = 0; column < 2; column++)
            {
                const auto* pixel = bytes + row * pixels.GetValue()->rowStride + column * 4;
                if (jpeg)
                {
                    const std::array<std::array<int, 3>, 4> colors{{{{24, 38, 59}}, {{170, 50, 42}}, {{53, 177, 85}}, {{194, 177, 60}}}};
                    const auto& color = colors[(2 * row + column + (frame == original.GetValue() ? 0 : 1)) % colors.size()];
                    if (std::abs(pixel[0] - color[0]) > 3 || std::abs(pixel[1] - color[1]) > 3 || std::abs(pixel[2] - color[2]) > 3 || pixel[3] != 255)
                    {
                        return 86;
                    }
                    continue;
                }
                if (pixel[0] != (column ? 160 : 30) || pixel[1] != (row ? 180 : 20) || pixel[2] != (frame == original.GetValue() ? 41 : 42) || pixel[3] != 255)
                {
                    return 86;
                }
            }
        }
    }
    return 0;
}

/** @brief 从移位安装包加载一幅 UTM 区域高清瓦片，核对反行地址、定位、原像元和纯元数据署名。 */
int RunRegionalXyzConsumer(const std::string& resourceDirectory, const std::string& url, const double serviceRatio)
{
    using namespace mapweaver;
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = resourceDirectory;
    const auto runtime = Runtime::Create(options);
    if (!runtime.IsSuccess())
    {
        return 80;
    }
    const auto session = (*runtime.GetValue())->CreateMapSession();
    if (!session.IsSuccess())
    {
        return 81;
    }
    const auto crs = AwaitPublicTask((*session.GetValue())->ResolveCrs({CrsDialect::Authority, "EPSG:32650"})).GetCrs();
    if (!crs.IsSuccess())
    {
        return 82;
    }
    XyzSourceSpec spec;
    spec.name = "Regional UTM";
    spec.urlTemplate = url;
    spec.crs = *crs.GetValue();
    spec.grid.kind = XyzGridKind::Regional;
    spec.grid.origin = {{500000, 4200000}};
    spec.grid.tileHeight = 128;
    spec.grid.levels = {{3, 10, 3, 2, true, {{0, 0, 0, 0}}}, {11, 5, 7, 5}};
    spec.servicePixelRatio = serviceRatio;
    spec.grid.hasDisplayBounds = true;
    spec.grid.displayBounds = {{500000, 4198720, 502560, 4200000}};
    spec.attribution = "© Regional archive <source>";
    spec.attributionUrl = "https://example.invalid/map-terms";
    const auto credited = (*runtime.GetValue())->CreateLayerSource(spec);
    spec.attribution.clear();
    spec.attributionUrl.clear();
    const auto uncredited = (*runtime.GetValue())->CreateLayerSource(spec);
    if (!credited.IsSuccess() || !uncredited.IsSuccess())
    {
        return 83;
    }
    const auto declaration = (*credited.GetValue())->GetXyzSpec();
    const auto extent = (*credited.GetValue())->GetDisplayBounds();
    if (!declaration || declaration->attribution != "© Regional archive <source>" || declaration->attributionUrl != "https://example.invalid/map-terms" || !extent.IsSuccess() || *extent.GetValue() != spec.grid.displayBounds)
    {
        return 83;
    }
    SceneSpec scene;
    scene.layers.push_back({*credited.GetValue(), true, SamplingPolicy::NearestNeighbor});
    scene.view.crs = spec.crs;
    scene.view.displayMapping = *spec.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.displayPixelRatio = 2;
    scene.view.grid = {8, 8, {{501260, 5, 0, 4199380, 0, -5}}};
    const auto original = AwaitPublicTask((*session.GetValue())->ApplyScene(scene)).GetFrame();
    const auto refreshed = AwaitPublicTask((*session.GetValue())->Refresh()).GetFrame();
    scene.layers.front().source = *uncredited.GetValue();
    const auto withoutCredit = AwaitPublicTask((*session.GetValue())->ApplyScene(scene)).GetFrame();
    (*runtime.GetValue())->Close();
    for (const auto* result : {&original, &refreshed, &withoutCredit})
    {
        if (!result->IsSuccess())
        {
            return 84;
        }
        const auto& frame = **result->GetValue();
        const auto& metadata = frame.GetMetadata();
        if (metadata.completeness != FrameCompleteness::Complete || metadata.layers.size() != 1 || !metadata.layers[0].processing || metadata.layers[0].processing->requests.size() != 1)
        {
            return 85;
        }
        const auto& request = metadata.layers[0].processing->requests.front();
        if (!request.hasXyzAddress || request.xyzZoom != 3 || request.xyzColumn != 0 || request.xyzRowFromTop != 0 || request.encodedWidth != static_cast<std::uint32_t>(256 * serviceRatio) || request.encodedHeight != static_cast<std::uint32_t>(128 * serviceRatio) || request.grid.transform != std::array<double, 6>{{500000, 10 / serviceRatio, 0, 4200000, 0, -10 / serviceRatio}})
        {
            return 85;
        }
        const auto pixels = frame.GetPixels(PixelFormat::Rgba8Srgb);
        if (!pixels.IsSuccess())
        {
            return 85;
        }
        const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
        for (unsigned row = 0; row < 8; row++)
        {
            for (unsigned column = 0; column < 8; column++)
            {
                const std::array<std::uint8_t, 4> expected{{static_cast<std::uint8_t>(column < 4 ? 28 : 130), static_cast<std::uint8_t>(row < 4 ? 65 : 165), 91, 255}};
                if (std::memcmp(bytes + row * pixels.GetValue()->rowStride + 4 * column, expected.data(), expected.size()) != 0)
                {
                    return 86;
                }
            }
        }
    }
    return 0;
}
