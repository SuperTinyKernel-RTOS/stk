# 
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
# 
#  Source: https://github.com/SuperTinyKernel-RTOS
# 
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
# 

project(target)

if (VENDOR_STM32)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/stm32)
endif()

if (ARM_CORTEX_R)
    add_subdirectory(
        ${STK_TARGET_ARM_CORTEX_R_BRANCH_PATH}/deps/target/arm-r
        ${CMAKE_CURRENT_BINARY_DIR}/deps/target/arm-r
    )
endif()

if (ARM_CORTEX_A)
    add_subdirectory(
        ${STK_TARGET_ARM_CORTEX_A_BRANCH_PATH}/deps/target/arm-a
        ${CMAKE_CURRENT_BINARY_DIR}/deps/target/arm-a
    )
endif()

if (RISCV AND NOT VENDOR_RPI)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/risc-v)
endif()