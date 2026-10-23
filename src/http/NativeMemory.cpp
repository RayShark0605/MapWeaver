#ifdef _WIN32
#define NOMINMAX
#endif
#include "NativeMemory.h"

#include <curl/curl.h>
#include <openssl/crypto.h>
#include <openssl/ssl.h>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>

namespace mapweaver
{
namespace detail
{
namespace
{
thread_local NativeMemoryDomain* currentDomain = nullptr;
thread_local AllocationLease* initializationReservation = nullptr;

class InitializationAllocationScope
{
public:
    explicit InitializationAllocationScope(AllocationLease& reservation) noexcept
        : previous(initializationReservation)
    {
        initializationReservation = &reservation;
    }
    ~InitializationAllocationScope()
    {
        initializationReservation = previous;
    }
    InitializationAllocationScope(const InitializationAllocationScope&) = delete;
    InitializationAllocationScope& operator=(const InitializationAllocationScope&) = delete;

private:
    AllocationLease* const previous;
};

// MSVC的max_align_t为8，但原生jmp_buf/SIMD成员需要16字节；块头不能破坏malloc对齐。
struct alignas(std::max_align_t) alignas(16) NativeAllocation
{
    AllocationLease lease;
    std::shared_ptr<NativeMemoryDomain> domain;
    std::size_t numBytes;
};
thread_local const std::shared_ptr<NativeMemoryDomain>* currentOwner = nullptr;

void* NativeAllocate(const std::size_t numBytes) noexcept
{
    if (currentDomain == nullptr || currentOwner == nullptr || numBytes > std::numeric_limits<std::size_t>::max() - sizeof(NativeAllocation) - 256)
    {
        return nullptr;
    }
    try
    {
        const auto numChargedBytes = static_cast<std::uint64_t>(numBytes) + sizeof(NativeAllocation) + 256;
        const auto reserved = initializationReservation ? currentDomain->ledger.TrySplit(*initializationReservation, numChargedBytes) : currentDomain->ledger.TryReserve(numChargedBytes);
        if (!reserved.IsSuccess())
        {
            currentDomain->exhausted.store(true);
            return nullptr;
        }
        void* const memory = std::malloc(sizeof(NativeAllocation) + numBytes);
        if (memory == nullptr)
        {
            currentDomain->exhausted.store(true);
            return nullptr;
        }
        auto* const allocation = new (memory) NativeAllocation{*reserved.GetValue(), *currentOwner, numBytes};
        allocation->domain->numBytes.fetch_add(numBytes);
        return allocation + 1;
    }
    catch (...)
    {
        currentDomain->exhausted.store(true);
        return nullptr;
    }
}
void NativeFree(void* memory) noexcept
{
    if (memory == nullptr)
    {
        return;
    }
    auto* const allocation = static_cast<NativeAllocation*>(memory) - 1;
    allocation->domain->numBytes.fetch_sub(allocation->numBytes);
    const auto lease = std::move(allocation->lease);
    allocation->~NativeAllocation();
    std::free(allocation);
    // 实际块先释放，租约最后释放；任意合法线程释放不依赖当前TLS归属。
}
void* NativeReallocate(void* memory, const std::size_t numBytes) noexcept
{
    if (numBytes == 0)
    {
        NativeFree(memory);
        return nullptr;
    }
    if (memory == nullptr)
    {
        return NativeAllocate(numBytes);
    }
    auto* const allocation = static_cast<NativeAllocation*>(memory) - 1;
    // 新物理块属于当前合法分配域；旧块仍持原租约，直到复制完成后真实释放。
    // 无当前域的合法重分配才继承原块归属，不能把另一个Runtime的新分配强扣旧账本。
    const auto owner = currentOwner != nullptr ? *currentOwner : allocation->domain;
    const NativeMemoryScope scope(owner);
    void* const replacement = NativeAllocate(numBytes);
    if (replacement != nullptr)
    {
        std::memcpy(replacement, memory, numBytes < allocation->numBytes ? numBytes : allocation->numBytes);
        NativeFree(memory);
    }
    return replacement;
}
void* NativeCallocate(const std::size_t count, const std::size_t size) noexcept
{
    if (size != 0 && count > std::numeric_limits<std::size_t>::max() / size)
    {
        return nullptr;
    }
    const auto numBytes = count * size;
    void* const memory = NativeAllocate(numBytes);
    if (memory != nullptr)
    {
        std::memset(memory, 0, numBytes);
    }
    return memory;
}
char* NativeDuplicate(const char* text) noexcept
{
    const auto length = std::strlen(text) + 1;
    auto* const memory = static_cast<char*>(NativeAllocate(length));
    if (memory != nullptr)
    {
        std::memcpy(memory, text, length);
    }
    return memory;
}
void* CryptoAllocate(const std::size_t numBytes, const char*, int) noexcept
{
    return NativeAllocate(numBytes);
}
void* CryptoReallocate(void* memory, const std::size_t numBytes, const char*, int) noexcept
{
    return NativeReallocate(memory, numBytes);
}
void CryptoFree(void* memory, const char*, int) noexcept
{
    NativeFree(memory);
}
struct ProcessBackend
{
    std::mutex mutex;
    std::shared_ptr<NativeMemoryDomain> initialOwner;
    bool attempted = false;
    bool initialized = false;
    ~ProcessBackend()
    {
        if (initialized)
        {
            const NativeMemoryScope scope(initialOwner);
            curl_global_cleanup();
            OPENSSL_cleanup();
        }
    }
};
ProcessBackend& Backend()
{
    static ProcessBackend backend;
    return backend;
}
struct ThreadScope
{
    std::shared_ptr<NativeMemoryDomain> domain;
    AllocationLease stackLease;
};
struct DnsObserver
{
    std::shared_ptr<NativeDnsCounter> counter;
};
} // namespace

NativeMemoryDomain::NativeMemoryDomain(BudgetLedger ledger)
    : ledger(std::move(ledger))
{
}
void EnsureNativeLifetimeOwner()
{
    (void)Backend();
}
NativeMemoryScope::NativeMemoryScope(const std::shared_ptr<NativeMemoryDomain>& domain) noexcept
    : previous(currentDomain), previousOwner(currentOwner)
{
    // 保存每一层旧归属，嵌套可恢复；共享引用变量的寿命由同步调用者覆盖。
    currentDomain = domain.get();
    currentOwner = &domain;
}
NativeMemoryScope::~NativeMemoryScope()
{
    currentDomain = previous;
    currentOwner = previousOwner;
}
Status InitializeNativeBackend(const std::shared_ptr<NativeMemoryDomain>& domain)
{
    auto& backend = Backend();
    const std::lock_guard<std::mutex> lock(backend.mutex);
    if (!backend.attempted)
    {
        AllocationLease reservation;
        {
            const auto preflight = domain->ledger.TryReserve(8ULL * 1024 * 1024);
            if (!preflight.IsSuccess())
            {
                return preflight.GetStatus();
            }
            reservation = *preflight.GetValue();
        }
        const NativeMemoryScope scope(domain);
        // 初始化从独占预留拆出真实块租约，不在预留仍存活时再次扣额；余量在本调用结束后归还。
        // 已拆出的进程级原生块继续归原账本，直到实际释放；不重置第三方的部分初始化状态。
        const InitializationAllocationScope allocationScope(reservation);
        backend.attempted = true;
        backend.initialOwner = domain;
        if (CRYPTO_set_mem_functions(CryptoAllocate, CryptoReallocate, CryptoFree) != 1)
        {
            return Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, "Native backend was already initialized outside the owned allocation domain");
        }
        // 禁止库另行登记更早执行的atexit；正常退出由已登记的进程拥有者在原账本域内收尾。
        if (OPENSSL_init_ssl(OPENSSL_INIT_NO_ATEXIT | OPENSSL_INIT_NO_LOAD_CONFIG, nullptr) != 1)
        {
            return Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "Owned TLS initialization failed");
        }
        backend.initialized = curl_global_init_mem(CURL_GLOBAL_DEFAULT, NativeAllocate, NativeFree, NativeReallocate, NativeDuplicate, NativeCallocate) == CURLE_OK;
        if (backend.initialized)
        {
            const auto* version = curl_version_info(CURLVERSION_NOW);
            backend.initialized = version != nullptr && version->version_num == 0x081700 && (version->features & CURL_VERSION_THREADSAFE) != 0 && std::strcmp(OpenSSL_version(OPENSSL_VERSION), "OpenSSL 3.5.9 29 Sep 2026") == 0;
        }
    }
    return backend.initialized ? Status::Ok() : Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, "The fixed native backend could not establish its owned allocation domain");
}
void StopNativeThreadState(const std::shared_ptr<NativeMemoryDomain>& domain) noexcept
{
    const NativeMemoryScope scope(domain);
    OPENSSL_thread_stop();
}
void* AllocateNativeBytes(const std::size_t numBytes) noexcept
{
    return NativeAllocate(numBytes);
}
void FreeNativeBytes(void* memory) noexcept
{
    NativeFree(memory);
}
} // namespace detail
} // namespace mapweaver

extern "C" void* MapWeaverCaptureNativeThreadScope() noexcept
{
    using namespace mapweaver::detail;
    if (currentDomain == nullptr || currentOwner == nullptr)
    {
        return nullptr;
    }
    try
    {
        const auto stack = currentDomain->ledger.TryReserve(1024ULL * 1024);
        if (!stack.IsSuccess())
        {
            currentDomain->exhausted.store(true);
            return nullptr;
        }
        void* const storage = NativeAllocate(sizeof(ThreadScope));
        return storage == nullptr ? nullptr : new (storage) ThreadScope{*currentOwner, *stack.GetValue()};
    }
    catch (...)
    {
        currentDomain->exhausted.store(true);
        return nullptr;
    }
}
extern "C" void MapWeaverEnterNativeThreadScope(void* token) noexcept
{
    using namespace mapweaver::detail;
    const auto* scope = static_cast<const ThreadScope*>(token);
    currentDomain = scope->domain.get();
    currentOwner = &scope->domain;
}
extern "C" void MapWeaverLeaveNativeThreadScope() noexcept
{
    mapweaver::detail::currentDomain = nullptr;
    mapweaver::detail::currentOwner = nullptr;
}
extern "C" void MapWeaverReleaseNativeThreadScope(void* token) noexcept
{
    using namespace mapweaver::detail;
    static_cast<ThreadScope*>(token)->~ThreadScope();
    NativeFree(token);
}

extern "C" void* MapWeaverCaptureDnsObserver(void* pointer) noexcept
{
    using namespace mapweaver::detail;
    if (pointer == nullptr)
    {
        return nullptr;
    }
    const auto& counter = static_cast<const NativeTransferTag*>(pointer)->dns;
    void* const storage = NativeAllocate(sizeof(DnsObserver));
    if (storage == nullptr)
    {
        return nullptr;
    }
    auto* const observer = new (storage) DnsObserver{counter};
    counter->pending.fetch_add(1);
    return observer;
}
extern "C" void MapWeaverReleaseDnsObserver(void* pointer) noexcept
{
    using namespace mapweaver::detail;
    auto* const observer = static_cast<DnsObserver*>(pointer);
    const auto counter = std::move(observer->counter);
    observer->~DnsObserver();
    NativeFree(pointer);
    counter->pending.fetch_sub(1);
}
