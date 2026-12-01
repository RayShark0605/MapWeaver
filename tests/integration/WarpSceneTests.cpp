#include "../support/SceneFixture.h"
#include "image/LinearImage.h"
#include <mapweaver/BoundsSnapshot.h>
#include <mapweaver/ViewBoundsSnapshot.h>
#include <cmath>
#include <map>
#include <sstream>

using namespace mapweaver;
using namespace mapweaver_test;

TEST_CASE("BoundsCrossCrsIsIndependentAndDoesNotFetchMap")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("red");
    const auto scene = fixture.Scene(layer);
    const auto frame = fixture.Frame(scene);
    const auto mercator = fixture.core->session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"});
    REQUIRE(mercator.IsSuccess());
    const auto target = *fixture.Await(*mercator.GetValue()).GetCrs().GetValue();
    LayerBoundsSpec spec;
    spec.sources = {layer, layer};
    spec.targetCrs = target;
    spec.displayMapping = *target->GetDefaultDisplayMapping().GetValue();
    const auto generation = fixture.core->session->GetState().generation;
    const auto submitted = fixture.core->session->ResolveLayerBounds(spec);
    REQUIRE(submitted.IsSuccess());
    const auto outcome = fixture.Await(*submitted.GetValue());
    REQUIRE(outcome.GetCompletionStatus().IsSuccess());
    REQUIRE(outcome.GetBounds().IsSuccess());
    CHECK((*submitted.GetValue())->GetBounds().IsSuccess());
    const auto bounds = *outcome.GetBounds().GetValue();
    REQUIRE(bounds->GetLayers().size() == 2);
    CHECK(bounds->GetLayers()[0].source == layer);
    CHECK(bounds->GetLayers()[1].source == layer);
    CHECK(bounds->GetSpec().targetCrs == target);
    CHECK(bounds->GetDatabaseHash() == target->GetDatabaseHash());
    const double pi = std::acos(-1.0);
    const auto mercatorY = [pi](const double latitude)
    {
        return 6378137 * std::log(std::tan(pi / 4 + latitude * pi / 360));
    };
    const std::array<double, 4> truth{{6378137 * 10 * pi / 180, mercatorY(20), 6378137 * 70 * pi / 180, mercatorY(50)}};
    for (std::size_t index = 0; index < 4; index++)
    {
        CHECK(std::abs(bounds->GetExtent()[index] - truth[index]) < 1e-7);
    }
    CHECK(outcome.GetFrame().GetStatus().GetCode() == StatusCode::WrongResultKind);
    CHECK(fixture.core->session->GetState().generation == generation);
    CHECK(fixture.server.RequestCount("/scene/red/map") == 1);
    CHECK(frame->GetMetadata().generation == generation);
}

TEST_CASE("BoundsAdmissionRejectsEmptyForeignAndInvalidMapping")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("red");
    LayerBoundsSpec spec;
    spec.targetCrs = layer->GetCrs();
    spec.displayMapping = *spec.targetCrs->GetDefaultDisplayMapping().GetValue();
    CHECK(fixture.core->session->ResolveLayerBounds(spec).GetStatus().GetCode() == StatusCode::InvalidArgument);
    spec.sources = {layer};
    spec.displayMapping.yAxisIndex = spec.displayMapping.xAxisIndex;
    CHECK(fixture.core->session->ResolveLayerBounds(spec).GetStatus().GetCode() == StatusCode::InvalidArgument);
    spec.displayMapping = *spec.targetCrs->GetDefaultDisplayMapping().GetValue();
    RuntimeFixture other;
    CHECK(other.session->ResolveLayerBounds(spec).GetStatus().GetCode() == StatusCode::InvalidArgument);
}

namespace
{
SceneSpec WarpScene(SceneFixture& fixture, const std::shared_ptr<const LayerSource>& layer)
{
    auto scene = fixture.Scene(layer);
    const auto submitted = fixture.core->session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"});
    REQUIRE(submitted.IsSuccess());
    scene.view.crs = *fixture.Await(*submitted.GetValue()).GetCrs().GetValue();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid.numColumns = 4;
    scene.view.grid.numRows = 3;
    scene.view.grid.transform = {{1113194.9079327357, 55659.7453966368, 0, 4163881.144064293, 0, -55659.7453966368}};
    scene.layers[0].samplingPolicy = SamplingPolicy::NearestNeighbor;
    return scene;
}

std::map<std::string, std::string> LastQuery(const SceneFixture& fixture, const std::string& route)
{
    auto input = OpenFixtureInput(fixture.server.metadata.at("requestLog").get<std::string>());
    std::string line;
    std::map<std::string, std::string> query;
    while (std::getline(input, line))
    {
        const auto entry = nlohmann::json::parse(line);
        if (entry.at("route").get<std::string>() == route)
        {
            query.clear();
            for (const auto& pair : entry.at("query"))
            {
                query[pair.at(0).get<std::string>()] = pair.at(1).get<std::string>();
            }
        }
    }
    return query;
}
}

TEST_CASE("SceneCrossCrsNearestRendersAndRefreshesRealPixels")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("display-pattern");
    const auto scene = WarpScene(fixture, layer);
    const auto submitted = fixture.core->session->ApplyScene(scene);
    INFO(submitted.GetStatus().GetDiagnostic());
    REQUIRE(submitted.IsSuccess());
    const auto outcome = fixture.Await(*submitted.GetValue());
    INFO(outcome.GetCompletionStatus().GetDiagnostic());
    REQUIRE(outcome.GetCompletionStatus().IsSuccess());
    REQUIRE(outcome.GetFrame().IsSuccess());
    const auto frame = *outcome.GetFrame().GetValue();
    CHECK(frame->GetMetadata().completeness == FrameCompleteness::Complete);
    CHECK(frame->GetMetadata().numSucceededLayers == 1);
    REQUIRE(frame->GetMetadata().layers[0].processing);
    const auto processing = frame->GetMetadata().layers[0].processing;
    CHECK(processing->path == LayerProcessingPath::Warp);
    CHECK(processing->requestedPolicy == SamplingPolicy::NearestNeighbor);
    CHECK(processing->numNearestPixels == 12);
    CHECK(processing->operation.identity.size() == 64);
    CHECK(processing->operation.sourceCrs == layer->GetCrs());
    CHECK(processing->operation.targetCrs == scene.view.crs);
    CHECK(processing->operation.databaseHash == scene.view.crs->GetDatabaseHash());
    REQUIRE(processing->requests.size() == 1);
    const auto rgba = frame->GetPixels(PixelFormat::Rgba8Srgb);
    const auto linear = frame->GetPixels(PixelFormat::RgbaFloat32LinearPremultiplied);
    REQUIRE(rgba.IsSuccess());
    REQUIRE(linear.IsSuccess());
    CHECK(rgba.GetValue()->width == 4);
    CHECK(rgba.GetValue()->height == 3);
    const auto query = LastQuery(fixture, "/scene/display-pattern/map");
    REQUIRE(query.at("CRS") == "EPSG:4326");
    const auto width = static_cast<std::uint32_t>(std::stoul(query.at("WIDTH")));
    const auto height = static_cast<std::uint32_t>(std::stoul(query.at("HEIGHT")));
    CHECK(frame->GetMetadata().layers[0].encodedWidth == width);
    CHECK(frame->GetMetadata().layers[0].encodedHeight == height);
    CHECK(processing->requests[0].encodedWidth == width);
    CHECK(processing->requests[0].grid.numColumns == width);
    std::istringstream text(query.at("BBOX"));
    std::array<double, 4> bounds{};
    char separator = 0;
    text >> bounds[0] >> separator >> bounds[1] >> separator >> bounds[2] >> separator >> bounds[3];
    REQUIRE((text.good() || text.eof()));
    const double degrees = 180 / std::acos(-1.0);
    const auto* const pixels = static_cast<const std::uint8_t*>(rgba.GetValue()->data);
    const auto* const floating = static_cast<const float*>(linear.GetValue()->data);
    for (std::uint32_t row = 0; row < 3; row++)
    {
        for (std::uint32_t column = 0; column < 4; column++)
        {
            const double worldX = scene.view.grid.transform[0] + (column + 0.5) * scene.view.grid.transform[1];
            const double worldY = scene.view.grid.transform[3] + (row + 0.5) * scene.view.grid.transform[5];
            const double longitude = worldX / 6378137 * degrees;
            const double latitude = std::atan(std::sinh(worldY / 6378137)) * degrees;
            const auto sourceColumn = static_cast<std::uint32_t>(std::floor((longitude - bounds[1]) / (bounds[3] - bounds[1]) * width));
            const auto sourceRow = static_cast<std::uint32_t>(std::floor((bounds[2] - latitude) / (bounds[2] - bounds[0]) * height));
            const std::array<std::uint8_t, 4> expected{{static_cast<std::uint8_t>((sourceColumn + 1) * 17 % 256),
                static_cast<std::uint8_t>((sourceRow + 1) * 29 % 256), static_cast<std::uint8_t>((sourceColumn + sourceRow) * 7 % 256), 255}};
            const auto offset = (static_cast<std::size_t>(row) * 4 + column) * 4;
            for (std::size_t channel = 0; channel < 4; channel++)
            {
                CHECK(pixels[offset + channel] == expected[channel]);
                CHECK(std::abs(floating[offset + channel] - (channel == 3 ? 1.0 : detail::DecodeSrgb(expected[channel]))) < 1e-6);
            }
        }
    }
    const auto oldFirst = pixels[0];
    const auto refreshed = fixture.core->session->Refresh();
    REQUIRE(refreshed.IsSuccess());
    const auto next = fixture.Await(*refreshed.GetValue());
    REQUIRE(next.GetFrame().IsSuccess());
    CHECK((*next.GetFrame().GetValue())->GetMetadata().generation == frame->GetMetadata().generation + 1);
    CHECK(fixture.server.RequestCount("/scene/display-pattern/map") == 2);
    CHECK(pixels[0] == oldFirst);
}

TEST_CASE("SceneWarpIndependentSourceFailureCanBePartial")
{
    SceneFixture fixture;
    const auto blue = fixture.Layer("blue");
    const auto bad = fixture.Layer("bad");
    auto scene = WarpScene(fixture, blue);
    scene.layers.push_back({bad, true, SamplingPolicy::NearestNeighbor});
    const auto submitted = fixture.core->session->ApplyScene(scene);
    REQUIRE(submitted.IsSuccess());
    const auto outcome = fixture.Await(*submitted.GetValue());
    CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::PartialResult);
    REQUIRE(outcome.GetFrame().IsSuccess());
    const auto frame = *outcome.GetFrame().GetValue();
    CHECK(frame->GetMetadata().completeness == FrameCompleteness::Partial);
    CHECK(frame->GetMetadata().numSucceededLayers == 1);
    CHECK(frame->GetMetadata().layers[1].status.GetCode() == StatusCode::InvalidImage);
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(pixels.IsSuccess());
    const auto* const bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
    CHECK(bytes[0] == 0);
    CHECK(bytes[2] == 255);
    CHECK(bytes[3] == 255);
    CHECK(fixture.server.RequestCount("/scene/blue/map") == 1);
    CHECK(fixture.server.RequestCount("/scene/bad/map") == 1);
}

TEST_CASE("SceneAutomaticWarpRendersDefaultPolicyInLinearPremultipliedDomain")
{
    SceneFixture fixture;
    const auto black = fixture.Layer("black");
    const auto red = fixture.Layer("red");
    auto scene = WarpScene(fixture, black);
    scene.layers[0].samplingPolicy = SamplingPolicy::Automatic;
    scene.layers.push_back({red, true});
    const auto submitted = fixture.core->session->ApplyScene(scene);
    REQUIRE(submitted.IsSuccess());
    const auto outcome = fixture.Await(*submitted.GetValue());
    INFO(outcome.GetCompletionStatus().GetDiagnostic());
    REQUIRE(outcome.GetCompletionStatus().IsSuccess());
    REQUIRE(outcome.GetFrame().IsSuccess());
    const auto frame = *outcome.GetFrame().GetValue();
    CHECK(frame->GetMetadata().numSucceededLayers == 2);
    CHECK(frame->GetMetadata().completeness == FrameCompleteness::Complete);
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    const auto floating = frame->GetPixels(PixelFormat::RgbaFloat32LinearPremultiplied);
    REQUIRE(pixels.IsSuccess());
    REQUIRE(floating.IsSuccess());
    const auto* const rgba = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
    const auto* const linear = static_cast<const float*>(floating.GetValue()->data);
    for (std::size_t offset = 0; offset < 48; offset += 4)
    {
        CHECK(rgba[offset] == 188);
        CHECK(rgba[offset + 1] == 0);
        CHECK(rgba[offset + 3] == 255);
        CHECK(std::abs(linear[offset] - 128.0 / 255) < 1e-6);
        CHECK(linear[offset + 3] == 1);
    }
}

TEST_CASE("SceneWarpHonorsWmsTileFixedAndNoSubsetsConstraints")
{
    for (const std::string kind : {"limited", "fixed", "nosubsets"})
    {
        INFO(kind);
        SceneFixture fixture;
        const auto layer = fixture.Layer(kind);
        auto scene = WarpScene(fixture, layer);
        scene.layers[0].samplingPolicy = SamplingPolicy::Automatic;
        const auto frame = fixture.Frame(scene);
        REQUIRE(frame->GetMetadata().layers[0].processing);
        const auto& processing = *frame->GetMetadata().layers[0].processing;
        REQUIRE(processing.requests.size() >= 1);
        CHECK(frame->GetMetadata().completeness == FrameCompleteness::Complete);
        CHECK(frame->GetMetadata().numSucceededLayers == 1);
        if (kind != "nosubsets")
        {
            CHECK(processing.requests.size() > 1);
            CHECK(frame->GetMetadata().layers[0].encodedWidth == 0);
        }
        for (const auto& request : processing.requests)
        {
            CHECK(request.status.IsSuccess());
            CHECK(request.grid.numColumns == request.encodedWidth);
            CHECK(request.grid.numRows == request.encodedHeight);
            if (kind == "limited")
            {
                CHECK(request.encodedWidth <= 3);
                CHECK(request.encodedHeight <= 3);
            }
            if (kind == "fixed")
            {
                CHECK(request.encodedWidth == 4);
                CHECK(request.encodedHeight == 3);
            }
        }
        const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(pixels.IsSuccess());
        const auto* const rgba = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
        for (std::size_t offset = 0; offset < 48; offset += 4)
        {
            CHECK(rgba[offset] == 255);
            CHECK(rgba[offset + 1] == 0);
            const auto column = static_cast<double>((offset / 4) % 4);
            const double worldX = scene.view.grid.transform[0] + (column + 0.5) * scene.view.grid.transform[1];
            const double longitude = worldX / 6378137 * 180 / std::acos(-1.0);
            // noSubsets固定全幅的真实首列中心远于目标；源外双线性邻点权重为0，不重归一。
            const double expectedAlpha = kind == "nosubsets" ? 128 * std::min(1.0, (longitude - 10) / 7.5 + 0.5) : 128;
            CHECK(rgba[offset + 3] == static_cast<std::uint8_t>(std::floor(expectedAlpha + 0.5)));
        }
        if (kind == "nosubsets")
        {
            const auto query = LastQuery(fixture, "/scene/nosubsets/map");
            CHECK(query.at("BBOX") == "20,10,50,70");
            CHECK(query.at("WIDTH") == "8");
            CHECK(query.at("HEIGHT") == "6");
        }
    }
}

TEST_CASE("SceneWarpTileFailureRetainsOnlyValidNewPieces")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("limited-fail");
    const auto scene = WarpScene(fixture, layer);
    const auto submitted = fixture.core->session->ApplyScene(scene);
    REQUIRE(submitted.IsSuccess());
    const auto outcome = fixture.Await(*submitted.GetValue());
    CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::PartialResult);
    REQUIRE(outcome.GetFrame().IsSuccess());
    const auto frame = *outcome.GetFrame().GetValue();
    CHECK(frame->GetMetadata().numContributingLayers == 1);
    CHECK(frame->GetMetadata().numSucceededLayers == 0);
    CHECK_FALSE(frame->GetMetadata().layers[0].acquired);
    REQUIRE(frame->GetMetadata().layers[0].processing);
    std::size_t numFailed = 0;
    for (const auto& request : frame->GetMetadata().layers[0].processing->requests)
    {
        numFailed += request.status.IsSuccess() ? 0 : 1;
    }
    CHECK(numFailed == 1);
}

TEST_CASE("BestAvailableSceneReprojectsCgcs2000AndKeepsRequestCrs")
{
    RuntimeOptions options;
    options.coordinateOperationPolicy = CoordinateOperationPolicy::BestAvailable;
    SceneFixture fixture(options);
    const auto source = fixture.Layer("cgcs2000", "EPSG:4490");
    const auto resolved = fixture.core->session->ResolveCrs({CrsDialect::Authority, "EPSG:4326"});
    REQUIRE(resolved.IsSuccess());
    const auto target = *fixture.Await(*resolved.GetValue()).GetCrs().GetValue();
    auto scene = fixture.Scene(source);
    scene.view.crs = target;
    scene.view.displayMapping = *target->GetDefaultDisplayMapping().GetValue();
    scene.view.grid.transform = {{106.875, 3.75, 0.0, 28.125, 0.0, -4.21875}};
    scene.layers[0].samplingPolicy = SamplingPolicy::NearestNeighbor;
    const auto frame = fixture.Frame(scene);
    REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
    const auto processing = frame->GetMetadata().layers[0].processing;
    REQUIRE(processing);
    CHECK(processing->path == LayerProcessingPath::Warp);
    CHECK(processing->operation.sourceCrs == source->GetCrs());
    CHECK(processing->operation.targetCrs == target);
    CHECK(processing->operation.isBallpark);
    CHECK(processing->operation.usedFallback);
    CHECK_FALSE(processing->operation.hasAccuracy);
    CHECK(source->GetWmsSelection()->crsIdentifier == "EPSG:4490");
    CHECK(LastQuery(fixture, "/scene/cgcs2000/map").at("SRS") == "EPSG:4490");
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(pixels.IsSuccess());
    const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
    for (std::size_t index = 0; index < pixels.GetValue()->numBytes; index += 4)
    {
        CHECK(bytes[index] == 255);
        CHECK(bytes[index + 1] == 0);
        CHECK(bytes[index + 2] == 0);
        CHECK(bytes[index + 3] == 128);
    }
    const auto refreshed = fixture.core->session->Refresh();
    REQUIRE(refreshed.IsSuccess());
    const auto renewed = fixture.Await(*refreshed.GetValue()).GetFrame();
    REQUIRE(renewed.IsSuccess());
    CHECK((*renewed.GetValue())->GetMetadata().layers[0].processing->operation.isBallpark);
    CHECK(fixture.server.RequestCount("/scene/cgcs2000/map") == 2);
}

TEST_CASE("BestAvailableBoundsConvertCgcs2000WithoutFetchingMap")
{
    for (const auto policy : {CoordinateOperationPolicy::Strict, CoordinateOperationPolicy::BestAvailable})
    {
        RuntimeOptions options;
        options.coordinateOperationPolicy = policy;
        SceneFixture fixture(options);
        const auto source = fixture.Layer("cgcs2000", "EPSG:4490");
        const auto resolved = fixture.core->session->ResolveCrs({CrsDialect::Authority, "EPSG:4326"});
        REQUIRE(resolved.IsSuccess());
        const auto target = *fixture.Await(*resolved.GetValue()).GetCrs().GetValue();
        LayerBoundsSpec spec;
        spec.sources = {source};
        spec.targetCrs = target;
        spec.displayMapping = *target->GetDefaultDisplayMapping().GetValue();
        const auto started = fixture.core->session->ResolveLayerBounds(spec);
        REQUIRE(started.IsSuccess());
        const auto outcome = fixture.Await(*started.GetValue());
        if (policy == CoordinateOperationPolicy::Strict)
        {
            CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::UnprovenCrsRelation);
            continue;
        }
        INFO(outcome.GetCompletionStatus().GetDiagnostic());
        REQUIRE(outcome.GetCompletionStatus().IsSuccess());
        const auto bounds = outcome.GetBounds();
        REQUIRE(bounds.IsSuccess());
        REQUIRE((*bounds.GetValue())->GetLayers().size() == 1);
        const auto& boundsOperation = (*bounds.GetValue())->GetLayers()[0].operation;
        CHECK(boundsOperation.sourceCrs == source->GetCrs());
        CHECK(boundsOperation.targetCrs == target);
        CHECK(boundsOperation.isBallpark);
        CHECK(boundsOperation.usedFallback);
        CHECK_FALSE(boundsOperation.hasAccuracy);
        CHECK((*bounds.GetValue())->GetExtent() == std::array<double, 4>{{106.875, 19.6875, 118.125, 28.125}});
        ViewBoundsSpec viewSpec;
        viewSpec.sourceView = fixture.Scene(source).view;
        viewSpec.sourceView.grid.transform = {{106.875, 3.75, 0.0, 28.125, 0.0, -4.21875}};
        viewSpec.targetCrs = target;
        viewSpec.targetDisplayMapping = spec.displayMapping;
        const auto viewStarted = fixture.core->session->ResolveViewBounds(viewSpec);
        REQUIRE(viewStarted.IsSuccess());
        const auto viewOutcome = fixture.Await(*viewStarted.GetValue());
        INFO(viewOutcome.GetCompletionStatus().GetDiagnostic());
        REQUIRE(viewOutcome.GetCompletionStatus().IsSuccess());
        REQUIRE(viewOutcome.GetViewBounds().IsSuccess());
        const auto& viewOperation = (*viewOutcome.GetViewBounds().GetValue())->GetOperation();
        CHECK(viewOperation.isBallpark);
        CHECK_FALSE(viewOperation.hasAccuracy);
        CHECK(viewOperation.identity == boundsOperation.identity);
        CHECK((*viewOutcome.GetViewBounds().GetValue())->GetExtent() == (*bounds.GetValue())->GetExtent());
        CHECK(fixture.server.RequestCount("/scene/cgcs2000/map") == 0);
    }
}
