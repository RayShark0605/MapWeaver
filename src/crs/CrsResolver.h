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
};
} // namespace detail
} // namespace mapweaver
