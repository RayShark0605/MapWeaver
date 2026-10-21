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
    std::uint64_t GetUsedBytes() const;

private:
    std::shared_ptr<LedgerState> state;
};
} // namespace detail
} // namespace mapweaver
