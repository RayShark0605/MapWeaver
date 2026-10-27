# 两处已批查询的窄派生；尚未建立完整资源目录，不生成accepted后端。
function(MapWeaverReplaceUniqueOperationBlock original oldBlock newBlock outputName)
    string(FIND "${original}" "${oldBlock}" firstOffset)
    if(firstOffset LESS 0)
        message(FATAL_ERROR "Operation lookup adaptation anchor missing")
    endif()
    string(LENGTH "${oldBlock}" blockLength)
    math(EXPR afterOffset "${firstOffset} + ${blockLength}")
    string(SUBSTRING "${original}" ${afterOffset} -1 remainder)
    string(FIND "${remainder}" "${oldBlock}" secondOffset)
    if(NOT secondOffset LESS 0)
        message(FATAL_ERROR "Operation lookup adaptation anchor is not unique")
    endif()
    string(REPLACE "${oldBlock}" "${newBlock}" result "${original}")
    set(${outputName} "${result}" PARENT_SCOPE)
endfunction()

# NE-04仅验证已明确批准的DMS小数点语义，原前缀仍未资源适配。
function(MapWeaverPatchOperationAngularAscii sourceDirectory derivedDirectory)
    if(NOT IS_ABSOLUTE "${sourceDirectory}" OR NOT IS_ABSOLUTE "${derivedDirectory}" OR NOT IS_DIRECTORY "${sourceDirectory}")
        message(FATAL_ERROR "Operation angular patch requires explicit absolute source and derived directories")
    endif()
    if(EXISTS "${derivedDirectory}")
        message(FATAL_ERROR "Operation angular derived directory already exists; refusing to overwrite")
    endif()
    file(REAL_PATH "${sourceDirectory}" originalAbsolute)
    cmake_path(GET derivedDirectory PARENT_PATH derivedParent)
    cmake_path(GET derivedDirectory FILENAME derivedName)
    if(NOT IS_DIRECTORY "${derivedParent}" OR derivedName STREQUAL "")
        message(FATAL_ERROR "Operation angular patch requires an existing derived parent directory")
    endif()
    file(REAL_PATH "${derivedParent}" derivedAbsolute)
    cmake_path(APPEND derivedAbsolute "${derivedName}")
    cmake_path(IS_PREFIX originalAbsolute "${derivedAbsolute}" NORMALIZE outputInsideSource)
    if(outputInsideSource)
        message(FATAL_ERROR "Operation angular derived directory must not overlap its original source")
    endif()
    file(READ "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/source-adaptation.json" manifest)
    string(JSON patch GET "${manifest}" angularAsciiPatch)
    string(JSON schema GET "${patch}" schemaVersion)
    string(JSON kind GET "${patch}" kind)
    string(JSON qualification GET "${patch}" qualification)
    string(JSON completeDirectory GET "${patch}" completeDirectory)
    string(JSON semanticPolicy GET "${patch}" semanticPolicy)
    string(JSON numSources LENGTH "${patch}" sources)
    if(NOT schema EQUAL 1 OR NOT kind STREQUAL "operation-angular-ascii-observation-patch" OR NOT qualification STREQUAL "NotQualified" OR completeDirectory OR NOT semanticPolicy STREQUAL "ascii-decimal-point" OR NOT numSources EQUAL 1)
        message(FATAL_ERROR "Invalid or prematurely qualified operation angular manifest")
    endif()
    string(JSON relativeFile GET "${patch}" sources 0 path)
    string(JSON numFunctions LENGTH "${patch}" sources 0 functions)
    string(JSON functionName GET "${patch}" sources 0 functions 0)
    if(NOT relativeFile STREQUAL "src/dmstor.cpp" OR NOT numFunctions EQUAL 1 OR NOT functionName STREQUAL "proj_strtod")
        message(FATAL_ERROR "Operation angular manifest scope mismatch")
    endif()
    string(JSON expectedHash GET "${patch}" sources 0 originalSha256)
    file(SHA256 "${sourceDirectory}/${relativeFile}" originalHash)
    if(NOT originalHash STREQUAL expectedHash OR NOT originalHash STREQUAL "cb01e8b8825d89773d563ea133ad4dc797beda965fb34af9aba00c08b4938653")
        message(FATAL_ERROR "Operation angular source identity mismatch")
    endif()
    file(READ "${sourceDirectory}/${relativeFile}" original)
    MapWeaverReplaceUniqueOperationBlock("${original}" "result = strtod(nptr, endptr);" "result = pj_strtod(nptr, endptr);" adapted)
    file(MAKE_DIRECTORY "${derivedDirectory}")
    file(COPY "${sourceDirectory}/" DESTINATION "${derivedDirectory}")
    file(CONFIGURE OUTPUT "${derivedDirectory}/${relativeFile}" CONTENT "${adapted}" @ONLY NEWLINE_STYLE UNIX)
endfunction()

# NE-03仅建立错误写入的独立观察派生，不与未改前缀组成接受后端。
function(MapWeaverPatchOperationContextErrors sourceDirectory derivedDirectory)
    if(NOT IS_ABSOLUTE "${sourceDirectory}" OR NOT IS_ABSOLUTE "${derivedDirectory}" OR NOT IS_DIRECTORY "${sourceDirectory}")
        message(FATAL_ERROR "Operation context patch requires explicit absolute source and derived directories")
    endif()
    if(EXISTS "${derivedDirectory}")
        message(FATAL_ERROR "Operation context derived directory already exists; refusing to overwrite")
    endif()
    file(REAL_PATH "${sourceDirectory}" originalAbsolute)
    file(REAL_PATH "${derivedDirectory}" derivedAbsolute)
    cmake_path(IS_PREFIX originalAbsolute "${derivedAbsolute}" NORMALIZE outputInsideSource)
    if(outputInsideSource)
        message(FATAL_ERROR "Operation context derived directory must not overlap its original source")
    endif()
    file(READ "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/source-adaptation.json" manifest)
    string(JSON patch GET "${manifest}" contextErrorPatch)
    string(JSON schema GET "${patch}" schemaVersion)
    string(JSON kind GET "${patch}" kind)
    string(JSON qualification GET "${patch}" qualification)
    string(JSON completeDirectory GET "${patch}" completeDirectory)
    string(JSON resourceKind GET "${patch}" resourceKind)
    string(JSON numSources LENGTH "${patch}" sources)
    if(NOT schema EQUAL 1 OR NOT kind STREQUAL "operation-context-error-resource-patch" OR NOT qualification STREQUAL "NotQualified" OR completeDirectory OR NOT numSources EQUAL 2 OR NOT resourceKind STREQUAL "synchronous-context-error-state")
        message(FATAL_ERROR "Invalid or prematurely qualified operation context manifest")
    endif()
    string(JSON relativeFile GET "${patch}" sources 0 path)
    string(JSON expectedHash GET "${patch}" sources 0 originalSha256)
    string(JSON numFunctions LENGTH "${patch}" sources 0 functions)
    string(JSON firstFunction GET "${patch}" sources 0 functions 0)
    string(JSON secondFunction GET "${patch}" sources 0 functions 1)
    if(NOT relativeFile STREQUAL "src/ctx.cpp" OR NOT numFunctions EQUAL 2 OR NOT firstFunction STREQUAL "proj_errno_set" OR NOT secondFunction STREQUAL "proj_errno_reset")
        message(FATAL_ERROR "Operation context manifest scope mismatch")
    endif()
    file(SHA256 "${sourceDirectory}/${relativeFile}" originalHash)
    if(NOT originalHash STREQUAL expectedHash OR NOT originalHash STREQUAL "92bffa08fe8f39c33f2bb38101d122d0fd6b8dea5a0f32cb898971b1ef4ee5c9")
        message(FATAL_ERROR "Operation context source identity mismatch")
    endif()
    file(READ "${sourceDirectory}/${relativeFile}" original)
    MapWeaverReplaceUniqueOperationBlock("${original}" "#include \"proj_internal.h\"" "#include \"proj_internal.h\"\n#include \"warp/OperationBridge.h\"" adapted)
    set(oldSet [=[    proj_context_errno_set(pj_get_ctx((PJ *)P), err);
    errno = err;]=])
    set(newSet [=[    if (MapWeaverOperationCheckStop() != mapweaver::detail::OperationStatus::Ok)
    {
        return err;
    }
    proj_context_errno_set(pj_get_ctx((PJ *)P), err);]=])
    MapWeaverReplaceUniqueOperationBlock("${adapted}" "${oldSet}" "${newSet}" adapted)
    set(oldReset [=[    int last_errno;
    last_errno = proj_errno(P);

    proj_context_errno_set(pj_get_ctx((PJ *)P), 0);
    errno = 0;]=])
    set(newReset [=[    if (MapWeaverOperationWriteErrno(0) != mapweaver::detail::OperationStatus::Ok)
    {
        return 0;
    }
    const int previousError = proj_errno(P);
    proj_context_errno_set(pj_get_ctx((PJ *)P), 0);]=])
    MapWeaverReplaceUniqueOperationBlock("${adapted}" "${oldReset}" "${newReset}" adapted)
    MapWeaverReplaceUniqueOperationBlock("${adapted}" "    return last_errno;" "    return previousError;" adapted)
    string(JSON internalFile GET "${patch}" sources 1 path)
    string(JSON expectedInternalHash GET "${patch}" sources 1 originalSha256)
    string(JSON numInternalFunctions LENGTH "${patch}" sources 1 functions)
    string(JSON internalFunction GET "${patch}" sources 1 functions 0)
    if(NOT internalFile STREQUAL "src/internal.cpp" OR NOT numInternalFunctions EQUAL 1 OR NOT internalFunction STREQUAL "proj_context_errno_set")
        message(FATAL_ERROR "Operation context manifest low-level scope mismatch")
    endif()
    file(SHA256 "${sourceDirectory}/${internalFile}" internalHash)
    if(NOT internalHash STREQUAL expectedInternalHash OR NOT internalHash STREQUAL "71b06149a587fe11a7bbdd058d5564bbffaa496eb91da903991ba28d8c1db58a")
        message(FATAL_ERROR "Operation context low-level source identity mismatch")
    endif()
    file(READ "${sourceDirectory}/${internalFile}" internalOriginal)
    MapWeaverReplaceUniqueOperationBlock("${internalOriginal}" "#include \"proj_internal.h\"" "#include \"proj_internal.h\"\n#include \"warp/OperationBridge.h\"" internalAdapted)
    set(oldLowLevel [=[    if (nullptr == ctx)
        ctx = pj_get_default_ctx();
    ctx->last_errno = err;
    if (err == 0)
        return;
    errno = err;]=])
    set(newLowLevel [=[    // 私有错误协议：低层直接清context不清数值槽；停止不触发默认上下文。
    const auto status = err == 0 ? MapWeaverOperationCheckStop() : MapWeaverOperationWriteErrno(err);
    if (status != mapweaver::detail::OperationStatus::Ok)
    {
        return;
    }
    if (nullptr == ctx)
    {
        ctx = pj_get_default_ctx();
    }
    ctx->last_errno = err;]=])
    MapWeaverReplaceUniqueOperationBlock("${internalAdapted}" "${oldLowLevel}" "${newLowLevel}" internalAdapted)
    file(COPY "${sourceDirectory}/" DESTINATION "${derivedDirectory}")
    file(WRITE "${derivedDirectory}/${relativeFile}" "${adapted}")
    file(WRITE "${derivedDirectory}/${internalFile}" "${internalAdapted}")
endfunction()

# 已批factory资源种类的独立派生，不隐式混用两查询候选或生成完整B后端。
function(MapWeaverPatchOperationDatabaseLifetime sourceDirectory derivedDirectory)
    if(NOT IS_ABSOLUTE "${sourceDirectory}" OR NOT IS_ABSOLUTE "${derivedDirectory}" OR NOT IS_DIRECTORY "${sourceDirectory}")
        message(FATAL_ERROR "Operation database patch requires explicit absolute source and derived directories")
    endif()
    if(EXISTS "${derivedDirectory}")
        message(FATAL_ERROR "Operation database derived directory already exists; refusing to overwrite")
    endif()
    file(REAL_PATH "${sourceDirectory}" originalAbsolute)
    file(REAL_PATH "${derivedDirectory}" derivedAbsolute)
    cmake_path(IS_PREFIX originalAbsolute "${derivedAbsolute}" NORMALIZE outputInsideSource)
    if(outputInsideSource)
        message(FATAL_ERROR "Operation database derived directory must not overlap its original source")
    endif()
    file(READ "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/source-adaptation.json" manifest)
    string(JSON patch GET "${manifest}" databaseLifetimePatch)
    string(JSON schema GET "${patch}" schemaVersion)
    string(JSON kind GET "${patch}" kind)
    string(JSON qualification GET "${patch}" qualification)
    string(JSON completeDirectory GET "${patch}" completeDirectory)
    string(JSON resourceKind GET "${patch}" resourceKind)
    string(JSON numSources LENGTH "${patch}" sources)
    if(NOT schema EQUAL 1 OR NOT kind STREQUAL "operation-database-lifetime-resource-patch" OR NOT qualification STREQUAL "NotQualified" OR completeDirectory OR NOT numSources EQUAL 1 OR NOT resourceKind STREQUAL "context-database-ownership")
        message(FATAL_ERROR "Invalid or prematurely qualified operation database manifest")
    endif()
    string(JSON relativeFile GET "${patch}" sources 0 path)
    string(JSON expectedHash GET "${patch}" sources 0 originalSha256)
    string(JSON numRegions LENGTH "${patch}" sources 0 regions)
    if(NOT relativeFile STREQUAL "src/iso19111/factory.cpp" OR NOT numRegions EQUAL 5)
        message(FATAL_ERROR "Operation database manifest scope mismatch")
    endif()
    set(expectedRegions "SQLiteHandleCache" "DatabaseContext::Private::open" "SQLiteHandle::open" "DatabaseContext::create" "pj_clear_sqlite_cache")
    foreach(index RANGE 0 4)
        string(JSON actualRegion GET "${patch}" sources 0 regions ${index})
        list(GET expectedRegions ${index} expectedRegion)
        if(NOT actualRegion STREQUAL expectedRegion)
            message(FATAL_ERROR "Operation database manifest region mismatch")
        endif()
    endforeach()
    file(SHA256 "${sourceDirectory}/${relativeFile}" originalHash)
    if(NOT originalHash STREQUAL expectedHash OR NOT originalHash STREQUAL "3445c3306d64e9b5a74239c8115e4a06327e1b4931bfdc69d808ab630e6edb67")
        message(FATAL_ERROR "Operation database source identity mismatch")
    endif()
    file(READ "${sourceDirectory}/${relativeFile}" original)
    string(FIND "${original}" "class SQLiteHandleCache {" cacheStart)
    string(FIND "${original}" "struct DatabaseContext::Private {" cacheEnd)
    if(cacheStart LESS 0 OR NOT cacheEnd GREATER cacheStart)
        message(FATAL_ERROR "Operation database cache ownership anchors missing")
    endif()
    math(EXPR cacheLength "${cacheEnd} - ${cacheStart}")
    string(SUBSTRING "${original}" ${cacheStart} ${cacheLength} cacheBlock)
    string(SHA256 cacheBlockHash "${cacheBlock}")
    if(NOT cacheBlockHash STREQUAL "727af759e737b01fbecffbd69e2d4b0000dac2953c7b04e38488c3fbac419f30")
        message(FATAL_ERROR "Operation database cache ownership span mismatch")
    endif()
    MapWeaverReplaceUniqueOperationBlock("${original}" "${cacheBlock}" "// MapWeaver私有资源适配：数据库连接由各DatabaseContext持有，不建立全局句柄缓存。\n\n" adapted)
    MapWeaverReplaceUniqueOperationBlock("${adapted}" "    sqlite_handle_ = SQLiteHandleCache::get().getHandle(path, ctx);" "    sqlite_handle_ = SQLiteHandle::open(ctx, path);" adapted)
    set(oldOwner [=[    auto handle =
        std::shared_ptr<SQLiteHandle>(new SQLiteHandle(sqlite_handle, true));
]=])
    set(newOwner [=[    // SQLite已经成功打开；外层C++拥有者物化失败也必须关闭原连接。
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> pendingHandle(sqlite_handle, sqlite3_close);
    SQLiteHandle* const newHandle = new SQLiteHandle(pendingHandle.get(), true);
    pendingHandle.release();
    const auto handle = std::shared_ptr<SQLiteHandle>(newHandle);
]=])
    MapWeaverReplaceUniqueOperationBlock("${adapted}" "${oldOwner}" "${newOwner}" adapted)
    set(oldAux [=[    if (auxDbs.empty()) {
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
    MapWeaverReplaceUniqueOperationBlock("${adapted}" "${oldAux}" "    // MapWeaver私有资源适配：辅助库只由显式输入决定，不继承宿主环境。\n" adapted)
    set(oldCleanup "void pj_clear_sqlite_cache() { NS_PROJ::io::SQLiteHandleCache::get().clear(); }")
    set(newCleanup [=[void pj_clear_sqlite_cache()
{
    // 本副本没有全局句柄缓存；真实连接由DatabaseContext析构，清理不经懒Getter创建对象。
}]=])
    MapWeaverReplaceUniqueOperationBlock("${adapted}" "${oldCleanup}" "${newCleanup}" adapted)
    file(COPY "${sourceDirectory}/" DESTINATION "${derivedDirectory}")
    file(WRITE "${derivedDirectory}/${relativeFile}" "${adapted}")
    file(SHA256 "${derivedDirectory}/${relativeFile}" derivedHash)
    set(MAPWEAVER_OPERATION_DATABASE_ORIGINAL_SHA256 "${originalHash}" PARENT_SCOPE)
    set(MAPWEAVER_OPERATION_DATABASE_DERIVED_SHA256 "${derivedHash}" PARENT_SCOPE)
endfunction()

function(MapWeaverPatchOperationLookups sourceDirectory derivedDirectory)
    if(NOT IS_ABSOLUTE "${sourceDirectory}" OR NOT IS_ABSOLUTE "${derivedDirectory}" OR NOT IS_DIRECTORY "${sourceDirectory}")
        message(FATAL_ERROR "Operation lookup patch requires explicit absolute source and derived directories")
    endif()
    if(EXISTS "${derivedDirectory}")
        message(FATAL_ERROR "Operation lookup derived directory already exists; refusing to overwrite")
    endif()
    file(REAL_PATH "${sourceDirectory}" originalAbsolute)
    file(REAL_PATH "${derivedDirectory}" derivedAbsolute)
    cmake_path(IS_PREFIX originalAbsolute "${derivedAbsolute}" NORMALIZE outputInsideSource)
    if(outputInsideSource)
        message(FATAL_ERROR "Operation lookup derived directory must not overlap its original source")
    endif()
    file(READ "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/source-adaptation.json" manifest)
    string(JSON schema GET "${manifest}" schemaVersion)
    string(JSON kind GET "${manifest}" kind)
    string(JSON qualification GET "${manifest}" qualification)
    string(JSON completeDirectory GET "${manifest}" completeDirectory)
    string(JSON numSources LENGTH "${manifest}" sources)
    if(NOT schema EQUAL 1 OR NOT kind STREQUAL "operation-lookup-resource-patch" OR NOT qualification STREQUAL "NotQualified" OR completeDirectory OR NOT numSources EQUAL 1)
        message(FATAL_ERROR "Invalid or prematurely qualified operation lookup manifest")
    endif()
    string(JSON relativeFile GET "${manifest}" sources 0 path)
    string(JSON expectedHash GET "${manifest}" sources 0 originalSha256)
    string(JSON numFunctions LENGTH "${manifest}" sources 0 functions)
    string(JSON firstFunction GET "${manifest}" sources 0 functions 0)
    string(JSON secondFunction GET "${manifest}" sources 0 functions 1)
    string(JSON resourceKind GET "${manifest}" sources 0 resourceKind)
    if(NOT relativeFile STREQUAL "src/iso19111/coordinatesystem.cpp" OR NOT numFunctions EQUAL 2 OR NOT firstFunction STREQUAL "AxisDirection::valueOf" OR NOT secondFunction STREQUAL "RangeMeaning::valueOf" OR NOT resourceKind STREQUAL "readonly-enumeration-lookup")
        message(FATAL_ERROR "Operation lookup patch scope mismatch")
    endif()
    file(SHA256 "${sourceDirectory}/${relativeFile}" originalHash)
    if(NOT originalHash STREQUAL expectedHash OR NOT originalHash STREQUAL "3579d5fc014b7a89d0b920298233db313d62a25f810300ff8722cedcba658c2e")
        message(FATAL_ERROR "Operation lookup source identity mismatch")
    endif()
    file(READ "${sourceDirectory}/${relativeFile}" original)
    set(oldAxis [=[const AxisDirection *
AxisDirection::valueOf(const std::string &nameIn) noexcept {
    auto iter = registry.find(tolower(nameIn));
    if (iter == registry.end())
        return nullptr;
    return iter->second;
}
]=])
    set(newAxis [=[const AxisDirection *
AxisDirection::valueOf(const std::string &nameIn) noexcept
{
    return FindRegisteredValue(registry, nameIn);
}
]=])
    MapWeaverReplaceUniqueOperationBlock("${original}" "${oldAxis}" "${newAxis}" adapted)
    set(oldRange [=[const RangeMeaning *RangeMeaning::valueOf(const std::string &nameIn) noexcept {
    auto iter = registry.find(tolower(nameIn));
    if (iter == registry.end())
        return nullptr;
    return iter->second;
}
]=])
    set(newRange [=[const RangeMeaning *RangeMeaning::valueOf(const std::string &nameIn) noexcept
{
    return FindRegisteredValue(registry, nameIn);
}
]=])
    MapWeaverReplaceUniqueOperationBlock("${adapted}" "${oldRange}" "${newRange}" adapted)
    set(constructorAnchor "AxisDirection::AxisDirection(const std::string &nameIn) : CodeList(nameIn) {")
    set(helper [=[// MapWeaver私有资源适配：保持完整字符串的ASCII折叠含义，不创建查询临时块。
template<class Value>
static const Value* FindRegisteredValue(const std::map<std::string, const Value*>& registry, const std::string& inputName) noexcept
{
    const auto numBytes = inputName.size();
    for (const auto& entry : registry)
    {
        if (entry.first.size() != numBytes)
        {
            continue;
        }
        bool matches = true;
        for (std::size_t byteIndex = 0; byteIndex < numBytes; byteIndex++)
        {
            const auto sourceByte = static_cast<unsigned char>(inputName[byteIndex]);
            const unsigned char foldedByte = sourceByte >= 'A' && sourceByte <= 'Z' ? static_cast<unsigned char>(sourceByte + ('a' - 'A')) : sourceByte;
            if (foldedByte != static_cast<unsigned char>(entry.first[byteIndex]))
            {
                matches = false;
                break;
            }
        }
        if (matches)
        {
            return entry.second;
        }
    }
    return nullptr;
}

]=])
    MapWeaverReplaceUniqueOperationBlock("${adapted}" "${constructorAnchor}" "${helper}${constructorAnchor}" adapted)
    # 所有校验及锚点转换先完成，失败不创建或覆盖派生树。
    file(COPY "${sourceDirectory}/" DESTINATION "${derivedDirectory}")
    file(WRITE "${derivedDirectory}/${relativeFile}" "${adapted}")
    file(SHA256 "${derivedDirectory}/${relativeFile}" derivedHash)
    set(MAPWEAVER_OPERATION_LOOKUP_ORIGINAL_SHA256 "${originalHash}" PARENT_SCOPE)
    set(MAPWEAVER_OPERATION_LOOKUP_DERIVED_SHA256 "${derivedHash}" PARENT_SCOPE)
endfunction()
