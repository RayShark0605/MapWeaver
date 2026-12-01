#include "../support/SceneFixture.h"
#include <array>
#include <cmath>

using namespace mapweaver;
using namespace mapweaver_test;

TEST_CASE("JpegTilesPreserveMatrixGeometryAndExplicitFormat")
{
    SceneFixture fixture;
    WmtsConnectionSpec connection{fixture.server.Url("valid", "/wmts/jpeg.xml"), WmtsCapabilitiesBinding::Document, false};
    const auto discovery = fixture.core->session->DiscoverWmts(connection);
    REQUIRE(discovery.IsSuccess());
    const auto catalog = fixture.Await(*discovery.GetValue()).GetWmtsSource();
    REQUIRE(catalog.IsSuccess());
    WmtsLayerSelection selection;
    selection.source = *catalog.GetValue();
    selection.layer = "grid";
    selection.style = "base";
    selection.format = "image/jpeg";
    selection.matrixSet = "geographic";
    selection.binding = WmtsTileBinding::Rest;
    const auto tiles = fixture.core->state->CreateLayerSource(selection);
    REQUIRE(tiles.IsSuccess());
    auto scene = fixture.Scene(*tiles.GetValue());
    scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
    scene.layers[0].samplingPolicy = SamplingPolicy::NearestNeighbor;
    const auto frame = fixture.Frame(scene);
    REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
    REQUIRE(frame->GetMetadata().layers[0].processing->requests.size() == 4);
    for (const auto& read : frame->GetMetadata().layers[0].processing->requests)
    {
        CHECK(read.encodedWidth == 4);
        CHECK(read.encodedHeight == 3);
    }
    const auto output = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(output.IsSuccess());
    const auto* bytes = static_cast<const std::uint8_t*>(output.GetValue()->data);
    CHECK(bytes[0] == 119);
    CHECK(bytes[3] == 255);

    const auto crsTask = fixture.core->session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"});
    REQUIRE(crsTask.IsSuccess());
    XyzSourceSpec xyz;
    xyz.crs = *fixture.Await(*crsTask.GetValue()).GetCrs().GetValue();
    xyz.urlTemplate = fixture.server.Url("valid", "/jpeg-tiles/{z}/{x}/{y}.jpg");
    xyz.name = "photographic tiles";
    xyz.minZoom = xyz.maxZoom = 1;
    const double step = std::acos(-1.0) * 6378137.0 / 256;
    for (const std::string format : {"image/png", "", "image/jpeg"})
    {
        xyz.format = format;
        const auto source = fixture.core->state->CreateLayerSource(xyz);
        REQUIRE(source.IsSuccess());
        auto mosaic = fixture.Scene(*source.GetValue());
        mosaic.view.grid = {2, 2, {{-step, step, 0, step, 0, -step}}};
        mosaic.layers[0].samplingPolicy = SamplingPolicy::NearestNeighbor;
        const auto started = fixture.core->session->ApplyScene(mosaic);
        REQUIRE(started.IsSuccess());
        const auto outcome = fixture.Await(*started.GetValue());
        if (format == "image/png")
        {
            CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::UnexpectedResponse);
            CHECK_FALSE(outcome.GetFrame().IsSuccess());
            continue;
        }
        REQUIRE(outcome.GetCompletionStatus().IsSuccess());
        const auto layerPixels = (*outcome.GetFrame().GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(layerPixels.IsSuccess());
        const auto* data = static_cast<const std::uint8_t*>(layerPixels.GetValue()->data);
        CHECK(std::abs(data[0] - 24) <= 3);
        CHECK(std::abs(data[layerPixels.GetValue()->rowStride + 4] - 194) <= 3);
        CHECK(data[3] == 255);
    }
}

TEST_CASE("JpegOnlyWmsRendersActualOpaquePixelsAndRefreshes")
{
    SceneFixture fixture;
    WmsConnectionSpec connection;
    connection.url = fixture.server.Url("valid", "/scene/jpeg-only/capabilities");
    const auto task = fixture.core->session->DiscoverWms(connection);
    REQUIRE(task.IsSuccess());
    const auto catalog = fixture.Await(*task.GetValue()).GetWmsSource();
    REQUIRE(catalog.IsSuccess());
    WmsLayerSelection selection;
    selection.source = *catalog.GetValue();
    selection.layerId = 2;
    selection.crsIdentifier = "CRS:84";
    selection.format = "image/jpeg";
    const auto created = fixture.core->state->CreateLayerSource(selection);
    INFO(created.GetStatus().GetDiagnostic());
    REQUIRE(created.IsSuccess());
    auto scene = fixture.Scene(*created.GetValue());
    scene.view.grid = {32, 16, {{10, 1, 0, 50, 0, -1}}};
    const auto frame = fixture.Frame(scene);
    REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(pixels.IsSuccess());
    const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
    const std::array<std::array<int, 3>, 4> expected{{{{24, 38, 59}}, {{170, 50, 42}}, {{53, 177, 85}}, {{194, 177, 60}}}};
    for (int index = 0; index < 4; index++)
    {
        const auto* pixel = bytes + (4 + index / 2 * 8) * pixels.GetValue()->rowStride + (8 + index % 2 * 16) * 4;
        for (int channel = 0; channel < 3; channel++)
        {
            CHECK(std::abs(pixel[channel] - expected[index][channel]) <= 3);
        }
        CHECK(pixel[3] == 255);
    }
    const auto refresh = fixture.core->session->Refresh();
    REQUIRE(refresh.IsSuccess());
    CHECK(fixture.Await(*refresh.GetValue()).GetCompletionStatus().IsSuccess());
    CHECK(fixture.server.RequestCount("/scene/jpeg-only/map") == 2);
}
