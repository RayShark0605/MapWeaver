#pragma once

#include "warp/KernelBridge.h"
#include "warp/KernelMemory.h"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace mapweaver_kernel_test
{
class Gate
{
public:
    void ArriveAndWait();
    bool WaitUntilArrived();
    void Open();
private:
    std::mutex mutex;
    std::condition_variable condition;
    bool arrived = false;
    bool open = false;
};

struct KernelFixture
{
    explicit KernelFixture(std::uint64_t budget = 1024 * 1024);
    mapweaver::detail::KernelRequest MakeRequest(mapweaver::detail::KernelSampling sampling);
    mapweaver::detail::KernelCallbacks MakeCallbacks();
    static void* Allocate(void* argument, std::size_t numBytes, std::size_t alignment);
    static void Free(void* argument, void* memory);
    static int Transform(void* argument, mapweaver::detail::KernelTransformDirection direction, int numPoints, double* x, double* y, double* z, int* succeeded);
    static mapweaver::detail::KernelStopReason CheckStop(void* argument);
    mapweaver::detail::BudgetLedger ledger;
    mapweaver::detail::KernelMemoryDomain memory;
    std::array<float, 24> source{{1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 0.25f, 0.5f, 0.75f, 1, 0.75f, 0.5f, 0.25f, 1, 0.125f, 0.25f, 0.5f, 1}};
    std::array<std::uint8_t, 6> validity{{1, 1, 0, 1, 1, 1}};
    std::array<float, 24> target;
    std::uint64_t numAllocateAttempts = 0;
    std::uint64_t failOrdinal = 0;
    std::uint64_t numFreed = 0;
    std::uint64_t numStopChecks = 0;
    std::uint64_t cancelCheckOrdinal = 0;
    std::uint64_t chargedAtTransform = 0;
    std::uint64_t numTransformValidationBatches = 0;
    bool transformFailed = false;
    bool nonfiniteTransform = false;
    bool allForwardPointsFail = false;
    Gate* transformGate = nullptr;
    Gate* allocationGate = nullptr;
    std::uint64_t allocationGateOrdinal = 0;
    Gate* freeGate = nullptr;
    double sourceOffsetX = 0.0;
    bool useAffine = false;
    std::array<double, 6> affine{{0, 1, 0, 0, 0, 1}};
    std::atomic<mapweaver::detail::KernelStopReason> stop{mapweaver::detail::KernelStopReason::None};
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max();
};
} // namespace mapweaver_kernel_test
