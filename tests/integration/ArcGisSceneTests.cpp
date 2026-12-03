#include "../support/SceneFixture.h"
#include "arcgis/ArcGisProvider.h"
#include <algorithm>
#include <map>

using namespace mapweaver;
using namespace mapweaver_test;

namespace
{
std::shared_ptr<const ArcGisSourceSnapshot> Discover(SceneFixture& fixture, const std::string& url)
{
    const auto read = fixture.core->session->DiscoverArcGis({url, false});
    REQUIRE(read.IsSuccess());
    const auto outcome = fixture.Await(*read.GetValue());
    INFO(outcome.GetCompletionStatus().GetDiagnostic());
    const auto catalog = outcome.GetArcGisSource();
    REQUIRE(catalog.IsSuccess());
    return *catalog.GetValue();
}
ArcGisLayerSelection Selection(const std::shared_ptr<const ArcGisSourceSnapshot>& catalog, const bool dynamic, const bool sublayer)
{
    ArcGisLayerSelection input;
    input.source = catalog;
    input.mode = dynamic ? ArcGisRenderMode::DynamicExport : ArcGisRenderMode::Automatic;
    if (sublayer)
    {
        input.layerIds = {19};
    }
    return input;
}
SceneSpec SmallScene(SceneFixture& fixture, const std::shared_ptr<const LayerSource>& source)
{
    auto scene = fixture.Scene(source);
    scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
    scene.layers[0].samplingPolicy = SamplingPolicy::NearestNeighbor;
    return scene;
}
std::string FieldValue(const IdentifyRecord& record, const std::string& name)
{
    const auto found = std::find_if(record.fields.begin(), record.fields.end(), [&](const IdentifyField& field) { return field.name == name; });
    REQUIRE(found != record.fields.end());
    return found->value;
}
std::map<std::string, std::string> RecordedQuery(const FixtureClient& server, const std::string& route)
{
    REQUIRE(server.RequestCount(route) == 1);
    auto log = OpenFixtureInput(server.metadata.at("requestLog").get<std::string>());
    std::string line;
    while (std::getline(log, line))
    {
        const auto observed = nlohmann::json::parse(line);
        if (observed.at("route") == route)
        {
            std::map<std::string, std::string> query;
            for (const auto& field : observed.at("query"))
            {
                query.emplace(field.at(0).get<std::string>(), field.at(1).get<std::string>());
            }
            return query;
        }
    }
    return {};
}
}
TEST_CASE("ArcGisDirectoryAndCacheUseRealChildrenLodsAndTileOrder")
{
    SceneFixture fixture;
    const auto root = Discover(fixture, fixture.server.Url("valid", "/arcgis/rest/services?f=pjson&deployment=a%2Bb"));
    REQUIRE(root->GetKind() == ArcGisResourceKind::Directory);
    REQUIRE(root->GetEntries().size() == 3);
    CHECK(root->GetEntries()[2].kind == ArcGisResourceKind::Other);
    CHECK_FALSE(fixture.core->state->CreateLayerSource(Selection(root, false, false)).IsSuccess());
    CHECK(fixture.server.RequestCount("/arcgis/rest/services/Raster") == 0);
    const auto folder = Discover(fixture, root->GetEntries()[0].url);
    REQUIRE(folder->GetEntries().size() == 1);
    CHECK(folder->GetEntries()[0].url.find("/Raster/Raster/") == std::string::npos);
    const auto image = Discover(fixture, folder->GetEntries()[0].url);
    const auto map = Discover(fixture, root->GetEntries()[1].url);
    REQUIRE(map->GetLayers().size() == 2);
    CHECK(map->GetLayers()[1].id == 19);
    CHECK(map->GetLayers()[1].parentId == 4);
    for (const auto& catalog : {map, image})
    {
        REQUIRE(catalog->GetTileInfo().rendered);
        REQUIRE(catalog->GetTileInfo().lods.size() == 2);
        CHECK(catalog->GetTileInfo().lods[1].level == 7);
        const auto source = fixture.core->state->CreateLayerSource(Selection(catalog, false, false));
        REQUIRE(source.IsSuccess());
        CHECK((*source.GetValue())->GetArcGisSelection()->mode == ArcGisRenderMode::CachedTiles);
        auto scene = SmallScene(fixture, *source.GetValue());
        // 两个服务发布相同的物理 LOD，而非 XYZ 的逻辑像素档。显示比例不能偷偷将缓存切到粗一级。
        scene.view.displayPixelRatio = catalog == image ? 2.0 : 1.0;
        const auto frame = fixture.Frame(scene);
        REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
        REQUIRE(frame->GetMetadata().layers[0].processing->requests.size() == 4);
        const auto plane = frame->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(plane.IsSuccess());
        const auto* bytes = static_cast<const std::uint8_t*>(plane.GetValue()->data);
        CHECK(bytes[0] == 30);
        CHECK(bytes[4 * 5] == 65);
        CHECK(bytes[4 * plane.GetValue()->rowStride + 1] == 120);
        CHECK(bytes[2] == (catalog == map ? 65 : 115));
    }
    auto invalid = Selection(map, false, true);
    invalid.mode = ArcGisRenderMode::CachedTiles;
    CHECK_FALSE(fixture.core->state->CreateLayerSource(invalid).IsSuccess());
    const auto data = Discover(fixture, fixture.server.Url("valid", "/arcgis/rest/services/Raster/Elevation/ImageServer"));
    CHECK_FALSE(data->GetTileInfo().rendered);
    CHECK(fixture.core->state->CreateLayerSource(Selection(data, true, false)).IsSuccess());
    CHECK(fixture.server.RequestCount("/arcgis/rest/services/City/MapServer/tile/7/1/0") == 1);
    CHECK(fixture.server.RequestCount("/arcgis/rest/services/Raster/Study/ImageServer/tile/7/1/0") == 1);
}
TEST_CASE("ArcGisTimeInstantsReachOnlyDynamicExportRefreshAndIdentify")
{
    SceneFixture fixture;
    const std::array<const char*, 4> periods{{"default", "epoch", "day2", "day3"}};
    const std::array<std::int64_t, 4> instants{{0, 0, 1577923200000LL, 1578009600000LL}};
    const std::array<std::uint8_t, 4> green{{35, 65, 95, 125}};
    for (const bool map : {true, false})
    {
        const std::string service = map ? "/arcgis/rest/services/City/MapServer" : "/arcgis/rest/services/Raster/Study/ImageServer";
        const auto url = fixture.server.Url("valid", service);
        const auto conflict = fixture.core->session->DiscoverArcGis({url + "?%54iMe=1577923200000", false});
        CHECK_FALSE(conflict.IsSuccess());
        CHECK(fixture.server.RequestCount(service) == 0);
        const auto catalog = Discover(fixture, url + "?case=temporal");
        REQUIRE(catalog->GetTimeInfo().supportsTime);
        CHECK(catalog->GetTimeInfo().hasExtent);
        CHECK(catalog->GetTimeInfo().hasLiveData);
        CHECK(catalog->GetTimeInfo().startUtcMilliseconds == -1000);
        CHECK(catalog->GetTimeInfo().endUtcMilliseconds == 1578009600000LL);
        auto cache = Selection(catalog, false, false);
        cache.hasTimeInstant = true;
        CHECK(fixture.core->state->CreateLayerSource(cache).GetStatus().GetCode() == StatusCode::UnsupportedInput);
        cache.mode = ArcGisRenderMode::CachedTiles;
        CHECK(fixture.core->state->CreateLayerSource(cache).GetStatus().GetCode() == StatusCode::UnsupportedInput);
        auto unavailable = Selection(Discover(fixture, url), true, false);
        CHECK_FALSE(unavailable.source->GetTimeInfo().supportsTime);
        unavailable.hasTimeInstant = true;
        CHECK(fixture.core->state->CreateLayerSource(unavailable).GetStatus().GetCode() == StatusCode::UnsupportedInput);
        CHECK(fixture.server.RequestCount(service + (map ? "/export" : "/exportImage")) == 0);
        for (std::size_t index = 0; index < periods.size(); index++)
        {
            auto selected = Selection(catalog, true, map);
            selected.hasTimeInstant = index != 0;
            selected.timeUtcMilliseconds = instants[index];
            const auto source = fixture.core->state->CreateLayerSource(selected);
            REQUIRE(source.IsSuccess());
            auto frame = fixture.Frame(SmallScene(fixture, *source.GetValue()));
            for (unsigned generation = 0; generation < 2; generation++)
            {
                if (generation != 0)
                {
                    const auto refresh = fixture.core->session->Refresh();
                    REQUIRE(refresh.IsSuccess());
                    const auto refreshed = fixture.Await(*refresh.GetValue()).GetFrame();
                    REQUIRE(refreshed.IsSuccess());
                    frame = *refreshed.GetValue();
                }
                REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
                const auto plane = frame->GetPixels(PixelFormat::Rgba8Srgb);
                REQUIRE(plane.IsSuccess());
                const auto* pixel = static_cast<const std::uint8_t*>(plane.GetValue()->data);
                CHECK(pixel[0] == 20);
                CHECK(pixel[1] == green[index]);
                CHECK(pixel[2] == 90 + (2 * index + generation + 1) % 4);
                IdentifySpec click;
                click.frame = frame;
                click.instanceId = (*source.GetValue())->GetInstanceId();
                click.column = 6;
                click.row = 4;
                const auto started = fixture.core->session->Identify(click);
                REQUIRE(started.IsSuccess());
                const auto reply = fixture.Await(*started.GetValue()).GetIdentify();
                REQUIRE(reply.IsSuccess());
                const auto& layer = (*reply.GetValue())->layers.front();
                REQUIRE(layer.records.size() == 1);
                CHECK(FieldValue(layer.records.front(), map ? "period" : "value") == periods[index]);
            }
        }
        CHECK(fixture.server.RequestCount(service + (map ? "/export" : "/exportImage")) == 8);
        CHECK(fixture.server.RequestCount(service + "/identify") == 8);
        CHECK(fixture.server.RequestCount(service + "/tile/7/0/0") == 0);
    }
}
TEST_CASE("ArcGisRejectsUnusableExportsWithoutFallbackOrOldImage")
{
    SceneFixture fixture;
    const auto url = fixture.server.Url("valid", "/arcgis/rest/services/City/MapServer");
    const auto conflict = fixture.core->session->DiscoverArcGis({url + "?case=conflict", false});
    REQUIRE(conflict.IsSuccess());
    CHECK(fixture.Await(*conflict.GetValue()).GetCompletionStatus().GetCode() == StatusCode::InvalidCrs);
    unsigned expectedExports = 0;
    for (const std::string fault : {"missing-extent", "unknown-sr", "error", "busy", "wrong-size", "omitted-sr"})
    {
        const auto catalog = Discover(fixture, url + "?case=" + fault);
        const auto selected = fixture.core->state->CreateLayerSource(Selection(catalog, true, false));
        REQUIRE(selected.IsSuccess());
        const auto task = fixture.core->session->ApplyScene(SmallScene(fixture, *selected.GetValue()));
        REQUIRE(task.IsSuccess());
        const auto outcome = fixture.Await(*task.GetValue());
        expectedExports++;
        INFO(fault);
        CHECK(fixture.server.RequestCount("/arcgis/rest/services/City/MapServer/export") == expectedExports);
        if (fault == "omitted-sr")
        {
            REQUIRE(outcome.GetFrame().IsSuccess());
            const auto& processing = (*outcome.GetFrame().GetValue())->GetMetadata().layers[0].processing;
            REQUIRE(processing);
            REQUIRE(processing->requests.size() == 1);
            CHECK_FALSE(processing->requests[0].hasExplicitResponseCrs);
            continue;
        }
        REQUIRE_FALSE(outcome.GetFrame().IsSuccess());
        if (fault != "wrong-size")
        {
            CHECK(fixture.server.RequestCount("/arcgis-output/map/" + std::to_string(expectedExports) + "/10/6.png") == 0);
        }
        else
        {
            CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::InvalidImage);
        }
        if (fault == "error")
        {
            CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::ServiceException);
        }
    }
}
TEST_CASE("FourServiceFamiliesShareOneVisibleSceneAndOrdering")
{
    SceneFixture fixture;
    const auto map = Discover(fixture, fixture.server.Url("valid", "/arcgis/rest/services/City/MapServer"));
    const auto arc = fixture.core->state->CreateLayerSource(Selection(map, true, true));
    REQUIRE(arc.IsSuccess());
    auto scene = SmallScene(fixture, *arc.GetValue());
    const auto x = fixture.core->state->CreateLayerSource(XyzSourceSpec{"tiles", fixture.server.Url("valid", "/tiles/{z}/{x}/{y}.png"), scene.view.crs, 18, 18, false});
    REQUIRE(x.IsSuccess());
    const auto wmtsRead = fixture.core->session->DiscoverWmts({fixture.server.Url("valid", "/wmts/shared.xml"), WmtsCapabilitiesBinding::Document, false});
    REQUIRE(wmtsRead.IsSuccess());
    const auto wmts = fixture.Await(*wmtsRead.GetValue()).GetWmtsSource();
    REQUIRE(wmts.IsSuccess());
    const auto tile = fixture.core->state->CreateLayerSource(WmtsLayerSelection{*wmts.GetValue(), "grid", "base", "image/png", "geographic", {}, WmtsTileBinding::Kvp});
    REQUIRE(tile.IsSuccess());
    const auto wms = fixture.Layer("black", "CRS:84");
    scene.layers = {{wms, true, SamplingPolicy::NearestNeighbor}, {*x.GetValue(), true, SamplingPolicy::NearestNeighbor}, {*tile.GetValue(), true, SamplingPolicy::NearestNeighbor}, {*arc.GetValue(), true, SamplingPolicy::NearestNeighbor}};
    const auto all = fixture.Frame(scene);
    REQUIRE(all->GetMetadata().numSucceededLayers == 4);
    REQUIRE(all->GetMetadata().numContributingLayers == 4);
    const auto top = all->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(top.IsSuccess());
    CHECK(static_cast<const std::uint8_t*>(top.GetValue()->data)[1] == 70);
    scene.layers.back().isVisible = false;
    const auto hidden = fixture.Frame(scene);
    REQUIRE(hidden->GetMetadata().numSucceededLayers == 3);
    CHECK(static_cast<const std::uint8_t*>(hidden->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data)[1] == 20);
    CHECK(fixture.server.RequestCount("/arcgis/rest/services/City/MapServer/export") == 1);
}
TEST_CASE("ArcGisDynamicActualExtentIdentifyAndNewHrefAreCoherent")
{
    SceneFixture fixture;
    for (const bool map : {true, false})
    {
        const std::string service = map ? "City/MapServer" : "Raster/Study/ImageServer";
        const auto catalog = Discover(fixture, fixture.server.Url("valid", "/arcgis/rest/services/" + service));
        const auto selection = Selection(catalog, !map, map);
        const auto source = fixture.core->state->CreateLayerSource(selection);
        REQUIRE(source.IsSuccess());
        CHECK((*source.GetValue())->GetArcGisSelection()->mode == ArcGisRenderMode::DynamicExport);
        const auto scene = SmallScene(fixture, *source.GetValue());
        const auto frame = fixture.Frame(scene);
        const auto& read = frame->GetMetadata().layers[0].processing->requests.front();
        CHECK(read.hasExportIntent);
        CHECK(read.hasExplicitResponseCrs);
        CHECK(read.grid.numColumns == 10);
        CHECK(read.grid.transform[0] == 9);
        CHECK(read.exportIntent.numColumns == 8);
        CHECK(frame->GetMetadata().view.grid.transform[0] == 10);
        const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(pixels.IsSuccess());
        const auto* data = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
        CHECK(data[0] == 20); // 实际左边界有哨兵，目标范围左边不是哨兵。
        CHECK(data[7 * 4] == 27);
        CHECK(data[1] == (map ? 70 : 140));
        CHECK(data[2] == 91);
        IdentifySpec point;
        point.frame = frame;
        point.instanceId = (*source.GetValue())->GetInstanceId();
        point.column = 6;
        point.row = 4;
        const auto started = fixture.core->session->Identify(point);
        REQUIRE(started.IsSuccess());
        const auto finished = fixture.Await(*started.GetValue());
        INFO(finished.GetCompletionStatus().GetDiagnostic());
        REQUIRE(finished.GetCompletionStatus().IsSuccess());
        const auto& hit = (*finished.GetIdentify().GetValue())->layers.front();
        CHECK(hit.sourceColumn == 7);
        CHECK(hit.sourceRow == 4);
        REQUIRE(hit.records.size() == (map ? 1u : 2u));
        if (map)
        {
            CHECK(FieldValue(hit.records[0], "坐标") == "16.5,45.5");
            CHECK(FieldValue(hit.records[0], "范围") == "10,44,18,50");
            CHECK(FieldValue(hit.records[0], "显示") == "8,6,96");
            CHECK(FieldValue(hit.records[0], "层") == "all:19");
        }
        else
        {
            CHECK(FieldValue(hit.records[0], "value") == "17, 30");
            CHECK(FieldValue(hit.records[0], "Values") == "[17,30]");
            CHECK(hit.records[1].id == "31");
        }
        const auto refreshed = fixture.core->session->Refresh();
        REQUIRE(refreshed.IsSuccess());
        const auto next = fixture.Await(*refreshed.GetValue()).GetFrame();
        REQUIRE(next.IsSuccess());
        CHECK(static_cast<const std::uint8_t*>((*next.GetValue())->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data)[2] == 92);
        CHECK(data[2] == 91);
        CHECK(fixture.server.RequestCount(map ? "/arcgis-output/map/1/10/6.png" : "/arcgis-output/image/1/10/6.png") == 1);
        CHECK(fixture.server.RequestCount(map ? "/arcgis-output/map/2/10/6.png" : "/arcgis-output/image/2/10/6.png") == 1);
    }
}

TEST_CASE("ArcGisIdentifyUsesFractionalViewport")
{
    SceneFixture fixture;
    const bool mapService = GENERATE(true, false);
    CAPTURE(mapService);
    const std::string service = mapService ? "/arcgis/rest/services/City/MapServer" : "/arcgis/rest/services/Raster/Study/ImageServer";
    const auto catalog = Discover(fixture, fixture.server.Url("valid", service));
    const auto source = fixture.core->state->CreateLayerSource(Selection(catalog, true, mapService));
    REQUIRE(source.IsSuccess());
    auto scene = SmallScene(fixture, *source.GetValue());
    scene.view.grid.transform = {{10, 0.3, 0, 50, 0, -0.35}};
    IdentifySpec click;
    click.column = 6;
    click.row = 4;
    click.instanceId = (*source.GetValue())->GetInstanceId();
    click.frame = fixture.Frame(scene);
    REQUIRE(click.frame->GetMetadata().numContributingLayers == 1);
    const auto& acquired = click.frame->GetMetadata().layers.front().processing->requests.front();
    REQUIRE(acquired.hasExportIntent);
    CHECK(acquired.exportIntent.numColumns == 8);
    CHECK(acquired.exportIntent.numRows == 6);
    CHECK(acquired.exportIntent.transform == scene.view.grid.transform);
    CHECK(acquired.grid.numColumns == 10);
    const auto pixels = click.frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(pixels.IsSuccess());
    CHECK(static_cast<const std::uint8_t*>(pixels.GetValue()->data)[0] == 20);
    const auto task = fixture.core->session->Identify(click);
    REQUIRE(task.IsSuccess());
    const auto outcome = fixture.Await(*task.GetValue());
    INFO(outcome.GetCompletionStatus().GetDiagnostic());
    REQUIRE(outcome.GetCompletionStatus().IsSuccess());
    // 以服务实际接收的出图和点查参数为准，不重用待测规划器的中间状态。
    const auto extent = nlohmann::json::array({10.0, 47.9, 12.4, 50.0});
    const auto exported = RecordedQuery(fixture.server, service + (mapService ? "/export" : "/exportImage"));
    CHECK(exported.at("size") == "8,6");
    CHECK(nlohmann::json::parse("[" + exported.at("bbox") + "]") == extent);
    const auto identified = RecordedQuery(fixture.server, service + "/identify");
    if (mapService)
    {
        const auto point = nlohmann::json::parse("[" + identified.at("geometry") + "]");
        CHECK(point.at(0).get<double>() == Catch::Approx(11.95));
        CHECK(point.at(1).get<double>() == Catch::Approx(48.425));
        CHECK(nlohmann::json::parse("[" + identified.at("mapExtent") + "]") == extent);
        CHECK(identified.at("imageDisplay") == "8,6,96");
    }
    else
    {
        const auto size = nlohmann::json::parse(identified.at("pixelSize"));
        CHECK(size.at("x").get<double>() == 0.3);
        CHECK(size.at("y").get<double>() == 0.35);
        const auto point = nlohmann::json::parse(identified.at("geometry"));
        CHECK(point.at("x").get<double>() == Catch::Approx(11.95));
        CHECK(point.at("y").get<double>() == Catch::Approx(48.425));
    }
    scene.view.grid.transform[2] = 0.1;
    click.frame = fixture.Frame(scene);
    const auto rotated = fixture.core->session->Identify(click);
    REQUIRE(rotated.IsSuccess());
    CHECK(fixture.Await(*rotated.GetValue()).GetCompletionStatus().GetCode() == StatusCode::UnprovenGeometry);
    CHECK(fixture.server.RequestCount(service + "/identify") == 1);
}

TEST_CASE("ArcGisOversizedExportDoesNotHideAnIndependentLayer")
{
    RuntimeOptions options;
    options.budgetLimits.numImageSidePixels = 10;
    SceneFixture fixture(options);
    const auto url = fixture.server.Url("valid", "/arcgis/rest/services/City/MapServer");
    const auto good = fixture.core->state->CreateLayerSource(Selection(Discover(fixture, url), true, false));
    const auto oversized = fixture.core->state->CreateLayerSource(Selection(Discover(fixture, url + "?case=wrong-size"), true, false));
    REQUIRE(good.IsSuccess());
    REQUIRE(oversized.IsSuccess());
    auto scene = SmallScene(fixture, *good.GetValue());
    scene.layers.push_back({*oversized.GetValue(), true, SamplingPolicy::NearestNeighbor});
    for (std::size_t goodIndex = 0; goodIndex < 2; goodIndex++)
    {
        const auto task = fixture.core->session->ApplyScene(scene);
        REQUIRE(task.IsSuccess());
        const auto outcome = fixture.Await(*task.GetValue());
        REQUIRE(outcome.GetCompletionStatus().GetCode() == StatusCode::PartialResult);
        const auto frame = outcome.GetFrame();
        REQUIRE(frame.IsSuccess());
        const auto& metadata = (*frame.GetValue())->GetMetadata();
        CHECK(metadata.numSucceededLayers == 1);
        CHECK(metadata.numContributingLayers == 1);
        CHECK(metadata.layers[goodIndex].acquired);
        CHECK(metadata.layers[1 - goodIndex].status.GetCode() == StatusCode::ResourceExhausted);
        const auto plane = (*frame.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(plane.IsSuccess());
        CHECK(static_cast<const std::uint8_t*>(plane.GetValue()->data)[0] == 20);
        std::swap(scene.layers[0], scene.layers[1]);
    }
    // 两轮次的第 2、3 次导出超出原片上限；都不应读取该次给出的 href。
    CHECK(fixture.server.RequestCount("/arcgis-output/map/2/10/6.png") == 0);
    CHECK(fixture.server.RequestCount("/arcgis-output/map/3/10/6.png") == 0);
    const auto alone = fixture.core->session->ApplyScene(SmallScene(fixture, *oversized.GetValue()));
    REQUIRE(alone.IsSuccess());
    const auto failed = fixture.Await(*alone.GetValue());
    CHECK(failed.GetCompletionStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK_FALSE(failed.GetFrame().IsSuccess());
}

TEST_CASE("ArcGisExportResponseLimitsRemainLocalToTheirSource")
{
    const std::string variant = GENERATE("export-body", "export-gzip", "export-wire", "export-nodes", "export-depth");
    CAPTURE(variant);
    RuntimeOptions options;
    options.budgetLimits.numMetadataBytes = variant == "export-body" || variant == "export-gzip" ? 1024 : 4096;
    options.budgetLimits.numEncodedBodyBytes = variant == "export-wire" ? 1024 : 4096;
    options.budgetLimits.numTraversalNodes = 256;
    options.budgetLimits.numTraversalDepth = 16;
    SceneFixture fixture(options);
    const auto url = fixture.server.Url("valid", "/arcgis/rest/services/City/MapServer");
    const auto good = fixture.core->state->CreateLayerSource(Selection(Discover(fixture, url), true, false));
    const auto limited = fixture.core->state->CreateLayerSource(Selection(Discover(fixture, url + "?case=" + variant), true, false));
    REQUIRE(good.IsSuccess());
    REQUIRE(limited.IsSuccess());
    if (variant == "export-body")
    {
        // 同一份很小的正文没有超过任何单次输入门槛。共享解析账本不能容纳第一批节点，与正文超限区分。
        using namespace mapweaver::detail;
        const std::string text = R"({"width":10,"height":6,"extent":{"xmin":9,"ymin":44,"xmax":19,"ymax":50},"href":"/arcgis-output/limited/10/6.png"})";
        BudgetLedger bodyLedger(8192), parseLedger(10000);
        const auto reserved = bodyLedger.TryReserve(sizeof(HttpBody));
        REQUIRE(reserved.IsSuccess());
        const auto body = std::make_shared<HttpBody>(bodyLedger, *reserved.GetValue());
        REQUIRE(body->Append(reinterpret_cast<const unsigned char*>(text.data()), text.size(), options.budgetLimits.numMetadataBytes).IsSuccess());
        HttpResponse response;
        response.contentType = "application/json";
        response.effectiveUrl = url;
        response.body = body;
        const WorkContext work{std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(10)};
        bool local = true;
        const auto answer = ArcGisProvider::ReadExport(**good.GetValue(), response, {}, parseLedger, work, local);
        CHECK(answer.GetStatus().GetCode() == StatusCode::ResourceExhausted);
        CHECK_FALSE(local);
        CHECK(parseLedger.GetUsedBytes() == 0);
    }
    const auto exportsBefore = fixture.server.RequestCount("/arcgis/rest/services/City/MapServer/export");
    auto scene = SmallScene(fixture, *good.GetValue());
    scene.layers.push_back({*limited.GetValue(), true, SamplingPolicy::NearestNeighbor});
    for (std::size_t goodIndex = 0; goodIndex < 2; goodIndex++)
    {
        const auto applied = fixture.core->session->ApplyScene(scene);
        REQUIRE(applied.IsSuccess());
        const auto outcome = fixture.Await(*applied.GetValue());
        REQUIRE(outcome.GetCompletionStatus().GetCode() == StatusCode::PartialResult);
        const auto frame = outcome.GetFrame();
        REQUIRE(frame.IsSuccess());
        const auto& metadata = (*frame.GetValue())->GetMetadata();
        CHECK(metadata.completeness == FrameCompleteness::Partial);
        CHECK(metadata.numContributingLayers == 1);
        CHECK(metadata.layers[goodIndex].acquired);
        CHECK(metadata.layers[1 - goodIndex].status.GetCode() == StatusCode::ResourceExhausted);
        const auto pixels = (*frame.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(pixels.IsSuccess());
        CHECK(static_cast<const std::uint8_t*>(pixels.GetValue()->data)[0] == 20);
        std::swap(scene.layers[0], scene.layers[1]);
    }
    const auto alone = fixture.core->session->ApplyScene(SmallScene(fixture, *limited.GetValue()));
    REQUIRE(alone.IsSuccess());
    const auto failure = fixture.Await(*alone.GetValue());
    CHECK(failure.GetCompletionStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK_FALSE(failure.GetFrame().IsSuccess());
    CHECK(fixture.server.RequestCount("/arcgis/rest/services/City/MapServer/export") == exportsBefore + 5);
    CHECK(fixture.server.RequestCount("/arcgis-output/limited/10/6.png") == 0);
}
