#pragma once

#include <mapweaver/CrsSnapshot.h>
#include "../runtime/RuntimeState.h"
#include "../resources/ResourceBundle.h"

namespace mapweaver
{
namespace detail
{
struct CrsRecord
{
    AllocationLease lease;
    std::shared_ptr<const void> ownerIdentity;
    CrsDefinition definition;
    CrsKind kind = CrsKind::Engineering;
    std::vector<CrsAxis> axes;
    std::string canonicalWkt;
    std::string referenceIdentity;
    std::string databaseHash;
    DisplayAxisMapping defaultMapping;
    bool hasDefaultMapping = false;
    bool hasRegisteredReference = false;
};

class CrsResolver
{
public:
    static Result<std::shared_ptr<const CrsSnapshot>> Resolve(const CrsDefinition& definition, const ResourceLocations& locations, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& context, const BudgetLimits& limits = BudgetLimits());
    // 同一同步任务可复用已校验的不可变数据库字节；单个解释仍使用独立批次。
    static Result<std::shared_ptr<const CrsSnapshot>> ResolvePrepared(const CrsDefinition& definition, const std::shared_ptr<const ResourceBundle>& bundle, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& context, const BudgetLimits& limits);
    // 批次仅在原任务内串行使用；持有原停止记录/绝对期限及工作租约，不跨任务缓存。
    // 每32次后端解释重新创建上下文，限制第三方缓存的驻留范围；不重置原任务期限。
    static Result<std::shared_ptr<struct CrsBatch>> CreateBatch(const std::shared_ptr<const ResourceBundle>& bundle, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& context, const BudgetLimits& limits);
    static Result<std::shared_ptr<const CrsSnapshot>> ResolveInBatch(const CrsDefinition& definition, struct CrsBatch& batch);
};
} // namespace detail
} // namespace mapweaver
