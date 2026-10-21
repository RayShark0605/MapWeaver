#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <netdb.h>
#include <pthread.h>
#endif
#include "DnsBarrier.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

namespace
{
struct BarrierState
{
    std::mutex mutex;
    std::condition_variable changed;
    bool released = true;
    std::atomic<unsigned> numEntered{0};
    std::atomic<std::uint64_t> maximumStackBytes{0};
};
BarrierState& State()
{
    static BarrierState state;
    return state;
}
std::uint64_t GetStackBytes()
{
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION information{};
    if (VirtualQuery(&information, &information, sizeof(information)) != sizeof(information))
    {
        return 0;
    }
    const auto* allocation = static_cast<unsigned char*>(information.AllocationBase);
    const unsigned char* cursor = allocation;
    std::uint64_t numBytes = 0;
    while (VirtualQuery(cursor, &information, sizeof(information)) == sizeof(information) && information.AllocationBase == allocation)
    {
        numBytes += information.RegionSize;
        cursor += information.RegionSize;
    }
    return numBytes;
#else
    pthread_attr_t attributes;
    if (pthread_getattr_np(pthread_self(), &attributes) != 0)
    {
        return 0;
    }
    void* base = nullptr;
    std::size_t numBytes = 0;
    pthread_attr_getstack(&attributes, &base, &numBytes);
    pthread_attr_destroy(&attributes);
    return numBytes;
#endif
}
bool WaitAtBarrier(const char* hostname)
{
    if (hostname == nullptr || std::strcmp(hostname, "held-dns.example.invalid") != 0)
    {
        return false;
    }
    auto& state = State();
    const auto stackBytes = GetStackBytes();
    auto previous = state.maximumStackBytes.load();
    while (previous < stackBytes && !state.maximumStackBytes.compare_exchange_weak(previous, stackBytes))
    {
    }
    std::unique_lock<std::mutex> lock(state.mutex);
    state.numEntered.fetch_add(1);
    state.changed.notify_all();
    state.changed.wait_for(lock, std::chrono::seconds(10), [&]
                           {
                               return state.released;
                           });
    return true;
}
#ifdef _WIN32
using Resolver = decltype(&::getaddrinfo);
Resolver RealResolver()
{
    const auto address = GetProcAddress(GetModuleHandleW(L"ws2_32.dll"), "getaddrinfo");
    Resolver function = nullptr;
    static_assert(sizeof(function) == sizeof(address), "The actual Windows function pointer representation must match");
    std::memcpy(&function, &address, sizeof(function));
    return function;
}
int WSAAPI ControlledGetAddrInfo(const char* hostname, const char* service, const addrinfo* hints, addrinfo** result)
{
    static const auto function = RealResolver();
    if (function == nullptr)
    {
        return EAI_FAIL;
    }
    const bool held = WaitAtBarrier(hostname);
    return function(held ? "localhost" : hostname, service, hints, result);
}
#endif
} // namespace

#ifdef _WIN32
extern "C"
{
Resolver __imp_getaddrinfo = ControlledGetAddrInfo;
}
#else
extern "C" int __real_getaddrinfo(const char*, const char*, const addrinfo*, addrinfo**);
extern "C" int __wrap_getaddrinfo(const char* hostname, const char* service, const addrinfo* hints, addrinfo** result)
{
    const bool held = WaitAtBarrier(hostname);
    return __real_getaddrinfo(held ? "localhost" : hostname, service, hints, result);
}
#endif

namespace mapweaver_test
{
DnsBarrier::DnsBarrier()
{
    auto& state = State();
    const std::lock_guard<std::mutex> lock(state.mutex);
    state.released = false;
    state.numEntered.store(0);
    state.maximumStackBytes.store(0);
}
DnsBarrier::~DnsBarrier()
{
    Release();
}
bool DnsBarrier::HasEntered() const noexcept
{
    return State().numEntered.load() != 0;
}
void DnsBarrier::Release()
{
    auto& state = State();
    const std::lock_guard<std::mutex> lock(state.mutex);
    state.released = true;
    state.changed.notify_all();
}
std::uint64_t DnsBarrier::GetMaximumStackBytes() const noexcept
{
    return State().maximumStackBytes.load();
}
} // namespace mapweaver_test
