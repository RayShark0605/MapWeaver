#include "../support/SceneFixture.h"
#include <cmath>

using namespace mapweaver;
using namespace mapweaver_test;

TEST_CASE("WmtsAmbiguousIdentifiersDoNotOverrideIndependentBindings")
{
    SceneFixture fixture;
    WmtsConnectionSpec connection;
    connection.binding = WmtsCapabilitiesBinding::Document;
    connection.url = fixture.server.Url("valid", "/wmts/ambiguous.xml");
    const auto discovery = fixture.core->session->DiscoverWmts(connection);
    REQUIRE(discovery.IsSuccess());
    const auto catalog = fixture.Await(*discovery.GetValue()).GetWmtsSource();
    REQUIRE(catalog.IsSuccess());
    WmtsLayerSelection selection;
    selection.source = *catalog.GetValue();
    selection.style = "base";
    selection.format = "image/png";
    selection.matrixSet = "geographic";
    const auto& layers = selection.source->GetLayers();
    const auto& matrixSets = selection.source->GetMatrixSets();
    REQUIRE(layers.size() == 5);
    REQUIRE(matrixSets.size() == 3);
    for (const auto& layer : layers)
    {
        if (layer.identifier == "conflict-layer")
        {
            CHECK(layer.status.GetCode() == StatusCode::InvalidCapabilities);
        }
        if (layer.identifier == "link-user")
        {
            REQUIRE(layer.links.size() == 2);
            for (const auto& link : layer.links)
            {
                CHECK(link.status.GetCode() == StatusCode::InvalidCapabilities);
            }
        }
    }
    for (const auto& matrixSet : matrixSets)
    {
        if (matrixSet.identifier == "conflict-set")
        {
            CHECK(matrixSet.status.GetCode() == StatusCode::InvalidCapabilities);
        }
    }
    for (const auto* layer : {"conflict-layer", "set-user", "link-user"})
    {
        CAPTURE(layer);
        selection.layer = layer;
        selection.matrixSet = selection.layer == "set-user" ? "conflict-set" : "geographic";
        CHECK(selection.source->GetEligibleResourceTemplates(selection, WmtsResourceKind::Tile, "image/png").empty());
        CHECK(selection.source->GetEligibleResourceTemplates(selection, WmtsResourceKind::FeatureInfo, "application/json").empty());
        for (const auto binding : {WmtsTileBinding::Kvp, WmtsTileBinding::Rest})
        {
            selection.binding = binding;
            CHECK_FALSE(fixture.core->state->CreateLayerSource(selection).IsSuccess());
        }
    }
    selection.layer = "grid";
    selection.matrixSet = "geographic";
    selection.binding = WmtsTileBinding::Rest;
    REQUIRE(selection.source->GetEligibleResourceTemplates(selection, WmtsResourceKind::Tile, selection.format).size() == 1);
    const auto bound = fixture.core->state->CreateLayerSource(selection);
    REQUIRE(bound.IsSuccess());
    auto scene = fixture.Scene(*bound.GetValue());
    scene.layers.front().samplingPolicy = SamplingPolicy::NearestNeighbor;
    scene.view.grid = {4, 3, {{10, 1, 0, 50, 0, -1}}};
    const auto frame = fixture.Frame(scene);
    CHECK(frame->GetMetadata().completeness == FrameCompleteness::Complete);
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(pixels.IsSuccess());
    const auto* pixel = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
    CHECK(pixel[0] == 30);
    CHECK(pixel[1] == 20);
    CHECK(pixel[2] == 40);
    CHECK(pixel[3] == 255);
    IdentifySpec click;
    click.frame = frame;
    click.instanceId = (*bound.GetValue())->GetInstanceId();
    click.column = 1;
    click.row = 2;
    const auto queried = fixture.core->session->Identify(click);
    REQUIRE(queried.IsSuccess());
    const auto answer = fixture.Await(*queried.GetValue()).GetIdentify();
    REQUIRE(answer.IsSuccess());
    REQUIRE((*answer.GetValue())->layers.size() == 1);
    REQUIRE((*answer.GetValue())->layers.front().records.size() == 1);
    CHECK((*answer.GetValue())->layers.front().records.front().id == "2020-07-04:0:0:1:2");
}

TEST_CASE("WmtsRequestConflictPreservesIndependentMapLayers")
{
    SceneFixture fixture;
    WmtsConnectionSpec connection;
    connection.binding = WmtsCapabilitiesBinding::Document;
    connection.url = fixture.server.Url("valid", "/wmts/fixed-date.xml");
    const auto discovered = fixture.core->session->DiscoverWmts(connection);
    REQUIRE(discovered.IsSuccess());
    const auto catalog = fixture.Await(*discovered.GetValue()).GetWmtsSource();
    REQUIRE(catalog.IsSuccess());
    WmtsLayerSelection selection;
    selection.source = *catalog.GetValue();
    selection.layer = "grid";
    selection.style = "base";
    selection.format = "image/png";
    selection.matrixSet = "geographic";
    selection.binding = WmtsTileBinding::Kvp;
    selection.dimensions.emplace_back("Time", "2020-09-05");
    const auto conflicted = fixture.core->state->CreateLayerSource(selection);
    REQUIRE(conflicted.IsSuccess());
    const auto base = fixture.Layer("blue");
    auto scene = fixture.Scene(base);
    scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
    scene.layers.push_back({*conflicted.GetValue(), true, SamplingPolicy::NearestNeighbor});

    for (std::size_t baseIndex = 0; baseIndex < 2; baseIndex++)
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
        REQUIRE(metadata.layers.size() == 2);
        CHECK(metadata.layers[baseIndex].acquired);
        const auto& failed = metadata.layers[1 - baseIndex];
        CHECK_FALSE(failed.acquired);
        CHECK(failed.status.GetCode() == StatusCode::InvalidArgument);
        REQUIRE(failed.processing);
        REQUIRE(failed.processing->requests.size() == 4);
        for (const auto& tile : failed.processing->requests)
        {
            CHECK(tile.status.GetCode() == StatusCode::InvalidArgument);
        }
        const auto pixels = (*frame.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(pixels.IsSuccess());
        const auto* firstPixel = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
        CHECK(firstPixel[0] == 0);
        CHECK(firstPixel[2] == 255);
        CHECK(firstPixel[3] == 255);
        std::swap(scene.layers[0], scene.layers[1]);
    }
    scene.layers.erase(scene.layers.begin());
    const auto onlyConflicted = fixture.core->session->ApplyScene(scene);
    REQUIRE(onlyConflicted.IsSuccess());
    const auto failure = fixture.Await(*onlyConflicted.GetValue());
    CHECK(failure.GetCompletionStatus().GetCode() == StatusCode::InvalidArgument);
    CHECK_FALSE(failure.GetFrame().IsSuccess());
    CHECK(fixture.server.RequestCount("/wmts/tile") == 0);
    CHECK(fixture.server.RequestCount("/scene/blue/map") == 2);
}

TEST_CASE("WmtsExplicitDocumentLocalBoundsAndFailedTileIdentification")
{
    SceneFixture fixture;
    for (const bool missingTile : {false, true})
    {
        WmtsConnectionSpec connection;
        connection.binding = WmtsCapabilitiesBinding::Document;
        connection.url = fixture.server.Url("valid", missingTile ? "/wmts/missing.xml" : "/wmts/local.xml");
        const auto started = fixture.core->session->DiscoverWmts(connection);
        REQUIRE(started.IsSuccess());
        const auto catalog = fixture.Await(*started.GetValue()).GetWmtsSource();
        REQUIRE(catalog.IsSuccess());
        WmtsLayerSelection selection;
        selection.source = *catalog.GetValue();
        selection.layer = "grid";
        selection.style = "base";
        selection.format = "image/png";
        selection.matrixSet = "geographic";
        if (!missingTile)
        {
            CHECK_FALSE(fixture.core->state->CreateLayerSource(selection).IsSuccess());
            selection.dimensions.emplace_back("Time", "2020-09-05");
        }
        const auto created = fixture.core->state->CreateLayerSource(selection);
        REQUIRE(created.IsSuccess());
        const auto source = *created.GetValue();
        if (!missingTile)
        {
            REQUIRE(source->GetDisplayBounds().IsSuccess());
            const auto bounds = *source->GetDisplayBounds().GetValue();
            CHECK(bounds == std::array<double, 4>{{11, 45, 16, 49}});
            continue;
        }
        auto scene = fixture.Scene(source);
        scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
        const auto frame = fixture.Frame(scene);
        REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Partial);
        IdentifySpec click;
        click.frame = frame;
        click.instanceId = source->GetInstanceId();
        click.column = 6;
        click.row = 4;
        const auto result = fixture.core->session->Identify(click);
        REQUIRE(result.IsSuccess());
        CHECK_FALSE(fixture.Await(*result.GetValue()).GetCompletionStatus().IsSuccess());
        CHECK(fixture.server.RequestCount("/wmts/info") == 0);
    }
}

TEST_CASE("WmtsUsesAdvertisedMatrixLimitsBindingsAndTilePixel")
{
    SceneFixture fixture;
    WmtsConnectionSpec connection;
    connection.url = fixture.server.Url("valid", "/wmts/service?service=WMTS&request=GetCapabilities");
    const auto started = fixture.core->session->DiscoverWmts(connection);
    REQUIRE(started.IsSuccess());
    const auto catalog = fixture.Await(*started.GetValue()).GetWmtsSource();
    INFO(catalog.GetStatus().GetDiagnostic());
    REQUIRE(catalog.IsSuccess());
    REQUIRE((*catalog.GetValue())->GetLayers().size() == 1);
    REQUIRE((*catalog.GetValue())->GetMatrixSets().size() == 1);
    const auto& matrixSet = (*catalog.GetValue())->GetMatrixSets().front();
    REQUIRE(matrixSet.status.IsSuccess());
    CHECK(matrixSet.matrices.front().identifier == "level:A");
    CHECK(matrixSet.matrices.front().matrixWidth == 3);
    for (const auto binding : {WmtsTileBinding::Kvp, WmtsTileBinding::Rest})
    {
        WmtsLayerSelection selection;
        selection.source = *catalog.GetValue();
        selection.layer = "grid";
        selection.style = "base";
        selection.format = "image/png";
        selection.matrixSet = "geographic";
        selection.binding = binding;
        if (binding == WmtsTileBinding::Rest)
        {
            selection.dimensions.emplace_back("Time", "2020-09-05");
        }
        const auto created = fixture.core->state->CreateLayerSource(selection);
        INFO(created.GetStatus().GetDiagnostic());
        REQUIRE(created.IsSuccess());
        const auto layer = *created.GetValue();
        CHECK(layer->GetKind() == LayerSourceKind::Wmts);
        REQUIRE(layer->GetDisplayBounds().IsSuccess());
        const auto extent = *layer->GetDisplayBounds().GetValue();
        CHECK(std::abs(extent[0] - 10.0) < 1e-7);
        CHECK(std::abs(extent[1] - 44.0) < 1e-7);
        CHECK(std::abs(extent[2] - 18.0) < 1e-7);
        auto scene = fixture.Scene(layer);
        scene.layers.front().samplingPolicy = SamplingPolicy::NearestNeighbor;
        scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
        const auto frame = fixture.Frame(scene);
        REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
        const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(pixels.IsSuccess());
        const auto* pixel = static_cast<const std::uint8_t*>(pixels.GetValue()->data) + 4 * pixels.GetValue()->rowStride + 6 * 4;
        CHECK(pixel[0] == 160);
        CHECK(pixel[1] == 180);
        CHECK(pixel[2] == (binding == WmtsTileBinding::Rest ? 90 : 40));
        IdentifySpec click;
        click.frame = frame;
        click.instanceId = layer->GetInstanceId();
        click.column = 6;
        click.row = 4;
        const auto queried = fixture.core->session->Identify(click);
        REQUIRE(queried.IsSuccess());
        const auto answer = fixture.Await(*queried.GetValue()).GetIdentify();
        REQUIRE(answer.IsSuccess());
        const auto& hits = (*answer.GetValue())->layers;
        REQUIRE(hits.size() == 1);
        REQUIRE(hits[0].status.IsSuccess());
        REQUIRE(hits[0].records.size() == 1);
        CHECK(hits[0].records[0].id == (binding == WmtsTileBinding::Rest ? "2020-09-05:1:1:2:1" : "2020-07-04:1:1:2:1"));
    }
}
