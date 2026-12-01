#include <mapweaver/Runtime.h>
#include <algorithm>
#include <array>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);

namespace
{
using namespace mapweaver;

struct DimensionCase
{
    const char* layer;
    const char* key;
    const char* value;
    std::uint8_t red;
};

Result<std::shared_ptr<const LayerSource>> BindDimension(Runtime& runtime, const std::shared_ptr<const WmtsSourceSnapshot>& catalog, const DimensionCase& item, const WmtsTileBinding binding)
{
    WmtsLayerSelection selection;
    selection.source = catalog;
    selection.layer = item.layer;
    selection.style = "default";
    selection.format = "image/png";
    selection.matrixSet = "grid";
    selection.binding = binding;
    selection.dimensions.emplace_back(item.key, item.value);
    return runtime.CreateLayerSource(selection);
}

bool CheckFrameAndPoint(MapSession& session, const std::shared_ptr<const LayerSource>& source, const DimensionCase& expected)
{
    const auto& dimensions = source->GetWmtsSelection()->dimensions;
    if (dimensions.size() != 1 || dimensions.front().first != expected.key || dimensions.front().second != expected.value)
    {
        return false;
    }
    SceneSpec scene;
    scene.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
    scene.view.crs = source->GetCrs();
    const auto mapping = scene.view.crs->GetDefaultDisplayMapping();
    if (!mapping.IsSuccess())
    {
        return false;
    }
    scene.view.displayMapping = *mapping.GetValue();
    scene.view.grid = {4, 4, {{0, 1, 0, 4, 0, -1}}};
    const auto rendered = AwaitPublicTask(session.ApplyScene(scene)).GetFrame();
    if (!rendered.IsSuccess())
    {
        return false;
    }
    const auto frame = *rendered.GetValue();
    const auto& metadata = frame->GetMetadata();
    if (metadata.completeness != FrameCompleteness::Complete || metadata.layers.size() != 1 || !metadata.layers[0].processing)
    {
        return false;
    }
    const auto& requests = metadata.layers[0].processing->requests;
    if (requests.size() != 1 || !requests.front().status.IsSuccess() || requests.front().encodedWidth != 4 || requests.front().encodedHeight != 4)
    {
        return false;
    }
    const auto plane = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!plane.IsSuccess() || plane.GetValue()->width != 4 || plane.GetValue()->height != 4)
    {
        return false;
    }
    const std::array<std::uint8_t, 4> color{{expected.red, 32, 61, 255}};
    for (unsigned row = 0; row < 4; row++)
    {
        const auto* line = static_cast<const std::uint8_t*>(plane.GetValue()->data) + row * plane.GetValue()->rowStride;
        for (unsigned column = 0; column < 4; column++)
        {
            if (!std::equal(color.begin(), color.end(), line + 4 * column))
            {
                return false;
            }
        }
    }
    IdentifySpec point;
    point.frame = frame;
    point.instanceId = source->GetInstanceId();
    point.column = 2;
    point.row = 1;
    const auto identified = AwaitPublicTask(session.Identify(point)).GetIdentify();
    if (!identified.IsSuccess() || (*identified.GetValue())->layers.size() != 1)
    {
        return false;
    }
    const auto& records = (*identified.GetValue())->layers[0].records;
    return records.size() == 1 && records.front().id == expected.value;
}
}

int RunWmtsDimensionConsumer(const std::string& directory, const std::string& origin)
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
    WmtsConnectionSpec connection;
    connection.url = origin + "/wmts-dimension-fixture/catalog";
    connection.binding = WmtsCapabilitiesBinding::Document;
    const auto found = AwaitPublicTask(session->DiscoverWmts(connection)).GetWmtsSource();
    if (!found.IsSuccess() || (*found.GetValue())->GetLayers().size() != 2)
    {
        return 3;
    }
    const auto catalog = *found.GetValue();
    const DimensionCase rejected[]{{"runs", "Run", "run/not-declared", 0}, {"time", "Time", "2024-01-02", 0}, {"time", "Time", "2024-01-01/2024-01-09/P2D", 0}};
    const DimensionCase accepted[]{{"runs", "Run", "run/a", 17}, {"time", "Time", "2024-01-05", 103}, {"time", "Time", "current", 199}};
    for (const auto binding : {WmtsTileBinding::Kvp, WmtsTileBinding::Rest})
    {
        for (const auto& item : rejected)
        {
            if (BindDimension(*runtime, catalog, item, binding).GetStatus().GetCode() != StatusCode::InvalidArgument)
            {
                return 4;
            }
        }
        for (const auto& item : accepted)
        {
            const auto layer = BindDimension(*runtime, catalog, item, binding);
            if (!layer.IsSuccess() || !CheckFrameAndPoint(*session, *layer.GetValue(), item))
            {
                return 5;
            }
        }
    }
    runtime->Close();
    return 0;
}
