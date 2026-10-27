#include "warp/OperationMemory.h"
#include "support/MemoryProviderProbe.h"
#include "support/NewObserver.h"
#include <proj.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

using namespace mapweaver::detail;
using mapweaver_operation_test::MemoryProviderProbe;

static_assert(__cplusplus == 201402L, "The real context error observer must remain C++14");

// 固定原包内部声明；仅测试该必要调用点，不新增公开SDK接口。
void proj_context_errno_set(PJ_CONTEXT* context, int errorNumber);

namespace
{
struct NativeObjects
{
    PJ_CONTEXT* contexts[2]{};
    PJ* operations[2]{};

    bool Initialize()
    {
        for (unsigned int index = 0; index < 2; index++)
        {
            contexts[index] = proj_context_create();
            if (contexts[index] == nullptr)
            {
                return false;
            }
            proj_log_level(contexts[index], PJ_LOG_NONE);
            operations[index] = proj_create(contexts[index], "+proj=noop");
            if (operations[index] == nullptr)
            {
                return false;
            }
        }
        return true;
    }

    ~NativeObjects()
    {
        for (unsigned int index = 0; index < 2; index++)
        {
            proj_destroy(operations[index]);
            proj_context_destroy(contexts[index]);
        }
    }
};

struct StopState
{
    OperationStatus reason = OperationStatus::Ok;

    static OperationStatus Check(void* userData) noexcept
    {
        return static_cast<StopState*>(userData)->reason;
    }
};

bool HasSlot(const std::int32_t expected)
{
    std::int32_t observed = 79;
    return MapWeaverOperationReadErrno(&observed) == OperationStatus::Ok && observed == expected;
}

bool Run(const char* mode, NativeObjects& objects, const OperationMemoryDomain& domain, BudgetLedger& ledger)
{
    PJ* const operation = objects.operations[0];
    if (std::strcmp(mode, "semantics") == 0)
    {
        OperationScope scope(domain.GetProvider(), {});
        bool passed = proj_errno_set(operation, 37) == 37 && proj_errno(operation) == 37;
        passed = (proj_errno_set(operation, 0) == 0 && proj_errno(operation) == 37) && passed;
        passed = (proj_errno_restore(operation, 0) == 0 && proj_errno(operation) == 37) && passed;
        passed = (proj_errno_reset(operation) == 37 && proj_errno(operation) == 0) && passed;
        passed = (proj_errno_restore(operation, 37) == 0 && proj_errno(operation) == 37) && passed;
        passed = (proj_errno_set(operation, -7) == -7 && proj_context_errno(objects.contexts[0]) == -7) && passed;
        passed = (proj_errno_reset(operation) == -7 && proj_errno_reset(operation) == 0) && passed;
        return passed && scope.GetStatus() == OperationStatus::Ok;
    }
    if (std::strcmp(mode, "host-errno") == 0)
    {
        OperationScope scope(domain.GetProvider(), {});
        const int previousErrno = errno;
        errno = 31;
        proj_errno_set(operation, 37);
        const int afterSet = errno;
        proj_errno_reset(operation);
        const int afterReset = errno;
        proj_errno_restore(operation, 41);
        const int afterRestore = errno;
        errno = previousErrno;
        std::printf("HOST_ERRNO set=%d reset=%d restore=%d expected=31\n", afterSet, afterReset, afterRestore);
        return afterSet == 31 && afterReset == 31 && afterRestore == 31;
    }
    if (std::strcmp(mode, "private-slot") == 0)
    {
        OperationScope scope(domain.GetProvider(), {});
        proj_errno_set(operation, 37);
        bool passed = HasSlot(37);
        proj_errno_set(operation, 0);
        passed = HasSlot(37) && passed;
        proj_errno_reset(operation);
        passed = HasSlot(0) && passed;
        proj_errno_restore(operation, -41);
        return HasSlot(-41) && passed;
    }
    if (std::strcmp(mode, "low-level-semantics") == 0)
    {
        OperationScope scope(domain.GetProvider(), {});
        proj_context_errno_set(objects.contexts[0], 37);
        const int afterSet = proj_errno(operation);
        proj_context_errno_set(objects.contexts[0], 0);
        return afterSet == 37 && proj_errno(operation) == 0;
    }
    if (std::strcmp(mode, "low-level-private-state") == 0)
    {
        OperationScope scope(domain.GetProvider(), {});
        const int previousErrno = errno;
        errno = 31;
        proj_context_errno_set(objects.contexts[0], 37);
        const bool afterSet = HasSlot(37) && proj_errno(operation) == 37 && errno == 31;
        proj_context_errno_set(objects.contexts[0], 0);
        // 原低层clear只清context，不像proj_errno_reset那样清数值范围槽。
        const bool afterClear = HasSlot(37) && proj_errno(operation) == 0 && errno == 31;
        errno = previousErrno;
        return afterSet && afterClear;
    }
    if (std::strcmp(mode, "low-level-rejection") == 0)
    {
        {
            OperationScope scope(domain.GetProvider(), {});
            proj_errno_set(operation, 37);
        }
        proj_context_errno_set(objects.contexts[0], 41);
        const bool missingRejected = proj_errno(operation) == 37;
        OperationScope scope(domain.GetProvider(), {});
        scope.Fail(OperationStatus::ResourceExhausted);
        proj_context_errno_set(objects.contexts[0], 0);
        return missingRejected && proj_errno(operation) == 37 && scope.GetStatus() == OperationStatus::ResourceExhausted;
    }
    if (std::strcmp(mode, "missing-scope") == 0)
    {
        proj_errno_set(operation, 41);
        const int afterSet = proj_errno(operation);
        proj_errno_reset(operation);
        return afterSet == 0 && proj_errno(operation) == 0 && MapWeaverOperationCheckStop() == OperationStatus::InvalidArgument;
    }
    if (std::strcmp(mode, "failed-scope") == 0 || std::strcmp(mode, "stopped-scope") == 0 || std::strcmp(mode, "invalid-inner") == 0)
    {
        OperationScope outer(domain.GetProvider(), {});
        proj_errno_set(operation, 37);
        if (std::strcmp(mode, "invalid-inner") == 0)
        {
            OperationScope inner({}, {});
            proj_errno_set(operation, 41);
            proj_errno_reset(operation);
            return proj_errno(operation) == 37 && inner.GetStatus() == OperationStatus::InvalidArgument;
        }
        StopState stop;
        OperationScope inner(domain.GetProvider(), {&stop, StopState::Check});
        const auto expected = std::strcmp(mode, "failed-scope") == 0 ? OperationStatus::ResourceExhausted : OperationStatus::Canceled;
        if (expected == OperationStatus::ResourceExhausted)
        {
            inner.Fail(expected);
        }
        else
        {
            stop.reason = expected;
        }
        proj_errno_set(operation, 41);
        proj_errno_reset(operation);
        proj_errno_restore(operation, 43);
        return proj_errno(operation) == 37 && inner.GetStatus() == expected;
    }
    if (std::strcmp(mode, "zero-budget") == 0)
    {
        MemoryProviderProbe probe{domain.GetProvider()};
        const auto reservation = ledger.TryReserve(65536 - ledger.GetUsedBytes());
        if (!reservation.IsSuccess())
        {
            return false;
        }
        probe.failAt = 1;
        OperationScope scope(probe.GetProvider(), {});
        mapweaver_kernel_test::BeginCppAllocationObservation();
        const int setResult = proj_errno_set(operation, 37);
        const int resetResult = proj_errno_reset(operation);
        const int restoreResult = proj_errno_restore(operation, 37);
        const auto observation = mapweaver_kernel_test::EndCppAllocationObservation();
        return setResult == 37 && resetResult == 37 && restoreResult == 0 && observation.numAllocations == 0 && probe.numAllocations == 0 && ledger.GetUsedBytes() == 65536;
    }
    if (std::strcmp(mode, "scope-context-separation") == 0)
    {
        {
            OperationScope scope(domain.GetProvider(), {});
            proj_errno_set(operation, 37);
        }
        OperationScope scope(domain.GetProvider(), {});
        const bool startsFresh = HasSlot(0) && proj_errno(operation) == 37;
        const int previous = proj_errno_reset(operation);
        proj_errno_restore(operation, previous);
        return startsFresh && previous == 37 && HasSlot(37) && proj_errno(operation) == 37;
    }
    if (std::strcmp(mode, "nested-contexts") == 0)
    {
        OperationScope outer(domain.GetProvider(), {});
        proj_errno_set(operation, 37);
        bool passed;
        {
            OperationScope inner(domain.GetProvider(), {});
            passed = HasSlot(0);
            proj_errno_set(objects.operations[1], 41);
            passed = HasSlot(41) && passed;
        }
        return passed && HasSlot(37) && proj_errno(operation) == 37 && proj_errno(objects.operations[1]) == 41;
    }
    if (std::strcmp(mode, "concurrent-contexts") == 0)
    {
        std::atomic<unsigned int> ready{0};
        bool passed[2]{};
        std::thread workers[2];
        for (unsigned int index = 0; index < 2; index++)
        {
            workers[index] = std::thread([&, index]
            {
                const BudgetLedger threadLedger(65536);
                const OperationMemoryDomain threadDomain(threadLedger);
                OperationScope scope(threadDomain.GetProvider(), {});
                const int errorNumber = index == 0 ? 37 : 41;
                proj_errno_set(objects.operations[index], errorNumber);
                ready.fetch_add(1, std::memory_order_release);
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                while (ready.load(std::memory_order_acquire) != 2)
                {
                    if (std::chrono::steady_clock::now() >= deadline)
                    {
                        return;
                    }
                    std::this_thread::yield();
                }
                passed[index] = HasSlot(errorNumber) && proj_errno(objects.operations[index]) == errorNumber;
            });
        }
        for (auto& worker : workers)
        {
            worker.join();
        }
        return passed[0] && passed[1];
    }
    return false;
}
}

int main(const int numArguments, char** arguments)
{
    if (numArguments != 2)
    {
        return 64;
    }
    try
    {
        BudgetLedger ledger(65536);
        const OperationMemoryDomain domain(ledger);
        NativeObjects objects;
        {
            OperationScope bootstrap(domain.GetProvider(), {});
            if (!objects.Initialize())
            {
                return 3;
            }
        }
        // 原库bootstrap和销毁未适配；窗口仅测试同步错误写入，不签发整库拥有/预算证明。
        const bool passed = Run(arguments[1], objects, domain, ledger);
        std::printf("{\"kind\":\"context-error-observation\",\"qualification\":\"NotQualified\",\"mode\":\"%s\",\"passed\":%s}\n", arguments[1], passed ? "true" : "false");
        return passed ? 0 : 2;
    }
    catch (...)
    {
        return 3;
    }
}
