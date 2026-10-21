#include <catch2/catch_amalgamated.hpp>
#include "../support/ManualNotificationContext.h"
#include "../support/FailingAllocation.h"

#include <atomic>
#include <cstdio>
#include <thread>

using namespace mapweaver;
using namespace mapweaver_test;

TEST_CASE("TicketRejectDiscardInlineAndThrow")
{
    for (const auto mode : {ManualNotificationContext::Mode::Reject, ManualNotificationContext::Mode::Inactive, ManualNotificationContext::Mode::Inline})
    {
        RuntimeFixture fixture;
        const auto context = std::make_shared<ManualNotificationContext>(mode);
        std::atomic<int> numCalls{0};
        const RuntimeCleanup cleanup(fixture, {});
        const auto binding = fixture.session->BindNotifications(context, [&](const Notification&)
                                                                {
                                                                    numCalls++;
                                                                });
        REQUIRE(binding.IsSuccess());
        REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
        REQUIRE(WaitFor([&]
                        {
                            return !(*binding.GetValue())->GetStatus().IsSuccess();
                        }));
        CHECK(numCalls.load() == 0);
        CHECK(fixture.session->GetState().isOpen);
        const auto code = (*binding.GetValue())->GetStatus().GetCode();
        CHECK((code == StatusCode::NotificationRejected || code == StatusCode::NotificationContextInactive || code == StatusCode::NotificationInlineExecution));
    }
    SECTION("Discard settles once and revokes the binding")
    {
        RuntimeFixture fixture;
        const auto context = std::make_shared<ManualNotificationContext>();
        std::atomic<int> numCalls{0};
        const RuntimeCleanup cleanup(fixture, {});
        const auto binding = *fixture.session->BindNotifications(context, [&](const Notification&)
                                                                 {
                                                                     numCalls++;
                                                                 })
                                  .GetValue();
        REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
        const auto ticket = context->Take();
        REQUIRE(ticket);
        CHECK(ticket->Discard() == TicketResult::Discarded);
        CHECK(ticket->Execute() == TicketResult::AlreadyConsumed);
        CHECK(ticket->Discard() == TicketResult::AlreadyConsumed);
        CHECK(binding->GetStatus().GetCode() == StatusCode::NotificationDiscarded);
        CHECK(numCalls.load() == 0);
    }
    SECTION("Handler exception does not rewrite work outcome or expose exception text")
    {
        RuntimeFixture fixture;
        const auto context = std::make_shared<ManualNotificationContext>();
        const auto binding = *fixture.session->BindNotifications(context, [](const Notification&)
                                                                 {
                                                                     throw std::runtime_error("private-exception-sentinel");
                                                                 })
                                  .GetValue();
        const auto accepted = fixture.Submit(FailureWork());
        REQUIRE(accepted.IsSuccess());
        const auto task = *accepted.GetValue();
        const auto ticket = context->Take();
        REQUIRE(ticket);
        CHECK(ticket->Execute() == TicketResult::HandlerFailed);
        CHECK(binding->GetStatus().GetCode() == StatusCode::NotificationHandlerException);
        CHECK(binding->GetStatus().GetDiagnostic().find("private-exception-sentinel") == std::string::npos);
        REQUIRE(task->GetOutcome().IsSuccess());
        CHECK(task->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::UnsupportedInput);
    }
}

TEST_CASE("RetainedTicketCannotReachReleasedHandler")
{
    RuntimeFixture fixture;
    const auto context = std::make_shared<ManualNotificationContext>();
    auto lifetime = std::make_shared<int>(7);
    const std::weak_ptr<int> weakLifetime = lifetime;
    std::atomic<int> numCalls{0};
    const auto binding = *fixture.session->BindNotifications(context, [lifetime, &numCalls](const Notification&)
                                                             {
                                                                 numCalls++;
                                                             })
                              .GetValue();
    lifetime.reset();
    REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
    const auto ticket = context->Take();
    REQUIRE(ticket);
    const auto close = binding->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    CHECK(weakLifetime.expired());
    CHECK(ticket->Execute() == TicketResult::Invalidated);
    CHECK(numCalls.load() == 0);
}

TEST_CASE("ReentrantCloseRebindAndSessionSerialization")
{
    RuntimeFixture fixture;
    const auto firstContext = std::make_shared<ManualNotificationContext>();
    const auto secondContext = std::make_shared<ManualNotificationContext>();
    std::shared_ptr<NotificationBinding> firstBinding;
    std::shared_ptr<NotificationBinding> secondBinding;
    std::shared_ptr<CloseHandle> firstClose;
    std::atomic<int> numActive{0};
    std::atomic<int> numSecondCalls{0};
    std::atomic<bool> wasClosedInside{false};
    std::atomic<bool> acceptedInside{false};
    Gate entered;
    Gate release;
    const RuntimeCleanup cleanup(fixture, {&release});
    firstBinding = *fixture.session->BindNotifications(firstContext, [&](const Notification&)
                                                       {
                                                           numActive++;
                                                           firstClose = firstBinding->Close();
                                                           wasClosedInside = firstClose->GetState().IsQuiescent();
                                                           const auto bound = fixture.session->BindNotifications(secondContext, [&](const Notification&)
                                                                                                                 {
                                                                                                                     if (numActive.load() == 0)
                                                                                                                     {
                                                                                                                         numSecondCalls++;
                                                                                                                     }
                                                                                                                 });
                                                           if (bound.IsSuccess())
                                                           {
                                                               secondBinding = *bound.GetValue();
                                                           }
                                                           acceptedInside = fixture.Submit(FailureWork()).IsSuccess();
                                                           entered.Open();
                                                           release.Wait();
                                                           numActive--;
                                                       })
                        .GetValue();
    REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
    const auto firstTicket = firstContext->Take();
    REQUIRE(firstTicket);
    std::thread callback([&]
                         {
                             firstTicket->Execute();
                         });
    const bool didEnter = entered.Wait();
    release.Open();
    callback.join();
    REQUIRE(didEnter);
    CHECK_FALSE(wasClosedInside.load());
    CHECK(acceptedInside.load());
    REQUIRE(firstClose);
    REQUIRE(WaitFor([&]
                    {
                        return firstClose->GetState().IsQuiescent();
                    }));
    const auto secondTicket = secondContext->Take();
    REQUIRE(secondTicket);
    CHECK(secondTicket->Execute() == TicketResult::Executed);
    CHECK(numSecondCalls.load() == 1);
}

TEST_CASE("TwoQueuedBindingsCannotEnterSameSessionConcurrently")
{
    RuntimeFixture fixture;
    const auto firstContext = std::make_shared<ManualNotificationContext>();
    const auto secondContext = std::make_shared<ManualNotificationContext>();
    Gate entered;
    Gate release;
    std::atomic<int> numActive{0};
    std::atomic<int> numSecondCalls{0};
    const RuntimeCleanup cleanup(fixture, {&release});
    const auto firstBinding = *fixture.session->BindNotifications(firstContext, [&](const Notification&)
                                                                  {
                                                                      numActive++;
                                                                      entered.Open();
                                                                      release.Wait();
                                                                      numActive--;
                                                                  })
                                   .GetValue();
    const auto secondBinding = *fixture.session->BindNotifications(secondContext, [&](const Notification&)
                                                                   {
                                                                       if (numActive.load() == 0)
                                                                       {
                                                                           numSecondCalls++;
                                                                       }
                                                                   })
                                    .GetValue();
    REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
    const auto firstTicket = firstContext->Take();
    const auto secondTicket = secondContext->Take();
    REQUIRE(firstTicket);
    REQUIRE(secondTicket);
    std::thread first([&]
                      {
                          firstTicket->Execute();
                      });
    const bool didEnter = entered.Wait();
    const auto secondResult = secondTicket->Execute();
    release.Open();
    first.join();
    REQUIRE(didEnter);
    CHECK(secondResult == TicketResult::Deferred);
    const auto resumed = secondContext->Take();
    REQUIRE(resumed);
    CHECK(resumed->Execute() == TicketResult::Executed);
    CHECK(numSecondCalls.load() == 1);
}

TEST_CASE("EarlyOtherThreadIsLegalAndBlockedPostPreventsQuiescence")
{
    class EarlyContext final : public INotificationContext
    {
    public:
        PostResult TryPost(std::shared_ptr<NotificationTicket> ticket) noexcept override
        {
            std::thread executor([ticket]
                                 {
                                     ticket->Execute();
                                 });
            executor.join();
            return PostResult::Accepted;
        }
    };
    SECTION("Another thread may execute before TryPost returns")
    {
        RuntimeFixture fixture;
        std::atomic<int> numCalls{0};
        const RuntimeCleanup cleanup(fixture, {});
        const auto context = std::make_shared<EarlyContext>();
        const auto binding = *fixture.session->BindNotifications(context, [&](const Notification&)
                                                                 {
                                                                     numCalls++;
                                                                 })
                                  .GetValue();
        REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
        REQUIRE(WaitFor([&]
                        {
                            return numCalls.load() == 1;
                        }));
        CHECK(binding->GetStatus().IsSuccess());
    }
    SECTION("Post access is part of the close barrier")
    {
        class BlockingContext final : public INotificationContext
        {
        public:
            PostResult TryPost(std::shared_ptr<NotificationTicket>) noexcept override
            {
                entered.Open();
                release.Wait();
                return PostResult::Rejected;
            }
            Gate entered;
            Gate release;
        };
        RuntimeFixture fixture;
        const auto context = std::make_shared<BlockingContext>();
        const RuntimeCleanup cleanup(fixture, {&context->release});
        const auto binding = *fixture.session->BindNotifications(context, [](const Notification&)
                                                                 {
                                                                 })
                                  .GetValue();
        REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
        REQUIRE(context->entered.Wait());
        const auto close = binding->Close();
        CHECK_FALSE(close->GetState().IsUserAccessClosed());
        CHECK_FALSE(close->GetState().IsQuiescent());
        context->release.Open();
        REQUIRE(WaitFor([&]
                        {
                            return close->GetState().IsQuiescent();
                        }));
    }
}

TEST_CASE("NotificationQuotaCountsRetainedInvalidTickets")
{
    RuntimeOptions options;
    options.budgetLimits.numNotificationTickets = 1;
    RuntimeFixture fixture(options);
    const auto context = std::make_shared<ManualNotificationContext>();
    const auto first = *fixture.session->BindNotifications(context, [](const Notification&)
                                                           {
                                                           })
                            .GetValue();
    REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
    auto retained = context->Take();
    REQUIRE(retained);
    const auto firstClose = first->Close();
    REQUIRE(WaitFor([&]
                    {
                        return firstClose->GetState().IsQuiescent();
                    }));
    const auto second = *fixture.session->BindNotifications(context, [](const Notification&)
                                                            {
                                                            })
                             .GetValue();
    REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
    REQUIRE(WaitFor([&]
                    {
                        return !second->GetStatus().IsSuccess();
                    }));
    CHECK(second->GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(retained->Execute() == TicketResult::Invalidated);
    retained.reset();
    const auto third = *fixture.session->BindNotifications(context, [](const Notification&)
                                                           {
                                                           })
                            .GetValue();
    REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
    const auto restored = context->Take();
    REQUIRE(restored);
    CHECK(restored->Execute() == TicketResult::Executed);
}

TEST_CASE("CancelCompletedTaskAndNewMapIntentRevokeQueuedEvents")
{
    RuntimeFixture fixture;
    const auto context = std::make_shared<ManualNotificationContext>();
    std::atomic<int> numCalls{0};
    std::atomic<std::uint64_t> deliveredTask{0};
    const RuntimeCleanup cleanup(fixture, {});
    const auto binding = *fixture.session->BindNotifications(context, [&](const Notification& event)
                                                             {
                                                                 numCalls++;
                                                                 deliveredTask = event.taskId;
                                                             })
                              .GetValue();
    const auto accepted = fixture.Submit(FailureWork(true));
    REQUIRE(accepted.IsSuccess());
    const auto task = *accepted.GetValue();
    const auto first = context->Take();
    REQUIRE(first);
    CHECK(task->Cancel().IsSuccess());
    CHECK(task->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::UnsupportedInput);
    CHECK(first->Execute() == TicketResult::Invalidated);
    REQUIRE(fixture.Submit(FailureWork(true)).IsSuccess());
    const auto second = context->Take();
    REQUIRE(second);
    REQUIRE(fixture.Submit(FailureWork(true)).IsSuccess());
    const auto newestTask = fixture.session->GetState().currentTaskId;
    CHECK(second->Execute() == TicketResult::Invalidated);
    const auto third = context->Take();
    REQUIRE(third);
    CHECK(third->Execute() == TicketResult::Executed);
    CHECK(numCalls.load() == 1);
    CHECK(deliveredTask.load() == newestTask);
}

TEST_CASE("LastUnconsumedTicketReferenceDisablesBinding")
{
    RuntimeFixture fixture;
    const auto context = std::make_shared<ManualNotificationContext>();
    const auto binding = *fixture.session->BindNotifications(context, [](const Notification&)
                                                             {
                                                             })
                              .GetValue();
    REQUIRE(fixture.Submit(FailureWork()).IsSuccess());
    auto ticket = context->Take();
    REQUIRE(ticket);
    ticket.reset();
    REQUIRE(WaitFor([&]
                    {
                        return !binding->GetStatus().IsSuccess();
                    }));
    CHECK(binding->GetStatus().GetCode() == StatusCode::NotificationDiscarded);
}

TEST_CASE("AllocationFailureReleasesUnacceptedHandlerOutsideControlLock")
{
    struct ReenterOnRelease
    {
        explicit ReenterOnRelease(const std::shared_ptr<MapSession>& session)
            : session(session)
        {
        }
        ~ReenterOnRelease()
        {
            if (const auto owner = session.lock())
            {
                owner->GetState();
            }
        }
        std::weak_ptr<MapSession> session;
    };
    RuntimeFixture fixture;
    const auto context = std::make_shared<ManualNotificationContext>();
    int numFailures = 0;
    for (int index = 0; index < 13; index++)
    {
        std::fprintf(stderr, "binding allocation point %d\n", index);
        auto capture = std::make_shared<ReenterOnRelease>(fixture.session);
        NotificationHandler handler = [capture](const Notification&)
        {
        };
        capture.reset();
        FailAllocationAfter(index);
        try
        {
            const auto created = fixture.session->BindNotifications(context, std::move(handler));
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
    CHECK(fixture.session->GetState().isOpen);
}
