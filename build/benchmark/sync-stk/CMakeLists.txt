#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/Benchmark.cmake)

# STK is compiled into the benchmark (not taken from the stk library), see perf-stk
set(STK_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../../stk)
file(GLOB STK_SRC ${STK_DIR}/src/*.cpp ${STK_DIR}/src/arch/arm/cortex-m/*.cpp)

stk_add_benchmark(sync-stk
    SOURCES        main.cpp ../sync/sync.cpp ${STK_SRC}
    INCLUDES       ${CMAKE_CURRENT_SOURCE_DIR}/../sync
    DEFINES        STK_EXTERNAL_TICK=1)
