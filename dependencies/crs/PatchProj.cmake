# 对已校验原始源码的私有适配：显式辅助库及上下文内数据库寿命。
# 原包保持不变；仅写入另行构建的派生源码目录，不改系统环境或其他GIS。
function(MapWeaverPatchProj sourceDirectory derivedDirectory)
    if(EXISTS "${derivedDirectory}")
        message(FATAL_ERROR "PROJ derived source directory already exists; refusing to overwrite")
    endif()
    set(relativeFile src/iso19111/factory.cpp)
    file(SHA256 "${sourceDirectory}/${relativeFile}" originalHash)
    if(NOT originalHash STREQUAL "3445c3306d64e9b5a74239c8115e4a06327e1b4931bfdc69d808ab630e6edb67")
        message(FATAL_ERROR "PROJ adaptation source identity mismatch")
    endif()
    file(COPY "${sourceDirectory}/" DESTINATION "${derivedDirectory}")
    file(READ "${sourceDirectory}/${relativeFile}" original)
    set(oldBlock [=[    if (auxDbs.empty()) {
        const char *auxDbStr = getenv("PROJ_AUX_DB");
        if (auxDbStr) {
#ifdef _WIN32
            const char *delim = ";";
#else
            const char *delim = ":";
#endif
            auxDbs = split(auxDbStr, delim);
        }
    }
]=])
    string(FIND "${original}" "${oldBlock}" blockOffset)
    if(blockOffset LESS 0)
        message(FATAL_ERROR "PROJ adaptation anchor missing")
    endif()
    string(REPLACE "${oldBlock}" "    // MapWeaver private build: auxiliary databases are explicit only.\n" adapted "${original}")
    set(cacheAnchor "    sqlite_handle_ = SQLiteHandleCache::get().getHandle(path, ctx);")
    string(FIND "${adapted}" "${cacheAnchor}" cacheOffset)
    if(cacheOffset LESS 0)
        message(FATAL_ERROR "PROJ context-lifetime adaptation anchor missing")
    endif()
    string(REPLACE "${cacheAnchor}" "    // Private VFS owns immutable bytes only for this database context.\n    sqlite_handle_ = ctx->custom_sqlite3_vfs_name.empty()\n                         ? SQLiteHandleCache::get().getHandle(path, ctx)\n                         : SQLiteHandle::open(ctx, path);" adapted "${adapted}")
    file(WRITE "${derivedDirectory}/${relativeFile}" "${adapted}")
endfunction()
