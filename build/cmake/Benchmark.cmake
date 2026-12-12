#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#

# Helper for build/benchmark/perf-<name>/CMakeLists.txt
#
#   stk_add_benchmark(<target>
#       SOURCES        <files, relative to the benchmark folder or absolute>
#       [INCLUDES      <extra include dirs>]
#       [DEFINES       <extra compile definitions, simple NAME or NAME=VALUE>])
#
# The common workload (build/benchmark/perf) is always added. As stk_add_example() it is a macro on purpose, see
# Example.cmake. Benchmarks which can not be built with the current configuration are skipped with a WARNING.
#
# Optimization follows the Eclipse benchmark projects (build/benchmark/eclipse), so that every kernel is compiled
# with the same flags and the results of both build systems are comparable:
#   CMAKE_BUILD_TYPE=Debug   -O0, as "Debug"
#   any other                -Ofast with LTO, as "Release (Fast)"
#   ... and ENABLE_SMALL=ON  -Os with LTO, as "Release (Small)"

include_guard(GLOBAL)

# Fetch a third-party kernel into build/benchmark/deps/ext/<name> with its fetch script, unless it is already there
function(stk_benchmark_fetch _NAME _REVISION _CHECK_FILE)
    set(_DIR ${CMAKE_SOURCE_DIR}/build/benchmark/deps)
    if (NOT EXISTS ${_DIR}/ext/${_NAME}/${_CHECK_FILE})
        execute_process(
            COMMAND ${Python3_EXECUTABLE} ${_DIR}/scripts/fetch_${_NAME}.py --revision ${_REVISION}
            RESULT_VARIABLE _fetch_result
        )
        if (NOT _fetch_result EQUAL 0)
            message(FATAL_ERROR "stk_benchmark_fetch: failed to fetch ${_NAME} ${_REVISION}")
        endif()
    endif()
endfunction()

# Check whether the current configuration can build the benchmarks, the reason is empty if it can
macro(stk_benchmark_check _OUT_REASON)
    set(${_OUT_REASON} "")
    if (NOT VENDOR_STM32 OR NOT (TARGET_CORTEX_M3 OR TARGET_CORTEX_M4))
        set(${_OUT_REASON} "needs an STM32 Cortex-M3/M4 target, configure with -DCMAKE_TOOLCHAIN_FILE=build/cmake/toolchain/arm-none-eabi-gcc.cmake -DVENDOR_STM32=ON")
    elseif (ENABLE_HARD_FP)
        set(${_OUT_REASON} "kernels are compared without FPU context, use -DENABLE_HARD_FP=OFF")
    elseif (NOT TARGET stk)
        set(${_OUT_REASON} "needs the STK library, configure with -DBUILD_LIB=ON")
    endif()
endmacro()

macro(stk_add_benchmark _BM_NAME)
    cmake_parse_arguments(_BM "" "" "SOURCES;INCLUDES;DEFINES" ${ARGN})

    stk_benchmark_check(_BM_SKIP_REASON)

    if (_BM_SKIP_REASON)
        message(WARNING "benchmark '${_BM_NAME}' skipped: ${_BM_SKIP_REASON}")
    else()
        set(TARGET_NAME ${_BM_NAME})
        message(STATUS "- " ${TARGET_NAME})

        # Project root dir
        set(ROOT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
        set(BENCHMARK_DIR ${ROOT_DIR}/build/benchmark)

        include_directories(
            ${ROOT_DIR}/stk/include
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${BENCHMARK_DIR}/perf
            ${_BM_INCLUDES})

        if (_BM_DEFINES)
            add_compile_definitions(${_BM_DEFINES})
        endif()

        # Run-time checks: same policy for all kernels (see BENCHMARK_NO_CHECKS in build/benchmark/CMakeLists.txt).
        # STK_BENCH_NO_CHECKS is evaluated by FreeRTOSConfig.h (configASSERT) and tx_user.h (TX_DISABLE_ERROR_CHECKING).
        if (BENCHMARK_NO_CHECKS)
            add_compile_definitions(STK_BENCH_NO_CHECKS=1 STK_STACK_GUARD=0)
        else()
            add_compile_definitions(STK_BENCH_NO_CHECKS=0)
        endif()

        # Optimization (comes after CMAKE_<LANG>_FLAGS of the toolchain file, therefore overrides its -O level)
        add_compile_options(-fno-builtin -fno-unwind-tables
            "$<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti>")
        if (NOT CMAKE_BUILD_TYPE MATCHES "Debug")
            if (ENABLE_SMALL)
                set(_BM_OPT -Os)
            else()
                set(_BM_OPT -Ofast)
            endif()
            add_compile_options(${_BM_OPT} -flto)
            add_link_options(${_BM_OPT} -flto)
        endif()
        # Same alignment of functions and loops for all kernels (BENCHMARK_ALIGN_CODE). The link options are for LTO,
        # which generates the code at the link step.
        if (BENCHMARK_ALIGN_CODE)
            add_compile_options(-falign-functions=${BENCHMARK_ALIGN_CODE} -falign-loops=${BENCHMARK_ALIGN_CODE})
            if (NOT CMAKE_BUILD_TYPE MATCHES "Debug")
                add_link_options(-falign-functions=${BENCHMARK_ALIGN_CODE} -falign-loops=${BENCHMARK_ALIGN_CODE})
            endif()
        endif()
        # newlib-nano (the toolchain file adds it itself for ENABLE_SMALL)
        if (NOT ENABLE_SMALL)
            add_link_options(--specs=nano.specs)
        endif()

        # Fixed flash address of the workload (the .bench_hot section of deps/target/stm32/src/ld/sections.ld)
        if (BENCHMARK_PIN_HOT_CODE AND VENDOR_STM32)
            add_compile_definitions(STK_BENCH_PIN_HOT=1)
            # --defsym goes first (before -T, see mem.ld), the family scripts are appended after it
            set(CMAKE_CXX_LINK_FLAGS "-Xlinker --defsym=BENCH_HOT_OFFSET=${BENCHMARK_HOT_OFFSET} ${CMAKE_CXX_LINK_FLAGS}")
            set(CMAKE_C_LINK_FLAGS   "-Xlinker --defsym=BENCH_HOT_OFFSET=${BENCHMARK_HOT_OFFSET} ${CMAKE_C_LINK_FLAGS}")
        endif()

        # Sources: benchmark and the common workload
        set(TEST_SRC ${BENCHMARK_DIR}/perf/perf.cpp ${BENCHMARK_DIR}/perf/crc32.c)
        foreach (_BM_SRC ${_BM_SOURCES})
            get_filename_component(_BM_SRC_ABS ${_BM_SRC} ABSOLUTE)
            list(APPEND TEST_SRC ${_BM_SRC_ABS})
        endforeach()

        # Finalize (add_executable, link with stk and target dependencies, post-build steps)
        include(${ROOT_DIR}/build/cmake/MakeExecutable.cmake)
    endif()
endmacro()
