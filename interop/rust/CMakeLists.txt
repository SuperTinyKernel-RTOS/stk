#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#

# Builds and tests the Rust examples (-DBUILD_RUST=ON). Cargo does the building, including STK itself
# (see build.rs), so the STK library and configuration of this CMake build are not used.

set(STK_RUST_PROFILE "release" CACHE STRING "Cargo profile of the Rust examples: release or dev")
set_property(CACHE STK_RUST_PROFILE PROPERTY STRINGS release dev)
set(STK_RUST_CARGO_ARGS "" CACHE STRING "Extra arguments of 'cargo build'")
set(STK_RUST_CMSIS_DIR "${PROJECT_SOURCE_DIR}/deps/ext/stm32/cmsis-core/Include" CACHE PATH
    "CMSIS core headers for the MPS2 examples")

find_program(CARGO_EXECUTABLE NAMES cargo HINTS "$ENV{CARGO_HOME}/bin" "$ENV{HOME}/.cargo/bin" "$ENV{USERPROFILE}/.cargo/bin")
if (NOT CARGO_EXECUTABLE)
    message(FATAL_ERROR "stk: BUILD_RUST requires cargo, install Rust (https://rustup.rs) or set CARGO_EXECUTABLE")
endif()

# QEMU: same variables and search hints as the C++ targets (see build/cmake/MakeExecutable.cmake)
include(${PROJECT_SOURCE_DIR}/build/cmake/QemuDownload.cmake)
foreach (_pair "QEMU_ARM_EXECUTABLE;qemu-system-gnuarmeclipse" "QEMU_SYSTEM_ARM_EXECUTABLE;qemu-system-arm")
    list(GET _pair 0 _var)
    list(GET _pair 1 _exe)
    find_program(${_var} NAMES ${_exe} ${_exe}.exe HINTS "$ENV{QEMU_ARM_PATH}")
    if (QEMU_ARM_DOWNLOAD AND NOT ${_var})
        stk_download_qemu(arm 8.2.6-1 ${_exe} ${_var})
    endif()
endforeach()

separate_arguments(_cargo_args NATIVE_COMMAND "${STK_RUST_CARGO_ARGS}")
if (STK_RUST_PROFILE STREQUAL "release")
    list(APPEND _cargo_args --release)
    set(_profile_dir release)
else()
    set(_profile_dir debug)
endif()

set(_display --nographic)
if (QEMU_SHOW_GUI)
    set(_display "")
endif()

# stk_add_rust_example(<name> DIR <folder in examples/> BIN <binary> TRIPLE <rust target>
#                      MACHINE <discovery | mps2 | mps2-amp> [TEST] [ENV <cmake -E env args>] [FEATURES <list>] [OPTIONS <cargo args>])
function(stk_add_rust_example name)
    cmake_parse_arguments(A "TEST" "DIR;BIN;TRIPLE;MACHINE" "ENV;FEATURES;OPTIONS" ${ARGN})

    set(_target_dir ${CMAKE_CURRENT_BINARY_DIR}/${name})
    set(_elf ${_target_dir}/${A_TRIPLE}/${_profile_dir}/${A_BIN})
    set(_features)
    if (A_FEATURES)
        set(_features --features ${A_FEATURES})
    endif()

    # compile the C++ sources with the compiler of the CMake toolchain, if that is an Arm cross compiler
    set(_env ${A_ENV})
    if (CMAKE_CXX_COMPILER MATCHES "arm-none-eabi-g")
        string(REPLACE "-" "_" _suffix ${A_TRIPLE})
        list(APPEND _env CXX_${_suffix}=${CMAKE_CXX_COMPILER} AR_${_suffix}=${CMAKE_AR})
    endif()

    # always run cargo, it knows what is out of date; it must start in the example to see .cargo/config.toml
    add_custom_target(${name} ALL
        COMMAND ${CMAKE_COMMAND} -E env ${_env}
                ${CARGO_EXECUTABLE} build --target ${A_TRIPLE} --target-dir ${_target_dir} ${_features} ${A_OPTIONS} ${_cargo_args}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/examples/${A_DIR}
        USES_TERMINAL
        VERBATIM
    )

    set(_run)
    if (A_MACHINE STREQUAL "discovery" AND QEMU_ARM_EXECUTABLE)
        set(_run ${QEMU_ARM_EXECUTABLE} --board STM32F4-Discovery --mcu STM32F407VG ${_display}
                 --semihosting-config enable=on,target=native --image ${_elf})
    elseif (A_MACHINE STREQUAL "mps2" AND QEMU_SYSTEM_ARM_EXECUTABLE)
        set(_run ${QEMU_SYSTEM_ARM_EXECUTABLE} -machine mps2-an385 -cpu cortex-m3 -nographic
                 -semihosting-config enable=on,target=native -kernel ${_elf})
    elseif (A_MACHINE STREQUAL "mps2-amp" AND QEMU_SYSTEM_ARM_EXECUTABLE)
        set(_run ${QEMU_SYSTEM_ARM_EXECUTABLE} -machine mps2-an521 -nographic
                 -semihosting-config enable=on,target=native -kernel ${_elf})
    elseif (A_MACHINE)
        message(STATUS "stk: Rust: no QEMU for '${name}', it is built only (set QEMU_ARM_PATH or QEMU_ARM_DOWNLOAD=ON)")
    endif()

    if (_run)
        add_custom_target(qemu-${name} COMMAND ${_run} USES_TERMINAL VERBATIM)
        add_dependencies(qemu-${name} ${name})
        if (A_TEST)
            add_test(NAME ${name} COMMAND ${_run})
            set_tests_properties(${name} PROPERTIES TIMEOUT 120)
        endif()
    endif()
endfunction()

# STM32F4-Discovery: the examples name their headers in .cargo/config.toml
set(_board_env --unset=STK_INCLUDE_DIRS --unset=STK_CONFIG_DIR)
if (EXISTS "${PROJECT_SOURCE_DIR}/deps/ext/stm32/f4/cmsis-device/Include/stm32f4xx.h")
    # the board (hard-float)
    stk_add_rust_example(rust-blinky-stm32f4 DIR blinky-stm32f4-discovery BIN stk-blinky-stm32f4-discovery
        TRIPLE thumbv7em-none-eabihf ENV ${_board_env})
    stk_add_rust_example(rust-selftest-stm32f4 DIR selftest-stm32f4-discovery BIN stk-selftest-stm32f4-discovery
        TRIPLE thumbv7em-none-eabihf ENV ${_board_env})

    # the emulated board has no FPU
    stk_add_rust_example(rust-blinky-stm32f4-emu DIR blinky-stm32f4-discovery BIN stk-blinky-stm32f4-discovery
        TRIPLE thumbv7em-none-eabi MACHINE discovery ENV ${_board_env})
    stk_add_rust_example(rust-selftest-stm32f4-emu DIR selftest-stm32f4-discovery BIN stk-selftest-stm32f4-discovery
        TRIPLE thumbv7em-none-eabi MACHINE discovery ENV ${_board_env} FEATURES qemu TEST)
else()
    message(WARNING "stk: skipping the Rust STM32F4-Discovery examples, fetch the headers: "
                    "python3 deps/scripts/fetch_deps.py stm32-f4")
endif()

# Arm MPS2-AN385 (Cortex-M3), QEMU only
if (EXISTS "${STK_RUST_CMSIS_DIR}/core_cm3.h")
    set(_mps2_env STK_INCLUDE_DIRS=${STK_RUST_CMSIS_DIR} --unset=STK_CONFIG_DIR)
    stk_add_rust_example(rust-selftest-mps2 DIR qemu-mps2 BIN stk-qemu-mps2
        TRIPLE thumbv7m-none-eabi MACHINE mps2 ENV ${_mps2_env} TEST)
    stk_add_rust_example(rust-selftest-mps2-external-tick DIR qemu-mps2-external-tick BIN stk-qemu-mps2-external-tick
        TRIPLE thumbv7m-none-eabi MACHINE mps2 ENV ${_mps2_env} TEST)
    # run-time weights and time slices: with preemption thresholds, fixed priorities and weighted round-robin
    stk_add_rust_example(rust-priority-mps2 DIR qemu-mps2-priority BIN stk-qemu-mps2-priority
        TRIPLE thumbv7m-none-eabi MACHINE mps2 ENV ${_mps2_env} TEST)
    stk_add_rust_example(rust-priority-mps2-fp32 DIR qemu-mps2-priority BIN stk-qemu-mps2-priority
        TRIPLE thumbv7m-none-eabi MACHINE mps2 ENV ${_mps2_env} STK_STRATEGY=fp32
        OPTIONS --no-default-features TEST)
    stk_add_rust_example(rust-priority-mps2-swrr DIR qemu-mps2-priority BIN stk-qemu-mps2-priority
        TRIPLE thumbv7m-none-eabi MACHINE mps2 ENV ${_mps2_env} STK_STRATEGY=swrr
        OPTIONS --no-default-features TEST)
    # MPU: unprivileged tasks, per-task regions, stack guard and the faults they raise
    stk_add_rust_example(rust-mpu-mps2 DIR qemu-mps2-mpu BIN stk-qemu-mps2-mpu
        TRIPLE thumbv7m-none-eabi MACHINE mps2 ENV ${_mps2_env} TEST)
    # two cores (Cortex-M33), each with its own kernel
    stk_add_rust_example(rust-amp-mps2 DIR qemu-mps2-amp BIN stk-qemu-mps2-amp
        TRIPLE thumbv8m.main-none-eabi MACHINE mps2-amp ENV ${_mps2_env} TEST)
    # hard real-time: rate-monotonic with schedulability analysis, and earliest deadline first
    stk_add_rust_example(rust-hrt-mps2 DIR qemu-mps2-hrt BIN stk-qemu-mps2-hrt
        TRIPLE thumbv7m-none-eabi MACHINE mps2 ENV ${_mps2_env} TEST)
    stk_add_rust_example(rust-hrt-mps2-edf DIR qemu-mps2-hrt BIN stk-qemu-mps2-hrt
        TRIPLE thumbv7m-none-eabi MACHINE mps2 ENV ${_mps2_env} STK_STRATEGY=edf TEST)
else()
    message(WARNING "stk: skipping the Rust MPS2 self-tests, set STK_RUST_CMSIS_DIR to the CMSIS core headers")
endif()
