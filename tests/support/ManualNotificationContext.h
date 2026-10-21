#pragma once

#include "ControlledClock.h"
#include <mapweaver/INotificationContext.h>
#include <mapweaver/NotificationTicket.h>
#include "runtime/RuntimeState.h"

#include <deque>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <vector>

namespace mapweaver_test
{
class ManualNotificationContext final : public mapweaver::INotificationContext
{
public:
    enum class Mode
    {
        Accept,
        Reject,
        Inactive,
        Inline
    };
    explicit ManualNotificationContext(const Mode mode = Mode::Accept)
        : mode(mode)
    {
    }
    mapweaver::PostResult TryPost(std::shared_ptr<mapweaver::NotificationTicket> ticket) noexcept override
    {
        if (mode == Mode::Reject)
        {
            return mapweaver::PostResult::Rejected;
        }
        if (mode == Mode::Inactive)
        {
            return mapweaver::PostResult::Inactive;
        }
        if (mode == Mode::Inline)
        {
            inlineResult = ticket->Execute();
            return mapweaver::PostResult::Accepted;
        }
        try
        {
            const std::lock_guard<std::mutex> lock(mutex);
            tickets.push_back(std::move(ticket));
            changed.notify_all();
            return mapweaver::PostResult::Accepted;
        }
        catch (...)
        {
            return mapweaver::PostResult::Rejected;
        }
    }
    std::shared_ptr<mapweaver::NotificationTicket> Take()
    {
        std::unique_lock<std::mutex> lock(mutex);
        if (!changed.wait_for(lock, std::chrono::seconds(5), [this]
                              {
                                  return !tickets.empty();
                              }))
        {
            return {};
        }
        auto ticket = std::move(tickets.front());
        tickets.pop_front();
        return ticket;
    }

    mapweaver::TicketResult inlineResult = mapweaver::TicketResult::Invalidated;

private:
    Mode mode;
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::shared_ptr<mapweaver::NotificationTicket>> tickets;
};

inline mapweaver::detail::WorkRequest FailureWork(const bool replacesMapIntent = false)
{
    mapweaver::detail::WorkRequest request;
    request.kind = mapweaver::TaskOutcomeKind::Crs;
    request.replacesMapIntent = replacesMapIntent;
    request.execute = [](const mapweaver::detail::WorkContext&)
    {
        return mapweaver::detail::WorkResult::Failure(mapweaver::TaskOutcomeKind::Crs, mapweaver::Status::Error(mapweaver::StatusCode::UnsupportedInput, mapweaver::OperationStage::Processing, std::string()));
    };
    return request;
}

class RuntimeFixture
{
public:
    explicit RuntimeFixture(const mapweaver::RuntimeOptions& options = mapweaver::RuntimeOptions())
    {
        const auto created = mapweaver::detail::RuntimeState::Create(options);
        if (!created.IsSuccess())
        {
            throw std::runtime_error("Runtime fixture creation failed");
        }
        state = *created.GetValue();
        const auto createdSession = state->CreateMapSession();
        if (!createdSession.IsSuccess())
        {
            throw std::runtime_error("Session fixture creation failed");
        }
        session = *createdSession.GetValue();
    }
    ~RuntimeFixture()
    {
        const auto close = state->Close();
        WaitFor([&]
                {
                    return close->GetState().IsQuiescent();
                });
    }
    mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>> Submit(mapweaver::detail::WorkRequest request)
    {
        return state->Submit(session->GetState().sessionId, std::move(request));
    }

    std::shared_ptr<mapweaver::detail::RuntimeState> state;
    std::shared_ptr<mapweaver::MapSession> session;
};
// 先放开所有测试屏障，再等待真实核心收束；必须先于Gate/借用捕获对象析构。
class RuntimeCleanup
{
public:
    RuntimeCleanup(RuntimeFixture& fixture, std::initializer_list<Gate*> gates)
        : fixture(fixture), gates(gates)
    {
    }
    ~RuntimeCleanup()
    {
        for (auto* gate : gates)
        {
            gate->Open();
        }
        const auto close = fixture.state->Close();
        WaitFor([&]
                {
                    return close->GetState().IsQuiescent();
                });
    }

private:
    RuntimeFixture& fixture;
    std::vector<Gate*> gates;
};
} // namespace mapweaver_test
