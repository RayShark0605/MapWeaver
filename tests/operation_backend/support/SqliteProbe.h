#pragma once

#include "warp/native/OperationSqlite.h"
#include <cstdint>

// 只编入独立观察的私有归档，不进入正式后端/SDK；所有参数和结果为非拥有POD。
struct OperationSqliteStepObservation
{
    bool isStepping;
    int numVmSteps;
};

struct OperationSqliteVfsObservation
{
    int defaultOpen;
    int unknownVfs;
    int wrongName;
    int writeOpen;
    int attachedOpen;
    int attachedSame;
    int attachedMemory;
    int numDatabases;
    int writeSql;
};

extern "C"
{
mapweaver::detail::OperationStatus OperationSqliteProbeQuery(void* database, const char* sql, std::int64_t* value, OperationSqliteStepObservation* observation = nullptr) noexcept;
mapweaver::detail::OperationStatus OperationSqliteProbeVfsDenials(void* database, OperationSqliteVfsObservation* observation) noexcept;
void* OperationSqliteProbeMutexCreate() noexcept;
void OperationSqliteProbeMutexEnter(void* mutex) noexcept;
int OperationSqliteProbeMutexTry(void* mutex) noexcept;
void OperationSqliteProbeMutexLeave(void* mutex) noexcept;
void OperationSqliteProbeMutexFree(void* mutex) noexcept;
}
