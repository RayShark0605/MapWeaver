#include <proj.h>
#include <proj/io.hpp>
#include <sqlite3.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <new>
#include <vector>

static_assert(__cplusplus == 201703L, "This independent database observation requires C++17");

void pj_clear_sqlite_cache();

namespace
{
constexpr char databaseName[] = "operation-observation.db";
constexpr char vfsName[] = "operation-observation-vfs";
const unsigned char* databaseBytes = nullptr;
std::size_t numDatabaseBytes = 0;
std::size_t numOpenedFiles = 0;
std::size_t numClosedFiles = 0;
std::size_t numReadCalls = 0;
std::size_t numRejectedOpens = 0;
std::size_t numPostOpenAllocations = 0;
std::size_t rejectOrdinal = 0;
std::size_t numRejectedBytes = 0;
bool allocationWindow = false;
bool allocationRejected = false;

int CloseDatabase(sqlite3_file* const file)
{
    file->pMethods = nullptr;
    numClosedFiles++;
    return SQLITE_OK;
}

int ReadDatabase(sqlite3_file*, void* const output, const int numBytes, const sqlite3_int64 offset)
{
    numReadCalls++;
    if (numBytes < 0 || offset < 0)
    {
        return SQLITE_IOERR_READ;
    }
    const auto start = static_cast<sqlite3_uint64>(offset);
    const std::size_t available = start < numDatabaseBytes ? numDatabaseBytes - static_cast<std::size_t>(start) : 0;
    const std::size_t copied = std::min(available, static_cast<std::size_t>(numBytes));
    if (copied != 0)
    {
        std::memcpy(output, databaseBytes + static_cast<std::size_t>(start), copied);
    }
    if (copied < static_cast<std::size_t>(numBytes))
    {
        std::memset(static_cast<unsigned char*>(output) + copied, 0, static_cast<std::size_t>(numBytes) - copied);
        return SQLITE_IOERR_SHORT_READ;
    }
    return SQLITE_OK;
}

int WriteDatabase(sqlite3_file*, const void*, int, sqlite3_int64)
{
    return SQLITE_READONLY;
}

int TruncateDatabase(sqlite3_file*, sqlite3_int64)
{
    return SQLITE_READONLY;
}

int SyncDatabase(sqlite3_file*, int)
{
    return SQLITE_OK;
}

int GetDatabaseSize(sqlite3_file*, sqlite3_int64* const sizeOut)
{
    *sizeOut = static_cast<sqlite3_int64>(numDatabaseBytes);
    return SQLITE_OK;
}

int LockDatabase(sqlite3_file*, int)
{
    return SQLITE_OK;
}

int CheckDatabaseLock(sqlite3_file*, int* const lockedOut)
{
    *lockedOut = 0;
    return SQLITE_OK;
}

int ControlDatabase(sqlite3_file*, int, void*)
{
    return SQLITE_NOTFOUND;
}

int GetSectorSize(sqlite3_file*)
{
    return 4096;
}

int GetDeviceCharacteristics(sqlite3_file*)
{
    return SQLITE_IOCAP_IMMUTABLE;
}

const sqlite3_io_methods databaseMethods = {1, CloseDatabase, ReadDatabase, WriteDatabase, TruncateDatabase, SyncDatabase,
    GetDatabaseSize, LockDatabase, LockDatabase, CheckDatabaseLock, ControlDatabase, GetSectorSize, GetDeviceCharacteristics,
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

int OpenDatabase(sqlite3_vfs*, const char* const name, sqlite3_file* const file, const int flags, int* const flagsOut)
{
    file->pMethods = nullptr;
    if (name == nullptr || std::strcmp(name, databaseName) != 0 || (flags & SQLITE_OPEN_MAIN_DB) == 0 || (flags & SQLITE_OPEN_READONLY) == 0
        || (flags & (SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_DELETEONCLOSE)) != 0)
    {
        numRejectedOpens++;
        return SQLITE_CANTOPEN;
    }
    file->pMethods = &databaseMethods;
    if (flagsOut != nullptr)
    {
        *flagsOut = SQLITE_OPEN_READONLY;
    }
    numOpenedFiles++;
    allocationWindow = true;
    return SQLITE_OK;
}

int DeleteDatabase(sqlite3_vfs*, const char*, int)
{
    return SQLITE_READONLY;
}

int AccessDatabase(sqlite3_vfs*, const char* const name, const int flags, int* const resultOut)
{
    *resultOut = flags != SQLITE_ACCESS_READWRITE && name != nullptr && std::strcmp(name, databaseName) == 0;
    return SQLITE_OK;
}

int GetFullPath(sqlite3_vfs*, const char* const name, const int capacity, char* const output)
{
    if (name == nullptr || std::strcmp(name, databaseName) != 0 || capacity < static_cast<int>(sizeof(databaseName)))
    {
        return SQLITE_CANTOPEN;
    }
    std::memcpy(output, databaseName, sizeof(databaseName));
    return SQLITE_OK;
}

int GetRandomness(sqlite3_vfs*, const int numBytes, char* const output)
{
    if (numBytes > 0)
    {
        std::memset(output, 0, static_cast<std::size_t>(numBytes));
    }
    return numBytes;
}

int Sleep(sqlite3_vfs*, int)
{
    return 0;
}

int GetCurrentTime(sqlite3_vfs*, double* const output)
{
    *output = 2451544.5;
    return SQLITE_OK;
}

void* Allocate(const std::size_t numBytes)
{
    if (allocationWindow)
    {
        numPostOpenAllocations++;
        if (rejectOrdinal != 0 && numPostOpenAllocations == rejectOrdinal)
        {
            allocationRejected = true;
            numRejectedBytes = numBytes;
            allocationWindow = false;
            throw std::bad_alloc();
        }
    }
    void* const memory = std::malloc(numBytes == 0 ? 1 : numBytes);
    if (memory == nullptr)
    {
        throw std::bad_alloc();
    }
    return memory;
}

bool HasExpectedMetadata(const osgeo::proj::io::DatabaseContextPtr& database)
{
    const char* const value = database->getMetadata("DATABASE.LAYOUT.VERSION.MAJOR");
    return value != nullptr && std::strcmp(value, "1") == 0;
}
} // namespace

// 仅本观察进程的普通C++分配入口；VFS成功打开后才启用具名拒绝，不安装系统钩子。
void* operator new(const std::size_t numBytes)
{
    return Allocate(numBytes);
}

void* operator new[](const std::size_t numBytes)
{
    return Allocate(numBytes);
}

void operator delete(void* const memory) noexcept
{
    std::free(memory);
}

void operator delete[](void* const memory) noexcept
{
    std::free(memory);
}

void operator delete(void* const memory, std::size_t) noexcept
{
    std::free(memory);
}

void operator delete[](void* const memory, std::size_t) noexcept
{
    std::free(memory);
}

int main(const int argc, char** const argv)
{
    if (argc != 3)
    {
        return 64;
    }
    const bool ownerFailureMode = std::strcmp(argv[1], "failed-open-retires") == 0;
    const bool controlFailureMode = std::strcmp(argv[1], "failed-control-record-retires") == 0;
    const bool retryMode = std::strcmp(argv[1], "failed-open-retry") == 0;
    const bool failureMode = ownerFailureMode || controlFailureMode || retryMode;
    const bool ordinaryMode = std::strcmp(argv[1], "ordinary-control") == 0;
    const bool auxiliaryEnvironmentMode = std::strcmp(argv[1], "auxiliary-environment-ignored") == 0;
    const bool distinctMode = std::strcmp(argv[1], "distinct-contexts") == 0;
    const bool firstRetiredMode = std::strcmp(argv[1], "first-retired-peer-continues") == 0;
    const bool lastRetiredMode = std::strcmp(argv[1], "last-retired") == 0;
    if (!failureMode && !ordinaryMode && !auxiliaryEnvironmentMode && !distinctMode && !firstRetiredMode && !lastRetiredMode)
    {
        return 64;
    }
    if (auxiliaryEnvironmentMode)
    {
        constexpr char expectedAuxiliary[] = "operation-forbidden-auxiliary.db";
        char auxiliaryEnvironment[sizeof(expectedAuxiliary)]{};
        std::size_t numEnvironmentBytes = 0;
        const int environmentStatus = getenv_s(&numEnvironmentBytes, auxiliaryEnvironment, sizeof(auxiliaryEnvironment), "PROJ_AUX_DB");
        if (environmentStatus != 0 || numEnvironmentBytes != sizeof(expectedAuxiliary) || std::strcmp(auxiliaryEnvironment, expectedAuxiliary) != 0)
        {
            return 3;
        }
    }
    std::ifstream input(argv[2], std::ios::binary | std::ios::ate);
    const auto length = input.tellg();
    if (!input || length <= 0 || length > 64 * 1024 * 1024)
    {
        return 3;
    }
    std::vector<unsigned char> bytes(static_cast<std::size_t>(length));
    input.seekg(0);
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!input)
    {
        return 3;
    }
    databaseBytes = bytes.data();
    numDatabaseBytes = bytes.size();
    sqlite3_vfs vfs{};
    vfs.iVersion = 1;
    vfs.szOsFile = sizeof(sqlite3_file);
    vfs.mxPathname = 64;
    vfs.zName = vfsName;
    vfs.xOpen = OpenDatabase;
    vfs.xDelete = DeleteDatabase;
    vfs.xAccess = AccessDatabase;
    vfs.xFullPathname = GetFullPath;
    vfs.xRandomness = GetRandomness;
    vfs.xSleep = Sleep;
    vfs.xCurrentTime = GetCurrentTime;
    if (sqlite3_vfs_register(&vfs, 0) != SQLITE_OK)
    {
        return 3;
    }
    PJ_CONTEXT* const context = proj_context_create();
    PJ_CONTEXT* const otherContext = proj_context_create();
    if (context == nullptr || otherContext == nullptr || context == otherContext)
    {
        return 3;
    }
    proj_context_set_sqlite3_vfs_name(context, vfsName);
    proj_context_set_enable_network(context, 0);
    proj_log_level(context, PJ_LOG_NONE);
    proj_context_set_sqlite3_vfs_name(otherContext, vfsName);
    proj_context_set_enable_network(otherContext, 0);
    proj_log_level(otherContext, PJ_LOG_NONE);
    rejectOrdinal = controlFailureMode ? 2 : failureMode ? 1 : 0;
    bool metadataPassed = false;
    bool peerPassed = false;
    bool caughtAllocationFailure = false;
    bool unexpectedException = false;
    bool caughtFactoryFailure = false;
    bool retryPassed = false;
    bool handlesDistinct = false;
    bool firstContextRetired = false;
    std::size_t openedTogether = 0;
    std::size_t closedAfterFirst = 0;
    try
    {
        auto firstDatabase = osgeo::proj::io::DatabaseContext::create(databaseName, {}, context).as_nullable();
        metadataPassed = HasExpectedMetadata(firstDatabase);
        auto secondDatabase = osgeo::proj::io::DatabaseContext::create(databaseName, {}, otherContext).as_nullable();
        metadataPassed = metadataPassed && HasExpectedMetadata(secondDatabase);
        handlesDistinct = firstDatabase->getSqliteHandle() != secondDatabase->getSqliteHandle();
        openedTogether = numOpenedFiles;
        firstDatabase.reset();
        closedAfterFirst = numClosedFiles;
        proj_context_destroy(context);
        firstContextRetired = true;
        peerPassed = HasExpectedMetadata(secondDatabase);
        secondDatabase.reset();
    }
    catch (const std::bad_alloc&)
    {
        caughtAllocationFailure = true;
    }
    catch (const osgeo::proj::io::FactoryException&)
    {
        caughtFactoryFailure = true;
    }
    catch (...)
    {
        unexpectedException = true;
    }
    allocationWindow = false;
    const std::size_t closedAfterBoth = numClosedFiles;
    // 未到达具名拒绝时，首context可能已退出；不拿观察器失配复用悬空上下文。
    if (retryMode && allocationRejected && caughtAllocationFailure && !firstContextRetired)
    {
        rejectOrdinal = 0;
        try
        {
            const auto database = osgeo::proj::io::DatabaseContext::create(databaseName, {}, context).as_nullable();
            retryPassed = HasExpectedMetadata(database);
        }
        catch (...)
        {
            unexpectedException = true;
        }
        allocationWindow = false;
    }
    const std::size_t closedAfterRetry = numClosedFiles;
    if (!firstContextRetired)
    {
        proj_context_destroy(context);
    }
    proj_context_destroy(otherContext);
    const std::size_t closedAfterContext = numClosedFiles;
    pj_clear_sqlite_cache();
    const std::size_t closedAfterCleanup = numClosedFiles;
    const bool normalControl = metadataPassed && peerPassed && firstContextRetired && !caughtAllocationFailure && !caughtFactoryFailure && !unexpectedException && numReadCalls != 0 && numRejectedOpens == 0;
    bool passed = false;
    if (retryMode)
    {
        passed = allocationRejected && caughtAllocationFailure && !unexpectedException && closedAfterBoth == 1 && retryPassed && numOpenedFiles == 2 && closedAfterRetry == 2;
    }
    else if (failureMode)
    {
        passed = allocationRejected && caughtAllocationFailure && !unexpectedException && numOpenedFiles == 1 && closedAfterBoth == 1;
    }
    else if (ordinaryMode || auxiliaryEnvironmentMode)
    {
        passed = normalControl && closedAfterCleanup == numOpenedFiles;
    }
    else if (distinctMode)
    {
        passed = normalControl && handlesDistinct && openedTogether == 2;
    }
    else if (firstRetiredMode)
    {
        passed = normalControl && handlesDistinct && openedTogether == 2 && closedAfterFirst == 1;
    }
    else
    {
        passed = normalControl && handlesDistinct && openedTogether == 2 && closedAfterBoth == 2 && closedAfterContext == 2;
    }
    std::printf("{\"mode\":\"%s\",\"openedTogether\":%zu,\"openedFiles\":%zu,\"closedAfterFirst\":%zu,\"closedAfterBoth\":%zu,\"closedAfterContext\":%zu,\"closedAfterCleanup\":%zu,\"readCalls\":%zu,\"rejectedOpens\":%zu,\"postOpenAllocations\":%zu,\"allocationRejected\":%s,\"caughtAllocationFailure\":%s,\"metadataPassed\":%s,\"peerPassed\":%s,\"unexpectedException\":%s,\"passed\":%s,\"closedAfterRetry\":%zu,\"retryPassed\":%s,\"rejectedBytes\":%zu,\"handlesDistinct\":%s,\"firstContextRetired\":%s,\"caughtFactoryFailure\":%s,\"qualification\":\"NotQualified\"}\n",
        argv[1], openedTogether, numOpenedFiles, closedAfterFirst, closedAfterBoth, closedAfterContext, closedAfterCleanup, numReadCalls, numRejectedOpens, numPostOpenAllocations,
        allocationRejected ? "true" : "false", caughtAllocationFailure ? "true" : "false", metadataPassed ? "true" : "false", peerPassed ? "true" : "false",
        unexpectedException ? "true" : "false", passed ? "true" : "false", closedAfterRetry, retryPassed ? "true" : "false", numRejectedBytes,
        handlesDistinct ? "true" : "false", firstContextRetired ? "true" : "false", caughtFactoryFailure ? "true" : "false");
    sqlite3_vfs_unregister(&vfs);
    return unexpectedException ? 3 : passed ? 0 : 2;
}
