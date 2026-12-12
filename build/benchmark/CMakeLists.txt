#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#

project(benchmark)

# Build all benchmarks
option(BENCHMARK_ALL       "build all benchmarks"                     OFF)

option(BENCHMARK_BAREMETAL "build benchmark: bare metal (no kernel)"  OFF)
option(BENCHMARK_STK       "build benchmark: STK"                     OFF)
option(BENCHMARK_FREERTOS  "build benchmark: FreeRTOS"                OFF)
option(BENCHMARK_THREADX   "build benchmark: ThreadX"                 OFF)
# Run-time checks (STK stack guard, FreeRTOS configASSERT, ThreadX API error checking) are disabled for all kernels,
# so that none of them pays for a check the others do not do. Set to OFF to measure with the default checks.
option(BENCHMARK_NO_CHECKS "disable run-time checks in all kernels (fair comparison)" ON)

# The workload (CRC32 code and table) is placed at the same flash address in every binary (STM32 only), so the result of
# a kernel does not depend on where the linker happened to put the workload (ART accelerator: instruction/data cache).
option(BENCHMARK_PIN_HOT_CODE "pin the benchmark workload to a fixed flash address (fair comparison)" ON)
# Moves the pinned workload by this number of bytes (multiple of 4): link with several offsets to see how sensitive
# the results are to the code layout.
set(BENCHMARK_HOT_OFFSET "0" CACHE STRING "offset of the pinned benchmark workload in bytes")

# Alignment of every function and loop of C/C++ code, in bytes (0 = compiler default). The ART accelerator of the STM32
# reads flash in 16 byte lines, so a function which starts in the middle of a line costs extra fetches. The same alignment
# for all kernels removes this random start offset from the comparison (assembler code keeps its own alignment).
set(BENCHMARK_ALIGN_CODE "16" CACHE STRING "alignment of functions and loops in bytes, 0 = compiler default")

option(BENCHMARK_SYNC      "build benchmark: sync primitives, STK vs FreeRTOS vs ThreadX" OFF)

if (BENCHMARK_ALL OR BENCHMARK_BAREMETAL)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/perf-baremetal)
endif()

if (BENCHMARK_ALL OR BENCHMARK_STK)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/perf-stk)
endif()

if (BENCHMARK_ALL OR BENCHMARK_FREERTOS)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/perf-freertos)
endif()

if (BENCHMARK_ALL OR BENCHMARK_THREADX)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/perf-threadx)
endif()

if (BENCHMARK_ALL OR BENCHMARK_SYNC)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/sync-stk)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/sync-freertos)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/sync-threadx)
endif()
