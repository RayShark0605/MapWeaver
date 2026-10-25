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
