MapWeaverFetchLockedFile("${projectRoot}/dependencies/sources.lock.json" qtbase-everywhere-src-6.12.0.tar.xz "${dependencyRoot}/archives" qtArchive)
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef preparationId)
set(preparationRoot "${dependencyRoot}/preparations/gui-${MAPWEAVER_CONFIGURATION}-${preparationId}")
set(originalDirectory "${preparationRoot}/original/qtbase-everywhere-src-6.12.0")
set(sourceDirectory "${preparationRoot}/src")
set(buildDirectory "${preparationRoot}/b")
set(stageDirectory "${preparationRoot}/s")
if(EXISTS "${preparationRoot}")
    message(FATAL_ERROR "Preparation directory already exists")
endif()
file(ARCHIVE_EXTRACT INPUT "${qtArchive}" DESTINATION "${preparationRoot}/original")
file(COPY "${originalDirectory}/" DESTINATION "${sourceDirectory}")
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${sourceDirectory}" -B "${buildDirectory}" -G Ninja
    "-DCMAKE_BUILD_TYPE=${MAPWEAVER_CONFIGURATION}" "-DCMAKE_INSTALL_PREFIX=${stageDirectory}"
    "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL" -DBUILD_SHARED_LIBS=ON
    -DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF -DQT_BUILD_TESTS_BY_DEFAULT=OFF -DQT_BUILD_DOCS=OFF
    -DFEATURE_concurrent=OFF -DFEATURE_dbus=OFF -DFEATURE_network=OFF -DINPUT_opengl=no
    -DFEATURE_printsupport=OFF -DFEATURE_sql=OFF -DFEATURE_xml=OFF -DFEATURE_testlib=ON -DFEATURE_windeployqt=OFF
    -DFEATURE_gui=ON -DFEATURE_widgets=ON -DFEATURE_system_zlib=OFF -DFEATURE_system_pcre2=OFF
    -DFEATURE_system_png=OFF -DFEATURE_system_jpeg=OFF -DFEATURE_system_harfbuzz=OFF -DFEATURE_zstd=OFF
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${buildDirectory}" --parallel 4 COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${buildDirectory}" COMMAND_ERROR_IS_FATAL ANY)
# 同一次构建只发布产品所需文件；QtTest由独立测试准备入口按同一Core身份发布。
if(CMAKE_HOST_WIN32)
    if(MAPWEAVER_CONFIGURATION STREQUAL "Debug")
        set(coreFile bin/Qt6Cored.dll)
    else()
        set(coreFile bin/Qt6Core.dll)
    endif()
else()
    set(coreFile lib/libQt6Core.so.6.12.0)
endif()
file(MAKE_DIRECTORY "${dependencyRoot}/receipts")
include("${CMAKE_CURRENT_LIST_DIR}/QtPublish.cmake")
message(STATUS "Prepared dynamic Qt6.12.0 product modules without QtTest; matching test components remain staged")
