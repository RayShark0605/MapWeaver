#include "support/Fixtures.h"
#include "support/AllocationProbe.h"
#include <cpl_vsi.h>
#include <catch2/catch_amalgamated.hpp>
#include <iostream>
#include <memory>

using namespace warp_validation;

TEST_CASE("MemoryOptionIsNotLedgerLimit")
{
    const auto options = DefaultOptions();
    WarpValidationOperation* operation = nullptr;
    REQUIRE(WarpValidationCreate(&options, &operation) == WarpOk);
    const auto destroy = std::unique_ptr<WarpValidationOperation, decltype(&WarpValidationDestroy)>(operation, WarpValidationDestroy);
    Image source(256, 128);
    Image target(256, 128);
    const auto input = source.GetSource();
    auto output = target.GetOutput();
    auto spec = IdentityCase();
    WarpObservation observation{};
    spec.numWarpMemoryBytes = 1.0;
    CHECK(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpBackendFailure);
    spec.numWarpMemoryBytes = 0.0;
    spec.useConvenienceFunction = 1;
    spec.convenienceMemoryArgument = 1.0;
    CHECK(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpOk);
    const auto numInitialChunks = observation.numKernelChunks;
    REQUIRE(numInitialChunks > 0);
    spec.convenienceMemoryArgument = 100000.0;
    REQUIRE(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpOk);
    CHECK(observation.numKernelChunks == numInitialChunks);
    spec.numWarpMemoryBytes = 100000.0;
    REQUIRE(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpOk);
    CHECK(observation.numKernelChunks > numInitialChunks);
    CHECK(observation.peakBytes > 100000);
    std::cout << "WARP_MEMORY {\"convenienceChunks\":" << numInitialChunks << ",\"optionsChunks\":" << observation.numKernelChunks << ",\"peakBytes\":" << observation.peakBytes << ",\"retainedBytes\":" << observation.retainedBytes << ",\"allocations\":" << observation.numNativeAllocations << ",\"frees\":" << observation.numNativeFrees << "}\n";
    auto tinyOptions = options;
    tinyOptions.numBudgetBytes = 1;
    WarpValidationOperation* refused = operation;
    CHECK(WarpValidationCreate(&tinyOptions, &refused) == WarpResourceExhausted);
    CHECK(refused == nullptr);
}
TEST_CASE("AllNativePathsMustBeMetered", "[contract]")
{
    const auto options = DefaultOptions();
    WarpValidationOperation* operation = nullptr;
    REQUIRE(WarpValidationCreate(&options, &operation) == WarpOk);
    const auto destroy = std::unique_ptr<WarpValidationOperation, decltype(&WarpValidationDestroy)>(operation, WarpValidationDestroy);
    Image source(2, 3);
    Image target(2, 3);
    const auto input = source.GetSource();
    auto output = target.GetOutput();
    const auto spec = IdentityCase();
    WarpObservation observation{};
    REQUIRE(WarpValidationRun(operation, &spec, &input, &output, &observation) == WarpOk);
    std::cout << "WARP_COVERAGE {\"allocationComplete\":" << observation.hasCompleteAllocationCoverage << ",\"nativeAllocations\":" << observation.numNativeAllocations << "}\n";
    CHECK(observation.hasCompleteAllocationCoverage == 1);
}
TEST_CASE("LeaseOwnershipSurvivesRetainedOutput")
{
    mapweaver::detail::BudgetLedger ledger(4096);
    AllocationProbe probe(ledger, 512);
    CHECK(ledger.GetUsedBytes() == 512);
    void* pointer = nullptr;
    {
        const AllocationScope scope(probe);
        pointer = VSIMalloc(64);
    }
    REQUIRE(pointer != nullptr);
    CHECK(ledger.GetUsedBytes() == 512); // 拆分兑现不重复加64。
    CHECK(probe.GetLiveBytes() == (MAPWEAVER_WARP_ADAPTED ? 64 : 0));
    probe.ReleaseReservation();
    CHECK(ledger.GetUsedBytes() == (MAPWEAVER_WARP_ADAPTED ? 64 : 0));
    auto owner = std::shared_ptr<void>(pointer, VSIFree);
    auto retained = owner;
    owner.reset();
    CHECK(ledger.GetUsedBytes() == (MAPWEAVER_WARP_ADAPTED ? 64 : 0));
    retained.reset();
    CHECK(ledger.GetUsedBytes() == 0);
    CHECK(probe.GetLiveBytes() == 0);
    if (MAPWEAVER_WARP_ADAPTED)
    {
        CHECK(probe.GetPeakBytes() >= 512);
        CHECK(probe.GetNumFrees() == 1);
    }
}
TEST_CASE("CrossDomainReallocationKeepsOwner")
{
    mapweaver::detail::BudgetLedger firstLedger(4096);
    mapweaver::detail::BudgetLedger secondLedger(4096);
    AllocationProbe first(firstLedger);
    AllocationProbe second(secondLedger);
    void* pointer = nullptr;
    {
        const AllocationScope scope(first);
        pointer = VSIMalloc(64);
    }
    REQUIRE(pointer != nullptr);
    {
        const AllocationScope scope(second);
        pointer = VSIRealloc(pointer, 128);
    }
    REQUIRE(pointer != nullptr);
    CHECK(firstLedger.GetUsedBytes() == (MAPWEAVER_WARP_ADAPTED ? 128 : 0));
    CHECK(secondLedger.GetUsedBytes() == 0);
    if (MAPWEAVER_WARP_ADAPTED)
    {
        first.SetFailAt(3);
        const AllocationScope scope(second);
        CHECK(VSIRealloc(pointer, 256) == nullptr);
        CHECK(firstLedger.GetUsedBytes() == 128);
        CHECK(secondLedger.GetUsedBytes() == 0);
    }
    VSIFree(pointer);
    CHECK(firstLedger.GetUsedBytes() == 0);
}
TEST_CASE("FaultsDoNotFabricateRecoverableSuccess")
{
    mapweaver::detail::BudgetLedger ledger(32);
    AllocationProbe probe(ledger);
    void* pointer = nullptr;
    {
        const AllocationScope scope(probe);
        pointer = VSIMalloc(64);
    }
    if (MAPWEAVER_WARP_ADAPTED)
    {
        CHECK(pointer == nullptr);
        CHECK(probe.WasDenied());
    }
    else
    {
        CHECK(pointer != nullptr);
        CHECK(probe.GetNumAllocations() == 0); // 未适配入口没有计量，不伪装已受限。
    }
    VSIFree(pointer);
    CHECK(ledger.GetUsedBytes() == 0);
}
