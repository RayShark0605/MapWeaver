#include "support/Fixtures.h"
#include "support/StopGate.h"
#include <catch2/catch_amalgamated.hpp>
#include <mapweaver/Runtime.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <processsnapshot.h>
#endif

using namespace warp_validation;
namespace
{
std::uint32_t ReadOwnNumThreads(const bool injectWalkFailureAfterFirst = false)
{
#ifdef _WIN32
    HPSS snapshot = nullptr;
    if (PssCaptureSnapshot(GetCurrentProcess(), PSS_CAPTURE_THREADS, 0, &snapshot) != ERROR_SUCCESS)
    {
        return 0;
    }
    HPSSWALK marker = nullptr;
    if (PssWalkMarkerCreate(nullptr, &marker) != ERROR_SUCCESS)
    {
        PssFreeSnapshot(GetCurrentProcess(), snapshot);
        return 0;
    }
    std::uint32_t count = 0;
    PSS_THREAD_ENTRY entry{};
    DWORD walkResult = ERROR_SUCCESS;
    while ((walkResult = PssWalkSnapshot(snapshot, PSS_WALK_THREADS, marker, &entry, injectWalkFailureAfterFirst && count > 0 ? 1 : sizeof(entry))) == ERROR_SUCCESS)
    {
        count++;
    }
    PssWalkMarkerFree(marker);
    PssFreeSnapshot(GetCurrentProcess(), snapshot);
    return walkResult == ERROR_NO_MORE_ITEMS ? count : 0;
#else
    (void)injectWalkFailureAfterFirst;
    return 0;
#endif
}
struct Job
{
    explicit Job(const WarpCheckpoint checkpoint) : gate(checkpoint), source(2, 3), target(2, 3)
    {
        for (size_t index = 0; index < 6; index++)
        {
            source.rgba[index * 4] = 0.25f;
            source.rgba[index * 4 + 3] = 1.0f;
        }
        std::fill(target.rgba.begin(), target.rgba.end(), 99.0f);
        std::fill(target.coverage.begin(), target.coverage.end(), -1.0f);
        auto options = DefaultOptions();
        options.checkpoint = StopGate::Callback;
        options.checkpointData = &gate;
        REQUIRE(WarpValidationCreate(&options, &operation) == WarpOk);
    }
    ~Job()
    {
        gate.Release();
        Join();
        WarpValidationDestroy(operation);
    }
    void Start()
    {
        worker = std::thread([this]
        {
            const auto input = source.GetSource();
            auto output = target.GetOutput();
            const auto spec = IdentityCase();
            status = WarpValidationRun(operation, &spec, &input, &output, &observation);
            returned.store(true);
        });
    }
    void Join()
    {
        if (worker.joinable())
        {
            worker.join();
        }
    }
    StopGate gate;
    Image source;
    Image target;
    WarpValidationOperation* operation = nullptr;
    WarpObservation observation{};
    WarpValidationStatus status = WarpBackendFailure;
    std::atomic<bool> returned{false};
    std::thread worker;
};
void CoreRoundTrip()
{
    mapweaver::RuntimeOptions options;
    options.resourceLocations.resourceDirectory = DefaultOptions().resourceDirectoryUtf8;
    const auto created = mapweaver::Runtime::Create(options);
    REQUIRE(created.IsSuccess());
    const auto runtime = *created.GetValue();
    const auto session = runtime->CreateMapSession();
    REQUIRE(session.IsSuccess());
    const auto submitted = (*session.GetValue())->ResolveCrs({mapweaver::CrsDialect::Authority, "EPSG:32650"});
    REQUIRE(submitted.IsSuccess());
    const auto task = *submitted.GetValue();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!task->GetOutcome().IsSuccess() && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::yield();
    }
    REQUIRE(task->GetOutcome().IsSuccess());
    const auto outcome = *task->GetOutcome().GetValue();
    REQUIRE(outcome.GetCompletionStatus().IsSuccess());
    const auto crs = outcome.GetCrs();
    REQUIRE(crs.IsSuccess());
    CHECK((*crs.GetValue())->GetAxes().size() == 2);
    CHECK((*crs.GetValue())->GetAxes()[0].unitToSi == 1.0);
    const auto close = runtime->Close();
    const auto closeDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!close->GetState().IsQuiescent() && std::chrono::steady_clock::now() < closeDeadline)
    {
        std::this_thread::yield();
    }
    CHECK(close->GetState().IsQuiescent());
    CHECK(close->GetState().AreOwnedThreadsStopped());
    CHECK((*crs.GetValue())->GetAxes()[0].unitToSi == 1.0);
}
} // namespace

TEST_CASE("StopWaitsForActualCleanup")
{
    for (const auto checkpoint : {WarpTransformEntered, WarpKernelEntered, WarpCleanupEntered})
    {
        Job job(checkpoint);
        const auto numThreadsBefore = ReadOwnNumThreads();
        REQUIRE(numThreadsBefore > 0);
        CHECK(ReadOwnNumThreads(true) == 0);
        job.Start();
        REQUIRE(job.gate.WaitForArrival());
        CHECK(job.gate.GetNumArrivals() > 0);
        CHECK_FALSE(job.returned.load());
        CHECK_FALSE(job.observation.isQuiescent);
        CHECK(job.gate.GetNumObservedThreads() == 1);
        const auto numThreadsAtGate = ReadOwnNumThreads();
        CHECK(numThreadsAtGate == numThreadsBefore + 1);
        WarpValidationRequestStop(job.operation, WarpStopCanceled);
        CHECK_FALSE(job.returned.load());
        CHECK_FALSE(job.observation.isQuiescent);
        job.gate.Release();
        job.Join();
        CHECK(job.status == WarpCanceled);
        CHECK(job.observation.isQuiescent == 1);
        CHECK(job.source.rgba[0] == 0.25f);
        CHECK(std::all_of(job.target.rgba.begin(), job.target.rgba.end(), [](const float value)
        {
            return value == 99.0f;
        }));
        CHECK(std::all_of(job.target.coverage.begin(), job.target.coverage.end(), [](const float value)
        {
            return value == -1.0f;
        }));
        CHECK(ReadOwnNumThreads() == numThreadsBefore);
        std::cout << "WARP_STOP {\"checkpoint\":" << checkpoint << ",\"beforeThreads\":" << numThreadsBefore << ",\"atGateThreads\":" << numThreadsAtGate << ",\"joined\":true}\n";
    }
}
TEST_CASE("DeadlineAndCancelStayDistinct")
{
    for (const auto reason : {WarpStopCanceled, WarpStopDeadline})
    {
        Job job(WarpKernelEntered);
        job.Start();
        REQUIRE(job.gate.WaitForArrival());
        WarpValidationRequestStop(job.operation, reason);
        WarpValidationRequestStop(job.operation, reason == WarpStopCanceled ? WarpStopDeadline : WarpStopCanceled);
        job.gate.Release();
        job.Join();
        CHECK(job.status == (reason == WarpStopCanceled ? WarpCanceled : WarpDeadlineExceeded));
    }
    Job normal(WarpKernelEntered);
    normal.Start();
    REQUIRE(normal.gate.WaitForArrival());
    normal.gate.Release();
    normal.Join();
    CHECK(normal.status == WarpOk);
    CHECK(normal.target.rgba[0] == 0.25f);
}
TEST_CASE("TwoDomainsDoNotCancelOrUnchargeEachOther")
{
    for (const bool reverse : {false, true})
    {
        std::unique_ptr<Job> canceled;
        std::unique_ptr<Job> survivor;
        if (reverse)
        {
            survivor.reset(new Job(WarpKernelEntered));
            canceled.reset(new Job(WarpKernelEntered));
        }
        else
        {
            canceled.reset(new Job(WarpKernelEntered));
            survivor.reset(new Job(WarpKernelEntered));
        }
        canceled->Start();
        survivor->Start();
        REQUIRE(canceled->gate.WaitForArrival());
        REQUIRE(survivor->gate.WaitForArrival());
        WarpValidationRequestStop(canceled->operation, WarpStopCanceled);
        canceled->gate.Release();
        canceled->Join();
        CHECK(canceled->status == WarpCanceled);
        canceled.reset();
        CHECK_FALSE(survivor->returned.load());
        CHECK_FALSE(survivor->observation.isQuiescent);
        survivor->gate.Release();
        survivor->Join();
        CHECK(survivor->status == WarpOk);
        CHECK(survivor->target.rgba[0] == 0.25f);
    }
}
TEST_CASE("ExistingCoreRemainsUsableInBothOrders")
{
    CoreRoundTrip();
    {
        Job job(WarpKernelEntered);
        job.Start();
        REQUIRE(job.gate.WaitForArrival());
        CoreRoundTrip();
        job.gate.Release();
        job.Join();
        CHECK(job.status == WarpOk);
    }
    CoreRoundTrip();
}
TEST_CASE("AllStopWindowsMustBeCovered", "[contract]")
{
    Job job(WarpKernelEntered);
    job.Start();
    REQUIRE(job.gate.WaitForArrival());
    job.gate.Release();
    job.Join();
    std::cout << "WARP_COVERAGE {\"stopComplete\":" << job.observation.hasCompleteStopCoverage << "}\n";
    CHECK(job.observation.hasCompleteStopCoverage == 1);
}
