# 
#  SuperTinyKernel™ (STK): Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
# 
#  Source: https://github.com/SuperTinyKernel-RTOS
# 
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
# 

cmake_minimum_required(VERSION 3.20)

project(global)

# ==============================================================================
# Vendor & Target Options
# ==============================================================================
option(VENDOR_STM32                   "Target ST STM32 devices"               OFF)
option(VENDOR_RPI                     "Target Raspberry Pi RP2040/RP2350 devices (Pico SDK)" OFF)
option(VENDOR_QEMU                    "Target QEMU"                           OFF)
option(VENDOR_FVP                     "ARM FVP emulator"                      OFF)

# ==============================================================================
# Core Build Options
# ==============================================================================
option(BUILD_LIB                      "Build Library"                         OFF)
option(BUILD_C_IFACE                  "Build C interface"                     OFF)
option(BUILD_EXAMPLES                 "Build Examples"                        OFF)
option(BUILD_BENCHMARK                "Build Benchmarks"                      OFF)
option(BUILD_TESTS                    "Build Tests"                           OFF)
option(BUILD_RUST                     "Build and test the Rust examples (requires cargo)" OFF)
option(BUILD_DOC                      "Build Documentation"                   OFF)
option(BUILD_PLATFORMIO_PACKAGES      "Add target 'pio_packages' which builds the PlatformIO packages (requires PlatformIO Core)" OFF)

include(CMakeDependentOption)

# RISC-V target which does not use the Pico SDK (no parentheses in dependent conditions before CMake 3.22)
# Cortex-R82 runs on the Arm FVP, not on QEMU
set(_stk_arm_r_qemu OFF)
if (ARM_CORTEX_R AND NOT TARGET_CORTEX_R82)
    set(_stk_arm_r_qemu ON)
endif()

set(_stk_riscv OFF)
if (RISCV AND NOT VENDOR_RPI)
    set(_stk_riscv ON)
endif()

# ==============================================================================
# QEMU Options
# note: ARM_CORTEX_A, ARM_CORTEX_R and RISCV are set by the toolchain files
# ==============================================================================
cmake_dependent_option(QEMU_SHOW_GUI  "Show the board GUI of qemu-system-gnuarmeclipse (requires a desktop session)" OFF
    "VENDOR_STM32 OR BUILD_RUST;NOT TARGET_CORTEX_M7" OFF)
cmake_dependent_option(QEMU_ARM_DOWNLOAD "Download xPack QEMU Arm if QEMU is not found (STM32, Cortex-A, Cortex-R)" OFF
    "VENDOR_STM32 OR ARM_CORTEX_A OR _stk_arm_r_qemu OR BUILD_RUST" OFF)
cmake_dependent_option(QEMU_RISCV_DOWNLOAD "Download xPack QEMU RISC-V if QEMU is not found" OFF
    "_stk_riscv" OFF)

# ==============================================================================
# Feature Toggles (Mapped to stk_config.h.in)
# ==============================================================================
option(ENABLE_TICKLESS                "Enable tickless idle mode"             OFF)
option(ENABLE_TLS                     "Enable thread-local storage (TLS)"     OFF)
option(ENABLE_MPU                     "Enable hardware MPU support"           OFF)
option(ENABLE_MPU_STACK_GUARD         "Enable MPU stack guard per switch"     OFF)
option(ENABLE_STRICT_COMPLIANCY       "Disallow performance workarounds"      OFF)
option(ENABLE_SEGGER_SYSVIEW          "Enable SEGGER SystemView tracing"      OFF)
option(ENABLE_REVISION                "Embed git revision in stk_version.h"    ON)
option(ENABLE_SBOM                    "Generate an SPDX 2.3 SBOM (sbom/stk.spdx.json)" OFF)

# ==============================================================================
# Semihosting & Program Exit (STM32 and RISC-V targets)
# ==============================================================================
cmake_dependent_option(STK_TRACE_SEMIHOSTING "Semihosting output through STDOUT (SYS_WRITE on ':tt'), exclusive with STK_TRACE_SEMIHOSTING_DEBUG" OFF
    "VENDOR_STM32 OR _stk_riscv" OFF)
cmake_dependent_option(STK_TRACE_SEMIHOSTING_DEBUG "Semihosting output through the debug channel (SYS_WRITE0), exclusive with STK_TRACE_SEMIHOSTING" OFF
    "VENDOR_STM32 OR _stk_riscv" OFF)
cmake_dependent_option(STK_SYSTEMRESET_ON_EXIT "Reset on exit() instead of stopping, ignored by DEBUG builds (Debug, RelWithDebInfo)" OFF
    "VENDOR_STM32 OR _stk_riscv" OFF)

# ==============================================================================
# General
# ==============================================================================
set(STK_STACK_GUARD                   ""   CACHE STRING "Check stack health on context switch, empty = default (see stk_defs.h for details)")
set(STK_USE_FAULT_HANDLERS            ""   CACHE STRING "Set to 1 to let the driver implement the fault/exception handlers (0 or 1)")
set(STK_SYNC_DEBUG_NAMES              ""   CACHE STRING "Enable debug names for sync objects, empty = default (see stk_defs.h for details)")

# ==============================================================================
# Tickless & Low-Power Tuning Parameters
# ==============================================================================
set(STK_TICKLESS_TICKS_MAX            ""   CACHE STRING "Maximum suppressed ticks in tickless idle, empty = default (see stk_defs.h for details)")
set(STK_SLEEP_TRAP_STACK_SIZE         ""   CACHE STRING "Stack size (words) of the sleep trap, empty = default (see stk_defs.h for details)")

# ==============================================================================
# MPU & Memory Protection Settings
# ==============================================================================
set(STK_MPU_TASK_REGIONS              ""   CACHE STRING "Number of MPU regions per task (2, 4, 6, 8, 12, 16), empty = default")

# ==============================================================================
# Advanced Tuning & Stack Parameters
# ==============================================================================
set(STK_STACK_SIZE_MIN                ""   CACHE STRING "Minimum stack size in Word elements, empty = default (see stk_defs.h for details)")
set(STK_CS_NESTINGS_MAX               ""   CACHE STRING "Maximum critical section nesting depth, empty = default (see stk_defs.h for details)")
set(STK_TIMER_THREADS_COUNT           ""   CACHE STRING "Number of threads handling timers in TimerHost, empty = default (see stk_defs.h for details)")
set(STK_TIMER_COMMAND_QUEUE_SIZE      ""   CACHE STRING "Capacity of TimerHost command queue, empty = default (see stk_defs.h for details)")
set(STK_MEMORY_BLOCKPOOL_BITMAP       ""   CACHE STRING "BlockMemoryPool per-block allocated bitmap (0 or 1), empty = default (0, see stk_memory_blockpool.h for details)")
set(STK_EXTERNAL_TICK                 ""   CACHE STRING "Disable port's tick timer and drive ticks manually (see stk_defs.h for details)")

# ==============================================================================
# C Interface (see stk_c.h, stk_c_time.h, stk_c_memory.h), empty = default
# ==============================================================================
set(STK_C_KERNEL_MAX_TASKS            ""   CACHE STRING "C interface: max tasks per kernel instance, empty = default (4)")
set(STK_C_CPU_COUNT                   ""   CACHE STRING "C interface: number of kernel instances / CPU cores, empty = default (1)")
set(STK_C_KERNEL_TYPE_CPU_0           ""   CACHE STRING "C interface: kernel type of core 0, empty = default (Kernel<KERNEL_STATIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>)")
set(STK_C_KERNEL_TYPE_CPU_1           ""   CACHE STRING "C interface: kernel type of core 1, empty = not defined")
set(STK_C_KERNEL_TYPE_CPU_2           ""   CACHE STRING "C interface: kernel type of core 2, empty = not defined")
set(STK_C_KERNEL_TYPE_CPU_3           ""   CACHE STRING "C interface: kernel type of core 3, empty = not defined")
set(STK_C_KERNEL_TYPE_CPU_4           ""   CACHE STRING "C interface: kernel type of core 4, empty = not defined")
set(STK_C_KERNEL_TYPE_CPU_5           ""   CACHE STRING "C interface: kernel type of core 5, empty = not defined")
set(STK_C_KERNEL_TYPE_CPU_6           ""   CACHE STRING "C interface: kernel type of core 6, empty = not defined")
set(STK_C_KERNEL_TYPE_CPU_7           ""   CACHE STRING "C interface: kernel type of core 7, empty = not defined")
set(STK_C_TIMER_COMMAND_QUEUE_MAX     ""   CACHE STRING "C interface: capacity of TimerHost command queue, empty = default (32)")
set(STK_C_TIMER_HANDLER_STACK_SIZE    ""   CACHE STRING "C interface: stack size of TimerHost handler tasks, empty = default (256)")
set(STK_C_TIMER_THREADS_COUNT         ""   CACHE STRING "C interface: number of TimerHost handler tasks, empty = default (1)")
set(STK_C_BLOCKPOOL_MAX               ""   CACHE STRING "C interface: max concurrent block pools, empty = default (8)")
set(STK_C_BYTEPOOL_MAX                ""   CACHE STRING "C interface: max concurrent byte pools, empty = default (8)")
set(STK_C_MEMORY_DEFAULT_ALLOCATOR    ""   CACHE STRING "C interface: general-purpose allocator, 0 = malloc/free, 1 = deterministic allocator, empty = default (0)")
set(STK_C_SEM_VALUE_TYPE              ""   CACHE STRING "C interface: semaphore counter type (uint8_t, uint16_t, uint32_t, uint64_t), empty = default (uint16_t)")
set(STK_C_EF_VALUE_TYPE               ""   CACHE STRING "C interface: event flags word type (uint8_t, uint16_t, uint32_t, uint64_t), empty = default (uint32_t)")

# ==============================================================================
# Root of this repository, used by the branch packages (folder name of the repository is not fixed)
# ==============================================================================

set(STK_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

# ==============================================================================
# ARM Cortex-R
# ==============================================================================

set(STK_TARGET_ARM_CORTEX_R_BRANCH_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../stk-arm-cortex-r" CACHE STRING "Path to ARM Cortex-R branch path")

# ==============================================================================
# ARM Cortex-A
# ==============================================================================

set(STK_TARGET_ARM_CORTEX_A_BRANCH_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../stk-arm-cortex-a" CACHE STRING "Path to ARM Cortex-A branch path")

# ==============================================================================
# ARM TrustZone (Cortex-M)
# ==============================================================================

set(STK_TARGET_ARM_TZ_BRANCH_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../stk-arm-tz" CACHE STRING "Path to ARM TrustZone branch path")

# TrustZone needs an ARMv8-M core (RP2350 on Raspberry Pi)
set(_stk_tz OFF)
if (TARGET_CORTEX_M23 OR TARGET_CORTEX_M33 OR TARGET_CORTEX_M35P OR TARGET_CORTEX_M55 OR TARGET_CORTEX_M85)
    set(_stk_tz ON)
elseif (VENDOR_RPI AND NOT RISCV AND NOT PICO_PLATFORM MATCHES "riscv|rp2040")
    set(_stk_tz ON)
endif()

# One build produces one image, so the Secure and Non-Secure binaries need separate build folders
cmake_dependent_option(ENABLE_TRUSTZONE_SECURE     "Build the TrustZone Secure image (requires stk-arm-tz)" OFF
    "_stk_tz" OFF)
cmake_dependent_option(ENABLE_TRUSTZONE_NON_SECURE "Build the TrustZone Non-Secure image (requires stk-arm-tz)" OFF
    "_stk_tz" OFF)

# ==============================================================================
# Mixed-Criticality (MCAS) scheduling strategies
# ==============================================================================

set(STK_MCAS_BRANCH_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../stk-mcas" CACHE STRING "Path to MCAS branch path")

# ==============================================================================
# ==============================================================================

# Hide the C interface settings from the basic view of cmake-gui/ccmake unless the C interface is built
get_cmake_property(_stk_cache_vars CACHE_VARIABLES)
foreach(_var ${_stk_cache_vars})
    if (_var MATCHES "^STK_C_")
        if (BUILD_C_IFACE)
            mark_as_advanced(CLEAR ${_var})
        else()
            mark_as_advanced(FORCE ${_var})
        endif()
    endif()
endforeach()

if (VENDOR_STM32 AND VENDOR_RPI)
    message(FATAL_ERROR "stk: enable only one of VENDOR_STM32 and VENDOR_RPI")
endif()

set(STK_TZ_SECURE_STACK_SIZE    "1024" CACHE STRING "TrustZone Secure image: Secure stack size of a Non-Secure task, in words")
set(STK_TZ_NON_SECURE_TASKS_MAX "4"    CACHE STRING "TrustZone Secure image: maximum number of Non-Secure tasks")
if (NOT ENABLE_TRUSTZONE_SECURE)
    mark_as_advanced(FORCE STK_TZ_SECURE_STACK_SIZE STK_TZ_NON_SECURE_TASKS_MAX)
else()
    mark_as_advanced(CLEAR STK_TZ_SECURE_STACK_SIZE STK_TZ_NON_SECURE_TASKS_MAX)
endif()

# TrustZone flags must be the same for the STK library and the application
if (ENABLE_TRUSTZONE_SECURE AND ENABLE_TRUSTZONE_NON_SECURE)
    message(FATAL_ERROR "stk: enable only one of ENABLE_TRUSTZONE_SECURE and ENABLE_TRUSTZONE_NON_SECURE")
endif()
if (ENABLE_TRUSTZONE_SECURE OR ENABLE_TRUSTZONE_NON_SECURE)
    if (NOT EXISTS ${STK_TARGET_ARM_TZ_BRANCH_PATH}/include/arch/arm/cortex-m/stk_arch_arm-tz.h)
        message(FATAL_ERROR "stk: TrustZone package not found at STK_TARGET_ARM_TZ_BRANCH_PATH '${STK_TARGET_ARM_TZ_BRANCH_PATH}'")
    endif()
    include_directories(${STK_TARGET_ARM_TZ_BRANCH_PATH}/include)
    if (ENABLE_TRUSTZONE_SECURE)
        # note: -mcmse is set on the stk target, not globally, as the Pico SDK boot stage does not accept it
        add_compile_definitions(
            _STK_CORTEX_M_TRUSTZONE
            STK_TZ_SECURE_STACK_SIZE=${STK_TZ_SECURE_STACK_SIZE}U
            STK_TZ_NON_SECURE_TASKS_MAX=${STK_TZ_NON_SECURE_TASKS_MAX}U)
    else()
        # note: _STK_CORTEX_M_TRUSTZONE must not be defined for the Non-Secure image
        add_compile_definitions(_STK_CORTEX_M_TRUSTZONE_NON_SECURE)
    endif()
endif()

# Python3 is required
find_package(Python3 COMPONENTS Interpreter)
if (NOT Python3_FOUND)
    message(FATAL_ERROR "stk: Python3 not found, install Python3 and continue")
endif()

# Examples are linked with the library
if (BUILD_EXAMPLES AND NOT BUILD_LIB AND (WIN32 OR VENDOR_STM32 OR VENDOR_RPI OR RISCV))
    message(STATUS "BUILD_EXAMPLES requires BUILD_LIB, enabling BUILD_LIB")
    set(BUILD_LIB ON CACHE BOOL "Build Library" FORCE)
endif()

# Benchmarks are linked with the library
if (BUILD_BENCHMARK AND NOT BUILD_LIB AND VENDOR_STM32)
    message(STATUS "BUILD_BENCHMARK requires BUILD_LIB, enabling BUILD_LIB")
    set(BUILD_LIB ON CACHE BOOL "Build Library" FORCE)
endif()

# Include CTest for running tests
if (BUILD_TESTS)
    include(CTest)

	# Coverage report
    option(ENABLE_COVERAGE "enable Coverage report" OFF)
    if (ENABLE_COVERAGE)
        include(build/cmake/Coverage.cmake)
    endif()
endif()

# Compiler related
if ("${CMAKE_CXX_COMPILER_ID}" MATCHES "Clang")
    set(CLANGC TRUE)
    set(GCC TRUE)
    set(CMAKE_COMPILER_IS_GNUCC TRUE)
    set(CMAKE_COMPILER_IS_GNUCXX TRUE)
elseif ("${CMAKE_CXX_COMPILER_ID}" STREQUAL "GNU")
    set(GCC TRUE)
    set(CMAKE_COMPILER_IS_GNUCC TRUE)
    set(CMAKE_COMPILER_IS_GNUCXX TRUE)
endif()
message(STATUS "System: ${CMAKE_SYSTEM_NAME}")
message(STATUS "C compiler: ${CMAKE_C_COMPILER}")
message(STATUS "C++ compiler: ${CMAKE_CXX_COMPILER}")

# Enforce C11 standard globally
if (VENDOR_RPI)
	# Pico SDK sources need GNU dialects (e.g. "asm" keyword), let CMake choose gnu11 / gnu++11
	set(CMAKE_C_STANDARD 11)
	set(CMAKE_CXX_STANDARD 11)
    add_definitions(-DPICO_CXX_DISABLE_ALLOCATION_OVERRIDES=1 -DPICO_CMSIS_RENAME_EXCEPTIONS=0)
elseif (GCC)
	set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -std=c11")
	set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=c++11")
endif()
if (MSVC)
	set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /std:c20")
	set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /std:c++20")
    
    # Definitions
    add_definitions(-D_CRT_SECURE_NO_WARNINGS)

    # Dependencies
	link_libraries("Winmm") # for CppUTest
endif()

# Semihosting channel and exit behavior, used by the C sources of the targets (must precede add_subdirectory)
if (STK_TRACE_SEMIHOSTING AND STK_TRACE_SEMIHOSTING_DEBUG)
    message(FATAL_ERROR "stk: enable only one of STK_TRACE_SEMIHOSTING and STK_TRACE_SEMIHOSTING_DEBUG")
endif()
if (STK_TRACE_SEMIHOSTING)
    add_definitions(-DSTK_TRACE_SEMIHOSTING)
endif()
if (STK_TRACE_SEMIHOSTING_DEBUG)
    add_definitions(-DSTK_TRACE_SEMIHOSTING_DEBUG=1)
endif()
if (STK_SYSTEMRESET_ON_EXIT)
    add_definitions(-DSTK_SYSTEMRESET_ON_EXIT)
    if (VENDOR_QEMU)
        message(WARNING "stk: with STK_SYSTEMRESET_ON_EXIT a non-DEBUG program restarts on exit and QEMU does not quit")
    endif()
endif()

# Vendor specific, global
if (VENDOR_QEMU)
    # QEMU RISC-V virt machine mtime counter runs at 10 MHz
    add_definitions(-DSTK_TIMER_CLOCK_FREQUENCY=10000000U)

    # Default semihosting channel for QEMU, unless one was selected above
    if (NOT STK_TRACE_SEMIHOSTING AND NOT STK_TRACE_SEMIHOSTING_DEBUG)
        add_definitions(-DSTK_TRACE_SEMIHOSTING_DEBUG=1)
    endif()
endif()

# Output binaries path
set(LIBRARY_OUTPUT_PATH ${CMAKE_BINARY_DIR}/lib)

# Configure file folder (note: must be defined before inclusion of the projects so that they could use it)
set(_STK_DEVICE_INC)
include_directories(${CMAKE_CURRENT_BINARY_DIR}/include)

# Add projects
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/deps)
if (BUILD_LIB)
	add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/stk)
endif()
if (BUILD_EXAMPLES)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/build/example)
endif()
if (BUILD_BENCHMARK)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/build/benchmark)
endif()
if (BUILD_TESTS)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/test)
endif()
if (BUILD_RUST)
    enable_testing() # must be called at the top level for ctest to see the tests
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/interop/rust)
endif()
if (BUILD_DOC)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/build/doc)
endif()
if (BUILD_PLATFORMIO_PACKAGES)
    include(build/cmake/PioPackages.cmake)
    stk_add_pio_packages(ROOT ${CMAKE_CURRENT_SOURCE_DIR})
endif()

# Create stk_config.h
include (build/cmake/ConfigureConfig.cmake)

# Log CPU family
message(STATUS "Target CPU family: ${TARGET_CPU_FAMILY}")