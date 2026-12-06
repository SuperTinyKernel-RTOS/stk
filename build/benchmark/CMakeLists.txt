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
