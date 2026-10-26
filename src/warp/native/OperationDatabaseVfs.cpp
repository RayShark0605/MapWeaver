#include "OperationSqliteInternal.h"
#include "OperationSqliteBuildIdentity.h"
#include "OperationBoundary.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <limits>
#include <new>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

static_assert(__cplusplus == 201703L, "The private SQLite VFS bridge requires C++17");
extern "C" const char MapWeaverOperationDatabaseVfsBuildIdentity[] = MAPWEAVER_OPERATION_SQLITE_SOURCE_SIGNATURE;

namespace mapweaver
{
namespace detail
{
namespace
{
constexpr char databaseName[] = "proj.db";
constexpr char databaseIdentity[] = "27ea4d5a088cf226a41ba9e096e41dae21d7455f4eba43f46b03fe6a8015a436";
constexpr std::size_t numDatabaseBytes = 10731520;
std::atomic<std::uint64_t> nextVfsIdentifier{1};

struct SqliteDatabase
{
    OperationDatabaseInput input{};
    void* epoch = nullptr;
    sqlite3* connection = nullptr;
    sqlite3_vfs vfs{};
    char vfsName[32]{};
    OperationDatabaseObservation observation{};
    bool resourceRetained = false;
    bool vfsRegistered = false;
};

struct DatabaseFile
{
    sqlite3_file base;
    SqliteDatabase* database;
};

int CloseFile(sqlite3_file* file) noexcept
{
    auto* const ownedFile = reinterpret_cast<DatabaseFile*>(file);
    ownedFile->database->observation.numClosedFiles++;
    ownedFile->base.pMethods = nullptr;
    return SQLITE_OK;
}

int ReadFile(sqlite3_file* file, void* output, const int numBytes, const sqlite3_int64 offset) noexcept
{
    auto* const database = reinterpret_cast<DatabaseFile*>(file)->database;
    database->observation.numReadCalls++;
    if (numBytes < 0 || offset < 0)
    {
        return SQLITE_IOERR_READ;
    }
    const auto begin = static_cast<sqlite3_uint64>(offset);
    const std::size_t available = begin < database->input.numBytes ? database->input.numBytes - static_cast<std::size_t>(begin) : 0;
    const std::size_t copied = std::min(available, static_cast<std::size_t>(numBytes));
    std::size_t completed = 0;
    while (completed < copied)
    {
        if (MapWeaverOperationCheckStop() != OperationStatus::Ok)
        {
            return SQLITE_IOERR_READ;
        }
        const auto count = std::min<std::size_t>(copied - completed, 65536);
        std::memcpy(static_cast<unsigned char*>(output) + completed, database->input.bytes + static_cast<std::size_t>(begin) + completed, count);
        completed += count;
    }
    if (copied < static_cast<std::size_t>(numBytes))
    {
        std::memset(static_cast<unsigned char*>(output) + copied, 0, static_cast<std::size_t>(numBytes) - copied);
        return SQLITE_IOERR_SHORT_READ;
    }
    return MapWeaverOperationCheckStop() == OperationStatus::Ok ? SQLITE_OK : SQLITE_IOERR_READ;
}

int WriteFile(sqlite3_file*, const void*, int, sqlite3_int64) noexcept
{
    return SQLITE_READONLY;
}

int TruncateFile(sqlite3_file*, sqlite3_int64) noexcept
{
    return SQLITE_READONLY;
}

int SyncFile(sqlite3_file*, int) noexcept
{
    return SQLITE_OK;
}

int FileSize(sqlite3_file* file, sqlite3_int64* output) noexcept
{
    *output = static_cast<sqlite3_int64>(reinterpret_cast<DatabaseFile*>(file)->database->input.numBytes);
    return SQLITE_OK;
}

int LockFile(sqlite3_file*, int) noexcept
{
    return SQLITE_OK;
}

int CheckLock(sqlite3_file*, int* output) noexcept
{
    *output = 0;
    return SQLITE_OK;
}

int FileControl(sqlite3_file*, int, void*) noexcept
{
    return SQLITE_NOTFOUND;
}

int SectorSize(sqlite3_file*) noexcept
{
    return 4096;
}

int DeviceCharacteristics(sqlite3_file*) noexcept
{
    return SQLITE_IOCAP_IMMUTABLE;
}

const sqlite3_io_methods fileMethods = {1, CloseFile, ReadFile, WriteFile, TruncateFile, SyncFile, FileSize, LockFile, LockFile, CheckLock, FileControl, SectorSize, DeviceCharacteristics, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

int OpenFile(sqlite3_vfs* vfs, const char* name, sqlite3_file* file, const int flags, int* flagsOut) noexcept
{
    file->pMethods = nullptr;
    if (name == nullptr || std::strcmp(name, databaseName) != 0 || (flags & SQLITE_OPEN_MAIN_DB) == 0 || (flags & SQLITE_OPEN_READONLY) == 0 || (flags & (SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_DELETEONCLOSE)) != 0)
    {
        return SQLITE_CANTOPEN;
    }
    if (MapWeaverOperationCheckStop() != OperationStatus::Ok)
    {
        return SQLITE_CANTOPEN;
    }
    auto* const database = static_cast<SqliteDatabase*>(vfs->pAppData);
    auto* const ownedFile = reinterpret_cast<DatabaseFile*>(file);
    ownedFile->database = database;
    ownedFile->base.pMethods = &fileMethods;
    database->observation.numOpenedFiles++;
    if (flagsOut != nullptr)
    {
        *flagsOut = SQLITE_OPEN_READONLY;
    }
    return SQLITE_OK;
}

int DenyOpen(sqlite3_vfs*, const char*, sqlite3_file* file, int, int*) noexcept
{
    file->pMethods = nullptr;
    return SQLITE_CANTOPEN;
}

int DeleteFile(sqlite3_vfs*, const char*, int) noexcept
{
    return SQLITE_READONLY;
}

int AccessFile(sqlite3_vfs*, const char* name, const int flags, int* output) noexcept
{
    *output = name != nullptr && std::strcmp(name, databaseName) == 0 && flags != SQLITE_ACCESS_READWRITE;
    return SQLITE_OK;
}

int FullPath(sqlite3_vfs*, const char* name, const int capacity, char* output) noexcept
{
    if (name == nullptr || std::strcmp(name, databaseName) != 0 || capacity < static_cast<int>(sizeof(databaseName)))
    {
        return SQLITE_CANTOPEN;
    }
    std::memcpy(output, databaseName, sizeof(databaseName));
    return SQLITE_OK;
}

int Randomness(sqlite3_vfs*, const int numBytes, char* output) noexcept
{
    if (numBytes > 0)
    {
        std::memset(output, 0, static_cast<std::size_t>(numBytes));
    }
    return numBytes;
}

int SleepVfs(sqlite3_vfs*, int) noexcept
{
    return 0;
}

int CurrentTime(sqlite3_vfs*, double* output) noexcept
{
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    ULARGE_INTEGER value{};
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    *output = static_cast<double>(value.QuadPart) / 864000000000.0 + 2305813.5;
    return SQLITE_OK;
}

void InitializeVfs(sqlite3_vfs& vfs, const char* name, void* userData) noexcept
{
    vfs = {};
    vfs.iVersion = 1;
    vfs.szOsFile = sizeof(DatabaseFile);
    vfs.mxPathname = 32;
    vfs.zName = name;
    vfs.pAppData = userData;
    vfs.xOpen = OpenFile;
    vfs.xDelete = DeleteFile;
    vfs.xAccess = AccessFile;
    vfs.xFullPathname = FullPath;
    vfs.xRandomness = Randomness;
    vfs.xSleep = SleepVfs;
    vfs.xCurrentTime = CurrentTime;
}

OperationStatus AssignVfsName(char* output) noexcept
{
    auto identifier = nextVfsIdentifier.load(std::memory_order_relaxed);
    for (;;)
    {
        const auto status = MapWeaverOperationCheckStop();
        if (status != OperationStatus::Ok)
        {
            return status;
        }
        if (identifier == std::numeric_limits<std::uint64_t>::max())
        {
            return MapWeaverOperationFail(OperationStatus::ResourceExhausted);
        }
        if (nextVfsIdentifier.compare_exchange_weak(identifier, identifier + 1, std::memory_order_relaxed))
        {
            break;
        }
    }
    std::memcpy(output, "mwop-", 5);
    constexpr char hexadecimal[] = "0123456789abcdef";
    for (std::size_t index = 0; index < 16; index++)
    {
        output[5 + index] = hexadecimal[(identifier >> ((15 - index) * 4)) & 15];
    }
    output[21] = '\0';
    return OperationStatus::Ok;
}

int CheckSqliteProgress(void*) noexcept
{
    return MapWeaverOperationCheckStop() != OperationStatus::Ok;
}
}

void InitializeOperationDeniedVfs(sqlite3_vfs& vfs) noexcept
{
    InitializeVfs(vfs, "mapweaver-operation-denied", nullptr);
    vfs.xOpen = DenyOpen;
}
}
}

extern "C" mapweaver::detail::OperationStatus MapWeaverOperationCreateSqliteDatabase(const mapweaver::detail::OperationDatabaseInput* input, void** databaseOut, mapweaver::detail::OperationError* error) noexcept
{
    using namespace mapweaver::detail;
    if (databaseOut != nullptr)
    {
        *databaseOut = nullptr;
    }
    SqliteDatabase* database = nullptr;
    const auto status = GuardOperation(error, [&]()
    {
        if (databaseOut == nullptr || input == nullptr || input->bytes == nullptr || input->numBytes != numDatabaseBytes || input->identity == nullptr || input->numIdentityBytes != sizeof(databaseIdentity) - 1 || std::memcmp(input->identity, databaseIdentity, sizeof(databaseIdentity) - 1) != 0 || input->owner == nullptr || input->retain == nullptr || input->release == nullptr)
        {
            return MapWeaverOperationFail(OperationStatus::InvalidArgument);
        }
        void* epoch = nullptr;
        const auto acquired = AcquireOperationSqliteEpoch(&epoch);
        if (acquired != OperationStatus::Ok)
        {
            return acquired;
        }
        void* const storage = MapWeaverOperationAlignedMalloc(sizeof(SqliteDatabase), alignof(SqliteDatabase));
        if (storage == nullptr)
        {
            ReleaseOperationSqliteEpoch(epoch);
            return MapWeaverOperationCheckStop();
        }
        database = new (storage) SqliteDatabase{};
        database->epoch = epoch;
        database->input = *input;
        input->retain(input->owner);
        database->resourceRetained = true;
        const auto named = AssignVfsName(database->vfsName);
        if (named != OperationStatus::Ok)
        {
            return named;
        }
        InitializeVfs(database->vfs, database->vfsName, database);
        int result = sqlite3_vfs_register(&database->vfs, 0);
        database->vfsRegistered = result == SQLITE_OK;
        if (result == SQLITE_OK)
        {
            result = sqlite3_open_v2(databaseName, &database->connection, SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX, database->vfsName);
        }
        if (result != SQLITE_OK || database->connection == nullptr)
        {
            return MapWeaverOperationFail(result == SQLITE_NOMEM ? OperationStatus::ResourceExhausted : OperationStatus::NativeFailure);
        }
        // 文件名/只读VFS不能阻止同名库或内存库ATTACH；发布前在连接层明确关闭附加。
        sqlite3_limit(database->connection, SQLITE_LIMIT_ATTACHED, 0);
        if (sqlite3_limit(database->connection, SQLITE_LIMIT_ATTACHED, -1) != 0)
        {
            return MapWeaverOperationFail(OperationStatus::NativeFailure);
        }
        sqlite3_progress_handler(database->connection, 1000, CheckSqliteProgress, nullptr);
        return OperationStatus::Ok;
    });
    if (status != OperationStatus::Ok)
    {
        MapWeaverOperationDestroySqliteDatabase(database, nullptr);
        return status;
    }
    *databaseOut = database;
    return OperationStatus::Ok;
}

extern "C" mapweaver::detail::OperationStatus MapWeaverOperationDestroySqliteDatabase(void* opaque, mapweaver::detail::OperationDatabaseObservation* observation) noexcept
{
    using namespace mapweaver::detail;
    auto* const database = static_cast<SqliteDatabase*>(opaque);
    if (database == nullptr)
    {
        return OperationStatus::Ok;
    }
    if (database->connection != nullptr)
    {
        while (auto* const statement = sqlite3_next_stmt(database->connection, nullptr))
        {
            sqlite3_finalize(statement);
        }
        if (sqlite3_close(database->connection) != SQLITE_OK)
        {
            return OperationStatus::NativeFailure;
        }
        database->connection = nullptr;
    }
    if (database->vfsRegistered)
    {
        sqlite3_vfs_unregister(&database->vfs);
    }
    const auto actual = database->observation;
    if (database->resourceRetained)
    {
        database->input.release(database->input.owner);
    }
    void* const epoch = database->epoch;
    database->~SqliteDatabase();
    MapWeaverOperationFree(database);
    ReleaseOperationSqliteEpoch(epoch);
    if (observation != nullptr)
    {
        *observation = actual;
    }
    return OperationStatus::Ok;
}

extern "C" void* MapWeaverOperationBorrowSqliteHandle(void* opaque) noexcept
{
    return opaque != nullptr ? static_cast<mapweaver::detail::SqliteDatabase*>(opaque)->connection : nullptr;
}
