#include "../support/SceneFixture.h"
#include <mapweaver/XyzSourceSpec.h>
#include <cmath>

using namespace mapweaver;
using namespace mapweaver_test;

namespace
{
XyzSourceSpec SourceSpec(SceneFixture& fixture)
{
    XyzSourceSpec spec;
    spec.name = "tile map";
    spec.urlTemplate = fixture.server.Url("valid", "/tiles/{z}/{x}/{y}.png");
    const auto resolved = fixture.core->session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"});
    REQUIRE(resolved.IsSuccess());
    spec.crs = *fixture.Await(*resolved.GetValue()).GetCrs().GetValue();
    spec.minZoom = 1;
    spec.maxZoom = 1;
    return spec;
}
}

TEST_CASE("RegionalXyzHalfOpenBoundariesUsePublishedTileCoordinates")
{
    SceneFixture fixture;
    auto spec = SourceSpec(fixture);
    spec.grid.kind = XyzGridKind::Regional;
    spec.grid.origin = {{-180, 180}};
    spec.grid.tileWidth = spec.grid.tileHeight = 16;
    spec.grid.levels = {{7, 0.1, 4, 4}};
    spec.urlTemplate = fixture.server.Url("valid", "/xyz-regional/edges/{z}/{x}/{y}.png");
    const auto source = fixture.core->state->CreateLayerSource(spec);
    REQUIRE(source.IsSuccess());
    auto scene = fixture.Scene(*source.GetValue());
    scene.layers.front().samplingPolicy = SamplingPolicy::NearestNeighbor;
    using Address = std::pair<std::uint32_t, std::uint32_t>;
    std::array<unsigned, 16> expectedCounts{};
    const auto checkView = [&](const double left, const double top, const std::vector<Address>& expected, const Address& firstPixelTile, const Address& lastPixelTile)
    {
        CAPTURE(left, top);
        scene.view.grid = {2, 2, {{left, 0.25, 0, top, 0, -0.25}}};
        const auto frame = fixture.Frame(scene);
        CHECK(frame->GetMetadata().completeness == FrameCompleteness::Complete);
        const auto& layer = frame->GetMetadata().layers.front();
        REQUIRE(layer.processing);
        std::vector<Address> addresses;
        for (const auto& request : layer.processing->requests)
        {
            CHECK(request.hasXyzAddress);
            CHECK(request.xyzZoom == 7);
            addresses.emplace_back(request.xyzColumn, request.xyzRowFromTop);
        }
        CHECK(addresses == expected);
        for (const auto& address : expected)
        {
            expectedCounts[address.second * 4 + address.first]++;
        }
        for (unsigned row = 0; row < 4; row++)
        {
            for (unsigned column = 0; column < 4; column++)
            {
                CAPTURE(column, row);
                const std::string route = "/xyz-regional/edges/7/" + std::to_string(column) + "/" + std::to_string(row) + ".png";
                CHECK(fixture.server.RequestCount(route) == expectedCounts[row * 4 + column]);
            }
        }
        const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(pixels.IsSuccess());
        const auto* first = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
        const auto* last = first + pixels.GetValue()->rowStride + 4;
        CHECK(first[0] == 40 * firstPixelTile.first);
        CHECK(first[1] == 50 * firstPixelTile.second);
        CHECK(last[0] == 40 * lastPixelTile.first);
        CHECK(last[1] == 50 * lastPixelTile.second);
        CHECK(first[3] == 255);
        CHECK(last[3] == 255);
    };
    // 前两个视口分别从片界开始、在片界结束；错误多取的外围行/列都是缺失片。
    checkView(-178.4, 178.4, {{1, 1}}, {1, 1}, {1, 1});
    checkView(-175.7, 175.7, {{2, 2}}, {2, 2}, {2, 2});
    checkView(-177.05, 177.05, {{1, 1}, {2, 1}, {1, 2}, {2, 2}}, {1, 1}, {2, 2});
    // 真正越过一格可表示的坐标也已跨界，不能用一个任意 epsilon 吃掉这条窄带。
    checkView(std::nextafter(-176.8, -177.0), 178, {{1, 1}, {2, 1}}, {2, 1}, {2, 1});
}

TEST_CASE("RegionalXyzUsesActualZHeightSubdomainAndDeclaration")
{
    SceneFixture fixture;
    auto spec = SourceSpec(fixture);
    spec.allowHttp = true;
    spec.grid.kind = XyzGridKind::Regional;
    spec.grid.origin = {{1000, 2000}};
    spec.grid.tileWidth = 512;
    spec.grid.tileHeight = 256;
    spec.grid.levels = {{3, 8, 3, 2, true, {{1, 0, 2, 1}}}, {11, 4, 7, 5, true, {{2, 1, 5, 3}}}};
    spec.grid.hasDisplayBounds = true;
    spec.grid.displayBounds = {{5200, -1500, 13000, 1900}};
    spec.constants = {{"season", "summer +/东"}};
    spec.subdomains = {"localhost", "127.0.0.1"};
    spec.attribution = "区域影像 · Test archive";
    spec.attributionUrl = "https://maps.example.invalid/terms";
    for (const bool reverse : {false, true})
    {
        const std::string mode = reverse ? "reverse" : "forward";
        spec.urlTemplate = fixture.server.Url("http", "/xyz-regional/" + mode + "/{z}/{x}/" + (reverse ? "{-y}" : "{y}") + ".png?season={season}");
        const auto host = spec.urlTemplate.find("localhost");
        REQUIRE(host != std::string::npos);
        spec.urlTemplate.replace(host, 9, "{s}");
        const auto created = fixture.core->state->CreateLayerSource(spec);
        INFO(created.GetStatus().GetDiagnostic());
        REQUIRE(created.IsSuccess());
        const auto layer = *created.GetValue();
        REQUIRE(layer->GetXyzSpec());
        CHECK(layer->GetXyzSpec()->attribution == spec.attribution);
        CHECK(*layer->GetDisplayBounds().GetValue() == spec.grid.displayBounds);
        CHECK(fixture.server.RequestCount("/xyz-regional/" + mode + "/3/2/1.png") == 0);
        auto scene = fixture.Scene(layer);
        scene.layers[0].samplingPolicy = SamplingPolicy::NearestNeighbor;
        scene.view.grid = {4, 4, {{9176, 8, 0, -32, 0, -8}}};
        const auto frame = fixture.Frame(scene);
        REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
        REQUIRE(frame->GetMetadata().layers[0].processing->requests.size() == 4);
        const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(pixels.IsSuccess());
        const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
        for (unsigned row = 0; row < 4; row++)
        {
            for (unsigned column = 0; column < 4; column++)
            {
                const auto offset = row * pixels.GetValue()->rowStride + 4 * column;
                CHECK(bytes[offset] == (column < 2 ? 55 : 90));
                CHECK(bytes[offset + 1] == (row < 2 ? 40 : 90));
                CHECK(bytes[offset + 2] == 63);
            }
        }
        CHECK(fixture.server.RequestCount("/xyz-regional/" + mode + "/3/2/1.png") == 1);
        CHECK(fixture.server.RequestCount("/xyz-regional/" + mode + "/3/2/7.png") == 0);
        scene.view.grid = {2, 2, {{1024, 8, 0, 1800, 0, -8}}};
        const auto outside = fixture.Frame(scene);
        const auto transparent = outside->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(transparent.IsSuccess());
        CHECK(static_cast<const std::uint8_t*>(transparent.GetValue()->data)[3] == 0);
        CHECK(fixture.server.RequestCount("/xyz-regional/" + mode + "/3/0/0.png") == 0);
    }
    CHECK(fixture.server.RequestCount("/xyz-observed/localhost") == 4);
    CHECK(fixture.server.RequestCount("/xyz-observed/127.0.0.1") == 4);
    spec.grid.levels[0].limits[3] = 2;
    CHECK_FALSE(fixture.core->state->CreateLayerSource(spec).IsSuccess());
}
TEST_CASE("RegionalXyzRetinaKeepsFootprintAndLogicalLevelAtTwoDisplayDensities")
{
    SceneFixture fixture;
    for (const bool square : {false, true})
    {
        auto spec = SourceSpec(fixture);
        spec.grid.kind = XyzGridKind::Regional;
        spec.grid.origin = {{1000, 2000}};
        spec.grid.tileHeight = square ? 256 : 128;
        spec.grid.levels = {{3, 10, 3, 2}, {11, 5, 7, 5}};
        for (const double ratio : {1.0, 2.0})
        {
            const std::string name = square ? (ratio == 1 ? "square" : "square-hi") : (ratio == 1 ? "single" : "hi");
            spec.servicePixelRatio = ratio;
            spec.urlTemplate = fixture.server.Url("valid", "/xyz-regional/" + name + "/{z}/{x}/{y}.png");
            const auto created = fixture.core->state->CreateLayerSource(spec);
            REQUIRE(created.IsSuccess());
            auto scene = fixture.Scene(*created.GetValue());
            scene.layers[0].samplingPolicy = SamplingPolicy::NearestNeighbor;
            const double midY = 2000 - 5.0 * spec.grid.tileHeight;
            for (const double dpr : {1.0, 2.0})
            {
                const auto side = static_cast<std::uint32_t>(4 * dpr);
                scene.view.displayPixelRatio = dpr;
                scene.view.grid = {side, side, {{2260, 10 / dpr, 0, midY + 20, 0, -10 / dpr}}};
                const auto frame = fixture.Frame(scene);
                REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
                const auto& requests = frame->GetMetadata().layers[0].processing->requests;
                REQUIRE(requests.size() == 1);
                const auto& request = requests[0];
                CHECK(request.hasXyzAddress);
                CHECK(request.xyzZoom == 3);
                CHECK(request.xyzColumn == 0);
                CHECK(request.xyzRowFromTop == 0);
                CHECK(request.encodedWidth == static_cast<unsigned>(ratio * 256));
                CHECK(request.encodedHeight == static_cast<unsigned>(ratio * spec.grid.tileHeight));
                CHECK(request.grid.transform == std::array<double, 6>{{1000, 10 / ratio, 0, 2000, 0, -10 / ratio}});
                const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
                REQUIRE(pixels.IsSuccess());
                const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
                for (unsigned row = 0; row < side; row++)
                {
                    for (unsigned column = 0; column < side; column++)
                    {
                        const auto offset = row * pixels.GetValue()->rowStride + 4 * column;
                        CHECK(bytes[offset] == (column < side / 2 ? 28 : 130));
                        CHECK(bytes[offset + 1] == (row < side / 2 ? 65 : 165));
                    }
                }
            }
            CHECK(fixture.server.RequestCount("/xyz-regional/" + name + "/3/0/0.png") == 2);
            CHECK(fixture.server.RequestCount("/xyz-regional/" + name + "/11/0/0.png") == 0);
        }
    }
    auto wrong = SourceSpec(fixture);
    wrong.grid.kind = XyzGridKind::Regional;
    wrong.grid.origin = {{1000, 2000}};
    wrong.grid.tileHeight = 128;
    wrong.grid.levels = {{3, 10, 3, 2}};
    wrong.urlTemplate = fixture.server.Url("valid", "/xyz-regional/hi/{z}/{x}/{y}.png");
    const auto created = fixture.core->state->CreateLayerSource(wrong);
    REQUIRE(created.IsSuccess());
    auto scene = fixture.Scene(*created.GetValue());
    scene.layers[0].samplingPolicy = SamplingPolicy::NearestNeighbor;
    scene.view.grid = {4, 4, {{1100, 10, 0, 1900, 0, -10}}};
    const auto started = fixture.core->session->ApplyScene(scene);
    REQUIRE(started.IsSuccess());
    const auto mismatch = fixture.Await(*started.GetValue());
    CHECK(mismatch.GetCompletionStatus().GetCode() == StatusCode::InvalidImage);
    CHECK_FALSE(mismatch.GetFrame().IsSuccess());
}
TEST_CASE("RegionalXyzFractionalRatioUsesExactEncodedSizesAndLogicalFootprints")
{
    SceneFixture fixture;
    struct RasterCase
    {
        const char* endpoint;
        double ratio;
        std::uint32_t logicalWidth, logicalHeight, encodedWidth, encodedHeight;
    };
    const std::array<RasterCase, 2> cases{{{"fractional", 1.5, 256, 128, 384, 192}, {"decimal", 1.1, 100, 200, 110, 220}}};
    for (const auto& sample : cases)
    {
        auto spec = SourceSpec(fixture);
        spec.urlTemplate = fixture.server.Url("valid", std::string("/xyz-regional/") + sample.endpoint + "/{z}/{x}/{-y}.png");
        spec.servicePixelRatio = sample.ratio;
        spec.grid.kind = XyzGridKind::Regional;
        spec.grid.origin = {{1000, 2000}};
        spec.grid.tileWidth = sample.logicalWidth;
        spec.grid.tileHeight = sample.logicalHeight;
        spec.grid.levels = {{3, 10, 3, 2, true, {{0, 0, 0, 0}}}, {11, 5, 7, 5, true, {{0, 0, 0, 0}}}};
        const auto source = fixture.core->state->CreateLayerSource(spec);
        REQUIRE(source.IsSuccess());
        const auto bounds = (*source.GetValue())->GetDisplayBounds();
        REQUIRE(bounds.IsSuccess());
        CHECK(*bounds.GetValue() == std::array<double, 4>{{1000, 2000 - 10.0 * sample.logicalHeight, 1000 + 10.0 * sample.logicalWidth, 2000}});
        auto scene = fixture.Scene(*source.GetValue());
        scene.layers.front().samplingPolicy = SamplingPolicy::NearestNeighbor;
        for (const double displayRatio : {1.0, 1.5, 2.0})
        {
            const auto side = static_cast<std::uint32_t>(4 * displayRatio);
            scene.view.displayPixelRatio = displayRatio;
            scene.view.grid = {side, side, {{1000 + 5.0 * sample.logicalWidth - 20, 10 / displayRatio, 0, 2000 - 5.0 * sample.logicalHeight + 20, 0, -10 / displayRatio}}};
            const auto frame = fixture.Frame(scene);
            REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
            const auto& requests = frame->GetMetadata().layers.front().processing->requests;
            REQUIRE(requests.size() == 1);
            const auto& request = requests.front();
            CHECK(request.hasXyzAddress);
            CHECK(request.xyzZoom == 3);
            CHECK(request.xyzRowFromTop == 0);
            CHECK(request.encodedWidth == sample.encodedWidth);
            CHECK(request.encodedHeight == sample.encodedHeight);
            CHECK(request.grid.transform == std::array<double, 6>{{1000, 10 / sample.ratio, 0, 2000, 0, -10 / sample.ratio}});
            const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
            REQUIRE(pixels.IsSuccess());
            const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
            for (std::uint32_t row = 0; row < side; row++)
            {
                for (std::uint32_t column = 0; column < side; column++)
                {
                    const auto* pixel = bytes + row * pixels.GetValue()->rowStride + column * 4;
                    CHECK(pixel[0] == (column < side / 2 ? 28 : 130));
                    CHECK(pixel[1] == (row < side / 2 ? 65 : 165));
                    CHECK(pixel[2] == 91);
                    CHECK(pixel[3] == 255);
                }
            }
        }
        const auto wirePath = std::string("/xyz-regional/") + sample.endpoint + "/3/0/1.png";
        CHECK(fixture.server.RequestCount(wirePath) == 3);
        for (const bool changeWidth : {true, false})
        {
            auto nonIntegral = spec;
            if (changeWidth)
            {
                nonIntegral.grid.tileWidth--;
            }
            else
            {
                nonIntegral.grid.tileHeight--;
            }
            CHECK(fixture.core->state->CreateLayerSource(nonIntegral).GetStatus().GetCode() == StatusCode::InvalidArgument);
        }
        auto adjacentRatio = spec;
        adjacentRatio.servicePixelRatio = std::nextafter(sample.ratio, 2.0);
        CHECK(fixture.core->state->CreateLayerSource(adjacentRatio).GetStatus().GetCode() == StatusCode::InvalidArgument);
        CHECK(fixture.server.RequestCount(wirePath) == 3);
    }
}
TEST_CASE("RegionalXyzDeclinesIncompleteGridsAndTemplatesBeforeNetwork")
{
    SceneFixture fixture;
    auto valid = SourceSpec(fixture);
    valid.grid.kind = XyzGridKind::Regional;
    valid.grid.origin = {{1000, 2000}};
    valid.grid.levels = {{11, 5, 7, 5}, {3, 10, 3, 2}};
    valid.constants = {{"season", "预报 +/春"}};
    valid.urlTemplate = fixture.server.Url("valid", "/xyz-regional/{season}/{z}/{x}/{y}.png");
    const auto accept = fixture.core->state->CreateLayerSource(valid);
    REQUIRE(accept.IsSuccess());
    valid.name = "edited after creation";
    CHECK((*accept.GetValue())->GetXyzSpec()->name != valid.name);
    const auto reject = [&](const XyzSourceSpec& spec)
    {
        const auto source = fixture.core->state->CreateLayerSource(spec);
        CHECK_FALSE(source.IsSuccess());
    };
    auto edited = valid;
    edited.crs.reset();
    reject(edited);
    edited = valid;
    edited.grid.levels.clear();
    reject(edited);
    edited = valid;
    edited.grid.levels[1].zoom = 11;
    reject(edited);
    edited = valid;
    edited.grid.levels[0].matrixHeight = 0;
    reject(edited);
    edited = valid;
    edited.grid.hasDisplayBounds = true;
    edited.grid.displayBounds = {{100, 2200, 500, 2400}};
    reject(edited);
    edited = valid;
    edited.constants.clear();
    reject(edited);
    edited = valid;
    edited.constants.push_back({"season", "autumn"});
    reject(edited);
    edited = valid;
    edited.constants.push_back({"unused", "x"});
    reject(edited);
    edited = valid;
    edited.subdomains = {"unexpected.invalid"};
    reject(edited);
    edited.urlTemplate = fixture.server.Url("valid", "/{s}/{season}/{z}/{x}/{y}.png");
    reject(edited);
    edited = valid;
    edited.urlTemplate = fixture.server.Url("valid", "/{z}/{x}/{y}.png?{season}=a");
    reject(edited);
    edited = valid;
    edited.attribution = "Test archive";
    edited.attributionUrl = "file:///invalid/terms";
    reject(edited);
    CHECK(fixture.server.RequestCount("/xyz-observed/localhost") == 0);
}
TEST_CASE("XyzRendersFourRealTilesAndRefreshes")
{
    SceneFixture fixture;
    const auto spec = SourceSpec(fixture);
    const auto created = fixture.core->state->CreateLayerSource(spec);
    REQUIRE(created.IsSuccess());
    const auto source = *created.GetValue();
    CHECK(source->GetWmsSelection() == nullptr);
    CHECK(source->GetKind() == LayerSourceKind::Xyz);
    const auto second = fixture.core->state->CreateLayerSource(spec);
    REQUIRE(second.IsSuccess());
    CHECK((*second.GetValue())->GetInstanceId() != source->GetInstanceId());
    CHECK(fixture.server.RequestCount("/tiles/1/0/0.png") == 0);
    auto scene = fixture.Scene(source);
    const double step = std::acos(-1.0) * 6378137.0 / 256.0;
    scene.view.grid = {4, 4, {{-2 * step, step, 0, 2 * step, 0, -step}}};
    scene.layers[0].samplingPolicy = SamplingPolicy::NearestNeighbor;
    const auto first = fixture.Frame(scene);
    const auto pixels = first->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(pixels.IsSuccess());
    const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
    CHECK(first->GetMetadata().completeness == FrameCompleteness::Complete);
    REQUIRE(first->GetMetadata().layers[0].processing);
    CHECK(first->GetMetadata().layers[0].processing->requests.size() == 4);
    for (std::uint32_t row = 0; row < 4; row++)
    {
        for (std::uint32_t column = 0; column < 4; column++)
        {
            const auto offset = row * pixels.GetValue()->rowStride + column * 4;
            CHECK(bytes[offset] == (column < 2 ? 30 : 160));
            CHECK(bytes[offset + 1] == (row < 2 ? 20 : 180));
            CHECK(bytes[offset + 2] == 41);
            CHECK(bytes[offset + 3] == 255);
        }
    }
    const auto refresh = fixture.core->session->Refresh();
    REQUIRE(refresh.IsSuccess());
    const auto outcome = fixture.Await(*refresh.GetValue());
    REQUIRE(outcome.GetFrame().IsSuccess());
    const auto renewed = (*outcome.GetFrame().GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(renewed.IsSuccess());
    CHECK(static_cast<const std::uint8_t*>(renewed.GetValue()->data)[2] == 42);
    CHECK(bytes[2] == 41);
    CHECK(fixture.server.RequestCount("/tiles/1/0/0.png") == 2);
}

TEST_CASE("XyzRejectsAnIncompatiblePresetAndBadTemplate")
{
    SceneFixture fixture;
    auto spec = SourceSpec(fixture);
    spec.urlTemplate = fixture.server.Url("valid", "/tiles/{z}/{unknown}/{y}.png");
    CHECK_FALSE(fixture.core->state->CreateLayerSource(spec).IsSuccess());
    spec.urlTemplate = fixture.server.Url("valid", "/tiles/{z}/{x}/{-y}.png");
    REQUIRE(fixture.core->state->CreateLayerSource(spec).IsSuccess());
    const auto resolved = fixture.core->session->ResolveCrs({CrsDialect::Authority, "EPSG:4326"});
    REQUIRE(resolved.IsSuccess());
    spec.crs = *fixture.Await(*resolved.GetValue()).GetCrs().GetValue();
    CHECK_FALSE(fixture.core->state->CreateLayerSource(spec).IsSuccess());
}

TEST_CASE("XyzReverseRowsReprojectAndMissingTileDoesNotEraseOtherLayers")
{
    SceneFixture fixture;
    auto spec = SourceSpec(fixture);
    spec.urlTemplate = fixture.server.Url("valid", "/one-missing/{z}/{x}/{-y}.png");
    const auto created = fixture.core->state->CreateLayerSource(spec);
    REQUIRE(created.IsSuccess());
    const auto layer = *created.GetValue();
    const auto base = fixture.Layer("black", "CRS:84");
    auto scene = fixture.Scene(base);
    scene.view.grid = {4, 4, {{-2, 1, 0, 2, 0, -1}}};
    scene.layers.push_back({layer, true, SamplingPolicy::NearestNeighbor});
    const auto frame = fixture.Frame(scene);
    REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Partial);
    REQUIRE_FALSE(frame->GetMetadata().layers[1].status.IsSuccess());
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(pixels.IsSuccess());
    const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
    // 反向行的北侧请求第 1 行，西北缺图透出下面的黑层；南侧应收到第 0 行。
    CHECK(bytes[0] == 0);
    CHECK(bytes[1] == 0);
    CHECK(bytes[3] == 255);
    CHECK(bytes[3 * 4] == 160);
    CHECK(bytes[3 * 4 + 1] == 180);
    CHECK(bytes[3 * pixels.GetValue()->rowStride] == 30);
    CHECK(bytes[3 * pixels.GetValue()->rowStride + 1] == 20);
    IdentifySpec click;
    click.frame = frame;
    click.instanceId = layer->GetInstanceId();
    const auto identify = fixture.core->session->Identify(click);
    REQUIRE(identify.IsSuccess());
    const auto outcome = fixture.Await(*identify.GetValue());
    CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::UnsupportedInput);
    scene.layers[1].isVisible = false;
    const auto hidden = fixture.Frame(scene);
    CHECK(hidden->GetMetadata().completeness == FrameCompleteness::Complete);
    CHECK(fixture.server.RequestCount("/one-missing/1/0/1.png") == 1);
    CHECK(fixture.server.RequestCount("/one-missing/1/1/0.png") == 1);
}
