# 
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
# 
#  Source: https://github.com/SuperTinyKernel-RTOS
# 
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
# 

# Raspberry Pi RP2040/RP2350 (Pico SDK) target settings. Included by the top-level CMakeLists.txt right after
# pico_sdk_init(), i.e. when -DVENDOR_RPI=ON. The Pico SDK itself is vendored in this folder (see CMakeLists.txt here).
#
#   -DPICO_PLATFORM=rp2350-arm-s (default) | rp2040 | rp2350-riscv
#   -DPICO_BOARD=pico2_w         (default, see boards/include/boards)
#   -DPICO_NO_PICOTOOL=1         (default set by the top-level, use 0 to let the SDK fetch/build picotool for UF2 output)

if (NOT PICO_PLATFORM)
    message(FATAL_ERROR "VENDOR_RPI requires PICO_PLATFORM")
endif()

# CPU platform of the scheduler port, consumed by build/cmake/ConfigureConfig.cmake and stk/CMakeLists.txt
if (PICO_PLATFORM STREQUAL "rp2350-riscv")
    set(RISCV TRUE)
    message(WARNING "PICO_PLATFORM=rp2350-riscv: the RISC-V Hazard3 port needs a hand-written stk_config.h (see stk/include/arch/risc-v/README.md), this configuration is not covered by the CMake examples")
elseif (PICO_PLATFORM MATCHES "^rp2350-arm" OR PICO_PLATFORM STREQUAL "rp2040")
    set(ARM TRUE)
else()
    message(FATAL_ERROR "VENDOR_RPI: unsupported PICO_PLATFORM '${PICO_PLATFORM}' (supported: rp2350-arm-s, rp2040, rp2350-riscv)")
endif()

if (ARM)
    # Device header of the CMSIS stub which comes with the Pico SDK (target cmsis_core)
    if (PICO_PLATFORM STREQUAL "rp2040")
        set(_STK_DEVICE_INC "RP2040.h" CACHE STRING "_STK_DEVICE_INC" FORCE)
    else()
        set(_STK_DEVICE_INC "RP2350.h" CACHE STRING "_STK_DEVICE_INC" FORCE)
    endif()

    # Interrupt handler names of the Pico SDK (crt0.S)
    set(STK_SYSTICK_HANDLER   isr_systick    CACHE STRING "STK_SYSTICK_HANDLER"   FORCE)
    set(STK_PENDSV_HANDLER    isr_pendsv     CACHE STRING "STK_PENDSV_HANDLER"    FORCE)
    set(STK_SVC_HANDLER       isr_svcall     CACHE STRING "STK_SVC_HANDLER"       FORCE)
    set(STK_MEMMANAGE_HANDLER isr_memmanage  CACHE STRING "STK_MEMMANAGE_HANDLER" FORCE)
    set(STK_HARDFAULT_HANDLER isr_hardfault  CACHE STRING "STK_HARDFAULT_HANDLER" FORCE)
else(RISCV)
    # Device header
    #set(_STK_DEVICE_INC "risc-v/encoding.h" CACHE STRING "_STK_DEVICE_INC" FORCE)
    set(_STK_DEVICE_INC "pico.h" CACHE STRING "_STK_DEVICE_INC" FORCE)
    include_directories(${PICO_SDK_PATH}/src/common/pico_base_headers/include)

    # RP2350 ISR handlers, see crt0_riscv.S of pico-sdk
    set(STK_SYSTICK_HANDLER isr_riscv_machine_timer     CACHE STRING "STK_SYSTICK_HANDLER" FORCE)
    set(STK_SVC_HANDLER     isr_riscv_machine_exception CACHE STRING "STK_SVC_HANDLER"     FORCE)
    set(STK_MSI_HANDLER     isr_riscv_machine_soft_irq  CACHE STRING "STK_MSI_HANDLER"     FORCE)
endif()

message(STATUS "Raspberry Pi platform: ${PICO_PLATFORM}, board: ${PICO_BOARD}")