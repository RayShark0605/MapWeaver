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

Source OpenFormat(Runtime& runtime, MapSession& session, const std::string& base, const char* scenario, const std::string& token)
{
    const auto discovered = AwaitPublicTask(session.DiscoverWms({base + "/wms-format-fixture/" + scenario})).GetWmsSource();
    if (!discovered.IsSuccess())
    {
        return {};
    }
    const auto catalog = *discovered.GetValue();
    const auto& layers = catalog->GetLayers();
    const auto named = std::find_if(layers.begin(), layers.end(), [](const WmsLayerInfo& layer)
    {
        return layer.name == "chart";
    });
    if (named == layers.end() || catalog->GetFormats() != std::vector<std::string>{token})
    {
        return {};
    }
    WmsLayerSelection choice;
    choice.source = catalog;
    choice.layerId = named->layerId;
    choice.crsIdentifier = "EPSG:3857";
    // 已知解码器能读并不等于服务声明了这一请求格式。
    choice.format = "image/png";
    if (runtime.CreateLayerSource(choice).IsSuccess())
    {
        return {};
    }
    choice.format = token;
    const auto bound = runtime.CreateLayerSource(choice);
    return bound.IsSuccess() && (*bound.GetValue())->GetFormat() == token ? *bound.GetValue() : Source{};
}

Frame DrawFormats(MapSession& session, const std::vector<Source>& sources, const bool refresh = false)
{
    SceneSpec scene;
    scene.view.crs = sources.front()->GetCrs();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid = {64, 32, {{0, 1, 0, 32, 0, -1}}};
    for (const auto& source : sources)
    {
        scene.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
    }
    const auto result = AwaitPublicTask(refresh ? session.Refresh() : session.ApplyScene(scene)).GetFrame();
    if (!result.IsSuccess())
    {
        std::cerr << "WMS scene failed: " << static_cast<int>(result.GetStatus().GetCode()) << '\n';
        return {};
    }
    return *result.GetValue();
}

bool CheckSamples(const Frame& frame, const bool jpeg)
{
    const auto output = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!output.IsSuccess() || output.GetValue()->width != 64 || output.GetValue()->height != 32 || output.GetValue()->rowStride < 256)
    {
        return false;
    }
    const auto& plane = *output.GetValue();
    const auto row = static_cast<const std::uint8_t*>(plane.data) + 16 * plane.rowStride;
    const std::array<int, 4> left = jpeg ? std::array<int, 4>{{184, 56, 45, 255}} : std::array<int, 4>{{30, 121, 183, 255}};
    const std::array<int, 4> right = jpeg ? std::array<int, 4>{{44, 161, 93, 255}} : std::array<int, 4>{{188, 62, 109, 128}};
    for (std::size_t channel = 0; channel < left.size(); channel++)
    {
        const int tolerance = jpeg && channel != 3 ? 5 : 0;
        if (std::abs(static_cast<int>(row[12 * 4 + channel]) - left[channel]) > tolerance || std::abs(static_cast<int>(row[51 * 4 + channel]) - right[channel]) > tolerance)
        {
            return false;
        }
    }
    return true;
}

bool CheckMapAndQuery(MapSession& session, const Source& source, const Frame& frame, const bool jpeg)
{
    if (!frame || frame->GetMetadata().completeness != FrameCompleteness::Complete || !CheckSamples(frame, jpeg))
    {
        return false;
    }
    IdentifySpec pick;
    pick.frame = frame;
    pick.instanceId = source->GetInstanceId();
    pick.column = 51;
    pick.row = 16;
    const auto response = AwaitPublicTask(session.Identify(pick)).GetIdentify();
    return response.IsSuccess() && (*response.GetValue())->layers.size() == 1 && (*response.GetValue())->layers[0].records.size() == 1 && (*response.GetValue())->layers[0].records[0].id == source->GetFormat() + ":51:16";
}

int Reject(const std::string& scenario)
{
    std::cerr << "WMS vendor output check failed: " << scenario << '\n';
    return 241;
}
}

int RunWmsFormatConsumer(const std::string& directory, const std::string& origin)
{
    using namespace mapweaver;
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = directory;
    const auto created = Runtime::Create(options);
    if (!created.IsSuccess())
    {
        return Reject("runtime");
    }
    const auto runtime = *created.GetValue();
    const auto opened = runtime->CreateMapSession();
    if (!opened.IsSuccess())
    {
        return Reject("session");
    }
    const auto session = *opened.GetValue();
    Source palette;
    struct PositiveCase
    {
        const char* scenario;
        const char* token;
        bool firstJpeg;
        bool mixed;
    };
    for (const auto& entry : {PositiveCase{"palette", "image/png8", false, false}, PositiveCase{"mixed", "image/vnd.jpeg-png", false, true}, PositiveCase{"mixed8", "image/vnd.jpeg-png8", true, true}})
    {
        const auto source = OpenFormat(*runtime, *session, origin, entry.scenario, entry.token);
        if (!source)
        {
            return Reject(std::string(entry.scenario) + " source");
        }
        const auto first = DrawFormats(*session, {source});
        if (!CheckMapAndQuery(*session, source, first, entry.firstJpeg))
        {
            return Reject(std::string(entry.scenario) + " first frame/query");
        }
        if (!entry.mixed)
        {
            palette = source;
        }
        else if (!CheckMapAndQuery(*session, source, DrawFormats(*session, {source}, true), !entry.firstJpeg) || !CheckSamples(first, entry.firstJpeg))
        {
            return Reject(std::string(entry.scenario) + " refreshed frame/query or retained frame");
        }
    }
    struct NegativeCase
    {
        const char* scenario;
        const char* token;
        StatusCode expected;
    };
    for (const auto& entry : {NegativeCase{"png8-jpeg", "image/png8", StatusCode::UnexpectedResponse}, NegativeCase{"mixed-gif", "image/vnd.jpeg-png", StatusCode::UnexpectedResponse}, NegativeCase{"mislabeled", "image/vnd.jpeg-png8", StatusCode::InvalidImage}, NegativeCase{"exception", "image/vnd.jpeg-png", StatusCode::ServiceException}, NegativeCase{"not-a-mime", "image/vnd.jpeg-png8", StatusCode::UnexpectedResponse}})
    {
        const auto source = OpenFormat(*runtime, *session, origin, entry.scenario, entry.token);
        if (!source)
        {
            return Reject(std::string(entry.scenario) + " source");
        }
        const auto partial = DrawFormats(*session, {palette, source});
        if (!partial || partial->GetMetadata().completeness != FrameCompleteness::Partial || !CheckSamples(partial, false))
        {
            return Reject(std::string(entry.scenario) + " lower map");
        }
        const auto& layers = partial->GetMetadata().layers;
        const auto rejected = std::find_if(layers.begin(), layers.end(), [&](const FrameLayerResult& layer)
        {
            return layer.source == source;
        });
        if (rejected == layers.end() || rejected->acquired || !rejected->processing || rejected->processing->requests.size() != 1 || rejected->processing->requests[0].status.GetCode() != entry.expected)
        {
            return Reject(std::string(entry.scenario) + " failure classification");
        }
    }
    // 同一个普通 XYZ 网格只改格式；WMS 选择能力不应变成全协议的图像别名，创建本身不应联网。
    XyzSourceSpec xyz;
    xyz.name = "Independent raster grid";
    xyz.crs = palette->GetCrs();
    xyz.urlTemplate = origin + "/wms-format-fixture/not-requested/{z}/{x}/{y}";
    xyz.format = "image/png";
    if (!runtime->CreateLayerSource(xyz).IsSuccess())
    {
        return Reject("ordinary XYZ PNG source");
    }
    for (const auto token : {"image/png8", "image/vnd.jpeg-png", "image/vnd.jpeg-png8"})
    {
        xyz.format = token;
        if (runtime->CreateLayerSource(xyz).IsSuccess())
        {
            return Reject("WMS-only choice leaked to XYZ");
        }
    }
    runtime->Close();
    return 0;
}
