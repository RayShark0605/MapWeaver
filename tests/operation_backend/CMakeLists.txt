cmake_minimum_required(VERSION 3.28)
project(MapWeaverOperationBackendTests LANGUAGES NONE)

if(NOT DEFINED Python3_EXECUTABLE OR NOT IS_ABSOLUTE "${Python3_EXECUTABLE}" OR NOT EXISTS "${Python3_EXECUTABLE}")
    message(FATAL_ERROR "An explicit Python3_EXECUTABLE is required for the independent observation tests")
endif()
find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
enable_testing()

add_test(NAME operation_inventory.ArchiveStructure
    COMMAND "${Python3_EXECUTABLE}" -X utf8 -B -m unittest discover -s "${CMAKE_CURRENT_SOURCE_DIR}" -p test_archive_inventory.py -v)
set_tests_properties(operation_inventory.ArchiveStructure PROPERTIES LABELS operation_inventory TIMEOUT 60)
