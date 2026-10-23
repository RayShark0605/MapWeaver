cmake_minimum_required(VERSION 3.28)

get_filename_component(repositoryRoot "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
file(REAL_PATH "${repositoryRoot}" repositoryRoot)
if(NOT DEFINED MAPWEAVER_VALIDATION_ROOT OR NOT DEFINED MAPWEAVER_CORE_DEPENDENCY_PREFIX)
    message(FATAL_ERROR "ExplicitValidationRootAndDependencyPrefixRequired")
endif()
file(REAL_PATH "${MAPWEAVER_VALIDATION_ROOT}" validationRoot BASE_DIRECTORY "${repositoryRoot}")
file(REAL_PATH "${MAPWEAVER_CORE_DEPENDENCY_PREFIX}" dependencyPrefix BASE_DIRECTORY "${repositoryRoot}")
cmake_path(IS_PREFIX dependencyPrefix "${validationRoot}" NORMALIZE overlapsDependency)
cmake_path(IS_PREFIX validationRoot "${dependencyPrefix}" NORMALIZE containsDependency)
if(overlapsDependency OR containsDependency)
    message(FATAL_ERROR "ValidationRootOverlapsDependency")
endif()
file(REAL_PATH "${repositoryRoot}/.local/warp-validation" allowedRoot)
cmake_path(IS_PREFIX allowedRoot "${validationRoot}" NORMALIZE insideAllowedRoot)
if(NOT insideAllowedRoot)
    message(FATAL_ERROR "ValidationRootOutsideWorkspace")
endif()
if(NOT MAPWEAVER_VALIDATION_VARIANT STREQUAL "Baseline")
    message(FATAL_ERROR "ValidationVariantNotImplemented")
endif()
if(NOT DEFINED MAPWEAVER_VALIDATION_ACTION)
    set(MAPWEAVER_VALIDATION_ACTION Prepare)
endif()
if(NOT MAPWEAVER_VALIDATION_ACTION MATCHES "^(CheckCache|Fetch|Prepare)$")
    message(FATAL_ERROR "InvalidValidationAction")
endif()

set(archiveName "gdal-3.13.3.tar.xz")
set(cacheDirectory "${validationRoot}/cache")
if(MAPWEAVER_VALIDATION_ACTION STREQUAL "CheckCache" AND NOT EXISTS "${cacheDirectory}/${archiveName}")
    message(FATAL_ERROR "SourceCacheMissing")
endif()
include("${repositoryRoot}/dependencies/FetchLocked.cmake")
MapWeaverFetchLockedFile("${CMAKE_CURRENT_LIST_DIR}/sources.lock.json" "${archiveName}" "${cacheDirectory}" archivePath)
if(MAPWEAVER_VALIDATION_ACTION STREQUAL "CheckCache" OR MAPWEAVER_VALIDATION_ACTION STREQUAL "Fetch")
    message(STATUS "VerifiedValidationArchive")
    return()
endif()

file(MAKE_DIRECTORY "${validationRoot}/evidence/baseline")
file(LOCK "${validationRoot}/prepare.lock" GUARD PROCESS TIMEOUT 0 RESULT_VARIABLE preparationLock)
if(NOT preparationLock STREQUAL "0")
    message(FATAL_ERROR "ValidationPreparationBusy")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar tf "${archivePath}" OUTPUT_VARIABLE archiveEntries RESULT_VARIABLE listingResult)
if(NOT listingResult EQUAL 0 OR archiveEntries MATCHES "(^|\n)(/|[A-Za-z]:)|(^|/)\\.\\.(/|\n)")
    message(FATAL_ERROR "InvalidValidationArchivePaths")
endif()
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef extractionIdentity)
set(originalParent "${validationRoot}/sources/original-${extractionIdentity}")
set(attemptEvidence "${validationRoot}/evidence/baseline/attempt-${extractionIdentity}")
file(MAKE_DIRECTORY "${attemptEvidence}")
file(MAKE_DIRECTORY "${originalParent}")
file(ARCHIVE_EXTRACT INPUT "${archivePath}" DESTINATION "${originalParent}")
set(originalSource "${originalParent}/gdal-3.13.3")
if(NOT EXISTS "${originalSource}/LICENSE.TXT" OR NOT EXISTS "${originalSource}/CMakeLists.txt")
    message(FATAL_ERROR "InvalidValidationArchiveLayout")
endif()
set(baselineSource "${validationRoot}/sources/baseline/gdal-3.13.3")
if(NOT EXISTS "${baselineSource}")
    file(MAKE_DIRECTORY "${baselineSource}")
    file(COPY "${originalSource}/" DESTINATION "${baselineSource}")
endif()
file(GLOB_RECURSE originalFiles LIST_DIRECTORIES FALSE RELATIVE "${originalSource}" "${originalSource}/*")
file(GLOB_RECURSE baselineFiles LIST_DIRECTORIES FALSE RELATIVE "${baselineSource}" "${baselineSource}/*")
if(NOT originalFiles STREQUAL baselineFiles)
    message(FATAL_ERROR "BaselineSourceFileListChanged")
endif()
foreach(relativeFile IN LISTS originalFiles)
    file(SHA256 "${originalSource}/${relativeFile}" originalHash)
    file(SHA256 "${baselineSource}/${relativeFile}" baselineHash)
    if(NOT originalHash STREQUAL baselineHash)
        message(FATAL_ERROR "BaselineSourceContentChanged")
    endif()
endforeach()
file(WRITE "${validationRoot}/evidence/baseline/original-root.txt" "${originalSource}\n")

set(buildDirectory "${validationRoot}/deps/build/baseline-mem-Release")
set(installPrefix "${validationRoot}/deps/baseline/Release")
message(STATUS "ConfigureValidationBaseline")
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${baselineSource}" -B "${buildDirectory}" -G Ninja
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD=17 -DCMAKE_C_STANDARD=99
    -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL "-DCMAKE_INSTALL_PREFIX=${installPrefix}"
    "-DCMAKE_PREFIX_PATH=${dependencyPrefix}" "-DPROJ_DIR=${dependencyPrefix}/lib/cmake/proj"
    "-DSQLite3_INCLUDE_DIR=${dependencyPrefix}/include" "-DSQLite3_LIBRARY=${dependencyPrefix}/lib/sqlite3.lib"
    -DGDAL_FIND_PACKAGE_PROJ_MODE=CONFIG -DBUILD_SHARED_LIBS=OFF -DBUILD_APPS=OFF
    -DBUILD_TESTING=OFF -DBUILD_PYTHON_BINDINGS=OFF -DBUILD_PYTHON_BINDINGS_OLD_VAL=OFF
    -DCMAKE_DISABLE_FIND_PACKAGE_SWIG=ON -DCMAKE_DISABLE_FIND_PACKAGE_CSharp=ON
    -DCMAKE_DISABLE_FIND_PACKAGE_Java=ON -DCMAKE_DISABLE_FIND_PACKAGE_JNI=ON -DGDAL_ENABLE_ALGORITHMS=OFF
    -DENABLE_GNM=OFF -DENABLE_PAM=OFF
    -DGDAL_BUILD_OPTIONAL_DRIVERS=OFF -DOGR_BUILD_OPTIONAL_DRIVERS=OFF
    -DGDAL_ENABLE_DRIVER_VRT=OFF -DOGR_ENABLE_DRIVER_GEOJSON=OFF -DOGR_ENABLE_DRIVER_SHAPE=OFF
    -DGDAL_ENABLE_PLUGINS=OFF -DGDAL_ENABLE_PLUGINS_NO_DEPS=OFF
    -DGDAL_USE_EXTERNAL_LIBS=OFF -DGDAL_USE_INTERNAL_LIBS=OFF
    -DGDAL_USE_JSONC_INTERNAL=ON -DGDAL_USE_ZLIB_INTERNAL=ON -DGDAL_USE_SHAPELIB_INTERNAL=ON
    -DGDAL_USE_JPEG12_INTERNAL=OFF
    -DGDAL_USE_TIFF=OFF -DGDAL_USE_GEOTIFF=OFF -DGDAL_USE_CURL=OFF -DGDAL_USE_OPENSSL=OFF
    -DGDAL_USE_SQLITE3=OFF -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF
    RESULT_VARIABLE configureResult
    OUTPUT_FILE "${attemptEvidence}/configure.log"
    ERROR_FILE "${attemptEvidence}/configure.log" TIMEOUT 300)
if(NOT configureResult EQUAL 0)
    message(FATAL_ERROR "ValidationBaselineConfigureFailed: inspect private configure receipt")
endif()
file(READ "${buildDirectory}/CMakeCache.txt" actualCache)
foreach(optionalCodec IN ITEMS TIFF GEOTIFF PNG JPEG JPEG12 GIF OPENCAD QHULL LERC)
    if(actualCache MATCHES "GDAL_USE_${optionalCodec}_INTERNAL:BOOL=ON")
        message(FATAL_ERROR "UnexpectedOptionalValidationCodec: ${optionalCodec}")
    endif()
endforeach()
string(REGEX MATCHALL "(GDAL|OGR)_ENABLE_DRIVER_[A-Z0-9_]+:BOOL=ON" enabledDrivers "${actualCache}")
foreach(enabledDriver IN LISTS enabledDrivers)
    if(NOT enabledDriver STREQUAL "GDAL_ENABLE_DRIVER_MEM:BOOL=ON")
        message(FATAL_ERROR "UnexpectedValidationDriver: ${enabledDriver}")
    endif()
endforeach()
message(STATUS "BuildValidationBaseline")
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${buildDirectory}" --parallel 2 RESULT_VARIABLE buildResult
    OUTPUT_FILE "${attemptEvidence}/build.log"
    ERROR_FILE "${attemptEvidence}/build.log" TIMEOUT 1800)
if(NOT buildResult EQUAL 0)
    message(FATAL_ERROR "ValidationBaselineBuildFailed: inspect private build receipt")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${buildDirectory}" RESULT_VARIABLE installResult
    OUTPUT_FILE "${attemptEvidence}/install.log"
    ERROR_FILE "${attemptEvidence}/install.log" TIMEOUT 120)
if(NOT installResult EQUAL 0)
    message(FATAL_ERROR "ValidationBaselineInstallFailed")
endif()
file(COPY "${originalSource}/LICENSE.TXT" DESTINATION "${installPrefix}/share/licenses/GDAL")
file(SHA256 "${archivePath}" archiveHash)
file(WRITE "${attemptEvidence}/preparation.json"
    "{\"variant\":\"Baseline\",\"version\":\"3.13.3\",\"archiveSha256\":\"${archiveHash}\",\"prepared\":true,\"runtimeValidated\":false}\n")
file(WRITE "${validationRoot}/evidence/baseline/accepted-attempt.txt" "${attemptEvidence}\n")
message(STATUS "ValidationBaselinePreparedNotRuntimeValidated")
