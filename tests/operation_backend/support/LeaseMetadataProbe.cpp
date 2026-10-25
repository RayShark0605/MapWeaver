#include "budget/BudgetLedger.h"
#include "../../warp_kernel/support/NewObserver.h"
#include <array>
#include <cstdio>

int main()
{
    mapweaver::detail::BudgetLedger ledger(65536);
    std::size_t maximum = 0;
    for (const auto numBytes : std::array<std::uint64_t, 3>{{1, 64, 8192}})
    {
        mapweaver_kernel_test::BeginCppAllocationObservation();
        const auto reservation = ledger.TryReserve(numBytes);
        const auto observation = mapweaver_kernel_test::EndCppAllocationObservation();
        if (!reservation.IsSuccess() || observation.numAllocations != 1 || observation.numBytes > 64)
        {
            std::printf("{\"leaseMetadataQualified\":false,\"allocations\":%zu,\"bytes\":%zu}\n", observation.numAllocations, observation.numBytes);
            return 2;
        }
        if (observation.numBytes > maximum)
        {
            maximum = observation.numBytes;
        }
    }
    if (ledger.GetUsedBytes() != 0)
    {
        return 2;
    }
    std::printf("{\"leaseMetadataQualified\":true,\"observations\":3,\"maxAllocationBytes\":%zu,\"chargedAllowanceBytes\":64,\"notBackendQualification\":true}\n", maximum);
    return 0;
}
