#include "../support/SceneFixture.h"
#include <mapweaver/Identify.h>

using namespace mapweaver;
using namespace mapweaver_test;

TEST_CASE("IdentifyUsesCurrentRenderedRequest")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("identify");
    const auto frame = fixture.Frame(fixture.Scene(layer));
    IdentifySpec spec;
    spec.frame = frame;
    spec.instanceId = layer->GetInstanceId();
    spec.column = 2;
    spec.row = 1;
    const auto started = fixture.core->session->Identify(spec);
    REQUIRE(started.IsSuccess());
    const auto outcome = fixture.Await(*started.GetValue());
    INFO(outcome.GetCompletionStatus().GetDiagnostic());
    REQUIRE(outcome.GetCompletionStatus().IsSuccess());
    const auto snapshot = *outcome.GetIdentify().GetValue();
    REQUIRE(snapshot->layers.size() == 1);
    const auto& result = snapshot->layers.front();
    CHECK(result.sourceColumn == 2);
    CHECK(result.sourceRow == 1);
    REQUIRE(result.records.size() == 1);
    CHECK(result.records.front().id == "2:1");
    CHECK(fixture.server.RequestCount("/scene/identify/info") == 1);
    CHECK(fixture.server.RequestCount("/scene/identify/map") == 1);
}
namespace
{
TaskOutcome Query(SceneFixture& fixture, const IdentifySpec& spec)
{
    const auto started = fixture.core->session->Identify(spec);
    REQUIRE(started.IsSuccess());
    return fixture.Await(*started.GetValue());
}
}

TEST_CASE("WmsExplicitDimensionsReachMapRefreshAndIdentifyInBothVersions")
{
    SceneFixture fixture;
    for (const std::string kind : {"identify-dimensions", "identify-dimensions-111"})
    {
        const auto path = "/scene/" + kind;
        WmsConnectionSpec connection;
        connection.url = fixture.server.Url("valid", path + "/capabilities");
        const auto started = fixture.core->session->DiscoverWms(connection);
        REQUIRE(started.IsSuccess());
        const auto catalog = fixture.Await(*started.GetValue()).GetWmsSource();
        REQUIRE(catalog.IsSuccess());
        WmsLayerSelection selection;
        selection.source = *catalog.GetValue();
        selection.layerId = 2;
        selection.crsIdentifier = "CRS:84";
        selection.format = "image/png";
        CHECK_FALSE(fixture.core->state->CreateLayerSource(selection).IsSuccess());
        using Choices = std::vector<std::pair<std::string, std::string>>;
        const Choices valid{{"TIME", "2026-01-02"}, {"Scenario", "Run + A"}};
        const std::vector<Choices> invalid{
            {{"time", "2026-01-04"}, {"Scenario", "base"}},
            {{"time", "2026-01-01/2026-01-03/P1D"}, {"Scenario", "base"}},
            {{"time", "2026-01-02"}, {"Scenario", "base,Run + A"}},
            {{"time", "current"}, {"Scenario", "base"}},
            {{"time", "2026-01-02"}, {"Scenario", "base"}, {"TIME", "2026-01-02"}},
            {{"time", "2026-01-02"}, {"Scenario", "base"}, {"unknown", "1"}},
            {{"time", "2026-01-02"}, {"Scenario", "base"}, {"Elevation", "125"}}};
        for (const auto& choices : invalid)
        {
            selection.dimensions = choices;
            CHECK_FALSE(fixture.core->state->CreateLayerSource(selection).IsSuccess());
        }
        CHECK(fixture.server.RequestCount(path + "/map") == 0);
        selection.dimensions = valid;
        const auto created = fixture.core->state->CreateLayerSource(selection);
        REQUIRE(created.IsSuccess());
        const auto layer = *created.GetValue();
        CHECK(layer->GetWmsSelection()->dimensions == valid);
        const auto scene = fixture.Scene(layer);
        const auto checkPixels = [](const std::shared_ptr<const FrameSnapshot>& frame, const unsigned red, const unsigned green, const unsigned blue)
        {
            REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
            const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
            REQUIRE(pixels.IsSuccess());
            const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
            CHECK(bytes[0] == red);
            CHECK(bytes[1] == green);
            CHECK(bytes[2] == blue);
            CHECK(bytes[3] == 255);
        };
        const auto first = fixture.Frame(scene);
        checkPixels(first, 80, 100, 210);
        const auto refresh = fixture.core->session->Refresh();
        REQUIRE(refresh.IsSuccess());
        const auto refreshed = fixture.Await(*refresh.GetValue()).GetFrame();
        REQUIRE(refreshed.IsSuccess());
        checkPixels(*refreshed.GetValue(), 80, 100, 210);
        IdentifySpec spec;
        spec.frame = *refreshed.GetValue();
        spec.instanceId = layer->GetInstanceId();
        spec.column = 2;
        spec.row = 1;
        const auto query = Query(fixture, spec);
        REQUIRE(query.GetCompletionStatus().IsSuccess());
        REQUIRE(query.GetIdentify().GetValue()->get()->layers.front().records.size() == 1);
        CHECK(query.GetIdentify().GetValue()->get()->layers.front().records.front().id == "2:1");
        selection.dimensions = {{"time", "2026-01-03"}, {"Elevation", "150"}, {"Scenario", "base"}};
        const auto alternate = fixture.core->state->CreateLayerSource(selection);
        REQUIRE(alternate.IsSuccess());
        checkPixels(fixture.Frame(fixture.Scene(*alternate.GetValue())), 120, 150, 10);
        checkPixels(first, 80, 100, 210);
        CHECK(fixture.server.RequestCount(path + "/map") == 3);
        CHECK(fixture.server.RequestCount(path + "/info") == 1);
    }
}

TEST_CASE("WmsNearestAndCurrentKeepRequestSeparateFromReportedValues")
{
    SceneFixture fixture;
    WmsConnectionSpec connection;
    connection.url = fixture.server.Url("valid", "/scene/identify-dimensions-nearest/capabilities");
    const auto started = fixture.core->session->DiscoverWms(connection);
    REQUIRE(started.IsSuccess());
    const auto catalog = fixture.Await(*started.GetValue()).GetWmsSource();
    REQUIRE(catalog.IsSuccess());
    WmsLayerSelection selection;
    selection.source = *catalog.GetValue();
    selection.layerId = 2;
    selection.crsIdentifier = "CRS:84";
    selection.format = "image/png";
    selection.dimensions = {{"time", "current"}, {"Elevation", "125"}, {"Scenario", "base"}};
    const auto created = fixture.core->state->CreateLayerSource(selection);
    REQUIRE(created.IsSuccess());
    const auto layer = *created.GetValue();
    const auto frame = fixture.Frame(fixture.Scene(layer));
    REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
    const auto& reports = frame->GetMetadata().layers.front().processing->requests.front().wmsReportedDimensions;
    REQUIRE(reports);
    REQUIRE(reports->size() == 1);
    CHECK(reports->front().name == "Elevation");
    CHECK(reports->front().value == "150");
    CHECK(reports->front().units == "m");
    CHECK(reports->front().usedNearest);
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(pixels.IsSuccess());
    const auto bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
    CHECK(bytes[0] == 120);
    CHECK(bytes[1] == 150);
    CHECK(layer->GetWmsSelection()->dimensions == selection.dimensions);
    IdentifySpec spec;
    spec.frame = frame;
    spec.instanceId = layer->GetInstanceId();
    spec.column = 2;
    spec.row = 1;
    const auto query = Query(fixture, spec);
    REQUIRE(query.GetCompletionStatus().IsSuccess());
    REQUIRE(query.GetIdentify().GetValue()->get()->layers.front().records.size() == 1);
}

TEST_CASE("IdentifyIsolatedCapabilityBudgetAndTransparency")
{
    RuntimeOptions options;
    options.budgetLimits.numMetadataBytes = 8192;
    SceneFixture fixture(options);
    const auto bad = fixture.Layer("identify-ambiguous");
    IdentifySpec spec;
    spec.frame = fixture.Frame(fixture.Scene(bad));
    spec.instanceId = bad->GetInstanceId();
    REQUIRE_FALSE(bad->GetWmsSelection()->source->HasFeatureInfoGet());
    CHECK(Query(fixture, spec).GetCompletionStatus().GetCode() == StatusCode::UnsupportedInput);
    CHECK(fixture.server.RequestCount("/scene/identify-ambiguous/info") == 0);
    const auto transparent = fixture.Layer("identify-transparent");
    spec.frame = fixture.Frame(fixture.Scene(transparent));
    spec.instanceId = transparent->GetInstanceId();
    REQUIRE(static_cast<const std::uint8_t*>(spec.frame->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data)[3] == 0);
    CHECK(Query(fixture, spec).GetCompletionStatus().IsSuccess());
    const auto large = fixture.Layer("identify-large-body");
    spec.frame = fixture.Frame(fixture.Scene(large));
    spec.instanceId = large->GetInstanceId();
    const auto limited = Query(fixture, spec);
    CHECK(limited.GetCompletionStatus().GetCode() == StatusCode::ResourceExhausted);
    REQUIRE(limited.GetIdentify().IsSuccess());
    CHECK((*limited.GetIdentify().GetValue())->layers.front().content == IdentifyContent::Failed);
}

TEST_CASE("IdentifyLegacyAndReorderedAxes")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("identify-111");
    auto scene = fixture.Scene(layer);
    scene.view.grid.numColumns = 2;
    scene.view.grid.numRows = 3;
    scene.view.grid.transform = {{70.0, 0.0, -20.0, 50.0, -15.0, 0.0}};
    IdentifySpec spec;
    spec.frame = fixture.Frame(scene);
    spec.column = 1;
    spec.instanceId = layer->GetInstanceId();
    const auto outcome = Query(fixture, spec);
    INFO(outcome.GetCompletionStatus().GetDiagnostic());
    REQUIRE(outcome.GetCompletionStatus().IsSuccess());
    const auto snapshot = *outcome.GetIdentify().GetValue();
    REQUIRE(snapshot->layers.front().records.front().id == "2:1");
    CHECK(snapshot->layers.front().sourceGrid.numColumns == 3);
    CHECK(layer->GetWmsSelection()->source->GetVersion() == WmsVersion::V111);
    const auto fresh = fixture.Frame(scene);
    CHECK_FALSE(fixture.core->session->Identify(spec).IsSuccess());
    spec.frame = fresh;
    const auto other = *fixture.core->state->CreateMapSession().GetValue();
    CHECK_FALSE(other->Identify(spec).IsSuccess());
    spec.column = fresh->GetMetadata().view.grid.numColumns;
    CHECK_FALSE(fixture.core->session->Identify(spec).IsSuccess());
    CHECK(fixture.server.RequestCount("/scene/identify-111/info") == 1);
}

TEST_CASE("IdentifyMapsWarpToActualSourceTile")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("limited-identify", "CRS:84");
    auto scene = fixture.Scene(layer);
    const auto crs = fixture.core->session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"});
    REQUIRE(crs.IsSuccess());
    scene.view.crs = *fixture.Await(*crs.GetValue()).GetCrs().GetValue();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid.numColumns = 11;
    scene.view.grid.numRows = 9;
    scene.view.grid.transform = {{1113194.9079327357, 55659.7453966368, 0, 4163881.144064293, 0, -55659.7453966368}};
    scene.layers[0].samplingPolicy = SamplingPolicy::NearestNeighbor;
    IdentifySpec spec;
    spec.frame = fixture.Frame(scene);
    REQUIRE(spec.frame->GetMetadata().layers.front().processing->requests.size() > 1);
    spec.instanceId = layer->GetInstanceId();
    spec.column = 8;
    spec.row = 6;
    const auto outcome = Query(fixture, spec);
    INFO(outcome.GetCompletionStatus().GetDiagnostic());
    REQUIRE(outcome.GetCompletionStatus().IsSuccess());
    const auto& result = outcome.GetIdentify().GetValue()->get()->layers.front();
    const auto& target = scene.view.grid.transform;
    const double degrees = 180 / std::acos(-1.0);
    const double longitude = (target[0] + 8.5 * target[1]) / 6378137.0 * degrees;
    const double latitude = std::atan(std::sinh((target[3] + 6.5 * target[5]) / 6378137.0)) * degrees;
    const auto& grid = result.sourceGrid.transform;
    CHECK(result.sourceColumn == std::floor((longitude - grid[0]) / grid[1]));
    CHECK(result.sourceRow == std::floor((latitude - grid[3]) / grid[5]));
    CHECK(result.sourceGrid.numColumns <= 3);
    CHECK(result.records.front().id == std::to_string(result.sourceColumn) + ":" + std::to_string(result.sourceRow));
}

TEST_CASE("IdentifyModesAndLateReplacement")
{
    SceneFixture fixture;
    const auto slow = fixture.Layer("identify-slow");
    const auto hit = fixture.Layer("identify");
    const auto empty = fixture.Layer("identify-empty");
    const auto unavailable = fixture.Layer("black");
    auto scene = fixture.Scene(slow);
    scene.layers.push_back({hit, true});
    scene.layers.push_back({empty, true});
    scene.layers.push_back({unavailable, true});
    IdentifySpec spec;
    spec.frame = fixture.Frame(scene);
    spec.instanceId = slow->GetInstanceId();
    const auto old = fixture.core->session->Identify(spec);
    REQUIRE(old.IsSuccess());
    REQUIRE(WaitFor([&]
                    {
                        return fixture.server.RequestCount("/scene/identify-slow/info") == 1;
                    }));
    spec.mode = IdentifyMode::FirstHit;
    const auto first = Query(fixture, spec);
    REQUIRE(first.GetCompletionStatus().IsSuccess());
    const auto firstHit = *first.GetIdentify().GetValue();
    REQUIRE(firstHit->layers.size() == 2);
    CHECK(firstHit->layers[0].content == IdentifyContent::Empty);
    CHECK(firstHit->layers[1].source == hit);
    CHECK(fixture.Await(*old.GetValue()).GetCompletionStatus().GetCode() == StatusCode::Canceled);
    CHECK(fixture.server.RequestCount("/scene/identify-slow/info") == 1);
    for (const auto mode : {IdentifyMode::AllLayers, IdentifyMode::LayerSelection})
    {
        spec.mode = mode;
        const auto all = Query(fixture, spec);
        REQUIRE(all.GetCompletionStatus().IsSuccess());
        REQUIRE(all.GetIdentify().GetValue()->get()->layers.size() == 3);
        CHECK(all.GetIdentify().GetValue()->get()->layers.back().source == slow);
    }
    CHECK(fixture.server.RequestCount("/scene/black/info") == 0);
    spec.mode = IdentifyMode::CurrentLayer;
    const auto pending = fixture.core->session->Identify(spec);
    REQUIRE(pending.IsSuccess());
    REQUIRE(fixture.core->session->Refresh().IsSuccess());
    CHECK(fixture.Await(*pending.GetValue()).GetCompletionStatus().GetCode() == StatusCode::Canceled);
}
TEST_CASE("IdentifyFormatsAndDiagnostics")
{
    SceneFixture fixture;
    const auto good = fixture.Layer("identify");
    IdentifySpec spec;
    spec.frame = fixture.Frame(fixture.Scene(good));
    spec.instanceId = good->GetInstanceId();
    for (const auto& format : {"application/json", "application/vnd.ogc.gml", "application/vnd.ogc.gml/3.1.1", "text/plain", "text/html"})
    {
        spec.infoFormat = format;
        const auto outcome = Query(fixture, spec);
        REQUIRE(outcome.GetCompletionStatus().IsSuccess());
        const auto snap = *outcome.GetIdentify().GetValue();
        const auto& result = snap->layers.front();
        if (spec.infoFormat == "application/json")
        {
            const auto& fields = result.records.front().fields;
            REQUIRE(fields.size() == 5);
            CHECK(fields[0].value.empty());
            CHECK(fields[0].kind == IdentifyValueKind::Text);
            CHECK(fields[1].value == "9007199254740993");
            CHECK(fields[2].kind == IdentifyValueKind::Null);
            CHECK(fields[3].value == "中文");
            CHECK(fields[4].value == "[true,null]");
        }
        else if (spec.infoFormat.find("gml") != std::string::npos)
        {
            CHECK(result.records.front().fields.front().name == "{urn:fixture}code");
            CHECK(result.records.front().fields.front().value == "002");
        }
        else
        {
            CHECK(result.content == IdentifyContent::Text);
            CHECK(result.text == (spec.infoFormat == "text/plain" ? "pixel=0:0" : "<b>literal only</b>"));
        }
    }
    for (const auto& kind : {"broken", "duplicate", "exception", "html-login", "bad-encoding", "doctype", "unknown"})
    {
        const auto layer = fixture.Layer(std::string("identify-") + kind);
        auto multiple = fixture.Scene(good);
        multiple.layers.push_back({layer, true});
        spec.frame = fixture.Frame(multiple);
        spec.mode = IdentifyMode::AllLayers;
        spec.infoFormat = std::string(kind) == "doctype" ? "application/vnd.ogc.gml" : "application/json";
        const auto outcome = Query(fixture, spec);
        const auto snap = outcome.GetIdentify();
        REQUIRE(snap.IsSuccess());
        const auto& first = (*snap.GetValue())->layers.front();
        if (std::string(kind) == "unknown")
        {
            CHECK(first.content == IdentifyContent::Text);
        }
        else
        {
            CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::PartialResult);
            CHECK(first.content == IdentifyContent::Failed);
            if (std::string(kind) == "exception")
            {
                CHECK(first.status.GetCode() == StatusCode::ServiceException);
            }
        }
        CHECK((*snap.GetValue())->layers.back().content == IdentifyContent::Features);
    }
}
