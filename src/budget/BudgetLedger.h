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

/**
 * @brief 同一预留的可复制拥有凭据；共享副本不重复记账或申请记录。
 * @details 最后引用真实释放记录存储后才退还原账本；不同副本允许跨线程退出。
 * 同一对象的修改/销毁不得与其复制并发，只读复制允许并发；内部表示不属于公开SDK稳定ABI。
 */
class AllocationLease
{
public:
    AllocationLease() noexcept = default;
    AllocationLease(const AllocationLease& other) noexcept : record(other.record)
    {
        RetainRecord(record);
    }
    AllocationLease(AllocationLease&& other) noexcept : record(other.record)
    {
        other.record = nullptr;
    }
    AllocationLease& operator=(const AllocationLease& other) noexcept
    {
        RetainRecord(other.record);
        auto* const previous = record;
        record = other.record;
        ReleaseRecord(previous);
        return *this;
    }
    AllocationLease& operator=(AllocationLease&& other) noexcept
    {
        if (this != &other)
        {
            auto* const previous = record;
            record = other.record;
            other.record = nullptr;
            ReleaseRecord(previous);
        }
        return *this;
    }
    ~AllocationLease()
    {
        ReleaseRecord(record);
    }
    std::uint64_t GetNumBytes() const noexcept;

private:
    friend class BudgetLedger;
    explicit AllocationLease(AllocationRecord* record) noexcept;
    // 真实拥有操作须链接新协议；新私有头不能静默消费旧Core中的共享指针表示。
    static void RetainRecord(AllocationRecord* record) noexcept;
    static void ReleaseRecord(AllocationRecord* record) noexcept;
    AllocationRecord* record = nullptr;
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
