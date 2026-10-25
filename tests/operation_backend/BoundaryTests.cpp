#include <catch2/catch_amalgamated.hpp>
#include "warp/OperationMemory.h"
#include "support/NativeFixture.h"
#include "support/MemoryProviderProbe.h"
#include "../warp_kernel/support/NewObserver.h"
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

using namespace mapweaver::detail;

TEST_CASE("StandardExceptionsStayCatchable")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    OperationScope scope(domain.GetProvider(), {});
    // 私有bad_alloc的静态借用文本与宿主自己的引用捕获分别保持，不再交换抛出函数。
    CHECK(OperationFixtureAllocationProtocol(3) == 1);
    try
    {
        throw std::runtime_error("host reference control");
    }
    catch (const std::runtime_error& error)
    {
        CHECK(std::strcmp(error.what(), "host reference control") == 0);
        CHECK(ledger.GetUsedBytes() == before);
    }
    CHECK(scope.GetStatus() == OperationStatus::Ok);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("PrivateValueCatchAndHostExceptionsRemainSeparate")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    OperationScope scope(domain.GetProvider(), {});
    for (const std::size_t length : {std::size_t(0), std::size_t(8192)})
    {
        const std::string message(length, 'e');
        std::uint64_t output = 0;
        CHECK(OperationFixtureRunBoundary(4, message.c_str(), &output, nullptr) == OperationStatus::Ok);
        CHECK(output == 17);
        CHECK(ledger.GetUsedBytes() == before);
        try
        {
            throw std::runtime_error(message);
        }
        catch (const std::runtime_error error)
        {
            const std::runtime_error copy(error);
            CHECK(std::strcmp(copy.what(), message.c_str()) == 0);
            CHECK(ledger.GetUsedBytes() == before);
        }
    }
    CHECK(scope.GetStatus() == OperationStatus::Ok);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("BoundaryReturnsOnlyStatusAndBoundedDiagnostic")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    const std::array<OperationStatus, 4> expected{{OperationStatus::Ok, OperationStatus::NativeFailure, OperationStatus::NativeFailure, OperationStatus::ResourceExhausted}};
    for (std::uint32_t mode = 0; mode < expected.size(); mode++)
    {
        CAPTURE(mode);
        OperationScope scope(domain.GetProvider(), {});
        char message[64] = "untouched";
        OperationError error{OperationStatus::InvalidArgument, message, sizeof(message)};
        std::uint64_t output = 1234567;
        const auto status = OperationFixtureRunBoundary(mode, "secret-native-text", &output, &error);
        CHECK(status == expected[mode]);
        CHECK(error.status == status);
        CHECK(scope.GetStatus() == status);
        CHECK(std::strcmp(message, mode == 0 ? "" : mode == 3 ? "Operation resource limit" : "Operation failed") == 0);
        CHECK(output == (mode == 0 ? 4426 : 1234567));
        CHECK(ledger.GetUsedBytes() == before);
    }
}

TEST_CASE("BoundaryFailureNeverPublishesOutput")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    for (std::size_t ordinal = 1; ordinal <= 3; ordinal++)
    {
        CAPTURE(ordinal);
        mapweaver_operation_test::MemoryProviderProbe probe{domain.GetProvider(), 0, ordinal};
        OperationScope scope(probe.GetProvider(), {});
        std::uint64_t output = 1234567;
        OperationError error{OperationStatus::Ok, nullptr, 0};
        CHECK(OperationFixtureRunBoundary(0, "", &output, &error) == OperationStatus::ResourceExhausted);
        CHECK(error.status == OperationStatus::ResourceExhausted);
        CHECK(output == 1234567);
        CHECK(ledger.GetUsedBytes() == before);
    }
    std::uint64_t output = 1234567;
    OperationError error{OperationStatus::Ok, nullptr, 0};
    CHECK(OperationFixtureRunBoundary(0, "", &output, &error) == OperationStatus::InvalidArgument);
    CHECK(output == 1234567);
}

namespace
{
struct ThrowingProvider
{
    OperationMemoryProvider original;
    OperationStatus firstReason = OperationStatus::Ok;
    bool badAllocation = false;
    static void* Allocate(void* userData, std::size_t, std::size_t)
    {
        const auto* const provider = static_cast<const ThrowingProvider*>(userData);
        if (provider->firstReason != OperationStatus::Ok)
        {
            OperationScope::GetCurrent()->Fail(provider->firstReason);
        }
        if (provider->badAllocation)
        {
            throw std::bad_alloc();
        }
        throw std::runtime_error("host allocator callback");
    }
    static void Free(void* userData, void* memory) noexcept
    {
        const auto* const provider = static_cast<const ThrowingProvider*>(userData);
        provider->original.free(provider->original.userData, memory);
    }
    static void Retain(void* userData) noexcept
    {
        const auto* const provider = static_cast<const ThrowingProvider*>(userData);
        provider->original.retain(provider->original.userData);
    }
    static void Release(void* userData) noexcept
    {
        const auto* const provider = static_cast<const ThrowingProvider*>(userData);
        provider->original.release(provider->original.userData);
    }
    OperationMemoryProvider GetProvider() noexcept
    {
        return {this, Allocate, Free, Retain, Release};
    }
};

OperationStatus ThrowStop(void*)
{
    throw std::runtime_error("host stop callback");
}
}

TEST_CASE("HostAllocatorExceptionIsContainedBeforeNativeReturn")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    for (std::uint32_t mode = 0; mode < 3; mode++)
    {
        ThrowingProvider provider{domain.GetProvider(), mode == 2 ? OperationStatus::Canceled : OperationStatus::Ok, mode == 1};
        OperationScope scope(provider.GetProvider(), {});
        std::uint64_t output = 1234567;
        OperationError error{OperationStatus::Ok, nullptr, 0};
        const auto expected = mode == 2 ? OperationStatus::Canceled : OperationStatus::NativeFailure;
        CHECK(OperationFixtureRunBoundary(0, "", &output, &error) == expected);
        CHECK(error.status == expected);
        CHECK(output == 1234567);
        CHECK(ledger.GetUsedBytes() == before);
    }
}

TEST_CASE("HostStopExceptionCannotEscapeBoundary")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    OperationScope scope(domain.GetProvider(), {nullptr, ThrowStop});
    OperationError error{OperationStatus::Ok, nullptr, 0};
    std::uint64_t output = 1234567;
    CHECK(OperationFixtureRunBoundary(0, "", &output, &error) == OperationStatus::NativeFailure);
    CHECK(error.status == OperationStatus::NativeFailure);
    CHECK(output == 1234567);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("BoundaryDiagnosticDoesNotAllocateOrLeakNativeText")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    for (const std::size_t capacity : {std::size_t(0), std::size_t(1), std::size_t(5), std::size_t(64)})
    {
        OperationScope scope(domain.GetProvider(), {});
        scope.Fail(OperationStatus::ResourceExhausted);
        std::array<char, 66> storage;
        storage.fill('?');
        OperationError error{OperationStatus::Ok, storage.data() + 1, capacity};
        std::uint64_t output = 1234567;
        mapweaver_kernel_test::BeginCppAllocationObservation();
        const auto status = OperationFixtureRunBoundary(1, "secret-native-text", &output, &error);
        const auto allocations = mapweaver_kernel_test::EndCppAllocationObservation();
        CHECK(status == OperationStatus::ResourceExhausted);
        CHECK(error.status == status);
        CHECK(allocations.numAllocations == 0);
        CHECK(storage[0] == '?');
        CHECK(storage[capacity + 1] == '?');
        if (capacity == 0)
        {
            CHECK(storage[1] == '?');
        }
        else
        {
            REQUIRE(std::memchr(storage.data() + 1, '\0', capacity) != nullptr);
            CHECK(std::strstr(storage.data() + 1, "secret") == nullptr);
        }
        CHECK(output == 1234567);
        CHECK(ledger.GetUsedBytes() == before);
    }
}

namespace
{
struct GateProvider
{
    OperationMemoryProvider original;
    bool atAllocation = false;
    std::mutex mutex;
    std::condition_variable changed;
    bool entered = false;
    bool released = false;
    bool physicallyFreed = false;
    void* selectedBlock = nullptr;
    std::size_t numSelectedBytes = 0;

    void Pause()
    {
        std::unique_lock<std::mutex> lock(mutex);
        entered = true;
        changed.notify_all();
        changed.wait(lock, [this]() { return released; });
    }
    bool Wait()
    {
        std::unique_lock<std::mutex> lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(5), [this]() { return entered; });
    }
    void Resume()
    {
        std::lock_guard<std::mutex> lock(mutex);
        released = true;
        changed.notify_all();
    }
    static void* Allocate(void* userData, const std::size_t numBytes, const std::size_t alignment) noexcept
    {
        auto* const provider = static_cast<GateProvider*>(userData);
        void* const block = provider->original.allocate(provider->original.userData, numBytes, alignment);
        if (block != nullptr && provider->selectedBlock == nullptr)
        {
            provider->selectedBlock = block;
            provider->numSelectedBytes = numBytes;
            if (provider->atAllocation)
            {
                provider->Pause();
            }
        }
        return block;
    }
    static void Free(void* userData, void* memory) noexcept
    {
        auto* const provider = static_cast<GateProvider*>(userData);
        if (memory == provider->selectedBlock && !provider->atAllocation)
        {
            provider->Pause();
        }
        provider->original.free(provider->original.userData, memory);
        if (memory == provider->selectedBlock)
        {
            std::lock_guard<std::mutex> lock(provider->mutex);
            provider->physicallyFreed = true;
        }
    }
    static void Retain(void* userData) noexcept
    {
        const auto* const provider = static_cast<const GateProvider*>(userData);
        provider->original.retain(provider->original.userData);
    }
    static void Release(void* userData) noexcept
    {
        const auto* const provider = static_cast<const GateProvider*>(userData);
        provider->original.release(provider->original.userData);
    }
    OperationMemoryProvider GetProvider() noexcept
    {
        return {this, Allocate, Free, Retain, Release};
    }
};

struct StopCounter
{
    std::size_t numChecks = 0;
    std::size_t stopAt = 0;
    static OperationStatus Check(void* userData) noexcept
    {
        auto* const counter = static_cast<StopCounter*>(userData);
        counter->numChecks++;
        return counter->stopAt != 0 && counter->numChecks >= counter->stopAt ? OperationStatus::Canceled : OperationStatus::Ok;
    }
};

struct Deadline
{
    std::chrono::steady_clock::time_point limit;
    static OperationStatus Check(void* userData) noexcept
    {
        const auto* const deadline = static_cast<const Deadline*>(userData);
        return std::chrono::steady_clock::now() >= deadline->limit ? OperationStatus::DeadlineExceeded : OperationStatus::Ok;
    }
};
}

TEST_CASE("ExceptionTextRetirementKeepsChargeUntilProviderFree")
{
    const std::string message(8192, 'e');
    BudgetLedger ledger(65536);
    auto domain = std::make_unique<OperationMemoryDomain>(ledger);
    const auto before = ledger.GetUsedBytes();
    GateProvider provider{domain->GetProvider()};
    OperationStatus result = OperationStatus::Ok;
    std::uint64_t output = 1234567;
    std::thread worker([&]()
    {
        OperationScope scope(provider.GetProvider(), {});
        result = OperationFixtureRunBoundary(1, message.c_str(), &output, nullptr);
    });
    const bool observed = provider.Wait();
    bool fullyReserved = false;
    const auto during = ledger.GetUsedBytes();
    bool alreadyFreed = false;
    if (observed)
    {
        {
            std::lock_guard<std::mutex> lock(provider.mutex);
            alreadyFreed = provider.physicallyFreed;
        }
        const auto reservation = ledger.TryReserve(65536 - before);
        fullyReserved = reservation.IsSuccess();
        domain.reset();
        const BudgetLedger secondLedger(65536);
        const OperationMemoryDomain second(secondLedger);
        const auto secondBefore = secondLedger.GetUsedBytes();
        OperationScope scope(second.GetProvider(), {});
        std::uint64_t secondOutput = 0;
        CHECK(OperationFixtureRunBoundary(4, message.c_str(), &secondOutput, nullptr) == OperationStatus::Ok);
        CHECK(secondOutput == 17);
        CHECK(secondLedger.GetUsedBytes() == secondBefore);
        CHECK(ledger.GetUsedBytes() == during);
    }
    provider.Resume();
    worker.join();
    REQUIRE(observed);
    CHECK(provider.numSelectedBytes >= 8193);
    CHECK_FALSE(alreadyFreed);
    CHECK(during >= before + 8193);
    CHECK_FALSE(fullyReserved);
    CHECK(provider.physicallyFreed);
    CHECK(result == OperationStatus::NativeFailure);
    CHECK(output == 1234567);
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("ExceptionFailureOrdinalsKeepOwnerAndRecovery")
{
    const std::string message(8192, 'e');
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    std::size_t numAllocations = 0;
    {
        mapweaver_operation_test::MemoryProviderProbe probe{domain.GetProvider()};
        OperationScope scope(probe.GetProvider(), {});
        std::uint64_t output = 0;
        REQUIRE(OperationFixtureRunBoundary(4, message.c_str(), &output, nullptr) == OperationStatus::Ok);
        REQUIRE(output == 17);
        numAllocations = probe.numAllocations;
    }
    REQUIRE(numAllocations >= 3);
    for (std::size_t ordinal = 1; ordinal <= numAllocations; ordinal++)
    {
        CAPTURE(ordinal);
        mapweaver_operation_test::MemoryProviderProbe probe{domain.GetProvider(), 0, ordinal};
        OperationScope scope(probe.GetProvider(), {});
        std::uint64_t output = 1234567;
        CHECK(OperationFixtureRunBoundary(4, message.c_str(), &output, nullptr) == OperationStatus::ResourceExhausted);
        CHECK(output == 1234567);
        CHECK(probe.numAllocations == ordinal);
        CHECK(ledger.GetUsedBytes() == before);
    }
    OperationScope recovery(domain.GetProvider(), {});
    std::uint64_t output = 0;
    CHECK(OperationFixtureRunBoundary(4, message.c_str(), &output, nullptr) == OperationStatus::Ok);
    CHECK(output == 17);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("BoundaryDeadlineAndPostCopyStopDenyPublication")
{
    const std::string message(8192, 'e');
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    GateProvider provider{domain.GetProvider(), true};
    Deadline deadline{std::chrono::steady_clock::now() + std::chrono::seconds(1)};
    OperationStatus result = OperationStatus::Ok;
    std::uint64_t output = 1234567;
    std::thread worker([&]()
    {
        OperationScope scope(provider.GetProvider(), {&deadline, Deadline::Check});
        result = OperationFixtureRunBoundary(4, message.c_str(), &output, nullptr);
    });
    const bool observed = provider.Wait();
    const auto during = ledger.GetUsedBytes();
    if (observed)
    {
        std::unique_lock<std::mutex> lock(provider.mutex);
        while (std::chrono::steady_clock::now() < deadline.limit)
        {
            provider.changed.wait_until(lock, deadline.limit);
        }
    }
    provider.Resume();
    worker.join();
    REQUIRE(observed);
    CHECK(during > before);
    CHECK(provider.physicallyFreed);
    CHECK(result == OperationStatus::DeadlineExceeded);
    CHECK(output == 1234567);
    CHECK(ledger.GetUsedBytes() == before);

    StopCounter baseline;
    {
        OperationScope scope(domain.GetProvider(), {&baseline, StopCounter::Check});
        CHECK(OperationFixtureRunBoundary(4, message.c_str(), &output, nullptr) == OperationStatus::Ok);
    }
    REQUIRE(baseline.numChecks > 64);
    for (std::size_t ordinal = 1; ordinal <= baseline.numChecks; ordinal++)
    {
        CAPTURE(ordinal);
        StopCounter stop{0, ordinal};
        OperationScope scope(domain.GetProvider(), {&stop, StopCounter::Check});
        output = 1234567;
        CHECK(OperationFixtureRunBoundary(4, message.c_str(), &output, nullptr) == OperationStatus::Canceled);
        CHECK(output == 1234567);
        CHECK(stop.numChecks == ordinal);
        CHECK(ledger.GetUsedBytes() == before);
    }
}

TEST_CASE("BoundaryInvalidInputsAndUnknownStatusFailClosed")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    for (std::uint32_t mode = 0; mode < 4; mode++)
    {
        OperationScope scope(domain.GetProvider(), {});
        std::uint64_t output = 1234567;
        OperationError error{OperationStatus::Ok, nullptr, mode == 0 ? 1u : 0u};
        const auto status = OperationFixtureRunBoundary(mode == 1 ? 99 : 0, mode == 2 ? nullptr : "", mode == 3 ? nullptr : &output, &error);
        CHECK(status == OperationStatus::InvalidArgument);
        CHECK(error.status == status);
        CHECK(output == 1234567);
        CHECK(ledger.GetUsedBytes() == before);
    }
    OperationScope scope(domain.GetProvider(), {});
    CHECK(MapWeaverOperationFail(static_cast<OperationStatus>(99)) == OperationStatus::NativeFailure);
    CHECK(MapWeaverOperationFail(OperationStatus::ResourceExhausted) == OperationStatus::NativeFailure);
}
