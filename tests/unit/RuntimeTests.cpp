#include <catch2/catch_amalgamated.hpp>
#include "../support/ManualNotificationContext.h"
#include "../support/FailingAllocation.h"
#include <mapweaver/Runtime.h>

#include <atomic>
#include <cstdio>
#include <thread>

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_test;

TEST_CASE("ContinuationKeepsLogicalTaskQuotaAndDeadline")
{
    RuntimeOptions options;
    options.budgetLimits.numTasks = 1;
    options.budgetLimits.numSessionTasks = 1;
    options.budgetLimits.numWorkNodes = 1;
    options.budgetLimits.numSessionWorkNodes = 1;
    options.budgetLimits.cpuTimeout = std::chrono::seconds(15);
    options.budgetLimits.metadataDeadline = std::chrono::seconds(10);
    RuntimeFixture fixture(options);
    Gate secondEntered;
    Gate release;
    const RuntimeCleanup cleanup(fixture, {&release});
    auto request = FailureWork(false);
    request.execute = [&](const WorkContext& firstContext)
    {
        WorkResult intermediate;
        intermediate.kind = TaskOutcomeKind::Crs;
        intermediate.completionStatus = Status::Ok();
        intermediate.continueCpu = [&, firstDeadline = firstContext.deadline](const WorkContext& secondContext)
        {
            CHECK(secondContext.deadline <= firstDeadline);
            secondEntered.Open();
            release.Wait();
            return WorkResult::Failure(TaskOutcomeKind::Crs, secondContext.GetStopStatus());
        };
        return intermediate;
    };
    const auto accepted = fixture.Submit(std::move(request));
    REQUIRE(accepted.IsSuccess());
    REQUIRE(secondEntered.Wait());
    const auto task = *accepted.GetValue();
    CHECK_FALSE(task->GetOutcome().IsSuccess());
    CHECK(fixture.session->GetState().numActiveTasks == 1);
    CHECK(fixture.Submit(FailureWork(false)).GetStatus().GetCode() == StatusCode::QueueFull);
    CHECK(task->Cancel().IsSuccess());
    const auto close = fixture.state->Close();
    CHECK_FALSE(close->GetState().IsQuiescent());
    release.Open();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    CHECK(task->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::Canceled);
}

TEST_CASE("QueueRejectKeepsOldIntent")
{
    RuntimeOptions options;
    options.budgetLimits.numTasks = 1;
    options.budgetLimits.numSessionTasks = 1;
    options.budgetLimits.numWorkNodes = 1;
    options.budgetLimits.numSessionWorkNodes = 1;
    options.budgetLimits.numCpuSlots = 1;
    RuntimeFixture fixture(options);
    Gate entered;
    Gate release;
    std::atomic<bool> wasStopped{false};
    const RuntimeCleanup cleanup(fixture, {&release});
    auto request = FailureWork(true);
    request.execute = [&](const WorkContext& context)
    {
        entered.Open();
        release.Wait();
        wasStopped = context.IsStopRequested();
        return WorkResult::Failure(TaskOutcomeKind::Crs, Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, std::string()));
    };
    const auto first = fixture.Submit(std::move(request));
    REQUIRE(first.IsSuccess());
    REQUIRE(entered.Wait());
    const auto before = fixture.session->GetState();
    const auto second = fixture.Submit(FailureWork(true));
    REQUIRE_FALSE(second.IsSuccess());
    CHECK(second.GetStatus().GetCode() == StatusCode::QueueFull);
    CHECK(fixture.session->GetState().generation == before.generation);
    CHECK(fixture.session->GetState().currentTaskId == before.currentTaskId);
    release.Open();
    const auto task = *first.GetValue();
    REQUIRE(WaitFor([&]
                    {
                        return task->GetOutcome().IsSuccess();
                    }));
    CHECK(task->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::UnsupportedInput);
    CHECK_FALSE(wasStopped.load());
}

TEST_CASE("RuntimeCloseDoesNotWaitForHostQueue")
{
    RuntimeFixture fixture;
    const auto context = std::make_shared<ManualNotificationContext>();
    std::atomic<int> numCalls{0};
    const auto binding = fixture.session->BindNotifications(context, [&](const Notification&)
                                                            {
                                                                numCalls++;
                                                            });
    REQUIRE(binding.IsSuccess());
    REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
    const auto heldTicket = context->Take();
    REQUIRE(heldTicket);
    Gate entered;
    Gate release;
    const RuntimeCleanup cleanup(fixture, {&release});
    auto request = FailureWork();
    request.execute = [&](const WorkContext&)
    {
        entered.Open();
        release.Wait();
        return WorkResult::Failure(TaskOutcomeKind::Crs, Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, std::string()));
    };
    REQUIRE(fixture.Submit(std::move(request)).IsSuccess());
    REQUIRE(entered.Wait());
    const auto close = fixture.state->Close();
    CHECK(close == fixture.state->Close());
    CHECK_FALSE(close->GetState().IsQuiescent());
    CHECK(heldTicket->Execute() == TicketResult::Invalidated);
    CHECK(numCalls.load() == 0);
    release.Open();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    CHECK(close->GetState().IsUserAccessClosed());
    CHECK(close->GetState().AreOwnedThreadsStopped());
    CHECK_FALSE(fixture.state->CreateMapSession().IsSuccess());
}

TEST_CASE("CancelOutcomeIsIndependentOfPhysicalStop")
{
    RuntimeFixture fixture;
    Gate entered;
    Gate release;
    const RuntimeCleanup cleanup(fixture, {&release});
    auto request = FailureWork();
    request.execute = [&](const WorkContext&)
    {
        entered.Open();
        release.Wait();
        return WorkResult::Failure(TaskOutcomeKind::Crs, Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, std::string()));
    };
    const auto accepted = fixture.Submit(std::move(request));
    REQUIRE(accepted.IsSuccess());
    const auto task = *accepted.GetValue();
    REQUIRE(entered.Wait());
    CHECK(task->GetOutcome().GetStatus().GetCode() == StatusCode::NotReady);
    CHECK(task->Cancel().IsSuccess());
    const auto outcome = task->GetOutcome();
    REQUIRE(outcome.IsSuccess());
    CHECK(outcome.GetValue()->GetCompletionStatus().GetCode() == StatusCode::Canceled);
    CHECK(outcome.GetValue()->GetCrs().GetStatus().GetCode() == StatusCode::Canceled);
    CHECK(outcome.GetValue()->GetFrame().GetStatus().GetCode() == StatusCode::WrongResultKind);
    const auto close = fixture.session->Close();
    CHECK_FALSE(close->GetState().IsQuiescent());
    release.Open();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    CHECK(task->GetState() == TaskState::Canceled);
}

TEST_CASE("FacadeReleaseAndIndependentSessionClose")
{
    const auto created = Runtime::Create(RuntimeOptions());
    REQUIRE(created.IsSuccess());
    auto runtime = *created.GetValue();
    auto session = *runtime->CreateMapSession().GetValue();
    const auto independent = *runtime->CreateMapSession().GetValue();
    CHECK_FALSE(session->Refresh().IsSuccess());
    const auto sessionClose = session->Close();
    session.reset();
    REQUIRE(WaitFor([&]
                    {
                        return sessionClose->GetState().IsQuiescent();
                    }));
    CHECK(independent->GetState().isOpen);
    const auto runtimeClose = runtime->Close();
    std::thread release([owned = std::move(runtime)]() mutable
                        {
                            owned.reset();
                        });
    release.join();
    REQUIRE(WaitFor([&]
                    {
                        return runtimeClose->GetState().IsQuiescent();
                    }));
    CHECK_FALSE(independent->GetState().isOpen);
}

TEST_CASE("SteadyDeadlineAndQueuedExpiry")
{
    ControlledClock clock;
    const auto start = clock.Now();
    const auto deadline = EarlierDeadline(start, std::chrono::seconds(60), start + std::chrono::seconds(20), std::chrono::seconds(30));
    CHECK(deadline == start + std::chrono::seconds(50));
    clock.Advance(std::chrono::seconds(51));
    CHECK(clock.Now() > deadline);
    RuntimeOptions options;
    options.budgetLimits.numCpuSlots = 1;
    options.budgetLimits.queueTimeout = std::chrono::milliseconds(30);
    options.budgetLimits.cpuTimeout = std::chrono::seconds(5);
    RuntimeFixture fixture(options);
    Gate entered;
    Gate release;
    std::atomic<bool> ran{false};
    const RuntimeCleanup cleanup(fixture, {&release});
    auto request = FailureWork();
    request.execute = [&](const WorkContext&)
    {
        entered.Open();
        release.Wait();
        return WorkResult::Failure(TaskOutcomeKind::Crs, Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, std::string()));
    };
    REQUIRE(fixture.Submit(std::move(request)).IsSuccess());
    REQUIRE(entered.Wait());
    auto queued = FailureWork();
    queued.execute = [&](const WorkContext&)
    {
        ran = true;
        return WorkResult::Failure(TaskOutcomeKind::Crs, Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, std::string()));
    };
    const auto accepted = fixture.Submit(std::move(queued));
    REQUIRE(accepted.IsSuccess());
    const auto task = *accepted.GetValue();
    REQUIRE(WaitFor([&]
                    {
                        return task->GetOutcome().IsSuccess();
                    }));
    CHECK(task->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::DeadlineExceeded);
    CHECK_FALSE(ran.load());
    release.Open();
}

TEST_CASE("CanceledQueueRetainsNodeUntilCaptureCleanup")
{
    struct BlockingRelease
    {
        BlockingRelease(Gate& entered, Gate& release)
            : entered(entered), release(release)
        {
        }
        ~BlockingRelease()
        {
            entered.Open();
            release.Wait();
        }
        Gate& entered;
        Gate& release;
    };
    RuntimeOptions options;
    options.budgetLimits.numCpuSlots = 1;
    options.budgetLimits.numTasks = 3;
    options.budgetLimits.numSessionTasks = 3;
    options.budgetLimits.numWorkNodes = 2;
    options.budgetLimits.numSessionWorkNodes = 2;
    RuntimeFixture fixture(options);
    Gate workEntered;
    Gate workRelease;
    Gate cleanupEntered;
    Gate cleanupRelease;
    const RuntimeCleanup cleanup(fixture, {&workRelease, &cleanupRelease});
    auto first = FailureWork();
    first.execute = [&](const WorkContext&)
    {
        workEntered.Open();
        workRelease.Wait();
        return WorkResult::Failure(TaskOutcomeKind::Crs, Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, std::string()));
    };
    REQUIRE(fixture.Submit(std::move(first)).IsSuccess());
    REQUIRE(workEntered.Wait());
    auto capture = std::make_shared<BlockingRelease>(cleanupEntered, cleanupRelease);
    auto queued = FailureWork();
    queued.execute = [capture](const WorkContext&)
    {
        return WorkResult::Failure(TaskOutcomeKind::Crs, Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, std::string()));
    };
    const auto accepted = fixture.Submit(std::move(queued));
    REQUIRE(accepted.IsSuccess());
    capture.reset();
    CHECK((*accepted.GetValue())->Cancel().IsSuccess());
    REQUIRE(cleanupEntered.Wait());
    const auto third = fixture.Submit(FailureWork());
    CHECK_FALSE(third.IsSuccess());
    if (!third.IsSuccess())
    {
        CHECK(third.GetStatus().GetCode() == StatusCode::QueueFull);
    }
    cleanupRelease.Open();
    workRelease.Open();
}

TEST_CASE("LastSessionFacadeReleaseCancelsWithoutWaiting")
{
    RuntimeFixture fixture;
    Gate entered;
    Gate release;
    const RuntimeCleanup cleanup(fixture, {&release});
    auto request = FailureWork();
    request.execute = [&](const WorkContext&)
    {
        entered.Open();
        release.Wait();
        return WorkResult::Failure(TaskOutcomeKind::Crs, Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, std::string()));
    };
    const auto accepted = fixture.Submit(std::move(request));
    REQUIRE(accepted.IsSuccess());
    REQUIRE(entered.Wait());
    auto session = std::move(fixture.session);
    Gate released;
    std::thread releaser([owned = std::move(session), &released]() mutable
                         {
                             owned.reset();
                             released.Open();
                         });
    const bool returnedBeforeWork = released.Wait();
    // 即使实现错误地等待，测试也必须释放工作并join，不能留下自己的悬空线程。
    release.Open();
    releaser.join();
    REQUIRE(returnedBeforeWork);
    CHECK((*accepted.GetValue())->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::Canceled);
}

TEST_CASE("AllocationFailureRollsBackSessionAdmission")
{
    RuntimeFixture fixture;
    int numFailures = 0;
    for (int index = 0; index < 12; index++)
    {
        std::fprintf(stderr, "session allocation point %d\n", index);
        FailAllocationAfter(index);
        try
        {
            const auto created = fixture.state->CreateMapSession();
            ResetAllocationFailure();
            if (created.IsSuccess())
            {
                const auto close = (*created.GetValue())->Close();
                REQUIRE(WaitFor([&]
                                {
                                    return close->GetState().IsQuiescent();
                                }));
            }
        }
        catch (const std::bad_alloc&)
        {
            ResetAllocationFailure();
            numFailures++;
        }
    }
    CHECK(numFailures >= 6);
    CHECK(fixture.state->CreateMapSession().IsSuccess());
}

TEST_CASE("LiveSessionAndBindingQuotasDoNotSilentlyClamp")
{
    RuntimeOptions options;
    options.budgetLimits.numSessions = 2;
    options.budgetLimits.numBindings = 2;
    RuntimeFixture fixture(options);
    auto second = *fixture.state->CreateMapSession().GetValue();
    CHECK_FALSE(fixture.state->CreateMapSession().IsSuccess());
    const auto close = second->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    CHECK_FALSE(fixture.state->CreateMapSession().IsSuccess());
    second.reset();
    std::shared_ptr<MapSession> replacement;
    REQUIRE(WaitFor([&]
                    {
                        const auto created = fixture.state->CreateMapSession();
                        if (created.IsSuccess())
                        {
                            replacement = *created.GetValue();
                            return true;
                        }
                        return false;
                    }));
    const auto context = std::make_shared<ManualNotificationContext>();
    auto firstBinding = *fixture.session->BindNotifications(context, [](const Notification&)
                                                            {
                                                            })
                             .GetValue();
    const auto secondBinding = *fixture.session->BindNotifications(context, [](const Notification&)
                                                                   {
                                                                   })
                                    .GetValue();
    CHECK_FALSE(fixture.session->BindNotifications(context, [](const Notification&)
                                                   {
                                                   })
                    .IsSuccess());
    const auto bindingClose = firstBinding->Close();
    REQUIRE(WaitFor([&]
                    {
                        return bindingClose->GetState().IsQuiescent();
                    }));
    CHECK_FALSE(fixture.session->BindNotifications(context, [](const Notification&)
                                                   {
                                                   })
                    .IsSuccess());
    firstBinding.reset();
    std::shared_ptr<NotificationBinding> rebound;
    REQUIRE(WaitFor([&]
                    {
                        const auto created = fixture.session->BindNotifications(context, [](const Notification&)
                                                                                {
                                                                                });
                        if (created.IsSuccess())
                        {
                            rebound = *created.GetValue();
                            return true;
                        }
                        return false;
                    }));
}

TEST_CASE("CpuDeadlineRetainsRunningResourcesAndAsyncExceptionIsIsolated")
{
    SECTION("Timeout is a logical result, not physical resource release")
    {
        RuntimeOptions options;
        options.budgetLimits.numCpuSlots = 1;
        options.budgetLimits.numTasks = 1;
        options.budgetLimits.numSessionTasks = 1;
        options.budgetLimits.cpuTimeout = std::chrono::milliseconds(30);
        RuntimeFixture fixture(options);
        Gate entered;
        Gate release;
        const RuntimeCleanup cleanup(fixture, {&release});
        auto request = FailureWork();
        request.execute = [&](const WorkContext&)
        {
            entered.Open();
            release.Wait();
            return WorkResult::Failure(TaskOutcomeKind::Crs, Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, std::string()));
        };
        const auto accepted = fixture.Submit(std::move(request));
        REQUIRE(accepted.IsSuccess());
        REQUIRE(entered.Wait());
        const auto task = *accepted.GetValue();
        REQUIRE(WaitFor([&]
                        {
                            return task->GetOutcome().IsSuccess();
                        }));
        CHECK(task->GetState() == TaskState::TimedOut);
        CHECK_FALSE(fixture.Submit(FailureWork()).IsSuccess());
        const auto close = fixture.state->Close();
        CHECK_FALSE(close->GetState().IsQuiescent());
        release.Open();
        REQUIRE(WaitFor([&]
                        {
                            return close->GetState().IsQuiescent();
                        }));
        CHECK(task->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::DeadlineExceeded);
    }
    SECTION("Captured ordinary exception is a failed task, not a stopped runtime")
    {
        RuntimeFixture fixture;
        auto request = FailureWork();
        request.execute = [](const WorkContext&) -> WorkResult
        {
            throw std::runtime_error("private-work-exception-sentinel");
        };
        const auto accepted = fixture.Submit(std::move(request));
        REQUIRE(accepted.IsSuccess());
        const auto task = *accepted.GetValue();
        REQUIRE(WaitFor([&]
                        {
                            return task->GetOutcome().IsSuccess();
                        }));
        const auto outcome = task->GetOutcome();
        CHECK(outcome.GetValue()->GetCompletionStatus().GetCode() == StatusCode::InternalError);
        CHECK(outcome.GetValue()->GetCompletionStatus().GetDiagnostic().empty());
        CHECK(fixture.session->GetState().isOpen);
        CHECK(fixture.Submit(FailureWork()).IsSuccess());
    }
}
