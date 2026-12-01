# 某些隔离终端没有主机环境变量。仅用实际编译器的目标架构补齐上游 SIMD 配置，绝不把 32 位或 ARM 说成 x64。
if(WIN32 AND MSVC AND NOT CMAKE_SYSTEM_PROCESSOR)
    if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR NOT CMAKE_C_COMPILER_ARCHITECTURE_ID MATCHES "^(x64|X64|AMD64)$")
        message(FATAL_ERROR "Cannot confirm the supported Windows x64 JPEG compiler target")
    endif()
    set(CMAKE_SYSTEM_PROCESSOR AMD64)
endif()
if(WIN32 AND MSVC)
    # NASM 不选择 CRT；C/C++ 的 /MD 或 /MDd 仍由 MSVC 工具链正常添加。
    set(CMAKE_ASM_NASM_COMPILE_OPTIONS_MSVC_RUNTIME_LIBRARY_MultiThreadedDLL "")
    set(CMAKE_ASM_NASM_COMPILE_OPTIONS_MSVC_RUNTIME_LIBRARY_MultiThreadedDebugDLL "")
endif()
