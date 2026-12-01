#include "../support/SceneFixture.h"
#include <algorithm>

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
