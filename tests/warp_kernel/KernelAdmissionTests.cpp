#include <catch2/catch_amalgamated.hpp>
#include <mapweaver/Runtime.h>
#include "support/KernelFixtures.h"
#include "support/NewObserver.h"
#include <algorithm>
#include <atomic>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

using namespace mapweaver::detail;
using namespace mapweaver_kernel_test;

namespace
{
bool CoreRoundTrip()
{
    mapweaver::RuntimeOptions options;
    options.resourceLocations.resourceDirectory = MAPWEAVER_KERNEL_TEST_RESOURCES;
    const auto created = mapweaver::Runtime::Create(options);
    if (!created.IsSuccess())
    {
        return false;
    }
    const auto runtime = *created.GetValue();
    const auto session = runtime->CreateMapSession();
    if (!session.IsSuccess())
    {
        return false;
    }
    const auto submitted = (*session.GetValue())->ResolveCrs({mapweaver::CrsDialect::Authority, "EPSG:32650"});
    if (!submitted.IsSuccess())
    {
        return false;
    }
    const auto task = *submitted.GetValue();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!task->GetOutcome().IsSuccess() && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::yield();
    }
    const auto outcome = task->GetOutcome();
    if (!outcome.IsSuccess() || !outcome.GetValue()->GetCompletionStatus().IsSuccess())
    {
        return false;
    }
    const auto crs = outcome.GetValue()->GetCrs();
    if (!crs.IsSuccess() || (*crs.GetValue())->GetAxes().size() != 2 || (*crs.GetValue())->GetAxes()[0].unitToSi != 1.0)
    {
        return false;
    }
    const auto close = runtime->Close();
    const auto closeDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!close->GetState().IsQuiescent() && std::chrono::steady_clock::now() < closeDeadline)
    {
        std::this_thread::yield();
    }
    return close->GetState().IsQuiescent() && close->GetState().AreOwnedThreadsStopped() && (*crs.GetValue())->GetAxes()[0].unitToSi == 1.0;
}
} // namespace

TEST_CASE("KernelNativeBlocksAreChargedUntilRealFree")
{
    const auto sampling = GENERATE(KernelSampling::Nearest, KernelSampling::Bilinear);
    KernelFixture fixture;
    const auto initial = fixture.ledger.GetUsedBytes();
    const auto request = fixture.MakeRequest(sampling);
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    REQUIRE(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::Ok);
    for (std::size_t index = 0; index < fixture.target.size(); index++)
    {
        CHECK(fixture.target[index] == (index / 4 == 2 ? 0.0f : fixture.source[index]));
    }
    CHECK(fixture.chargedAtTransform > initial);
    CHECK(observation.numNativeAllocations >= 4);
    CHECK(observation.numNativeAllocations == observation.numNativeFrees);
    CHECK(observation.numAllocations == observation.numFrees);
    CHECK(observation.numNearestPaths == (sampling == KernelSampling::Nearest ? 1 : 0));
    CHECK(observation.numBilinearPaths == (sampling == KernelSampling::Bilinear ? 1 : 0));
    CHECK(observation.numForwardCalls == 4);
    CHECK(observation.numInverseCalls == 3);
    CHECK(fixture.ledger.GetUsedBytes() == initial);
    CHECK(fixture.memory.GetNumLiveBlocks() == 0);
}

TEST_CASE("KernelNativeExecutionHasNoUnmeteredCppAllocation")
{
    const auto sampling = GENERATE(KernelSampling::Nearest, KernelSampling::Bilinear);
    KernelFixture fixture;
    const auto request = fixture.MakeRequest(sampling);
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    BeginCppAllocationObservation();
    const auto status = MapWeaverRunKernel(&request, &callbacks, &observation);
    const auto cpp = EndCppAllocationObservation();
    REQUIRE(status == KernelStatus::Ok);
    CHECK(cpp.numAllocations == 0);
    CHECK(cpp.numBytes == 0);
    CHECK(observation.numNativeAllocations >= 4);
}

TEST_CASE("KernelUsesCallbackRatherThanIdentityCopy")
{
    KernelFixture fixture;
    fixture.sourceOffsetX = 1.0;
    const auto request = fixture.MakeRequest(KernelSampling::Nearest);
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    REQUIRE(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::Ok);
    for (std::size_t row = 0; row < 3; row++)
    {
        for (std::size_t band = 0; band < 4; band++)
        {
            CHECK(fixture.target[row * 8 + band] == fixture.source[row * 8 + 4 + band]);
            CHECK(fixture.target[row * 8 + 4 + band] == 0.0f);
        }
    }
}

TEST_CASE("KernelPaddedRowsKeepSourceAndPadding")
{
    KernelFixture fixture;
    std::array<float, 36> source;
    std::array<float, 33> target;
    source.fill(-9.0f);
    target.fill(-7.0f);
    for (std::size_t row = 0; row < 3; row++)
    {
        std::copy_n(fixture.source.data() + row * 8, 8, source.data() + row * 12);
    }
    const auto original = source;
    auto request = fixture.MakeRequest(KernelSampling::Nearest);
    request.sourceRgba = source.data();
    request.sourceStrideBytes = 12 * sizeof(float);
    request.sourceCapacityBytes = sizeof(source);
    request.targetRgba = target.data();
    request.targetStrideBytes = 11 * sizeof(float);
    request.targetCapacityBytes = sizeof(target);
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    REQUIRE(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::Ok);
    CHECK(source == original);
    for (std::size_t row = 0; row < 3; row++)
    {
        for (std::size_t index = 0; index < 11; index++)
        {
            const float expected = index >= 8 ? -7.0f : row == 1 && index < 4 ? 0.0f : fixture.source[row * 8 + index];
            CHECK(target[row * 11 + index] == expected);
        }
    }
}

TEST_CASE("EachSelectedAllocationFailureReturnsWithoutPublishing")
{
    const auto sampling = GENERATE(KernelSampling::Nearest, KernelSampling::Bilinear);
    KernelFixture successful;
    const auto goodRequest = successful.MakeRequest(sampling);
    const auto goodCallbacks = successful.MakeCallbacks();
    KernelObservation goodObservation;
    REQUIRE(MapWeaverRunKernel(&goodRequest, &goodCallbacks, &goodObservation) == KernelStatus::Ok);
    REQUIRE(successful.numAllocateAttempts >= 7);
    for (std::uint64_t ordinal = 1; ordinal <= successful.numAllocateAttempts; ordinal++)
    {
        INFO("fault ordinal " << ordinal);
        KernelFixture fixture;
        fixture.failOrdinal = ordinal;
        const auto initial = fixture.ledger.GetUsedBytes();
        const auto request = fixture.MakeRequest(sampling);
        const auto callbacks = fixture.MakeCallbacks();
        KernelObservation observation;
        CHECK(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::ResourceExhausted);
        CHECK(std::all_of(fixture.target.begin(), fixture.target.end(), [](float value) { return value == -7.0f; }));
        CHECK(fixture.memory.GetNumLiveBlocks() == 0);
        CHECK(fixture.ledger.GetUsedBytes() == initial);
        CHECK(observation.numDeniedAllocations >= 1);
        CHECK(observation.numAllocations == observation.numFrees);
        CHECK(observation.numNativeAllocations == observation.numNativeFrees);
    }
}

TEST_CASE("TwoRealKernelsKeepOriginalLedgers")
{
    const bool exhaustFirst = GENERATE(false, true);
    REQUIRE(CoreRoundTrip());
    KernelFixture second;
    auto first = std::make_unique<KernelFixture>();
    const BudgetLedger firstLedger = first->ledger;
    const auto firstInitial = firstLedger.GetUsedBytes();
    const auto secondInitial = second.ledger.GetUsedBytes();
    Gate firstGate;
    Gate secondGate;
    if (exhaustFirst)
    {
        first->allocationGate = &firstGate;
        first->allocationGateOrdinal = 6;
    }
    else
    {
        first->transformGate = &firstGate;
    }
    second.transformGate = &secondGate;
    const auto firstRequest = first->MakeRequest(KernelSampling::Nearest);
    const auto secondRequest = second.MakeRequest(KernelSampling::Bilinear);
    const auto firstCallbacks = first->MakeCallbacks();
    const auto secondCallbacks = second.MakeCallbacks();
    KernelObservation firstObservation;
    KernelObservation secondObservation;
    KernelStatus firstStatus = KernelStatus::NativeFailure;
    KernelStatus secondStatus = KernelStatus::NativeFailure;
    std::thread firstThread([&]() { firstStatus = MapWeaverRunKernel(&firstRequest, &firstCallbacks, &firstObservation); });
    const bool firstArrived = firstGate.WaitUntilArrived();
    std::thread secondThread([&]() { secondStatus = MapWeaverRunKernel(&secondRequest, &secondCallbacks, &secondObservation); });
    const bool secondArrived = secondGate.WaitUntilArrived();
    const auto firstCharged = firstLedger.GetUsedBytes();
    const auto secondCharged = second.ledger.GetUsedBytes();
    const bool coreWhileBothActive = CoreRoundTrip();
    AllocationLease pressure;
    bool pressureAccepted = true;
    if (exhaustFirst)
    {
        const auto reserved = first->ledger.TryReserve(1024 * 1024 - firstCharged);
        pressureAccepted = reserved.IsSuccess();
        if (pressureAccepted)
        {
            pressure = *reserved.GetValue();
        }
    }
    else
    {
        first->stop.store(KernelStopReason::Canceled);
    }
    firstGate.Open();
    firstThread.join();
    pressure = AllocationLease();
    const auto firstAfterRun = firstLedger.GetUsedBytes();
    first.reset();
    const auto firstAfterDestroy = firstLedger.GetUsedBytes();
    const auto secondWhileFirstFreed = second.ledger.GetUsedBytes();
    secondGate.Open();
    secondThread.join();
    REQUIRE(firstArrived);
    REQUIRE(secondArrived);
    CHECK(coreWhileBothActive);
    CHECK(CoreRoundTrip());
    CHECK(pressureAccepted);
    CHECK(firstCharged > firstInitial);
    CHECK(secondCharged > secondInitial);
    CHECK(firstStatus == (exhaustFirst ? KernelStatus::ResourceExhausted : KernelStatus::Canceled));
    CHECK(secondWhileFirstFreed == secondCharged);
    CHECK(secondStatus == KernelStatus::Ok);
    CHECK(firstAfterRun == firstInitial);
    CHECK(firstAfterDestroy == 0);
    CHECK(second.ledger.GetUsedBytes() == secondInitial);
    CHECK(firstObservation.numNativeAllocations > 0);
    CHECK(secondObservation.numNativeAllocations > 0);
}

TEST_CASE("CancelAndWallClockDeadlineWaitForCleanup")
{
    const bool useDeadline = GENERATE(false, true);
    KernelFixture fixture;
    const auto initial = fixture.ledger.GetUsedBytes();
    Gate transformGate;
    Gate freeGate;
    fixture.transformGate = &transformGate;
    fixture.freeGate = &freeGate;
    const auto request = fixture.MakeRequest(KernelSampling::Bilinear);
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    KernelStatus status = KernelStatus::NativeFailure;
    std::atomic<bool> returned{false};
    std::thread worker([&]() { status = MapWeaverRunKernel(&request, &callbacks, &observation); returned.store(true); });
    const bool transformArrived = transformGate.WaitUntilArrived();
    if (useDeadline)
    {
        // 已到达变换屏障后再设真实期限，避免把线程调度延迟误当后端到期证据。
        fixture.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(60);
        std::this_thread::sleep_until(fixture.deadline);
    }
    else
    {
        fixture.stop.store(KernelStopReason::Canceled);
    }
    transformGate.Open();
    const bool freeArrived = freeGate.WaitUntilArrived();
    const bool returnedBeforeFree = returned.load();
    const auto retained = fixture.ledger.GetUsedBytes();
    freeGate.Open();
    worker.join();
    REQUIRE(transformArrived);
    REQUIRE(freeArrived);
    CHECK_FALSE(returnedBeforeFree);
    CHECK(retained > initial);
    CHECK(status == (useDeadline ? KernelStatus::DeadlineExceeded : KernelStatus::Canceled));
    CHECK(std::all_of(fixture.target.begin(), fixture.target.end(), [](float value) { return value == -7.0f; }));
    CHECK(fixture.ledger.GetUsedBytes() == initial);
}

TEST_CASE("StopDuringNativeCleanupCannotRetireEarlyOrPublish")
{
    KernelFixture fixture;
    const auto initial = fixture.ledger.GetUsedBytes();
    Gate freeGate;
    fixture.freeGate = &freeGate;
    const auto request = fixture.MakeRequest(KernelSampling::Bilinear);
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    KernelStatus status = KernelStatus::NativeFailure;
    std::atomic<bool> returned{false};
    std::thread worker([&]() { status = MapWeaverRunKernel(&request, &callbacks, &observation); returned.store(true); });
    const bool arrived = freeGate.WaitUntilArrived();
    fixture.stop.store(KernelStopReason::Canceled);
    const auto retained = fixture.ledger.GetUsedBytes();
    const bool prematurelyReturned = returned.load();
    freeGate.Open();
    worker.join();
    REQUIRE(arrived);
    CHECK_FALSE(prematurelyReturned);
    CHECK(retained > initial);
    CHECK(status == KernelStatus::Canceled);
    CHECK(std::all_of(fixture.target.begin(), fixture.target.end(), [](float value) { return value == -7.0f; }));
    CHECK(fixture.ledger.GetUsedBytes() == initial);
    CHECK(observation.numNativeAllocations == observation.numNativeFrees);
}

TEST_CASE("EveryObservedStopCheckDeniesOutputAndRetiresMemory")
{
    const auto sampling = GENERATE(KernelSampling::Nearest, KernelSampling::Bilinear);
    KernelFixture successful;
    const auto goodRequest = successful.MakeRequest(sampling);
    const auto goodCallbacks = successful.MakeCallbacks();
    KernelObservation goodObservation;
    REQUIRE(MapWeaverRunKernel(&goodRequest, &goodCallbacks, &goodObservation) == KernelStatus::Ok);
    REQUIRE(successful.numStopChecks == goodObservation.numStopChecks);
    REQUIRE(successful.numStopChecks > 20);
    for (std::uint64_t ordinal = 1; ordinal <= successful.numStopChecks; ordinal++)
    {
        INFO("stop check ordinal " << ordinal);
        KernelFixture fixture;
        fixture.cancelCheckOrdinal = ordinal;
        const auto initial = fixture.ledger.GetUsedBytes();
        const auto request = fixture.MakeRequest(sampling);
        const auto callbacks = fixture.MakeCallbacks();
        KernelObservation observation;
        CHECK(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::Canceled);
        CHECK(fixture.numStopChecks == ordinal);
        CHECK(std::all_of(fixture.target.begin(), fixture.target.end(), [](float value) { return value == -7.0f; }));
        CHECK(fixture.memory.GetNumLiveBlocks() == 0);
        CHECK(fixture.ledger.GetUsedBytes() == initial);
    }
}

TEST_CASE("WideNativeRowsAddBoundedPixelStopChecks")
{
    const auto sampling = GENERATE(KernelSampling::Nearest, KernelSampling::Bilinear);
    KernelFixture narrow;
    const auto narrowRequest = narrow.MakeRequest(sampling);
    const auto narrowCallbacks = narrow.MakeCallbacks();
    KernelObservation narrowObservation;
    REQUIRE(MapWeaverRunKernel(&narrowRequest, &narrowCallbacks, &narrowObservation) == KernelStatus::Ok);
    KernelFixture wide;
    std::vector<float> target(130 * 3 * 4, -7.0f);
    auto wideRequest = wide.MakeRequest(sampling);
    wideRequest.targetWidth = 130;
    wideRequest.targetRgba = target.data();
    wideRequest.targetStrideBytes = 130 * 4 * sizeof(float);
    wideRequest.targetCapacityBytes = target.size() * sizeof(float);
    const auto wideCallbacks = wide.MakeCallbacks();
    KernelObservation wideObservation;
    REQUIRE(MapWeaverRunKernel(&wideRequest, &wideCallbacks, &wideObservation) == KernelStatus::Ok);
    // 目标回填每64像元增加6次；真实原生三行各再增加2次，不能只在行末检查。
    INFO("forward " << narrowObservation.numForwardCalls << '/' << wideObservation.numForwardCalls << ", inverse " << narrowObservation.numInverseCalls << '/' << wideObservation.numInverseCalls);
    // 受控精确半开分支不再作默认边缘重试；多出的门控只能来自真正像元/坐标检查。
    CHECK(wideObservation.numInverseCalls == 3);
    CHECK(wideObservation.numStopChecks == narrowObservation.numStopChecks + 12 + 2 * (wideObservation.numTransformCalls - narrowObservation.numTransformCalls) + wide.numTransformValidationBatches - narrow.numTransformValidationBatches);
}

TEST_CASE("NonfiniteSuccessfulCoordinatesCannotBecomeNaturalTransparency")
{
    KernelFixture fixture;
    fixture.nonfiniteTransform = true;
    const auto request = fixture.MakeRequest(KernelSampling::Nearest);
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    CHECK(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::TransformFailure);
    CHECK(std::all_of(fixture.target.begin(), fixture.target.end(), [](float value) { return value == -7.0f; }));
    CHECK(fixture.memory.GetNumLiveBlocks() == 0);
}

TEST_CASE("KernelRejectsMalformedBuffersAndMissingAreaProvider")
{
    KernelFixture fixture;
    auto request = fixture.MakeRequest(KernelSampling::TargetArea);
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    CHECK(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::UnsupportedSampling);
    request.sampling = KernelSampling::Nearest;
    request.sourceCapacityBytes--;
    CHECK(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::InvalidArgument);
    request = fixture.MakeRequest(KernelSampling::Nearest);
    request.targetRgba = fixture.source.data();
    CHECK(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::InvalidArgument);
    request = fixture.MakeRequest(KernelSampling::Nearest);
    request.targetWidth = std::numeric_limits<std::uint32_t>::max();
    CHECK(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::InvalidArgument);
    CHECK(fixture.numAllocateAttempts == 0);
    CHECK(std::all_of(fixture.target.begin(), fixture.target.end(), [](float value) { return value == -7.0f; }));
}
