cmake_minimum_required(VERSION 3.28)
project(MapWeaverWarpValidation LANGUAGES NONE)

if(NOT CMAKE_BUILD_TYPE STREQUAL "Release")
    message(FATAL_ERROR "ValidationRequiresExplicitRelease")
endif()
if(NOT DEFINED Python3_EXECUTABLE OR NOT IS_ABSOLUTE "${Python3_EXECUTABLE}")
    message(FATAL_ERROR "ExplicitValidationPythonRequired")
endif()
find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
if(NOT DEFINED MAPWEAVER_VALIDATION_ROOT OR NOT DEFINED MAPWEAVER_CORE_DEPENDENCY_PREFIX)
    message(FATAL_ERROR "ExplicitValidationPrefixesRequired")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" "-DMAPWEAVER_VALIDATION_ROOT=${MAPWEAVER_VALIDATION_ROOT}"
    "-DMAPWEAVER_CORE_DEPENDENCY_PREFIX=${MAPWEAVER_CORE_DEPENDENCY_PREFIX}"
    "-DMAPWEAVER_VALIDATION_VARIANT=${MAPWEAVER_VALIDATION_VARIANT}"
    -DMAPWEAVER_VALIDATION_ACTION=CheckCache -P "${CMAKE_CURRENT_SOURCE_DIR}/dependencies/Prepare.cmake"
    RESULT_VARIABLE boundaryResult)
if(NOT boundaryResult EQUAL 0)
    message(FATAL_ERROR "ValidationInputsNotPrepared")
endif()
enable_testing()
add_test(NAME validation_lock.BehavioralPreparationBoundary
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_lock.py" --self-test)
set_tests_properties(validation_lock.BehavioralPreparationBoundary PROPERTIES LABELS characterization TIMEOUT 60)
