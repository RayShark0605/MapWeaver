#include "KernelFixtures.h"
#include "NewObserver.h"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace mapweaver_kernel_test
{
using namespace mapweaver::detail;

void Gate::ArriveAndWait()
{
    std::unique_lock<std::mutex> lock(mutex);
    arrived = true;
    condition.notify_all();
    if (!condition.wait_for(lock, std::chrono::seconds(10), [this]() { return open; }))
    {
        throw std::runtime_error("KernelTestGateTimeout");
    }
}

bool Gate::WaitUntilArrived()
{
    std::unique_lock<std::mutex> lock(mutex);
    return condition.wait_for(lock, std::chrono::seconds(10), [this]() { return arrived; });
}

void Gate::Open()
{
    std::lock_guard<std::mutex> lock(mutex);
    open = true;
    condition.notify_all();
}

KernelFixture::KernelFixture(std::uint64_t budget) : ledger(budget), memory(ledger)
{
    target.fill(-7.0f);
}

KernelRequest KernelFixture::MakeRequest(KernelSampling sampling)
{
    KernelRequest request;
    request.sampling = sampling;
    request.sourceWidth = 2;
    request.sourceHeight = 3;
    request.sourceRgba = source.data();
    request.sourceStrideBytes = 8 * sizeof(float);
    request.sourceCapacityBytes = sizeof(source);
    request.sourceValidity = validity.data();
    request.validityCapacityBytes = validity.size();
    request.targetWidth = 2;
    request.targetHeight = 3;
    request.targetRgba = target.data();
    request.targetStrideBytes = 8 * sizeof(float);
    request.targetCapacityBytes = sizeof(target);
    return request;
}

KernelCallbacks KernelFixture::MakeCallbacks()
{
    return KernelCallbacks{this, Allocate, Free, Transform, CheckStop};
}

void* KernelFixture::Allocate(void* argument, std::size_t numBytes, std::size_t alignment)
{
    auto& fixture = *static_cast<KernelFixture*>(argument);
    fixture.numAllocateAttempts++;
    if (fixture.allocationGate != nullptr && fixture.numAllocateAttempts == fixture.allocationGateOrdinal)
    {
        Gate* const gate = fixture.allocationGate;
        fixture.allocationGate = nullptr;
        gate->ArriveAndWait();
    }
    if (fixture.failOrdinal == fixture.numAllocateAttempts)
    {
        return nullptr;
    }
    const bool wasObserving = PauseCppAllocationObservation();
    void* const memory = KernelMemoryDomain::Allocate(fixture.memory.GetUserData(), numBytes, alignment);
    RestoreCppAllocationObservation(wasObserving);
    return memory;
}

void KernelFixture::Free(void* argument, void* memory)
{
    auto& fixture = *static_cast<KernelFixture*>(argument);
    if (memory != nullptr && fixture.freeGate != nullptr)
    {
        Gate* const gate = fixture.freeGate;
        fixture.freeGate = nullptr;
        gate->ArriveAndWait();
    }
    const bool wasObserving = PauseCppAllocationObservation();
    KernelMemoryDomain::Free(nullptr, memory);
    RestoreCppAllocationObservation(wasObserving);
    fixture.numFreed++;
}

int KernelFixture::Transform(void* argument, KernelTransformDirection direction, int numPoints, double* x, double* y, double*, int* succeeded)
{
    auto& fixture = *static_cast<KernelFixture*>(argument);
    fixture.chargedAtTransform = fixture.ledger.GetUsedBytes();
    fixture.numTransformValidationBatches += (static_cast<std::uint64_t>(numPoints) + 63) / 64;
    if (fixture.transformGate != nullptr)
    {
        Gate* const gate = fixture.transformGate;
        fixture.transformGate = nullptr;
        gate->ArriveAndWait();
    }
    std::fill_n(succeeded, numPoints, fixture.transformFailed ? 0 : 1);
    if (fixture.allForwardPointsFail && direction == KernelTransformDirection::SourceToTarget)
    {
        std::fill_n(succeeded, numPoints, 0);
    }
    for (int index = 0; index < numPoints; index++)
    {
        if (!fixture.useAffine)
        {
            x[index] += direction == KernelTransformDirection::TargetToSource ? fixture.sourceOffsetX : -fixture.sourceOffsetX;
            continue;
        }
        const auto& affine = fixture.affine;
        const double inputX = x[index];
        const double inputY = y[index];
        if (direction == KernelTransformDirection::TargetToSource)
        {
            x[index] = affine[0] + affine[1] * inputX + affine[2] * inputY;
            y[index] = affine[3] + affine[4] * inputX + affine[5] * inputY;
        }
        else
        {
            const double determinant = affine[1] * affine[5] - affine[2] * affine[4];
            if (determinant == 0.0)
            {
                succeeded[index] = 0;
                return 0;
            }
            x[index] = (affine[5] * (inputX - affine[0]) - affine[2] * (inputY - affine[3])) / determinant;
            y[index] = (affine[1] * (inputY - affine[3]) - affine[4] * (inputX - affine[0])) / determinant;
        }
    }
    if (fixture.nonfiniteTransform && numPoints > 0)
    {
        x[0] = std::numeric_limits<double>::quiet_NaN();
    }
    return fixture.transformFailed ? 0 : 1;
}

KernelStopReason KernelFixture::CheckStop(void* argument)
{
    auto& fixture = *static_cast<KernelFixture*>(argument);
    fixture.numStopChecks++;
    if (fixture.cancelCheckOrdinal != 0 && fixture.numStopChecks == fixture.cancelCheckOrdinal)
    {
        fixture.stop.store(KernelStopReason::Canceled);
    }
    const auto explicitStop = fixture.stop.load();
    if (explicitStop != KernelStopReason::None)
    {
        return explicitStop;
    }
    return std::chrono::steady_clock::now() >= fixture.deadline ? KernelStopReason::DeadlineExceeded : KernelStopReason::None;
}
} // namespace mapweaver_kernel_test
