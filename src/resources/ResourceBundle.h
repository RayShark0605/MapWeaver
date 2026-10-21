#pragma once

#include <mapweaver/ResourceLocations.h>
#include "../budget/BudgetLedger.h"
#include <vector>

namespace mapweaver
{
namespace detail
{
struct WorkContext;
class ResourceBundle
{
public:
    static Result<std::shared_ptr<const ResourceBundle>> Open(const ResourceLocations& locations, BudgetLedger ledger, const WorkContext* context = nullptr);
    const std::string& GetDatabasePath() const noexcept;
    const std::string& GetDatabaseHash() const noexcept;
    std::uint64_t GetNumDatabaseBytes() const noexcept;
    const std::vector<unsigned char>& GetDatabaseBytes() const noexcept;

private:
    ResourceBundle(AllocationLease lease, std::string databasePath, std::string databaseHash, std::vector<unsigned char> databaseBytes);
    AllocationLease lease;
    std::string databasePath;
    std::string databaseHash;
    std::vector<unsigned char> databaseBytes;
};
} // namespace detail
} // namespace mapweaver
