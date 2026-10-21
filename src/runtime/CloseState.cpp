#include <mapweaver/CloseHandle.h>
#include "RuntimeState.h"

namespace mapweaver
{
bool CloseState::IsCloseRequested() const noexcept
{
    return closeRequested;
}
bool CloseState::IsUserAccessClosed() const noexcept
{
    return closeRequested && numUserAccesses == 0 && numPendingCleanup == 0;
}
bool CloseState::IsQuiescent() const noexcept
{
    return IsUserAccessClosed() && numPendingWork == 0 && ownedThreadsStopped;
}
bool CloseState::AreOwnedThreadsStopped() const noexcept
{
    return ownedThreadsStopped;
}
CloseHandle::CloseHandle(std::shared_ptr<detail::CloseRecord> record)
    : record(std::move(record))
{
}
CloseState CloseHandle::GetState() const
{
    const std::lock_guard<std::mutex> lock(record->mutex);
    return record->value;
}
} // namespace mapweaver
