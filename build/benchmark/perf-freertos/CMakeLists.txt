#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/Benchmark.cmake)

stk_benchmark_check(FREERTOS_SKIP_REASON)

set(FREERTOS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../deps/ext/freertos)
if (NOT FREERTOS_SKIP_REASON)
    stk_benchmark_fetch(freertos V11.3.3 tasks.c)
endif()

# the Cortex-M3 port is used for Cortex-M4 too: no FPU context
stk_add_benchmark(perf-freertos
    SOURCES        main.cpp
                   ${FREERTOS_DIR}/list.c
                   ${FREERTOS_DIR}/queue.c
                   ${FREERTOS_DIR}/tasks.c
                   ${FREERTOS_DIR}/portable/GCC/ARM_CM3/port.c
    INCLUDES       ${FREERTOS_DIR}/include
                   ${FREERTOS_DIR}/portable/GCC/ARM_CM3)
