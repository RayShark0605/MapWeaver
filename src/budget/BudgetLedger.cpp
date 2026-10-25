#include "BudgetLedger.h"

#include <atomic>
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
    AllocationRecord(std::shared_ptr<LedgerState> ledger, const std::uint64_t numBytes) noexcept
        : ledger(std::move(ledger)), numBytes(numBytes)
    {
    }
    std::atomic<std::uint64_t> numReferences{1};
    std::shared_ptr<LedgerState> ledger;
    std::uint64_t numBytes;
};

namespace
{
void ReturnBytes(const std::shared_ptr<LedgerState>& ledger, const std::uint64_t numBytes) noexcept
{
    const std::lock_guard<std::mutex> lock(ledger->mutex);
    ledger->numUsedBytes -= numBytes;
}

// 仅拥有尚未交给记录的预留；存放在栈上，不制造另一个待退额控制块。
struct ReservationRollback
{
    ~ReservationRollback()
    {
        if (active)
        {
            ReturnBytes(ledger, numBytes);
        }
    }
    std::shared_ptr<LedgerState> ledger;
    const std::uint64_t numBytes;
    bool active = true;
};

StatusCode CheckSplit(const AllocationRecord* record, const std::shared_ptr<LedgerState>& ledger, const std::uint64_t numBytes) noexcept
{
    if (record == nullptr || record->numReferences.load(std::memory_order_acquire) != 1 || record->ledger != ledger)
    {
        return StatusCode::InvalidArgument;
    }
    return numBytes > record->numBytes ? StatusCode::ResourceExhausted : StatusCode::Ok;
}
} // namespace

AllocationLease::AllocationLease(AllocationRecord* const record) noexcept
    : record(record)
{
}

void AllocationLease::RetainRecord(AllocationRecord* const record) noexcept
{
    if (record != nullptr)
    {
        record->numReferences.fetch_add(1, std::memory_order_relaxed);
    }
}

void AllocationLease::ReleaseRecord(AllocationRecord* const record) noexcept
{
    if (record != nullptr && record->numReferences.fetch_sub(1, std::memory_order_acq_rel) == 1)
    {
        const auto ledger = std::move(record->ledger);
        const auto numBytes = record->numBytes;
        // 必须在原锁外真实delete；保存原账本直到物理记录已释放，才归还额度。
        delete record;
        ReturnBytes(ledger, numBytes);
    }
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
    bool admitted = false;
    {
        const std::lock_guard<std::mutex> lock(state->mutex);
        if (numBytes <= state->numLimitBytes - state->numUsedBytes)
        {
            state->numUsedBytes += numBytes;
            admitted = true;
        }
    }
    if (!admitted)
    {
        return Result<AllocationLease>::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Admission, std::string()));
    }
    ReservationRollback rollback{state, numBytes};
    AllocationLease lease(new AllocationRecord(state, numBytes));
    rollback.active = false;
    return Result<AllocationLease>::Success(std::move(lease));
}

std::uint64_t BudgetLedger::GetUsedBytes() const
{
    const std::lock_guard<std::mutex> lock(state->mutex);
    return state->numUsedBytes;
}

Result<AllocationLease> BudgetLedger::TrySplit(AllocationLease& reservation, const std::uint64_t numBytes)
{
    StatusCode checked;
    {
        const std::lock_guard<std::mutex> lock(state->mutex);
        checked = CheckSplit(reservation.record, state, numBytes);
    }
    if (checked != StatusCode::Ok)
    {
        return Result<AllocationLease>::Failure(Status::Error(checked, OperationStage::Admission, std::string()));
    }
    // 未承接额度的子记录先在锁外准备；任一分配/结果异常都不修改父预留。
    auto* const child = new AllocationRecord(state, 0);
    auto result = Result<AllocationLease>::Success(AllocationLease(child));
    {
        const std::lock_guard<std::mutex> lock(state->mutex);
        checked = CheckSplit(reservation.record, state, numBytes);
        if (checked == StatusCode::Ok)
        {
            reservation.record->numBytes -= numBytes;
            child->numBytes = numBytes;
        }
    }
    if (checked != StatusCode::Ok)
    {
        return Result<AllocationLease>::Failure(Status::Error(checked, OperationStage::Admission, std::string()));
    }
    return result;
}
} // namespace detail
} // namespace mapweaver
