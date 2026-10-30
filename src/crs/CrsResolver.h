#pragma once

#include <mapweaver/CrsSnapshot.h>
#include <mapweaver/CrsMetadataSnapshot.h>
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
    /**
     * @brief 私有准备流程共享快照已拥有的只读记录，不重新解释WKT或猜测参考关系。
     * @param snapshot 存活的原快照；移动后为空的内部对象返回空共享记录。
     * @return 原记录的只读共享所有权，不申请、不储存工作或停止对象；可独立保活原租约。
     * @details 只供内部准备使用，不安装、不改变公开CrsSnapshot方法或布局。
     */
    static std::shared_ptr<const CrsRecord> ShareRecord(const CrsSnapshot& snapshot) noexcept;

    static Result<std::shared_ptr<const CrsSnapshot>> Resolve(const CrsDefinition& definition, const ResourceLocations& locations, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& context, const BudgetLimits& limits = BudgetLimits());
    // 同一同步任务可复用已校验的不可变数据库字节；单个解释仍使用独立批次。
    static Result<std::shared_ptr<const CrsSnapshot>> ResolvePrepared(const CrsDefinition& definition, const std::shared_ptr<const ResourceBundle>& bundle, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& context, const BudgetLimits& limits);
    // 批次仅在原任务内串行使用；持有原停止记录/绝对期限及工作租约，不跨任务缓存。
    // 每32次后端解释重新创建上下文，限制第三方缓存的驻留范围；不重置原任务期限。
    static Result<std::shared_ptr<struct CrsBatch>> CreateBatch(const std::shared_ptr<const ResourceBundle>& bundle, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& context, const BudgetLimits& limits);
    static Result<std::shared_ptr<const CrsSnapshot>> ResolveInBatch(const CrsDefinition& definition, struct CrsBatch& batch);
    static Result<std::shared_ptr<const CrsCatalogSnapshot>> List(const CrsCatalogQuery& query, const ResourceLocations& locations, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& context, const BudgetLimits& limits);
    static Result<std::shared_ptr<const CrsMetadataSnapshot>> Inspect(const CrsDefinition& definition, const ResourceLocations& locations, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& context, const BudgetLimits& limits);
};
} // namespace detail
} // namespace mapweaver
