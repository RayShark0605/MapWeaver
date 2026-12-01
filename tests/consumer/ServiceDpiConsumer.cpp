#include <mapweaver/Runtime.h>
#include <algorithm>
#include <iostream>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);
int RunWmtsConsumer(const std::string& directory, const std::string& url);
int RunXyzConsumer(const std::string& directory, const std::string& url, bool jpeg);

namespace
{
using namespace mapweaver;
bool CheckDpiMap(MapSession& session, const std::shared_ptr<const LayerSource>& source, const int expected, const bool refresh = false)
{
    const bool wms = source->GetWmsSelection() != nullptr;
    SceneSpec scene;
    scene.view.crs = source->GetCrs();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid = wms ? PixelGrid{3, 2, {{10, 20, 0, 50, 0, -15}}} : PixelGrid{8, 6, {{10, 1, 0, 50, 0, -1}}};
    scene.view.displayPixelRatio = 2;
    scene.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
    const auto frame = AwaitPublicTask(refresh ? session.Refresh() : session.ApplyScene(scene)).GetFrame();
    if (!frame.IsSuccess() || (*frame.GetValue())->GetMetadata().completeness != FrameCompleteness::Complete)
    {
        return false;
    }
    const auto plane = (*frame.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
    if (!plane.IsSuccess() || plane.GetValue()->width != scene.view.grid.numColumns || plane.GetValue()->height != scene.view.grid.numRows || static_cast<const unsigned char*>(plane.GetValue()->data)[1] != (expected ? expected : 33))
    {
        return false;
    }
    IdentifySpec click;
    click.frame = *frame.GetValue();
    click.instanceId = source->GetInstanceId();
    click.column = 1;
    click.row = 1;
    const auto reply = AwaitPublicTask(session.Identify(click)).GetIdentify();
    if (!reply.IsSuccess() || (*reply.GetValue())->layers.size() != 1 || (*reply.GetValue())->layers.front().records.size() != 1)
    {
        return false;
    }
    const auto value = wms ? (expected ? "dpi:" + std::to_string(expected) : "none") : std::to_string(expected);
    const auto& fields = (*reply.GetValue())->layers.front().records.front().fields;
    return std::any_of(fields.begin(), fields.end(), [&](const IdentifyField& field)
                       {
                           return field.name == "serviceDpi" && field.value == value;
                       });
}
} // namespace

int RunServiceDpiConsumer(const std::string& directory, const std::string& base)
{
    using namespace mapweaver;
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = directory;
    const auto created = Runtime::Create(options);
    if (!created.IsSuccess())
    {
        return 170;
    }
    const auto runtime = *created.GetValue();
    const auto opened = runtime->CreateMapSession();
    if (!opened.IsSuccess())
    {
        return 171;
    }
    const auto session = *opened.GetValue();
    WmsConnectionSpec connection;
    connection.defaultGeoServerDpi = 144;
    for (const auto& kind : {std::string("identify-dpi"), std::string("identify-dpi-fixed"), std::string("identify-dpi-conflict"), std::string("identify-dpi-duplicate")})
    {
        connection.url = base + "/scene/" + kind + "/capabilities";
        const auto catalog = AwaitPublicTask(session->DiscoverWms(connection)).GetWmsSource();
        if (!catalog.IsSuccess())
        {
            return 172;
        }
        WmsLayerSelection selection;
        selection.source = *catalog.GetValue();
        selection.format = "image/png";
        selection.layerId = 2;
        selection.crsIdentifier = "CRS:84";
        const auto initial = runtime->CreateLayerSource(selection);
        if (!initial.IsSuccess() || (*initial.GetValue())->GetWmsSelection()->geoServerDpi != 144)
        {
            return 173;
        }
        if (kind == "identify-dpi-conflict" || kind == "identify-dpi-duplicate")
        {
            SceneSpec scene;
            scene.view.crs = (*initial.GetValue())->GetCrs();
            scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
            scene.view.grid = {3, 2, {{10, 20, 0, 50, 0, -15}}};
            scene.layers.push_back({*initial.GetValue(), true});
            const auto submitted = session->ApplyScene(scene);
            if (!submitted.IsSuccess())
            {
                if (submitted.GetStatus().GetCode() != StatusCode::InvalidArgument)
                {
                    return 174;
                }
                continue;
            }
            const auto result = AwaitPublicTask(submitted);
            const auto frame = result.GetFrame();
            const auto& status = frame.IsSuccess() ? (*frame.GetValue())->GetMetadata().layers.front().status : result.GetCompletionStatus();
            if (status.GetCode() != StatusCode::InvalidArgument)
            {
                std::cerr << "DPI conflict scene status: " << static_cast<int>(status.GetCode()) << " " << status.GetDiagnostic() << std::endl;
                return 174;
            }
            continue;
        }
        if (!CheckDpiMap(*session, *initial.GetValue(), 144))
        {
            return 175;
        }
        if (kind == "identify-dpi")
        {
            for (const int value : {192, 0})
            {
                selection.geoServerDpi = value;
                const auto changed = runtime->CreateLayerSource(selection);
                if (!changed.IsSuccess() || (*changed.GetValue())->GetWmsSelection()->geoServerDpi != value || !CheckDpiMap(*session, *changed.GetValue(), value))
                {
                    return 176;
                }
            }
            selection.geoServerDpi = -2;
            if (runtime->CreateLayerSource(selection).IsSuccess() || !CheckDpiMap(*session, *initial.GetValue(), 144) || !CheckDpiMap(*session, *initial.GetValue(), 144, true))
            {
                return 177;
            }
        }
    }
    ArcGisConnectionSpec arc;
    arc.url = base + "/arcgis/rest/services/City/MapServer?case=dpi";
    arc.defaultMapDpi = 144;
    const auto catalog = AwaitPublicTask(session->DiscoverArcGis(arc)).GetArcGisSource();
    if (!catalog.IsSuccess())
    {
        return 178;
    }
    ArcGisLayerSelection chosen;
    chosen.source = *catalog.GetValue();
    chosen.mode = ArcGisRenderMode::DynamicExport;
    chosen.layerIds = {19};
    for (const int value : {0, 192, 96})
    {
        chosen.mapDpi = static_cast<std::uint32_t>(value);
        const auto source = runtime->CreateLayerSource(chosen);
        const int expected = value ? value : 144;
        if (!source.IsSuccess() || (*source.GetValue())->GetArcGisSelection()->mapDpi != static_cast<std::uint32_t>(expected) || !CheckDpiMap(*session, *source.GetValue(), expected))
        {
            return 179;
        }
    }
    // MapServer 缓存读实际瓦片；ImageServer 是像元服务。即使上层连接保存了制图 DPI 也不能传错操作。
    for (const bool image : {false, true})
    {
        arc.url = base + (image ? "/arcgis/rest/services/Raster/Study/ImageServer?case=dpi" : "/arcgis/rest/services/City/MapServer?case=dpi");
        const auto read = AwaitPublicTask(session->DiscoverArcGis(arc)).GetArcGisSource();
        if (!read.IsSuccess())
        {
            return 180;
        }
        ArcGisLayerSelection choice;
        choice.source = *read.GetValue();
        choice.mode = image ? ArcGisRenderMode::DynamicExport : ArcGisRenderMode::CachedTiles;
        const auto source = runtime->CreateLayerSource(choice);
        if (!source.IsSuccess() || (image && (*source.GetValue())->GetArcGisSelection()->mapDpi != 0))
        {
            return 181;
        }
        SceneSpec scene;
        scene.view.crs = (*source.GetValue())->GetCrs();
        scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
        scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
        scene.layers.push_back({*source.GetValue(), true});
        const auto frame = AwaitPublicTask(session->ApplyScene(scene)).GetFrame();
        if (!frame.IsSuccess() || (*frame.GetValue())->GetMetadata().completeness != FrameCompleteness::Complete)
        {
            return 182;
        }
        if (image)
        {
            IdentifySpec click;
            click.frame = *frame.GetValue();
            click.column = 2;
            click.row = 1;
            click.instanceId = (*source.GetValue())->GetInstanceId();
            const auto result = AwaitPublicTask(session->Identify(click)).GetIdentify();
            if (!result.IsSuccess() || (*result.GetValue())->layers.empty() || (*result.GetValue())->layers[0].records.empty())
            {
                return 183;
            }
        }
    }
    if (RunWmtsConsumer(directory, base + "/wmts/grid.xml") != 0 || RunXyzConsumer(directory, base + "/tiles/{z}/{x}/{y}.png", false) != 0)
    {
        return 184;
    }
    return 0;
}
