#include <mapweaver/Runtime.h>
#include <mapweaver/FrameSnapshot.h>
#include <mapweaver/Identify.h>
#include <algorithm>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);

int RunArcGisTokenConsumer(const std::string& directory, const std::string& origin)
{
    using namespace mapweaver;
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = directory;
    const auto created = Runtime::Create(options);
    if (!created.IsSuccess()) { return 120; }
    const auto runtime = *created.GetValue();
    const auto opened = runtime->CreateMapSession();
    if (!opened.IsSuccess()) { return 121; }
    const auto session = *opened.GetValue();
    const auto root = origin + "/arcgis";
    const auto map = root + "/rest/services/City/MapServer";
    std::vector<ResourceAccessScope> scopes;
    for (const auto role : {ServiceRequestRole::Catalog, ServiceRequestRole::Map, ServiceRequestRole::Identify})
    {
        scopes.push_back({map, role, true, false});
    }
    ArcGisTokenRequest issue;
    issue.issuerUrl = origin + "/token-fixture/portal/generateToken";
    issue.kind = ArcGisTokenKind::Portal;
    issue.resourceRoot = origin + "/portal";
    issue.expirationMinutes = 37;
    const auto issued = AwaitPublicTask(session->AcquireArcGisToken(issue, "测试员", "sample +/&=")).GetAuthentication();
    if (!issued.IsSuccess() || (*issued.GetValue())->GetArcGisTokenInfo()->kind != ArcGisTokenKind::Portal) { return 122; }
    ArcGisFederationRequest exchange;
    exchange.portalIssuerUrl = issue.issuerUrl;
    exchange.serverUrl = root;
    exchange.placement = ArcGisTokenPlacement::Query;
    exchange.scopes = scopes;
    const auto server = AwaitPublicTask(session->ExchangeArcGisToken(exchange, *issued.GetValue())).GetAuthentication();
    if (!server.IsSuccess() || !(*server.GetValue())->GetArcGisTokenInfo()->httpsOnly) { return 123; }
    ArcGisTokenInfo supplied;
    supplied.resourceRoot = root;
    const auto manual = runtime->ImportArcGisToken(supplied, scopes, "manual.resource");
    if (!manual.IsSuccess()) { return 124; }
    for (const auto& identity : {*server.GetValue(), *manual.GetValue()})
    {
        const auto catalog = AwaitPublicTask(session->DiscoverArcGis({map, false, identity})).GetArcGisSource();
        if (!catalog.IsSuccess()) { return 125; }
        ArcGisLayerSelection settings;
        settings.source = *catalog.GetValue();
        settings.layerIds = {19};
        const auto layer = runtime->CreateLayerSource(settings);
        if (!layer.IsSuccess()) { return 126; }
        SceneSpec scene;
        scene.view.crs = (*layer.GetValue())->GetCrs();
        scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
        scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
        scene.layers = {{*layer.GetValue(), true, SamplingPolicy::NearestNeighbor}};
        for (unsigned index = 0; index < 2; index++)
        {
            const auto frame = AwaitPublicTask(index == 0 ? session->ApplyScene(scene) : session->Refresh()).GetFrame();
            if (!frame.IsSuccess() || (*frame.GetValue())->GetMetadata().completeness != FrameCompleteness::Complete) { return 127; }
            const auto pixels = (*frame.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
            if (!pixels.IsSuccess() || static_cast<const std::uint8_t*>(pixels.GetValue()->data)[1] != 70) { return 128; }
            if (index == 1)
            {
                IdentifySpec query;
                query.frame = *frame.GetValue();
                query.instanceId = (*layer.GetValue())->GetInstanceId();
                query.column = 6;
                query.row = 4;
                const auto hit = AwaitPublicTask(session->Identify(query)).GetIdentify();
                if (!hit.IsSuccess() || (*hit.GetValue())->layers.front().records.size() != 1) { return 129; }
            }
        }
    }
    (*issued.GetValue())->Revoke();
    return (*server.GetValue())->IsRevoked() && !(*manual.GetValue())->IsRevoked() ? 0 : 130;
}

/** @brief 使用安装版公开接口固定时刻；由地图像元、刷新代和识别属性分别验证，而非仅检查 HTTP 成功。 */
int RunArcGisTimeConsumer(const std::string& directory, const std::string& base)
{
    using namespace mapweaver;
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = directory;
    const auto runtime = Runtime::Create(options);
    if (!runtime.IsSuccess())
    {
        return 131;
    }
    const auto opened = (*runtime.GetValue())->CreateMapSession();
    if (!opened.IsSuccess())
    {
        return 132;
    }
    const auto session = *opened.GetValue();
    for (const bool map : {true, false})
    {
        const std::string path = map ? "/City/MapServer" : "/Raster/Study/ImageServer";
        const auto read = AwaitPublicTask(session->DiscoverArcGis({base + path + "?case=temporal", false})).GetArcGisSource();
        if (!read.IsSuccess() || !(*read.GetValue())->GetTimeInfo().supportsTime)
        {
            return 133;
        }
        ArcGisLayerSelection selected;
        selected.source = *read.GetValue();
        selected.mode = ArcGisRenderMode::DynamicExport;
        selected.hasTimeInstant = true;
        selected.timeUtcMilliseconds = 1577923200000LL;
        if (map)
        {
            selected.layerIds = {19};
        }
        const auto source = (*runtime.GetValue())->CreateLayerSource(selected);
        if (!source.IsSuccess())
        {
            return 134;
        }
        SceneSpec scene;
        scene.layers.push_back({*source.GetValue(), true, SamplingPolicy::NearestNeighbor});
        scene.view.crs = (*source.GetValue())->GetCrs();
        scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
        scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
        for (unsigned generation = 1; generation <= 2; generation++)
        {
            const auto frame = AwaitPublicTask(generation == 1 ? session->ApplyScene(scene) : session->Refresh()).GetFrame();
            if (!frame.IsSuccess() || (*frame.GetValue())->GetMetadata().completeness != FrameCompleteness::Complete)
            {
                return 135;
            }
            const auto pixels = (*frame.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
            if (!pixels.IsSuccess())
            {
                return 136;
            }
            const auto* first = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
            if (first[0] != 20 || first[1] != 95 || first[2] != 90 + generation || first[3] != 255)
            {
                return 137;
            }
            IdentifySpec click;
            click.frame = *frame.GetValue();
            click.column = 6;
            click.row = 4;
            click.instanceId = (*source.GetValue())->GetInstanceId();
            const auto hit = AwaitPublicTask(session->Identify(click)).GetIdentify();
            if (!hit.IsSuccess() || (*hit.GetValue())->layers.size() != 1 || (*hit.GetValue())->layers.front().records.size() != 1)
            {
                return 138;
            }
            const auto& fields = (*hit.GetValue())->layers.front().records.front().fields;
            const auto matches = [map](const IdentifyField& field)
            {
                return field.name == (map ? "period" : "value") && field.value == "day2";
            };
            if (std::none_of(fields.begin(), fields.end(), matches))
            {
                return 139;
            }
        }
    }
    (*runtime.GetValue())->Close();
    return 0;
}
int RunArcGisConsumer(const std::string& directory, const std::string& url)
{
    using namespace mapweaver;
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = directory;
    const auto runtime = Runtime::Create(options);
    if (!runtime.IsSuccess())
    {
        return 95;
    }
    const auto opened = (*runtime.GetValue())->CreateMapSession();
    if (!opened.IsSuccess())
    {
        return 96;
    }
    const auto& session = *opened.GetValue();
    const auto read = [&](const std::string& address) { return AwaitPublicTask(session->DiscoverArcGis({address, false})).GetArcGisSource(); };
    const auto root = read(url);
    if (!root.IsSuccess() || (*root.GetValue())->GetKind() != ArcGisResourceKind::Directory || (*root.GetValue())->GetEntries().size() != 3)
    {
        return 97;
    }
    const auto& entries = (*root.GetValue())->GetEntries();
    const auto folder = read(entries.front().url);
    if (!folder.IsSuccess() || (*folder.GetValue())->GetEntries().size() != 1)
    {
        return 98;
    }
    const auto image = read((*folder.GetValue())->GetEntries().front().url);
    const auto map = read(entries[1].url);
    if (!image.IsSuccess() || !map.IsSuccess())
    {
        return 99;
    }
    std::shared_ptr<const FrameSnapshot> held;
    for (const auto& catalog : {*map.GetValue(), *image.GetValue()})
    {
        ArcGisLayerSelection selection;
        selection.source = catalog;
        const bool mapService = catalog->GetKind() == ArcGisResourceKind::MapServer;
        if (mapService)
        {
            selection.layerIds = {19};
        }
        const auto created = (*runtime.GetValue())->CreateLayerSource(selection);
        if (!created.IsSuccess())
        {
            return 100;
        }
        const auto source = *created.GetValue();
        SceneSpec scene;
        scene.view = {source->GetCrs(), {8, 6, {{10, 1, 0, 50, 0, -1}}}, *source->GetCrs()->GetDefaultDisplayMapping().GetValue()};
        scene.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
        const auto frame = AwaitPublicTask(session->ApplyScene(scene)).GetFrame();
        if (!frame.IsSuccess() || (*frame.GetValue())->GetMetadata().completeness != FrameCompleteness::Complete)
        {
            return 101;
        }
        const auto pixels = (*frame.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
        if (!pixels.IsSuccess())
        {
            return 102;
        }
        const auto* data = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
        if (data[0] != (mapService ? 20 : 30) || data[1] != (mapService ? 70 : 40) || data[3] != 255)
        {
            return 103;
        }
        IdentifySpec click;
        click.frame = *frame.GetValue();
        click.column = 6;
        click.row = 4;
        click.instanceId = source->GetInstanceId();
        const auto result = AwaitPublicTask(session->Identify(click));
        const auto answer = result.GetIdentify();
        if (!result.GetCompletionStatus().IsSuccess() || !answer.IsSuccess() || (*answer.GetValue())->layers.size() != 1)
        {
            return 104;
        }
        const auto& records = (*answer.GetValue())->layers.front().records;
        if (records.size() != (mapService ? 1u : 2u) || records.back().id != (mapService ? "119" : "31"))
        {
            return 105;
        }
        const auto refreshed = AwaitPublicTask(session->Refresh()).GetFrame();
        if (!refreshed.IsSuccess() || (*refreshed.GetValue())->GetMetadata().generation <= click.frame->GetMetadata().generation)
        {
            return 106;
        }
        held = *refreshed.GetValue();
    }
    (*runtime.GetValue())->Close();
    return held && held->GetPixels(PixelFormat::Rgba8Srgb).IsSuccess() ? 0 : 107;
}
