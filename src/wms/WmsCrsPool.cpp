#include "WmsCrsPool.h"
#include <new>

namespace mapweaver
{
const std::vector<std::string>& WmsLayerInfo::GetCrsIdentifiers() const noexcept
{
    static const std::vector<std::string> empty;
    return crsList ? crsList->identifiers : empty;
}
namespace detail
{
namespace
{
Status Exhausted()
{
    return Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "WMS capability plan exceeded its bounded resources");
}
} // namespace
void WmsLayerAccess::SetCrsList(WmsLayerInfo& layer, std::shared_ptr<const WmsCrsListRecord> list)
{
    layer.crsList = std::move(list);
}
const std::shared_ptr<const WmsCrsListRecord>& WmsLayerAccess::GetCrsList(const WmsLayerInfo& layer) noexcept
{
    return layer.crsList;
}
WmsCrsPool::WmsCrsPool(BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
    : ledger(std::move(ledger)), context(context), limits(limits)
{
}
Status WmsCrsPool::CountUnits(const std::uint64_t count)
{
    if (context.IsStopRequested())
    {
        return context.GetStopStatus();
    }
    if (count > limits.numPlanUnits || numUnits > limits.numPlanUnits - count)
    {
        return Exhausted();
    }
    numUnits += count;
    return Status::Ok();
}
Result<std::shared_ptr<const WmsCrsListRecord>> WmsCrsPool::Intern(const std::shared_ptr<const WmsCrsListRecord>& inherited, const std::vector<std::string>& local)
{
    using Output = Result<std::shared_ptr<const WmsCrsListRecord>>;
    const auto counted = CountUnits(1 + local.size());
    if (!counted.IsSuccess())
    {
        return Output::Failure(counted);
    }
    try
    {
        std::uint64_t scratchBytes = 2048 + static_cast<std::uint64_t>(local.size()) * 128;
        for (const auto& identifier : local)
        {
            scratchBytes += 4 * identifier.size();
        }
        const auto scratch = ledger.TryReserve(scratchBytes);
        if (!scratch.IsSuccess())
        {
            return Output::Failure(scratch.GetStatus());
        }
        std::unordered_set<std::string> added;
        std::vector<const std::string*> additions;
        for (const auto& identifier : local)
        {
            if (context.IsStopRequested())
            {
                return Output::Failure(context.GetStopStatus());
            }
            if ((!inherited || inherited->membership.count(identifier) == 0) && added.insert(identifier).second)
            {
                additions.push_back(&identifier);
            }
        }
        if (additions.empty())
        {
            return Output::Success(inherited);
        }
        const auto numEntries = (inherited ? inherited->identifiers.size() : 0) + additions.size();
        const auto materialized = CountUnits(1 + numEntries);
        if (!materialized.IsSuccess())
        {
            return Output::Failure(materialized);
        }
        std::uint64_t recordBytes = 4096 + static_cast<std::uint64_t>(numEntries) * 512;
        if (inherited)
        {
            for (const auto& identifier : inherited->identifiers)
            {
                recordBytes += 8 * identifier.size();
            }
        }
        for (const auto* identifier : additions)
        {
            recordBytes += 8 * identifier->size();
        }
        const auto reserved = ledger.TryReserve(recordBytes);
        if (!reserved.IsSuccess())
        {
            return Output::Failure(reserved.GetStatus());
        }
        const auto record = std::make_shared<WmsCrsListRecord>();
        record->lease = *reserved.GetValue();
        record->identifiers.reserve(numEntries);
        if (inherited)
        {
            record->identifiers = inherited->identifiers;
        }
        for (const auto* identifier : additions)
        {
            record->identifiers.push_back(*identifier);
        }
        std::size_t hash = 0;
        for (const auto& identifier : record->identifiers)
        {
            if (context.IsStopRequested())
            {
                return Output::Failure(context.GetStopStatus());
            }
            hash ^= std::hash<std::string>{}(identifier) + 0x9e3779b9U + (hash << 6) + (hash >> 2);
        }
        const auto range = orderedLists.equal_range(hash);
        for (auto entry = range.first; entry != range.second; entry++)
        {
            const auto compared = CountUnits(numEntries);
            if (!compared.IsSuccess())
            {
                return Output::Failure(compared);
            }
            // 哈希仅缩小范围；有序内容相同才允许共享，碰撞不改变语义。
            if (entry->second->identifiers == record->identifiers)
            {
                return Output::Success(entry->second);
            }
        }
        record->membership.reserve(numEntries);
        record->membership.insert(record->identifiers.begin(), record->identifiers.end());
        orderedLists.emplace(hash, record);
        lists.push_back(record);
        return Output::Success(record);
    }
    catch (const std::bad_alloc&)
    {
        return Output::Failure(Exhausted());
    }
}
const std::vector<std::shared_ptr<const WmsCrsListRecord>>& WmsCrsPool::GetLists() const noexcept
{
    return lists;
}
} // namespace detail
} // namespace mapweaver
