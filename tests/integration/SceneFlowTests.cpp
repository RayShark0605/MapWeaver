#include "../support/SceneFixture.h"
#include <cmath>
#include <cstring>

using namespace mapweaver;
using namespace mapweaver_test;

TEST_CASE("TwoConnectionsTwoInstances")
{
    SceneFixture fixture;
    const auto black = fixture.Layer("black");
    const auto red = fixture.Layer("red");
    const auto duplicate = fixture.core->state->CreateLayerSource(*red->GetWmsSelection());
    REQUIRE(duplicate.IsSuccess());
    auto scene = fixture.Scene(black);
    scene.layers.push_back({red, true});
    scene.layers.push_back({*duplicate.GetValue(), false});
    const auto frame = fixture.Frame(scene);
    const auto& metadata = frame->GetMetadata();
    CHECK(metadata.numVisibleLayers == 2);
    CHECK(metadata.numSucceededLayers == 2);
    CHECK(metadata.completeness == FrameCompleteness::Complete);
    const auto rgba = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(rgba.IsSuccess());
    const auto* pixels = static_cast<const std::uint8_t*>(rgba.GetValue()->data);
    CHECK(pixels[0] == 188);
    CHECK(pixels[1] == 0);
    CHECK(pixels[3] == 255);
    CHECK(rgba.GetValue()->rowStride == 12);
    CHECK(rgba.GetValue()->numBytes == 24);
    const auto floating = frame->GetPixels(PixelFormat::RgbaFloat32LinearPremultiplied);
    REQUIRE(floating.IsSuccess());
    CHECK(reinterpret_cast<std::uintptr_t>(floating.GetValue()->data) % alignof(float) == 0);
    CHECK(std::abs(static_cast<const float*>(floating.GetValue()->data)[0] - 128.0 / 255.0) < 1e-6);
    CHECK(fixture.server.RequestCount("/scene/black/map") == 1);
    CHECK(fixture.server.RequestCount("/scene/red/map") == 1);
    scene.layers[2].isVisible = true;
    const auto next = fixture.Frame(scene);
    CHECK(next->GetMetadata().generation == metadata.generation + 1);
    CHECK(fixture.server.RequestCount("/scene/red/map") == 3);
    CHECK(black->GetWmsSelection()->crsIdentifier == "EPSG:4326");
    CHECK(red->GetWmsSelection()->source != black->GetWmsSelection()->source);
}

TEST_CASE("InvalidWarpGridRejectedBeforeNetwork")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("red");
    auto scene = fixture.Scene(layer);
    const auto original = fixture.Frame(scene);
    const auto before = fixture.core->session->GetState();
    const auto resolved = fixture.core->session->ResolveCrs({CrsDialect::Authority, "EPSG:3857"});
    REQUIRE(resolved.IsSuccess());
    scene.view.crs = *fixture.Await(*resolved.GetValue()).GetCrs().GetValue();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid.transform[1] = 0;
    scene.view.grid.transform[2] = 0;
    const auto rejected = fixture.core->session->ApplyScene(scene);
    REQUIRE_FALSE(rejected.IsSuccess());
    CHECK(rejected.GetStatus().GetCode() == StatusCode::InvalidArgument);
    CHECK(fixture.core->session->GetState().generation == before.generation);
    CHECK(fixture.core->session->GetState().currentTaskId == before.currentTaskId);
    CHECK(fixture.server.RequestCount("/scene/red/map") == 1);
    const auto refresh = fixture.core->session->Refresh();
    REQUIRE(refresh.IsSuccess());
    const auto renewed = *fixture.Await(*refresh.GetValue()).GetFrame().GetValue();
    CHECK(renewed->GetMetadata().view.crs == original->GetMetadata().view.crs);
    CHECK(fixture.server.RequestCount("/scene/red/map") == 2);
}

TEST_CASE("PartialFailedTransparentEmpty")
{
    SceneFixture fixture;
    const auto black = fixture.Layer("black");
    const auto bad = fixture.Layer("bad");
    const auto transparent = fixture.Layer("transparent");
    auto scene = fixture.Scene(black);
    scene.layers.push_back({bad, true});
    const auto applied = fixture.core->session->ApplyScene(scene);
    REQUIRE(applied.IsSuccess());
    const auto partial = fixture.Await(*applied.GetValue());
    CHECK((*applied.GetValue())->GetState() == TaskState::Partial);
    CHECK(partial.GetCompletionStatus().GetCode() == StatusCode::PartialResult);
    REQUIRE(partial.GetFrame().IsSuccess());
    CHECK((*partial.GetFrame().GetValue())->GetMetadata().completeness == FrameCompleteness::Partial);
    scene.layers = {{bad, true}};
    const auto failed = fixture.core->session->ApplyScene(scene);
    REQUIRE(failed.IsSuccess());
    const auto failure = fixture.Await(*failed.GetValue());
    CHECK((*failed.GetValue())->GetState() == TaskState::Failed);
    CHECK_FALSE(failure.GetFrame().IsSuccess());
    scene.layers = {{transparent, true}};
    const auto normal = fixture.Frame(scene);
    CHECK(normal->GetMetadata().completeness == FrameCompleteness::Complete);
    const auto* transparentPixel = static_cast<const std::uint8_t*>(normal->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data);
    CHECK(transparentPixel[0] == 10);
    CHECK(transparentPixel[3] == 0);
    scene.layers.clear();
    const auto empty = fixture.Frame(scene);
    CHECK(empty->GetMetadata().completeness == FrameCompleteness::Empty);
    CHECK(empty->GetMetadata().numVisibleLayers == 0);
    CHECK(static_cast<const std::uint8_t*>(empty->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data)[0] == 0);
    CHECK(static_cast<const std::uint8_t*>(empty->GetWhiteBackgroundPixels().GetValue()->data)[0] == 255);
}

TEST_CASE("RetainedFrameDoesNotMutate")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("red");
    auto scene = fixture.Scene(layer);
    auto frame = fixture.Frame(scene);
    const auto first = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(first.IsSuccess());
    std::vector<std::uint8_t> original(static_cast<const std::uint8_t*>(first.GetValue()->data), static_cast<const std::uint8_t*>(first.GetValue()->data) + first.GetValue()->numBytes);
    scene.outputs.rgba8 = false;
    scene.outputs.whiteBackground = false;
    const auto next = fixture.Frame(scene);
    CHECK(next->GetPixels(PixelFormat::Rgba8Srgb).GetStatus().GetCode() == StatusCode::OutputNotGenerated);
    CHECK(next->GetWhiteBackgroundPixels().GetStatus().GetCode() == StatusCode::OutputNotGenerated);
    CHECK(next->GetPixels(PixelFormat::RgbaFloat32LinearPremultiplied).IsSuccess());
    const auto close = fixture.core->state->Close();
    REQUIRE(WaitFor([&]
    {
        return close->GetState().IsQuiescent();
    }));
    CHECK(std::memcmp(frame->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data, original.data(), original.size()) == 0);
    CHECK(frame->GetMetadata().generation < next->GetMetadata().generation);
    const auto used = fixture.core->state->GetBudgetLedger().GetUsedBytes();
    std::thread releaser([owned = std::move(frame)]() mutable
    {
        owned.reset();
    });
    releaser.join();
    CHECK(fixture.core->state->GetBudgetLedger().GetUsedBytes() < used);
}

TEST_CASE("SceneNonWhitelistEngineeringAndActualReorder")
{
    SceneFixture fixture;
    for (const auto& identifier : {"EPSG:32650", "LOCAL:fixture"})
    {
        const auto layer = fixture.Layer("red", identifier);
        auto scene = fixture.Scene(layer);
        scene.view.grid.transform = {{1000.0, 20.0, 0.0, 2000.0, 0.0, -15.0}};
        const auto frame = fixture.Frame(scene);
        CHECK(frame->GetMetadata().view.crs == layer->GetCrs());
        CHECK(frame->GetMetadata().layers[0].source->GetWmsSelection()->crsIdentifier == identifier);
    }
    const auto pattern = fixture.Layer("pattern");
    auto scene = fixture.Scene(pattern);
    scene.view.grid.numColumns = 2;
    scene.view.grid.numRows = 3;
    scene.view.grid.transform = {{70.0, 0.0, -20.0, 50.0, -15.0, 0.0}};
    const auto frame = fixture.Frame(scene);
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(pixels.IsSuccess());
    const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
    CHECK(bytes[0] == 30);
    CHECK(bytes[4] == 60);
    CHECK(bytes[8] == 20);
    CHECK(bytes[20] == 40);
    CHECK(frame->GetMetadata().layers[0].encodedWidth == 3);
    CHECK(frame->GetMetadata().layers[0].encodedHeight == 2);
}

TEST_CASE("SceneResponseMimeUsesCompatibleWhitespaceAndRejectsWrongType")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("mime");
    const auto frame = fixture.Frame(fixture.Scene(layer));
    CHECK(frame->GetMetadata().numSucceededLayers == 1);
    const auto wrong = fixture.Layer("wrong-mime");
    const auto applied = fixture.core->session->ApplyScene(fixture.Scene(wrong));
    REQUIRE(applied.IsSuccess());
    const auto outcome = fixture.Await(*applied.GetValue());
    CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::UnexpectedResponse);
    CHECK_FALSE(outcome.GetFrame().IsSuccess());
}

TEST_CASE("EmptyMapResponseIsRemoteFailureNotInvalidArgumentsOrTransparentImage")
{
    SceneFixture fixture;
    const auto empty = fixture.Layer("empty-image");
    const auto applied = fixture.core->session->ApplyScene(fixture.Scene(empty));
    REQUIRE(applied.IsSuccess());
    const auto outcome = fixture.Await(*applied.GetValue());
    CHECK((*applied.GetValue())->GetState() == TaskState::Failed);
    CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::UnexpectedResponse);
    CHECK(outcome.GetCompletionStatus().GetDiagnostic().find("0") != std::string::npos);
    CHECK_FALSE(outcome.GetFrame().IsSuccess());
    const auto transparent = fixture.Layer("transparent");
    const auto frame = fixture.Frame(fixture.Scene(transparent));
    CHECK(frame->GetMetadata().completeness == FrameCompleteness::Complete);
    CHECK(static_cast<const std::uint8_t*>(frame->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data)[3] == 0);
}

TEST_CASE("IndependentSourceLimitOrStageTimeoutCanProducePartial")
{
    for (const auto& kind : {"large", "slow-layer"})
    {
        RuntimeOptions options;
        options.budgetLimits.numImageBodyBytes = 128;
        options.budgetLimits.transferTimeout = std::chrono::milliseconds(300);
        SceneFixture fixture(options);
        const auto black = fixture.Layer("black");
        const auto limited = fixture.Layer(kind);
        auto scene = fixture.Scene(black);
        scene.layers.push_back({limited, true});
        const auto applied = fixture.core->session->ApplyScene(scene);
        REQUIRE(applied.IsSuccess());
        const auto outcome = fixture.Await(*applied.GetValue());
        INFO(kind);
        CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::PartialResult);
        const auto frame = outcome.GetFrame();
        CHECK(frame.IsSuccess());
        if (frame.IsSuccess())
        {
            CHECK((*frame.GetValue())->GetMetadata().numSucceededLayers == 1);
            CHECK((*frame.GetValue())->GetMetadata().layers[1].status.GetCode() == (std::string(kind) == "large" ? StatusCode::ResourceExhausted : StatusCode::DeadlineExceeded));
            CHECK(static_cast<const std::uint8_t*>((*frame.GetValue())->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data)[3] == 255);
        }
    }
}
