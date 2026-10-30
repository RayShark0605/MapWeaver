#pragma once
#include <mapweaver/CrsMetadataSnapshot.h>
#include "../budget/BudgetLedger.h"
namespace mapweaver
{
namespace detail
{
/** @brief 后台拥有的目录/详情记录；租约最后释放，不保留原生PROJ借用指针。 */
struct CrsCatalogRecord
{
    AllocationLease lease;
    std::vector<CrsCatalogEntry> entries;
    std::string databaseHash;
};
struct CrsMetadataRecord
{
    AllocationLease lease;
    CrsDefinition definition;
    std::string name;
    std::string authorityIdentifier;
    std::string typeName;
    std::string celestialBodyName;
    std::string datumName;
    std::string ellipsoidName;
    std::string projectionMethodName;
    std::string canonicalWkt;
    std::string databaseHash;
    std::vector<CrsAxis> axes;
    CrsAreaOfUse areaOfUse;
    Result<std::shared_ptr<const CrsSnapshot>> resolved = Result<std::shared_ptr<const CrsSnapshot>>::Failure(Status::Error(StatusCode::NotReady, OperationStage::Processing, "尚未解释"));
};
}
}
