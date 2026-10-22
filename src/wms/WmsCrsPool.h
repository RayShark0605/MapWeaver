#pragma once

#include <mapweaver/WmsSourceSnapshot.h>
#include "../runtime/RuntimeState.h"
#include <unordered_map>
#include <unordered_set>

namespace mapweaver
{
namespace detail
{
// 列表及成员索引共同拥有预留；租约声明在前，确保物理容器销毁后才退额。
struct WmsCrsListRecord
{
    AllocationLease lease;
    std::vector<std::string> identifiers;
    std::unordered_set<std::string> membership;
};

class WmsLayerAccess
{
public:
    static void SetCrsList(WmsLayerInfo& layer, std::shared_ptr<const WmsCrsListRecord> list);
    static const std::shared_ptr<const WmsCrsListRecord>& GetCrsList(const WmsLayerInfo& layer) noexcept;
};

/** @brief 单次能力解释的有序CRS共享池，不跨任务缓存，不重新启动期限。 */
class WmsCrsPool
{
public:
    WmsCrsPool(BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
    Result<std::shared_ptr<const WmsCrsListRecord>> Intern(const std::shared_ptr<const WmsCrsListRecord>& inherited, const std::vector<std::string>& local);
    const std::vector<std::shared_ptr<const WmsCrsListRecord>>& GetLists() const noexcept;
    Status CountUnits(std::uint64_t count);

private:
    BudgetLedger ledger;
    const WorkContext& context;
    const BudgetLimits& limits;
    std::uint64_t numUnits = 0;
    std::vector<std::shared_ptr<const WmsCrsListRecord>> lists;
    std::unordered_multimap<std::size_t, std::shared_ptr<const WmsCrsListRecord>> orderedLists;
};
} // namespace detail
} // namespace mapweaver
