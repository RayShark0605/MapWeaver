#include <mapweaver/Runtime.h>
#include <mapweaver/Identify.h>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);

int RunWmtsConsumer(const std::string& directory, const std::string& url)
{
    using namespace mapweaver;
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = directory;
    const auto runtime = Runtime::Create(options);
    if (!runtime.IsSuccess())
    {
        return 87;
    }
    const auto opened = (*runtime.GetValue())->CreateMapSession();
    if (!opened.IsSuccess())
    {
        return 88;
    }
    const auto& session = *opened.GetValue();
    const auto catalog = AwaitPublicTask(session->DiscoverWmts({url, WmtsCapabilitiesBinding::Document, false})).GetWmtsSource();
    if (!catalog.IsSuccess())
    {
        return 89;
    }
    WmtsLayerSelection selection;
    selection.source = *catalog.GetValue();
    selection.layer = "grid";
    selection.style = "base";
    selection.format = "image/png";
    selection.matrixSet = "geographic";
    selection.binding = WmtsTileBinding::Rest;
    selection.dimensions.emplace_back("Time", "2020-09-05");
    const auto created = (*runtime.GetValue())->CreateLayerSource(selection);
    if (!created.IsSuccess())
    {
        return 90;
    }
    const auto source = *created.GetValue();
    SceneSpec scene;
    scene.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
    scene.view.crs = source->GetCrs();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
    const auto frame = AwaitPublicTask(session->ApplyScene(scene)).GetFrame();
    if (!frame.IsSuccess() || (*frame.GetValue())->GetMetadata().completeness != FrameCompleteness::Complete)
    {
        return 91;
    }
    IdentifySpec click;
    click.frame = *frame.GetValue();
    click.instanceId = source->GetInstanceId();
    click.column = 6;
    click.row = 4;
    const auto hits = AwaitPublicTask(session->Identify(click)).GetIdentify();
    const auto renewed = AwaitPublicTask(session->Refresh()).GetFrame();
    (*runtime.GetValue())->Close();
    if (!hits.IsSuccess() || !renewed.IsSuccess() || (*hits.GetValue())->layers.size() != 1 || (*hits.GetValue())->layers[0].records.size() != 1 || (*hits.GetValue())->layers[0].records[0].id != "2020-09-05:1:1:2:1")
    {
        return 92;
    }
    const auto pixels = (*renewed.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
    if (!pixels.IsSuccess())
    {
        return 93;
    }
    const auto* pixel = static_cast<const std::uint8_t*>(pixels.GetValue()->data) + pixels.GetValue()->rowStride * 4 + 6 * 4;
    return pixel[0] == 160 && pixel[1] == 180 && pixel[2] == 90 && pixel[3] == 255 ? 0 : 94;
}
