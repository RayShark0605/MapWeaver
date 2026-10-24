#include <catch2/catch_amalgamated.hpp>
#include "warp/AffineAreaKernel.h"
#include "support/KernelFixtures.h"
#include "support/NewObserver.h"
#include <chrono>
#include <cmath>
#include <limits>
#include <iostream>
#include <thread>

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_kernel_test;
using Catch::Approx;

namespace
{
struct AreaRun
{
    KernelStatus status;
    KernelObservation observation;
    CppAllocationObservation cpp;
};

WorkContext Context()
{
    return {std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(30)};
}

AreaRun Run(KernelFixture& fixture, const AffinePixelMap& mapping, double numMaxError = 1e-6)
{
    auto request = fixture.MakeRequest(KernelSampling::TargetArea);
    request.targetWidth = 1;
    request.targetHeight = 1;
    request.targetStrideBytes = 4 * sizeof(float);
    request.targetCapacityBytes = 4 * sizeof(float);
    AffineAreaKernel area(mapping, {request.sourceWidth, request.sourceHeight}, fixture.ledger, Context(), numMaxError);
    const auto provider = area.GetProvider();
    request.areaProvider = &provider;
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    BeginCppAllocationObservation();
    const auto status = MapWeaverRunKernel(&request, &callbacks, &observation);
    const auto cpp = EndCppAllocationObservation();
    return {status, observation, cpp};
}

void CheckNoPublication(const KernelFixture& fixture)
{
    for (const auto channel : fixture.target)
    {
        CHECK(channel == -7);
    }
}
}

TEST_CASE("AreaActualMaskMissingContributionAndTransparentCoverageAreIndependent")
{
    KernelFixture fixture;
    for (std::size_t pixel = 0; pixel < 6; pixel++)
    {
        fixture.source[pixel * 4] = 1;
        fixture.source[pixel * 4 + 3] = 1;
    }
    fixture.validity = {{1, 0, 1, 1, 1, 1}};
    const auto result = Run(fixture, {{{0, 2, 0, 0, 0, 2}}});
    REQUIRE(result.status == KernelStatus::Ok);
    CHECK(fixture.target[0] == 0.75f);
    CHECK(fixture.target[3] == 0.75f);
    CHECK(result.observation.numAreaPaths == 1);
    CHECK(result.observation.numCoveredAreaPixels == 1);
    fixture.source.fill(0);
    fixture.validity.fill(1);
    const auto transparent = Run(fixture, {});
    REQUIRE(transparent.status == KernelStatus::Ok);
    CHECK(fixture.target[3] == 0);
    CHECK(transparent.observation.numCoveredAreaPixels == 1);
    fixture.validity.fill(0);
    const auto invalid = Run(fixture, {});
    REQUIRE(invalid.status == KernelStatus::Ok);
    CHECK(fixture.target[3] == 0);
    CHECK(invalid.observation.numCoveredAreaPixels == 0);
}

TEST_CASE("AreaNativeUsesSourceChannelsAndEnforcesFinalFloat32Error")
{
    KernelFixture fixture;
    fixture.validity.fill(0);
    fixture.validity[0] = 1;
    fixture.source[0] = -2;
    fixture.source[1] = 3;
    const auto outside = Run(fixture, {{{-1, 2, 0, 0, 0, 1}}});
    REQUIRE(outside.status == KernelStatus::Ok);
    CHECK(fixture.target[0] == -1);
    CHECK(fixture.target[1] == 1.5f);
    CHECK(fixture.target[3] == 0.5f);
    fixture.target.fill(-7);
    const auto sourceCopy = fixture.source;
    const auto precision = Run(fixture, {{{-2, 3, 0, 0, 0, 1}}}, 0);
    CHECK(precision.status == KernelStatus::PrecisionNotMet);
    CheckNoPublication(fixture);
    CHECK(fixture.source == sourceCopy);
    const auto accepted = Run(fixture, {{{-2, 3, 0, 0, 0, 1}}});
    REQUIRE(accepted.status == KernelStatus::Ok);
    CHECK(fixture.target[3] == Approx(1.0 / 3.0).margin(1e-6));
    CHECK(accepted.cpp.numAllocations == 0);
}

TEST_CASE("AreaEveryActualNativeAllocationFaultRetiresBeforeReturn")
{
    const AffinePixelMap mapping{{{0, std::ldexp(1.0, 200), 0, 0, 0, std::ldexp(1.0, 200)}}};
    std::uint64_t numAllocations = 0;
    {
        KernelFixture fixture(8 * 1024 * 1024);
        const auto initial = fixture.ledger.GetUsedBytes();
        const auto result = Run(fixture, mapping);
        REQUIRE(result.status == KernelStatus::Ok);
        REQUIRE(result.cpp.numAllocations == 0);
        CHECK(result.observation.numAreaPaths == 1);
        CHECK(result.observation.numNativeAllocations > 1);
        CHECK(result.observation.numAllocations == result.observation.numFrees);
        CHECK(fixture.ledger.GetUsedBytes() == initial);
        numAllocations = fixture.numAllocateAttempts;
        std::cout << "{\"areaAllocationAttempts\":" << numAllocations << ",\"native\":" << result.observation.numNativeAllocations << ",\"cpp\":" << result.cpp.numAllocations << "}\n";
    }
    for (std::uint64_t ordinal = 1; ordinal <= numAllocations; ordinal++)
    {
        INFO("actual area native allocation " << ordinal << "/" << numAllocations);
        KernelFixture fixture(8 * 1024 * 1024);
        const auto initial = fixture.ledger.GetUsedBytes();
        fixture.failOrdinal = ordinal;
        const auto result = Run(fixture, mapping);
        CHECK(result.status == KernelStatus::ResourceExhausted);
        CheckNoPublication(fixture);
        CHECK(result.observation.numAllocations == result.observation.numFrees);
        CHECK(result.observation.numNativeAllocations == result.observation.numNativeFrees);
        CHECK(fixture.memory.GetNumLiveBlocks() == 0);
        CHECK(fixture.ledger.GetUsedBytes() == initial);
    }
}

TEST_CASE("AreaEveryObservedStopGateDeniesOutputAndReallyCleans")
{
    std::uint64_t numChecks = 0;
    {
        KernelFixture fixture;
        const auto result = Run(fixture, {{{0, 2, 0, 0, 0, 2}}});
        REQUIRE(result.status == KernelStatus::Ok);
        numChecks = result.observation.numStopChecks;
        std::cout << "{\"areaStopChecks\":" << numChecks << "}\n";
    }
    for (std::uint64_t ordinal = 1; ordinal <= numChecks; ordinal++)
    {
        INFO("actual area stop gate " << ordinal << "/" << numChecks);
        KernelFixture fixture;
        const auto initial = fixture.ledger.GetUsedBytes();
        fixture.cancelCheckOrdinal = ordinal;
        const auto result = Run(fixture, {{{0, 2, 0, 0, 0, 2}}});
        CHECK(result.status == KernelStatus::Canceled);
        CheckNoPublication(fixture);
        CHECK(fixture.memory.GetNumLiveBlocks() == 0);
        CHECK(fixture.ledger.GetUsedBytes() == initial);
    }
}

TEST_CASE("AreaOriginalWallClockDeadlineIncludesPausedRealAllocation")
{
    KernelFixture fixture;
    Gate gate;
    fixture.allocationGate = &gate;
    fixture.allocationGateOrdinal = 5;
    auto request = fixture.MakeRequest(KernelSampling::TargetArea);
    request.targetWidth = request.targetHeight = 1;
    const auto context = Context();
    auto timedContext = context;
    timedContext.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
    fixture.deadline = timedContext.deadline;
    AffineAreaKernel area({}, {request.sourceWidth, request.sourceHeight}, fixture.ledger, timedContext);
    const auto provider = area.GetProvider();
    request.areaProvider = &provider;
    const auto callbacks = fixture.MakeCallbacks();
    const auto initial = fixture.ledger.GetUsedBytes();
    KernelStatus status = KernelStatus::NativeFailure;
    KernelObservation observation;
    std::thread worker([&]()
    {
        status = MapWeaverRunKernel(&request, &callbacks, &observation);
    });
    const bool arrived = gate.WaitUntilArrived();
    CHECK(arrived);
    if (arrived)
    {
        CHECK(fixture.ledger.GetUsedBytes() > initial);
        CheckNoPublication(fixture);
        std::this_thread::sleep_until(timedContext.deadline);
    }
    gate.Open();
    worker.join();
    CHECK(status == KernelStatus::DeadlineExceeded);
    CheckNoPublication(fixture);
    CHECK(fixture.memory.GetNumLiveBlocks() == 0);
    CHECK(fixture.ledger.GetUsedBytes() == initial);
}

TEST_CASE("AreaCannotTurnUnknownOrInvalidSamplesIntoNormalTransparency")
{
    KernelFixture fixture;
    const auto singular = Run(fixture, {{{0, 1, 1, 0, 1, 1}}});
    CHECK(singular.status == KernelStatus::PrecisionNotMet);
    CheckNoPublication(fixture);
    fixture.source[0] = std::numeric_limits<float>::infinity();
    const auto invalid = Run(fixture, {});
    CHECK(invalid.status == KernelStatus::InvalidArgument);
    CheckNoPublication(fixture);
    fixture.validity[0] = 0;
    const auto masked = Run(fixture, {});
    CHECK(masked.status == KernelStatus::Ok);
    CHECK(fixture.target[3] == 0);
    CHECK(masked.observation.numCoveredAreaPixels == 0);
}

TEST_CASE("AreaOperationQuotaIsSharedAcrossPixelsAndPublishesNoPartialFrame")
{
    KernelFixture fixture;
    auto request = fixture.MakeRequest(KernelSampling::TargetArea);
    const auto callbacks = fixture.MakeCallbacks();
    AffineAreaLimits limits;
    limits.arithmetic.numMaxOperations = 1024;
    request.targetWidth = request.targetHeight = 1;
    {
        AffineAreaKernel area({}, {request.sourceWidth, request.sourceHeight}, fixture.ledger, Context(), 1e-6, limits);
        const auto provider = area.GetProvider();
        request.areaProvider = &provider;
        KernelObservation observation;
        REQUIRE(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::Ok);
    }
    std::array<float, 400> output;
    output.fill(-7);
    request.targetWidth = 100;
    request.targetStrideBytes = request.targetCapacityBytes = sizeof(output);
    request.targetRgba = output.data();
    AffineAreaKernel area({}, {request.sourceWidth, request.sourceHeight}, fixture.ledger, Context(), 1e-6, limits);
    const auto provider = area.GetProvider();
    request.areaProvider = &provider;
    KernelObservation observation;
    CHECK(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::ResourceExhausted);
    CHECK(observation.numAreaPixels > 0);
    for (const auto channel : output)
    {
        CHECK(channel == -7);
    }
    CHECK(observation.numNativeAllocations == observation.numNativeFrees);
}

TEST_CASE("AreaNativeChecksActualSourceIndicesBeforeReading")
{
    KernelFixture fixture;
    auto request = fixture.MakeRequest(KernelSampling::TargetArea);
    AffineAreaKernel area({}, {request.sourceWidth, request.sourceHeight}, fixture.ledger, Context());
    auto provider = area.GetProvider();
    provider.source = [](void*, std::uint64_t, std::uint32_t* column, std::uint32_t* row)
    {
        *column = std::numeric_limits<std::uint32_t>::max();
        *row = 0;
        return KernelStatus::Ok;
    };
    request.areaProvider = &provider;
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    CHECK(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::NativeFailure);
    CheckNoPublication(fixture);
    CHECK(observation.numNativeAllocations == observation.numNativeFrees);
}

TEST_CASE("AreaPaddedIdentityPreservesInputAndOutputPadding")
{
    KernelFixture fixture;
    std::array<float, 36> source;
    std::array<float, 36> target;
    source.fill(107);
    target.fill(-7);
    for (std::size_t row = 0; row < 3; row++)
    {
        for (std::size_t channel = 0; channel < 8; channel++)
        {
            source[row * 12 + channel] = fixture.source[row * 8 + channel];
        }
    }
    const auto sourceCopy = source;
    auto request = fixture.MakeRequest(KernelSampling::TargetArea);
    request.sourceRgba = source.data();
    request.sourceStrideBytes = 12 * sizeof(float);
    request.sourceCapacityBytes = sizeof(source);
    request.targetRgba = target.data();
    request.targetStrideBytes = 12 * sizeof(float);
    request.targetCapacityBytes = sizeof(target);
    AffineAreaKernel area({}, {request.sourceWidth, request.sourceHeight}, fixture.ledger, Context(), 0);
    const auto provider = area.GetProvider();
    request.areaProvider = &provider;
    const auto callbacks = fixture.MakeCallbacks();
    KernelObservation observation;
    REQUIRE(MapWeaverRunKernel(&request, &callbacks, &observation) == KernelStatus::Ok);
    CHECK(source == sourceCopy);
    for (std::size_t row = 0; row < 3; row++)
    {
        for (std::size_t channel = 0; channel < 12; channel++)
        {
            const auto pixel = row * 2 + channel / 4;
            CHECK(target[row * 12 + channel] == (channel >= 8 ? -7.0f : fixture.validity[pixel] == 0 ? 0.0f : source[row * 12 + channel]));
        }
    }
    CHECK(observation.numAreaPixels == 6);
    CHECK(observation.numCoveredAreaPixels == 5);
}

TEST_CASE("TwoRealAreaKernelsDoNotMoveOriginalLedgerCharges")
{
    KernelFixture first;
    KernelFixture second;
    second.source[0] = 0.5f;
    Gate gate;
    first.allocationGate = &gate;
    first.allocationGateOrdinal = 5;
    AreaRun firstResult{};
    const auto initial = first.ledger.GetUsedBytes();
    std::thread worker([&]()
    {
        firstResult = Run(first, {});
    });
    const bool arrived = gate.WaitUntilArrived();
    CHECK(arrived);
    const auto firstCharge = first.ledger.GetUsedBytes();
    const auto secondInitial = second.ledger.GetUsedBytes();
    const auto secondResult = Run(second, {});
    CHECK(secondResult.status == KernelStatus::Ok);
    CHECK(first.ledger.GetUsedBytes() == firstCharge);
    CHECK(second.ledger.GetUsedBytes() == secondInitial);
    gate.Open();
    worker.join();
    CHECK(firstResult.status == KernelStatus::Ok);
    CHECK(first.target[0] == 1);
    CHECK(second.target[0] == 0.5f);
    CHECK(first.ledger.GetUsedBytes() == initial);
    CHECK(first.memory.GetNumLiveBlocks() == 0);
    CHECK(second.memory.GetNumLiveBlocks() == 0);
}

TEST_CASE("AreaStopDuringRealRetirementKeepsChargesAndDeniesOutput")
{
    KernelFixture fixture;
    Gate gate;
    fixture.freeGate = &gate;
    const auto initial = fixture.ledger.GetUsedBytes();
    AreaRun result{};
    std::thread worker([&]()
    {
        result = Run(fixture, {});
    });
    const bool arrived = gate.WaitUntilArrived();
    CHECK(arrived);
    CHECK(fixture.ledger.GetUsedBytes() > initial);
    CHECK(fixture.memory.GetNumLiveBlocks() > 0);
    fixture.stop.store(KernelStopReason::Canceled);
    CheckNoPublication(fixture);
    gate.Open();
    worker.join();
    CHECK(result.status == KernelStatus::Canceled);
    CheckNoPublication(fixture);
    CHECK(fixture.ledger.GetUsedBytes() == initial);
    CHECK(fixture.memory.GetNumLiveBlocks() == 0);
}
