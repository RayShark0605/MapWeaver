#include "OperationSqliteInternal.h"
#include "OperationSqliteBuildIdentity.h"
#include "OperationLifetime.h"
#include <atomic>
#include <limits>
#include <new>

#ifndef _WIN32
#error The current SQLite component mutex evidence is Windows-only; other platforms remain unqualified.
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

static_assert(__cplusplus == 201703L, "The private SQLite mutex bridge requires C++17");
extern "C" const char MapWeaverOperationSqliteMutexBuildIdentity[] = MAPWEAVER_OPERATION_SQLITE_SOURCE_SIGNATURE;

namespace mapweaver
{
namespace detail
{
namespace
{
constexpr int firstStaticMutex = SQLITE_MUTEX_STATIC_MAIN;
constexpr int lastStaticMutex = SQLITE_MUTEX_STATIC_VFS3;
constexpr std::size_t numStaticMutexes = lastStaticMutex - firstStaticMutex + 1;
static_assert(firstStaticMutex == 2 && lastStaticMutex == 13 && numStaticMutexes == 12, "Reaudit the fixed SQLite static mutex directory");

struct SqliteMutex
{
    CRITICAL_SECTION native;
    std::atomic<DWORD> owner{0};
    std::atomic<unsigned> depth{0};
    bool isStatic = false;
};

struct SqliteEpochState
{
    SqliteMutex mutexes[numStaticMutexes];
    std::size_t numInitializedMutexes = 0;
    sqlite3_vfs deniedVfs{};
    bool sqliteConfigured = false;
    bool deniedVfsRegistered = false;
};

// 初始化/退出由同一代控制器串行化；存活连接持代，未使用时无拥有状态。
SqliteEpochState* currentSqliteState = nullptr;

bool InitializeMutex(SqliteMutex& mutex) noexcept
{
    return InitializeCriticalSectionEx(&mutex.native, 0, CRITICAL_SECTION_NO_DEBUG_INFO) != 0;
}

void MarkEntered(SqliteMutex& mutex) noexcept
{
    mutex.depth.fetch_add(1, std::memory_order_relaxed);
    mutex.owner.store(GetCurrentThreadId(), std::memory_order_release);
}

int MutexInitialize() noexcept
{
    return currentSqliteState != nullptr ? SQLITE_OK : SQLITE_MISUSE;
}

int MutexEnd() noexcept
{
    // 静态锁的存储/原租约由代拥有；SQLite shutdown返回后才真实销毁。
    return SQLITE_OK;
}

sqlite3_mutex* MutexAllocate(const int kind) noexcept
{
    if (currentSqliteState == nullptr)
    {
        MapWeaverOperationFail(OperationStatus::InvalidArgument);
        return nullptr;
    }
    if (kind >= firstStaticMutex && kind <= lastStaticMutex)
    {
        return reinterpret_cast<sqlite3_mutex*>(&currentSqliteState->mutexes[kind - firstStaticMutex]);
    }
    if (kind != SQLITE_MUTEX_FAST && kind != SQLITE_MUTEX_RECURSIVE)
    {
        MapWeaverOperationFail(OperationStatus::InvalidArgument);
        return nullptr;
    }
    void* const storage = MapWeaverOperationAlignedMalloc(sizeof(SqliteMutex), alignof(SqliteMutex));
    if (storage == nullptr)
    {
        return nullptr;
    }
    auto* const mutex = new (storage) SqliteMutex{};
    if (!InitializeMutex(*mutex))
    {
        mutex->~SqliteMutex();
        MapWeaverOperationFree(mutex);
        MapWeaverOperationFail(OperationStatus::NativeFailure);
        return nullptr;
    }
    return reinterpret_cast<sqlite3_mutex*>(mutex);
}

void MutexFree(sqlite3_mutex* opaque) noexcept
{
    auto* const mutex = reinterpret_cast<SqliteMutex*>(opaque);
    if (mutex == nullptr || mutex->isStatic)
    {
        return;
    }
    DeleteCriticalSection(&mutex->native);
    mutex->~SqliteMutex();
    MapWeaverOperationFree(mutex);
}

void MutexEnter(sqlite3_mutex* opaque) noexcept
{
    auto& mutex = *reinterpret_cast<SqliteMutex*>(opaque);
    // void接口不能因停止而假装已经获得锁；外层SQLite调用完成后报告原原因。
    EnterCriticalSection(&mutex.native);
    MarkEntered(mutex);
}

int MutexTry(sqlite3_mutex* opaque) noexcept
{
    auto& mutex = *reinterpret_cast<SqliteMutex*>(opaque);
    if (!TryEnterCriticalSection(&mutex.native))
    {
        return SQLITE_BUSY;
    }
    MarkEntered(mutex);
    return SQLITE_OK;
}

void MutexLeave(sqlite3_mutex* opaque) noexcept
{
    auto& mutex = *reinterpret_cast<SqliteMutex*>(opaque);
    if (mutex.depth.fetch_sub(1, std::memory_order_relaxed) == 1)
    {
        mutex.owner.store(0, std::memory_order_release);
    }
    LeaveCriticalSection(&mutex.native);
}

int MutexHeld(sqlite3_mutex* opaque) noexcept
{
    const auto* const mutex = reinterpret_cast<const SqliteMutex*>(opaque);
    return mutex == nullptr || (mutex->owner.load(std::memory_order_acquire) == GetCurrentThreadId() && mutex->depth.load(std::memory_order_relaxed) != 0);
}

int MutexNotHeld(sqlite3_mutex* opaque) noexcept
{
    return opaque == nullptr || !MutexHeld(opaque);
}

void* MemoryAllocate(const int numBytes) noexcept
{
    return numBytes > 0 ? MapWeaverOperationMalloc(static_cast<std::size_t>(numBytes)) : nullptr;
}

void MemoryFree(void* memory) noexcept
{
    MapWeaverOperationFree(memory);
}

void* MemoryReallocate(void* memory, const int numBytes) noexcept
{
    if (numBytes <= 0)
    {
        MapWeaverOperationFree(memory);
        return nullptr;
    }
    return MapWeaverOperationRealloc(memory, static_cast<std::size_t>(numBytes));
}

int MemorySize(void* memory) noexcept
{
    const auto size = MapWeaverOperationAllocationSize(memory);
    return size <= static_cast<std::size_t>(std::numeric_limits<int>::max()) ? static_cast<int>(size) : 0;
}

int MemoryRoundup(const int numBytes) noexcept
{
    return numBytes > 0 && numBytes <= std::numeric_limits<int>::max() - 7 ? (numBytes + 7) & ~7 : 0;
}

int MemoryInitialize(void*) noexcept
{
    return SQLITE_OK;
}

void MemoryShutdown(void*) noexcept
{
}

OperationStatus ConstructSqlite(void*, void* storage, void*, bool* constructed) noexcept
{
    auto* const state = new (storage) SqliteEpochState{};
    *constructed = true;
    currentSqliteState = state;
    for (std::size_t index = 0; index < numStaticMutexes; index++)
    {
        const auto status = MapWeaverOperationCheckStop();
        if (status != OperationStatus::Ok)
        {
            return status;
        }
        state->mutexes[index].isStatic = true;
        if (!InitializeMutex(state->mutexes[index]))
        {
            return MapWeaverOperationFail(OperationStatus::NativeFailure);
        }
        state->numInitializedMutexes++;
    }
    const sqlite3_mem_methods memory{MemoryAllocate, MemoryFree, MemoryReallocate, MemorySize, MemoryRoundup, MemoryInitialize, MemoryShutdown, nullptr};
    const sqlite3_mutex_methods mutex{MutexInitialize, MutexEnd, MutexAllocate, MutexFree, MutexEnter, MutexTry, MutexLeave, MutexHeld, MutexNotHeld};
    state->sqliteConfigured = true;
    int result = sqlite3_config(SQLITE_CONFIG_MALLOC, &memory);
    if (result == SQLITE_OK)
    {
        result = sqlite3_config(SQLITE_CONFIG_MUTEX, &mutex);
    }
    if (result == SQLITE_OK)
    {
        result = sqlite3_initialize();
    }
    if (result != SQLITE_OK)
    {
        return MapWeaverOperationFail(result == SQLITE_NOMEM ? OperationStatus::ResourceExhausted : OperationStatus::NativeFailure);
    }
    InitializeOperationDeniedVfs(state->deniedVfs);
    result = sqlite3_vfs_register(&state->deniedVfs, 1);
    state->deniedVfsRegistered = result == SQLITE_OK;
    return result == SQLITE_OK ? OperationStatus::Ok : MapWeaverOperationFail(OperationStatus::NativeFailure);
}

void DestroySqlite(void* storage, void*) noexcept
{
    auto* const state = static_cast<SqliteEpochState*>(storage);
    if (state->deniedVfsRegistered)
    {
        sqlite3_vfs_unregister(&state->deniedVfs);
    }
    if (state->sqliteConfigured)
    {
        // 固定amalgamation未启用OMIT_WSD/EXTRA回调，收尾返回SQLITE_OK；仅本私有实例。
        sqlite3_shutdown();
    }
    currentSqliteState = nullptr;
    while (state->numInitializedMutexes != 0)
    {
        state->numInitializedMutexes--;
        DeleteCriticalSection(&state->mutexes[state->numInitializedMutexes].native);
    }
    state->~SqliteEpochState();
}

const OperationEpochEntry sqliteDirectoryEntries[] = {{sizeof(SqliteEpochState), alignof(SqliteEpochState), nullptr, ConstructSqlite, DestroySqlite}};
const OperationEpochDirectory sqliteDirectory{sqliteDirectoryEntries, 1};
}

OperationStatus AcquireOperationSqliteEpoch(void** epochOut) noexcept
{
    return AcquireOperationEpoch(sqliteDirectory, epochOut);
}

void ReleaseOperationSqliteEpoch(void* epoch) noexcept
{
    ReleaseOperationEpoch(epoch);
}
}
}
