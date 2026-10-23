#include "../support/SceneFixture.h"

using namespace mapweaver;
using namespace mapweaver_test;

TEST_CASE("NewRefreshCannotUseOldRead")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("refresh");
    const auto scene = fixture.Scene(layer);
    const auto first = fixture.core->session->ApplyScene(scene);
    REQUIRE(first.IsSuccess());
    REQUIRE(WaitFor([&]
    {
        return fixture.server.RequestCount("/scene/refresh/map") == 1;
    }));
    const auto second = fixture.core->session->Refresh();
    REQUIRE(second.IsSuccess());
    const auto outcome = fixture.Await(*second.GetValue());
    REQUIRE(outcome.GetCompletionStatus().IsSuccess());
    const auto frame = *outcome.GetFrame().GetValue();
    CHECK(frame->GetMetadata().generation == 2);
    CHECK(frame->GetMetadata().taskId == fixture.core->session->GetState().currentTaskId);
    const auto* pixels = static_cast<const std::uint8_t*>(frame->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data);
    CHECK(pixels[0] == 0);
    CHECK(pixels[2] == 255);
    CHECK(fixture.server.RequestCount("/scene/refresh/map") == 2);
    REQUIRE(WaitFor([&]
    {
        return fixture.server.RequestCount("/scene/old-read-released") == 1;
    }));
    CHECK(fixture.Await(*first.GetValue()).GetCompletionStatus().GetCode() == StatusCode::Canceled);
    CHECK_FALSE(fixture.Await(*first.GetValue()).GetFrame().IsSuccess());
}

TEST_CASE("CancelAndCloseAtEveryStage")
{
    SceneFixture fixture;
    const auto layer = fixture.Layer("held");
    const auto scene = fixture.Scene(layer);
    const auto applied = fixture.core->session->ApplyScene(scene);
    REQUIRE(applied.IsSuccess());
    REQUIRE(WaitFor([&]
    {
        return fixture.server.RequestCount("/scene/held/map") == 1;
    }));
    const auto before = std::chrono::steady_clock::now();
    const auto close = fixture.core->state->Close();
    CHECK(std::chrono::steady_clock::now() - before < std::chrono::seconds(1));
    CHECK(fixture.Await(*applied.GetValue()).GetCompletionStatus().GetCode() == StatusCode::Canceled);
    CHECK_FALSE(fixture.Await(*applied.GetValue()).GetFrame().IsSuccess());
    REQUIRE(WaitFor([&]
    {
        return close->GetState().IsQuiescent();
    }));
    CHECK(fixture.core->session->Refresh().GetStatus().GetCode() == StatusCode::Closed);
}

TEST_CASE("RetainedFramesReachBudgetAndRecoverWithoutEviction")
{
    RuntimeOptions options;
    options.budgetLimits.numTotalBytes = 128ULL * 1024 * 1024;
    options.budgetLimits.numCacheTargetBytes = 16ULL * 1024 * 1024;
    options.budgetLimits.numDecodedBodyBytes = 64ULL * 1024 * 1024;
    SceneFixture fixture(options);
    const auto source = fixture.Layer("red");
    auto scene = fixture.Scene(source);
    scene.view.grid.numColumns = 1024;
    scene.view.grid.numRows = 1024;
    scene.view.grid.transform = {{10.0, 60.0 / 1024.0, 0.0, 50.0, 0.0, -30.0 / 1024.0}};
    std::vector<std::shared_ptr<const FrameSnapshot>> retained;
    bool refused = false;
    for (unsigned index = 0; index < 16 && !refused; index++)
    {
        const auto applied = fixture.core->session->ApplyScene(scene);
        REQUIRE(applied.IsSuccess());
        const auto outcome = fixture.Await(*applied.GetValue());
        if (outcome.GetCompletionStatus().IsSuccess())
        {
            retained.push_back(*outcome.GetFrame().GetValue());
        }
        else
        {
            CHECK(outcome.GetCompletionStatus().GetCode() == StatusCode::ResourceExhausted);
            CHECK_FALSE(outcome.GetFrame().IsSuccess());
            refused = true;
        }
        REQUIRE(WaitFor([&]
        {
            return fixture.core->session->GetState().numActiveTasks == 0;
        }));
    }
    REQUIRE_FALSE(retained.empty());
    CHECK(refused);
    const auto first = retained.front();
    CHECK(static_cast<const std::uint8_t*>(first->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data)[3] == 128);
    const auto before = fixture.core->state->GetBudgetLedger().GetUsedBytes();
    retained.clear();
    CHECK(fixture.core->state->GetBudgetLedger().GetUsedBytes() < before);
    const auto recovered = fixture.core->session->Refresh();
    REQUIRE(recovered.IsSuccess());
    CHECK(fixture.Await(*recovered.GetValue()).GetCompletionStatus().IsSuccess());
    CHECK(static_cast<const std::uint8_t*>(first->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data)[3] == 128);
}
