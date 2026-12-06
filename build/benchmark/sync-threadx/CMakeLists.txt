#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/Benchmark.cmake)

stk_benchmark_check(THREADX_SKIP_REASON)

set(THREADX_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../deps/ext/threadx)
if (TARGET_CORTEX_M3)
    set(THREADX_PORT_DIR ${THREADX_DIR}/ports/cortex_m3/gnu)
else()
    set(THREADX_PORT_DIR ${THREADX_DIR}/ports/cortex_m4/gnu)
endif()

if (NOT THREADX_SKIP_REASON)
    stk_benchmark_fetch(threadx v6.5.2.202603b_rel common/inc/tx_api.h)

    # the port has assembly sources, which the toolchain file does not pass the CPU flags to
    enable_language(ASM)
    set(CMAKE_ASM_FLAGS "${CMAKE_ASM_FLAGS} ${TOOLCHAIN_CPU} ${TOOLCHAIN_FPU}")
endif()

file(GLOB THREADX_SRC ${THREADX_DIR}/common/src/*.c ${THREADX_PORT_DIR}/src/*.S)

# same ThreadX configuration (tx_user.h) and low-level initialization as perf-threadx
stk_add_benchmark(sync-threadx
    SOURCES        main.cpp ../sync/sync.cpp ../perf-threadx/tx_initialize_low_level.c ${THREADX_SRC}
    INCLUDES       ${CMAKE_CURRENT_SOURCE_DIR}/../sync
                   ${CMAKE_CURRENT_SOURCE_DIR}/../perf-threadx
                   ${THREADX_DIR}/common/inc
                   ${THREADX_PORT_DIR}/inc
    DEFINES        TX_INCLUDE_USER_DEFINE_FILE)
