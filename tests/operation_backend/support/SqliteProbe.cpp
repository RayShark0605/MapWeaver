#include "SqliteProbe.h"
#include "OperationSqliteBuildIdentity.h"
#include "warp/native/OperationBoundary.h"
#include <sqlite3.h>

extern "C" const char OperationSqliteProbeBuildIdentity[] = MAPWEAVER_OPERATION_SQLITE_SOURCE_SIGNATURE;

extern "C" mapweaver::detail::OperationStatus OperationSqliteProbeQuery(void* database, const char* sql, std::int64_t* value, OperationSqliteStepObservation* observation) noexcept
{
    using namespace mapweaver::detail;
    std::int64_t candidate = 0;
    const auto status = GuardOperation(nullptr, [&]()
    {
        if (database == nullptr || sql == nullptr || value == nullptr)
        {
            return MapWeaverOperationFail(OperationStatus::InvalidArgument);
        }
        auto* const connection = static_cast<sqlite3*>(MapWeaverOperationBorrowSqliteHandle(database));
        sqlite3_stmt* statement = nullptr;
        int result = sqlite3_prepare_v2(connection, sql, -1, &statement, nullptr);
        if (result == SQLITE_OK)
        {
            if (observation != nullptr)
            {
                observation->isStepping = true;
            }
            result = sqlite3_step(statement);
            if (observation != nullptr)
            {
                observation->isStepping = false;
                observation->numVmSteps = sqlite3_stmt_status(statement, SQLITE_STMTSTATUS_VM_STEP, 0);
            }
            if (result == SQLITE_ROW)
            {
                candidate = sqlite3_column_int64(statement, 0);
            }
        }
        sqlite3_finalize(statement);
        return result == SQLITE_ROW ? OperationStatus::Ok : MapWeaverOperationFail(result == SQLITE_NOMEM ? OperationStatus::ResourceExhausted : OperationStatus::NativeFailure);
    });
    if (status == OperationStatus::Ok)
    {
        *value = candidate;
    }
    return status;
}

extern "C" mapweaver::detail::OperationStatus OperationSqliteProbeVfsDenials(void* database, OperationSqliteVfsObservation* observation) noexcept
{
    using namespace mapweaver::detail;
    OperationSqliteVfsObservation candidate{};
    const auto status = GuardOperation(nullptr, [&]()
    {
        if (database == nullptr || observation == nullptr)
        {
            return MapWeaverOperationFail(OperationStatus::InvalidArgument);
        }
        auto* const connection = static_cast<sqlite3*>(MapWeaverOperationBorrowSqliteHandle(database));
        sqlite3_vfs* vfs = nullptr;
        if (sqlite3_file_control(connection, "main", SQLITE_FCNTL_VFS_POINTER, &vfs) != SQLITE_OK || vfs == nullptr)
        {
            return MapWeaverOperationFail(OperationStatus::NativeFailure);
        }
        const auto open = [](const char* name, const int flags, const char* vfsName)
        {
            sqlite3* opened = nullptr;
            const int result = sqlite3_open_v2(name, &opened, flags, vfsName);
            sqlite3_close(opened);
            return result;
        };
        candidate.defaultOpen = open("proj.db", SQLITE_OPEN_READONLY, nullptr);
        candidate.unknownVfs = open("proj.db", SQLITE_OPEN_READONLY, "unknown-operation-vfs");
        candidate.wrongName = open("other.db", SQLITE_OPEN_READONLY, vfs->zName);
        candidate.writeOpen = open("proj.db", SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, vfs->zName);
        candidate.attachedOpen = sqlite3_exec(connection, "ATTACH DATABASE 'other.db' AS other", nullptr, nullptr, nullptr);
        candidate.attachedSame = sqlite3_exec(connection, "ATTACH DATABASE 'proj.db' AS same_file", nullptr, nullptr, nullptr);
        candidate.attachedMemory = sqlite3_exec(connection, "ATTACH DATABASE ':memory:' AS memory_file", nullptr, nullptr, nullptr);
        const auto count = [](void* userData, int, char**, char**) -> int
        {
            (*static_cast<int*>(userData))++;
            return 0;
        };
        if (sqlite3_exec(connection, "PRAGMA database_list", count, &candidate.numDatabases, nullptr) != SQLITE_OK)
        {
            return MapWeaverOperationFail(OperationStatus::NativeFailure);
        }
        candidate.writeSql = sqlite3_exec(connection, "CREATE TABLE component_forbidden(value)", nullptr, nullptr, nullptr);
        return OperationStatus::Ok;
    });
    if (status == OperationStatus::Ok)
    {
        *observation = candidate;
    }
    return status;
}

extern "C" void* OperationSqliteProbeMutexCreate() noexcept
{
    return sqlite3_mutex_alloc(SQLITE_MUTEX_RECURSIVE);
}

extern "C" void OperationSqliteProbeMutexEnter(void* mutex) noexcept
{
    sqlite3_mutex_enter(static_cast<sqlite3_mutex*>(mutex));
}

extern "C" int OperationSqliteProbeMutexTry(void* mutex) noexcept
{
    return sqlite3_mutex_try(static_cast<sqlite3_mutex*>(mutex));
}

extern "C" void OperationSqliteProbeMutexLeave(void* mutex) noexcept
{
    sqlite3_mutex_leave(static_cast<sqlite3_mutex*>(mutex));
}

extern "C" void OperationSqliteProbeMutexFree(void* mutex) noexcept
{
    sqlite3_mutex_free(static_cast<sqlite3_mutex*>(mutex));
}
