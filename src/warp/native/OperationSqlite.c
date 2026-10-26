/* 固定amalgamation由显式准备路径提供，不复制、修改查询或存储引擎源码。 */
#ifdef __cplusplus
#error The fixed SQLite amalgamation wrapper must be compiled as C, not C++.
#endif
#include "OperationSqliteBuildIdentity.h"
#include <sqlite3.c>

const char MapWeaverOperationSqliteBuildIdentity[] = MAPWEAVER_OPERATION_SQLITE_SOURCE_SIGNATURE;

int sqlite3_os_init(void)
{
    return SQLITE_OK;
}

int sqlite3_os_end(void)
{
    return SQLITE_OK;
}
