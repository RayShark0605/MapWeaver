#include <mapweaver/NotificationBinding.h>
#include <mapweaver/NotificationTicket.h>
#include "RuntimeState.h"

namespace mapweaver
{
NotificationBinding::NotificationBinding(std::shared_ptr<detail::RuntimeState> runtime, std::shared_ptr<detail::BindingRecord> record)
    : runtime(std::move(runtime)), record(std::move(record))
{
}
NotificationBinding::~NotificationBinding()
{
    if (record->registered)
    {
        runtime->CloseBinding(record);
    }
}
std::shared_ptr<CloseHandle> NotificationBinding::Close()
{
    return runtime->CloseBinding(record);
}
Status NotificationBinding::GetStatus() const
{
    return runtime->GetBindingStatus(record);
}
NotificationTicket::NotificationTicket(std::shared_ptr<detail::TicketState> state)
    : state(std::move(state))
{
}
NotificationTicket::~NotificationTicket() noexcept
{
    Discard();
}
TicketResult NotificationTicket::Execute() noexcept
{
    if (state->consumed.exchange(true))
    {
        return TicketResult::AlreadyConsumed;
    }
    const auto runtime = state->runtime.lock();
    return runtime ? runtime->ExecuteTicket(state) : TicketResult::Invalidated;
}
TicketResult NotificationTicket::Discard() noexcept
{
    if (state->consumed.exchange(true))
    {
        return TicketResult::AlreadyConsumed;
    }
    const auto runtime = state->runtime.lock();
    return runtime ? runtime->DiscardTicket(state) : TicketResult::Invalidated;
}
} // namespace mapweaver
