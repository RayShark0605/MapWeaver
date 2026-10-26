#pragma once

#include "OperationSqlite.h"
#include <sqlite3.h>

namespace mapweaver
{
namespace detail
{
// 只在私有C++17编译域消费，实际sqlite3符号与所有引用由同一归档映射隔离。
OperationStatus AcquireOperationSqliteEpoch(void** epochOut) noexcept;
void ReleaseOperationSqliteEpoch(void* epoch) noexcept;
void InitializeOperationDeniedVfs(sqlite3_vfs& vfs) noexcept;
}
}
