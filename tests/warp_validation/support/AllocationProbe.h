#pragma once

#include "budget/BudgetLedger.h"
#include <cstdint>
#include <memory>

namespace warp_validation
{
struct AllocationState;
/** @brief 仅计量派生库具名VSI入口的payload；STL/PROJ/系统与元数据开销仍未完整覆盖。 */
class AllocationProbe
{
public:
    explicit AllocationProbe(mapweaver::detail::BudgetLedger ledger, std::uint64_t numReservationBytes = 0);
    void ReleaseReservation();
    void SetFailAt(std::uint64_t ordinal);
    std::uint64_t GetNumAllocations() const;
    std::uint64_t GetNumFrees() const;
    std::uint64_t GetPeakBytes() const;
    std::uint64_t GetLiveBytes() const;
    bool WasDenied() const;
private:
    friend class AllocationScope;
    std::shared_ptr<AllocationState> state;
};
/** @brief 只选择当前验证线程的VSI拥有域；非当前域的已有块仍按其原始拥有者释放/重分配。 */
class AllocationScope
{
public:
    explicit AllocationScope(AllocationProbe& probe);
    ~AllocationScope();
    AllocationScope(const AllocationScope&) = delete;
    AllocationScope& operator=(const AllocationScope&) = delete;
private:
    std::shared_ptr<AllocationState> previous;
};
} // namespace warp_validation
