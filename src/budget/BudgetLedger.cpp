#include "BudgetLedger.h"

#include <mutex>
#include <utility>

namespace mapweaver
{
namespace detail
{
struct LedgerState
{
    explicit LedgerState(const std::uint64_t numLimitBytes)
        : numLimitBytes(numLimitBytes)
    {
    }
    std::mutex mutex;
    const std::uint64_t numLimitBytes;
    std::uint64_t numUsedBytes = 0;
};

struct AllocationRecord
{
    AllocationRecord(std::shared_ptr<LedgerState> ledger, const std::uint64_t numBytes)
        : ledger(std::move(ledger)), numBytes(numBytes)
    {
    }
    ~AllocationRecord()
    {
        const std::lock_guard<std::mutex> lock(ledger->mutex);
        ledger->numUsedBytes -= numBytes;
    }
    std::shared_ptr<LedgerState> ledger;
    std::uint64_t numBytes;
};

AllocationLease::AllocationLease(std::shared_ptr<AllocationRecord> record)
    : record(std::move(record))
{
}
std::uint64_t AllocationLease::GetNumBytes() const noexcept
{
    return record ? record->numBytes : 0;
}
BudgetLedger::BudgetLedger(const std::uint64_t numLimitBytes)
    : state(std::make_shared<LedgerState>(numLimitBytes))
{
}

Result<AllocationLease> BudgetLedger::TryReserve(const std::uint64_t numBytes)
{
    std::unique_lock<std::mutex> lock(state->mutex);
    if (numBytes > state->numLimitBytes - state->numUsedBytes)
    {
        return Result<AllocationLease>::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Admission, std::string()));
    }
    // 控制块先成功创建，才原子兑现预留；分配异常不会留下一笔无法归还的计数。
    auto record = std::make_shared<AllocationRecord>(state, numBytes);
    state->numUsedBytes += numBytes;
    lock.unlock();
    return Result<AllocationLease>::Success(AllocationLease(std::move(record)));
}

std::uint64_t BudgetLedger::GetUsedBytes() const
{
    const std::lock_guard<std::mutex> lock(state->mutex);
    return state->numUsedBytes;
}

Result<AllocationLease> BudgetLedger::TrySplit(AllocationLease& reservation, const std::uint64_t numBytes)
{
    if (!reservation.record || reservation.record.use_count() != 1 || reservation.record->ledger != state)
    {
        return Result<AllocationLease>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Admission, std::string()));
    }
    const std::lock_guard<std::mutex> lock(state->mutex);
    if (numBytes > reservation.record->numBytes)
    {
        return Result<AllocationLease>::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Admission, std::string()));
    }
    // 子控制块先构造成功；这只是同一已入账预留的所有权划分，不再次增加总额度。
    auto child = std::make_shared<AllocationRecord>(state, numBytes);
    reservation.record->numBytes -= numBytes;
    return Result<AllocationLease>::Success(AllocationLease(std::move(child)));
}
} // namespace detail
} // namespace mapweaver
