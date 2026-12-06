#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#

# SEGGER SystemView test: decodes the trace which the driver records into the RTT buffer. Build with
# ENABLE_SEGGER_SYSVIEW=ON (fetch the SEGGER sources with deps/scripts/fetch_deps.py segger-rtt segger-systemview).
# STK_TEST_QEMU_NO_RCC=ON: STM32F4 on QEMU (the RCC model has no PLL, the clock configuration is skipped).

if (NOT ENABLE_SEGGER_SYSVIEW)
    message(STATUS "- test-sysview: skipped (needs ENABLE_SEGGER_SYSVIEW)")
    return()
endif()

set(TARGET_NAME test-sysview)
project(${TARGET_NAME})
message(STATUS "- " ${TARGET_NAME})

option(STK_TEST_QEMU_NO_RCC "skip SystemClock_Config() of STM32F4 (QEMU has no PLL model)" OFF)
if (STK_TEST_QEMU_NO_RCC)
    add_definitions(-DSTK_TEST_QEMU_NO_RCC)
endif()

set(ROOT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)

include_directories(
    ${ROOT_DIR}/stk/include
    ${ROOT_DIR}/test
)

set(TEST_SRC ${CMAKE_CURRENT_SOURCE_DIR}/test_sysview.cpp)

include(${ROOT_DIR}/build/cmake/MakeExecutable.cmake)
