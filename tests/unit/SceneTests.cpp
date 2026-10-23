#include <catch2/catch_amalgamated.hpp>
#include "../support/ManualNotificationContext.h"
#include "../support/FailingAllocation.h"
#include <mapweaver/FrameSnapshot.h>

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_test;

namespace
{
SceneSpec EmptyScene(RuntimeFixture& fixture)
{
    const auto resolved = fixture.session->ResolveCrs({CrsDialect::Authority, "EPSG:32650"});
    REQUIRE(resolved.IsSuccess());
    const auto task = *resolved.GetValue();
    REQUIRE(WaitFor([&]
    {
        return task->GetOutcome().IsSuccess();
    }));
    const auto crs = task->GetOutcome().GetValue()->GetCrs();
    REQUIRE(crs.IsSuccess());
    SceneSpec scene;
    scene.view.crs = *crs.GetValue();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid.numColumns = 3;
    scene.view.grid.numRows = 2;
    scene.view.grid.transform = {{1000.0, 20.0, 0.0, 2000.0, 0.0, -15.0}};
    return scene;
}
RuntimeOptions Options()
{
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
    return options;
}
std::shared_ptr<const FrameSnapshot> AwaitFrame(const std::shared_ptr<TaskHandle>& task)
{
    REQUIRE(WaitFor([&]
    {
        return task->GetOutcome().IsSuccess();
    }));
    const auto frame = task->GetOutcome().GetValue()->GetFrame();
    REQUIRE(frame.IsSuccess());
    return *frame.GetValue();
}
} // namespace

TEST_CASE("SceneAdmissionFailureKeepsLastAcceptedScene")
{
    RuntimeFixture fixture(Options());
    auto scene = EmptyScene(fixture);
    const auto first = fixture.session->ApplyScene(scene);
    REQUIRE(first.IsSuccess());
    const auto old = AwaitFrame(*first.GetValue());
    REQUIRE(WaitFor([&]
    {
        return fixture.session->GetState().numActiveTasks == 0;
    }));
    const auto before = fixture.session->GetState();
    scene.outputs.rgba8 = false;
    CHECK_FALSE(fixture.session->ApplyScene(scene).IsSuccess());
    CHECK(fixture.session->GetState().generation == before.generation);
    CHECK(fixture.session->GetState().currentTaskId == before.currentTaskId);
    const auto refreshed = fixture.session->Refresh();
    REQUIRE(refreshed.IsSuccess());
    const auto frame = AwaitFrame(*refreshed.GetValue());
    CHECK(frame->GetPixels(PixelFormat::Rgba8Srgb).IsSuccess());
    CHECK(frame->GetMetadata().generation == old->GetMetadata().generation + 1);
    CHECK(frame->GetPixels(static_cast<PixelFormat>(12345)).GetStatus().GetCode() == StatusCode::InvalidArgument);
}

TEST_CASE("ClosedSceneRefreshDoesNotAllocateUnderFullBudget")
{
    RuntimeFixture fixture(Options());
    const auto scene = EmptyScene(fixture);
    const auto applied = fixture.session->ApplyScene(scene);
    REQUIRE(applied.IsSuccess());
    const auto frame = AwaitFrame(*applied.GetValue());
    REQUIRE(WaitFor([&]
    {
        return fixture.session->GetState().numActiveTasks == 0;
    }));
    auto ledger = fixture.state->GetBudgetLedger();
    const auto reserve = ledger.TryReserve(Options().budgetLimits.numTotalBytes - ledger.GetUsedBytes());
    REQUIRE(reserve.IsSuccess());
    const auto before = fixture.session->GetState();
    CHECK(fixture.session->ApplyScene(scene).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(fixture.session->GetState().generation == before.generation);
    const auto close = fixture.session->Close();
    CHECK(fixture.session->Refresh().GetStatus().GetCode() == StatusCode::Closed);
    CHECK_FALSE(frame->GetPixels(PixelFormat::Rgba8Srgb).GetValue()->data == nullptr);
}

TEST_CASE("ClosedSessionReleasesSceneButNotExternalFrame")
{
    RuntimeFixture fixture(Options());
    std::weak_ptr<const CrsSnapshot> observer;
    std::shared_ptr<const FrameSnapshot> retained;
    {
        const auto scene = EmptyScene(fixture);
        observer = scene.view.crs;
        const auto applied = fixture.session->ApplyScene(scene);
        REQUIRE(applied.IsSuccess());
        retained = AwaitFrame(*applied.GetValue());
    }
    const auto close = fixture.state->Close();
    REQUIRE(WaitFor([&]
    {
        return close->GetState().IsQuiescent();
    }));
    CHECK_FALSE(observer.expired());
    std::thread release([owned = std::move(retained)]() mutable
    {
        owned.reset();
    });
    release.join();
    CHECK(observer.expired());
}

TEST_CASE("SceneQueuedCancelAndAllocationAdmissionRollback")
{
    auto options = Options();
    options.budgetLimits.numCpuSlots = 1;
    RuntimeFixture fixture(options);
    const auto scene = EmptyScene(fixture);
    REQUIRE(WaitFor([&]
    {
        return fixture.session->GetState().numActiveTasks == 0;
    }));
    int numRefusals = 0;
    for (int index = 0; index < 14; index++)
    {
        const auto generation = fixture.session->GetState().generation;
        FailAllocationAfter(index);
        try
        {
            const auto applied = fixture.session->ApplyScene(scene);
            ResetAllocationFailure();
            if (applied.IsSuccess())
            {
                REQUIRE(WaitFor([&]
                {
                    return (*applied.GetValue())->GetOutcome().IsSuccess();
                }));
            }
            else
            {
                CHECK(fixture.session->GetState().generation == generation);
                numRefusals++;
            }
        }
        catch (const std::bad_alloc&)
        {
            ResetAllocationFailure();
            CHECK(fixture.session->GetState().generation == generation);
            numRefusals++;
        }
        REQUIRE(WaitFor([&]
        {
            return fixture.session->GetState().numActiveTasks == 0;
        }));
    }
    CHECK(numRefusals > 0);
    Gate entered;
    Gate release;
    const RuntimeCleanup cleanup(fixture, {&release});
    auto blocking = FailureWork();
    blocking.execute = [&](const WorkContext&)
    {
        entered.Open();
        release.Wait();
        return WorkResult::Failure(TaskOutcomeKind::Crs, Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, std::string()));
    };
    REQUIRE(fixture.Submit(std::move(blocking)).IsSuccess());
    REQUIRE(entered.Wait());
    const auto queued = fixture.session->ApplyScene(scene);
    REQUIRE(queued.IsSuccess());
    CHECK((*queued.GetValue())->GetState() == TaskState::Queued);
    CHECK((*queued.GetValue())->Cancel().IsSuccess());
    CHECK((*queued.GetValue())->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::Canceled);
    CHECK_FALSE((*queued.GetValue())->GetOutcome().GetValue()->GetFrame().IsSuccess());
    release.Open();
}
