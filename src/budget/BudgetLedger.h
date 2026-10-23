#pragma once

#include <mapweaver/Result.h>
#include <cstdint>
#include <memory>

namespace mapweaver
{
namespace detail
{
struct LedgerState;
struct AllocationRecord;

// 同一预留的可复制拥有凭据；共享引用不重复记账，最后一个凭据才退还。
class AllocationLease
{
public:
    AllocationLease() = default;
    std::uint64_t GetNumBytes() const noexcept;

private:
    friend class BudgetLedger;
    explicit AllocationLease(std::shared_ptr<AllocationRecord> record);
    std::shared_ptr<AllocationRecord> record;
};

class BudgetLedger
{
public:
    explicit BudgetLedger(std::uint64_t numLimitBytes);
    Result<AllocationLease> TryReserve(std::uint64_t numBytes);
    /** @brief 从本账本的独占预留拆出子租约；总计量不增加，父子按各自最后引用退额。
     * @details 仅独占父租约可变更；有共享副本、外账本或空父租约时拒绝，失败不修改预留。
     */
    Result<AllocationLease> TrySplit(AllocationLease& reservation, std::uint64_t numBytes);
    std::uint64_t GetUsedBytes() const;

private:
    std::shared_ptr<LedgerState> state;
};
} // namespace detail
} // namespace mapweaver
