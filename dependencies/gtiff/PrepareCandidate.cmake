cmake_minimum_required(VERSION 3.28)

# 仅供独立候选；不变更既有 MEM/warp 收据，不因成功构建而替代正式库。
get_filename_component(projectRoot "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
file(REAL_PATH "${projectRoot}" projectRoot)
foreach(arg IN ITEMS MAPWEAVER_GTIFF_WORK_ROOT MAPWEAVER_GTIFF_INSTALL_ROOT MAPWEAVER_CORE_DEPENDENCY_PREFIX)
    if(NOT IS_ABSOLUTE "${${arg}}")
        message(FATAL_ERROR "Explicit absolute candidate work, install and read-only dependency roots are required")
    endif()
endforeach()
file(REAL_PATH "${MAPWEAVER_CORE_DEPENDENCY_PREFIX}" corePrefix)
file(REAL_PATH "${projectRoot}/.local" localRoot)
get_filename_component(workRoot "${MAPWEAVER_GTIFF_WORK_ROOT}" ABSOLUTE)
get_filename_component(publishRoot "${MAPWEAVER_GTIFF_INSTALL_ROOT}" ABSOLUTE)
cmake_path(IS_PREFIX localRoot "${workRoot}" NORMALIZE validWork)
cmake_path(IS_PREFIX localRoot "${publishRoot}" NORMALIZE validOutput)
if(NOT validWork OR NOT validOutput OR workRoot STREQUAL localRoot OR publishRoot STREQUAL localRoot OR workRoot STREQUAL publishRoot OR NOT IS_DIRECTORY "${corePrefix}/lib")
    message(FATAL_ERROR "Candidate must use distinct isolated work and installation roots")
endif()
cmake_path(IS_PREFIX corePrefix "${publishRoot}" NORMALIZE overlapsCore)
cmake_path(IS_PREFIX corePrefix "${workRoot}" NORMALIZE workInCore)
if(overlapsCore OR workInCore)
    message(FATAL_ERROR "The existing dependency installation is read-only")
endif()
include("${projectRoot}/dependencies/FetchLocked.cmake")
MapWeaverFetchLockedFile("${projectRoot}/dependencies/sources.lock.json" gdal-3.13.3.tar.xz "${projectRoot}/.local/deps/archives" archive)
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef attempt)
set(kernelRoot "${workRoot}")
set(evidence "${workRoot}/evidence/${attempt}")
set(originalParent "${workRoot}/sources/original-${attempt}")
set(original "${originalParent}/gdal-3.13.3")
set(derivedSource "${workRoot}/sources/derived-${attempt}")
set(build "${workRoot}/build/${attempt}")
set(prefix "${publishRoot}/${attempt}/Release")
foreach(path IN ITEMS "${evidence}" "${originalParent}" "${derivedSource}" "${build}" "${prefix}")
    if(EXISTS "${path}")
        message(FATAL_ERROR "Refusing to overwrite an existing candidate")
    endif()
endforeach()
file(MAKE_DIRECTORY "${evidence}" "${originalParent}" "${derivedSource}")
file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${originalParent}")
if(NOT EXISTS "${original}/frmts/gtiff/libtiff/tiffvers.h")
    message(FATAL_ERROR "The locked GDAL archive does not contain the expected GeoTIFF source")
endif()
file(COPY "${original}/" DESTINATION "${derivedSource}")
# 与现行产品共享同一份经过哈希核对的 warp 钩子；不再引入第二份 GDAL 全局注册表。
include("${projectRoot}/dependencies/warp/ApplyKernelPatch.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/PatchPrivateTiff.cmake")
find_library(kernelSqlite NAMES sqlite3 PATHS "${corePrefix}/lib" NO_DEFAULT_PATH NO_CACHE REQUIRED)
if(CMAKE_HOST_WIN32)
    set(platform "-DCMAKE_CXX_FLAGS=/utf-8 /I\"${projectRoot}/src/warp\"")
else()
    set(platform "-DCMAKE_CXX_FLAGS=-I\"${projectRoot}/src/warp\"")
endif()
file(WRITE "${evidence}/inputs.txt" "archive=gdal-3.13.3.tar.xz\npatch=${observedPatchHash}\n")
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${derivedSource}" -B "${build}" -G Ninja
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD=17 -DCMAKE_C_STANDARD=99
    -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL "-DCMAKE_INSTALL_PREFIX=${prefix}"
    "-DCMAKE_PREFIX_PATH=${corePrefix}" "-DPROJ_DIR=${corePrefix}/lib/cmake/proj"
    "-DSQLite3_INCLUDE_DIR=${corePrefix}/include" "-DSQLite3_LIBRARY=${kernelSqlite}"
    -DGDAL_FIND_PACKAGE_PROJ_MODE=CONFIG -DBUILD_SHARED_LIBS=OFF -DBUILD_APPS=OFF -DBUILD_TESTING=OFF
    -DBUILD_PYTHON_BINDINGS=OFF -DBUILD_PYTHON_BINDINGS_OLD_VAL=OFF
    -DCMAKE_DISABLE_FIND_PACKAGE_SWIG=ON -DCMAKE_DISABLE_FIND_PACKAGE_CSharp=ON
    -DCMAKE_DISABLE_FIND_PACKAGE_Java=ON -DCMAKE_DISABLE_FIND_PACKAGE_JNI=ON
    -DGDAL_ENABLE_ALGORITHMS=OFF -DENABLE_GNM=OFF -DENABLE_PAM=OFF
    -DGDAL_BUILD_OPTIONAL_DRIVERS=OFF -DOGR_BUILD_OPTIONAL_DRIVERS=OFF
    -DGDAL_ENABLE_DRIVER_MEM=ON -DGDAL_ENABLE_DRIVER_GTIFF=ON -DGDAL_ENABLE_DRIVER_JPEG=OFF
    -DGDAL_ENABLE_DRIVER_VRT=OFF -DOGR_ENABLE_DRIVER_GEOJSON=OFF -DOGR_ENABLE_DRIVER_SHAPE=OFF
    -DGDAL_ENABLE_PLUGINS=OFF -DGDAL_ENABLE_PLUGINS_NO_DEPS=OFF
    -DGDAL_USE_EXTERNAL_LIBS=OFF -DGDAL_USE_INTERNAL_LIBS=OFF
    -DGDAL_USE_JSONC_INTERNAL=ON -DGDAL_USE_ZLIB_INTERNAL=ON -DGDAL_USE_SHAPELIB_INTERNAL=ON
    -DGDAL_USE_TIFF_INTERNAL=ON -DGDAL_USE_GEOTIFF_INTERNAL=ON -DGDAL_USE_JPEG_INTERNAL=ON
    -DGDAL_USE_TIFF=OFF -DGDAL_USE_GEOTIFF=OFF -DGDAL_USE_JPEG=OFF -DGDAL_USE_JPEG12_INTERNAL=OFF
    -DRENAME_INTERNAL_TIFF_SYMBOLS=ON -DRENAME_INTERNAL_GEOTIFF_SYMBOLS=ON -DRENAME_INTERNAL_JPEG_SYMBOLS=ON
    -DGDAL_USE_CURL=OFF -DGDAL_USE_OPENSSL=OFF -DGDAL_USE_SQLITE3=OFF
    -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF ${platform}
    COMMAND_ERROR_IS_FATAL ANY OUTPUT_FILE "${evidence}/configure.log" ERROR_FILE "${evidence}/configure.log")
file(READ "${build}/CMakeCache.txt" options)
foreach(codec IN ITEMS TIFF GEOTIFF JPEG ZLIB)
    if(NOT options MATCHES "GDAL_USE_${codec}_INTERNAL:BOOL=ON")
        message(FATAL_ERROR "Missing explicitly required bundled codec: ${codec}")
    endif()
endforeach()
string(REGEX MATCHALL "(GDAL|OGR)_ENABLE_DRIVER_[A-Z0-9_]+:BOOL=ON" selected "${options}")
list(SORT selected)
if(NOT selected STREQUAL "GDAL_ENABLE_DRIVER_GTIFF:BOOL=ON;GDAL_ENABLE_DRIVER_MEM:BOOL=ON")
    message(FATAL_ERROR "Unexpected candidate driver configuration: ${selected}")
endif()
if(NOT DEFINED MAPWEAVER_GTIFF_PARALLEL)
    set(MAPWEAVER_GTIFF_PARALLEL 5)
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${build}" --parallel "${MAPWEAVER_GTIFF_PARALLEL}"
    COMMAND_ERROR_IS_FATAL ANY OUTPUT_FILE "${evidence}/build.log" ERROR_FILE "${evidence}/build.log")
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${build}" COMMAND_ERROR_IS_FATAL ANY OUTPUT_FILE "${evidence}/install.log" ERROR_FILE "${evidence}/install.log")
find_library(candidate NAMES gdal PATHS "${prefix}/lib" NO_DEFAULT_PATH NO_CACHE REQUIRED)
file(COPY "${CMAKE_CURRENT_LIST_DIR}/notices/" DESTINATION "${prefix}/share/licenses/MapWeaver/gtiff")
file(SHA256 "${candidate}" digest)
file(SHA256 "${archive}" archiveHash)
file(WRITE "${evidence}/candidate.json" "{\"stage\":\"built-not-verified\",\"attempt\":\"${attempt}\",\"prefix\":\"${prefix}\",\"library\":\"${candidate}\",\"readOnlyCorePrefix\":\"${corePrefix}\",\"sha256\":\"${digest}\",\"gdalArchiveSha256\":\"${archiveHash}\",\"kernelPatchSha256\":\"${observedPatchHash}\"}\n")
file(COPY_FILE "${evidence}/candidate.json" "${workRoot}/latest-built.json")
message(STATUS "Isolated MEM + GTiff candidate built; actual TIFF I/O, licensing and product admission require separate evidence")
