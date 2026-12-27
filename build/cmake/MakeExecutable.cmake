# 
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
# 
#  Source: https://github.com/SuperTinyKernel-RTOS
# 
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
# 

# Deps
list(APPEND TARGET_DEPS stk)
list(APPEND TARGET_LIBS stk)

# SEGGER SystemView tracing (must follow stk on the link line)
if (ENABLE_SEGGER_SYSVIEW AND TARGET segger)
    include_directories(${ROOT_DIR}/deps/ext/segger)
    list(APPEND TARGET_DEPS segger)
    list(APPEND TARGET_LIBS segger)
endif()

# Target
if (VENDOR_STM32)
    include(${ROOT_DIR}/deps/target/stm32/ProjectInclude.cmake)
    include(${ROOT_DIR}/deps/target/stm32/ProjectIncludeLib.cmake)
    set(LINKER_FLAGS "-Wl,-Map=${TARGET_NAME}.map")
    set(CMAKE_C_LINK_FLAGS "${CMAKE_C_LINK_FLAGS} ${LINKER_FLAGS}")
    set(CMAKE_CXX_LINK_FLAGS "${CMAKE_CXX_LINK_FLAGS} ${LINKER_FLAGS}")
    set(TARGET_BINARY ${TARGET_NAME}.elf)
elseif (VENDOR_RPI)
    include(${ROOT_DIR}/deps/target/rpi/ProjectIncludeLib.cmake)
    set(LINKER_FLAGS "-Wl,-Map=${TARGET_NAME}.map")
    set(TARGET_BINARY ${TARGET_NAME}.elf)
elseif (ARM_CORTEX_R)
    include_directories(${STK_TARGET_ARM_CORTEX_R_BRANCH_PATH}/stk/include)
    include(${STK_TARGET_ARM_CORTEX_R_BRANCH_PATH}/deps/target/arm-r/ProjectInclude.cmake)
    include(${STK_TARGET_ARM_CORTEX_R_BRANCH_PATH}/deps/target/arm-r/ProjectIncludeLib.cmake)
    set(LINKER_FLAGS "-Wl,-Map=${TARGET_NAME}.map")
    set(CMAKE_C_LINK_FLAGS "${CMAKE_C_LINK_FLAGS} ${LINKER_FLAGS}")
    set(CMAKE_CXX_LINK_FLAGS "${CMAKE_CXX_LINK_FLAGS} ${LINKER_FLAGS}")
    set(TARGET_BINARY ${TARGET_NAME}.elf)
elseif (ARM_CORTEX_A)
    include_directories(${STK_TARGET_ARM_CORTEX_A_BRANCH_PATH}/stk/include)
    include(${STK_TARGET_ARM_CORTEX_A_BRANCH_PATH}/deps/target/arm-a/ProjectInclude.cmake)
    include(${STK_TARGET_ARM_CORTEX_A_BRANCH_PATH}/deps/target/arm-a/ProjectIncludeLib.cmake)
    set(LINKER_FLAGS "-Wl,-Map=${TARGET_NAME}.map")
    set(CMAKE_C_LINK_FLAGS "${CMAKE_C_LINK_FLAGS} ${LINKER_FLAGS}")
    set(CMAKE_CXX_LINK_FLAGS "${CMAKE_CXX_LINK_FLAGS} ${LINKER_FLAGS}")
    set(TARGET_BINARY ${TARGET_NAME}.elf)
elseif (RISCV)
    include(${ROOT_DIR}/deps/target/risc-v/ProjectInclude.cmake)
    include(${ROOT_DIR}/deps/target/risc-v/ProjectIncludeLib.cmake)
    set(LINKER_FLAGS "-Wl,-Map=${TARGET_NAME}.map")
    set(CMAKE_C_LINK_FLAGS "${CMAKE_C_LINK_FLAGS} ${LINKER_FLAGS}")
    set(CMAKE_CXX_LINK_FLAGS "${CMAKE_CXX_LINK_FLAGS} ${LINKER_FLAGS}")
    set(TARGET_BINARY ${TARGET_NAME}.elf)
else()
    set(TARGET_BINARY ${TARGET_NAME})
endif()

# Make target
add_executable(${TARGET_BINARY} ${TEST_SRC})
include(${ROOT_DIR}/deps/target/PostBuild.cmake)

# Link deps
add_dependencies(${TARGET_BINARY} ${TARGET_DEPS})
target_link_libraries(${TARGET_BINARY} ${TARGET_LIBS})

# Tests
if (BUILD_TESTS)
    # Add into tests
    add_test(NAME ${TARGET_BINARY} COMMAND ${TARGET_NAME})

    # Coverage report
    if (ENABLE_COVERAGE AND GCC AND NOT CMAKE_CROSSCOMPILING)
        target_add_coverage_compiler_options(${TARGET_BINARY})
        target_add_coverage_linker_options(${TARGET_BINARY})
    endif()
endif()

# Define a custom build target for flashing
if (VENDOR_STM32)
    add_custom_target(flash-${TARGET_BINARY}
        COMMAND ${Python3_EXECUTABLE} "${ROOT_DIR}/build/scripts/flash_stm32.py"
                $<TARGET_FILE:${TARGET_BINARY}>
                --jlink "C:/Program Files (x86)/SEGGER/JLink/JLink.exe"
        DEPENDS ${TARGET_BINARY}
        COMMENT "Flashing ${TARGET_BINARY} to the STM32 board..."
        WORKING_DIRECTORY "${ROOT_DIR}"
    )
elseif (VENDOR_RPI)
    set(_openocd_default_target "target/rp2350.cfg")
    if (PICO_PLATFORM STREQUAL "rp2040")
        set(_openocd_default_target "target/rp2040.cfg")
    endif()

    set(OPENOCD_INTERFACE "interface/cmsis-dap.cfg" CACHE STRING "OpenOCD interface config for RPI target")
    set(OPENOCD_TARGET "${_openocd_default_target}" CACHE STRING "OpenOCD target config for RPI target")
    set(OPENOCD_ADAPTER_SPEED "5000" CACHE STRING "OpenOCD SWD adapter speed in kHz")

    find_program(OPENOCD_EXECUTABLE
        NAMES openocd openocd.exe
        HINTS
            "$ENV{OPENOCD_PATH}"
            "$ENV{ProgramFiles}/OpenOCD/bin"
            "$ENV{ProgramFiles\(x86\)}/OpenOCD/bin"
            "C:/Program Files/OpenOCD/bin"
            "C:/openocd/bin"
            "/usr/local/bin"
            "/usr/bin"
    )

    if (OPENOCD_EXECUTABLE)
        add_custom_target(flash-${TARGET_BINARY}
            COMMAND ${OPENOCD_EXECUTABLE}
                    -f "${OPENOCD_INTERFACE}"
                    -f "${OPENOCD_TARGET}"
                    -c "adapter speed ${OPENOCD_ADAPTER_SPEED}"
                    -c "program $<TARGET_FILE:${TARGET_BINARY}> verify reset exit"
            DEPENDS ${TARGET_BINARY}
            USES_TERMINAL
            COMMENT "Flashing ${TARGET_BINARY} to the RPI board (${PICO_BOARD} / ${PICO_PLATFORM}) via OpenOCD..."
            WORKING_DIRECTORY "${ROOT_DIR}"
        )
        message(STATUS "OpenOCD: added target 'flash-${TARGET_BINARY}' using ${OPENOCD_EXECUTABLE} (${OPENOCD_INTERFACE}, ${OPENOCD_TARGET})")
    else()
        message(STATUS "OpenOCD: skipping target 'flash-${TARGET_BINARY}': openocd executable not found (set OPENOCD_EXECUTABLE or OPENOCD_PATH)")
    endif()
endif()

# Define a custom build target for running a Cortex-M7 binary in QEMU with semihosting
# note: QEMU (also qemu-system-gnuarmeclipse) has no STM32F7 model, the only Cortex-M7 machine is Arm MPS2-AN500, which has a different
#       memory map and no STM32 peripherals: the binary must be built with -DSTK_QEMU_MPS2=ON (see deps/target/stm32/ProjectInclude.cmake)
if (VENDOR_STM32 AND TARGET_CORTEX_M7)
    if (STK_QEMU_MPS2)
        find_program(QEMU_SYSTEM_ARM_EXECUTABLE
            NAMES qemu-system-arm qemu-system-arm.exe
            HINTS
                "$ENV{QEMU_ARM_PATH}"
                "/usr/local/bin"
        )
        if (QEMU_SYSTEM_ARM_EXECUTABLE)
            add_custom_target(qemu-${TARGET_BINARY}
                COMMAND ${QEMU_SYSTEM_ARM_EXECUTABLE}
                        -machine mps2-an500
                        -cpu cortex-m7
                        -nographic
                        -semihosting-config enable=on,target=native
                        -kernel $<TARGET_FILE:${TARGET_BINARY}>
                DEPENDS ${TARGET_BINARY}
                USES_TERMINAL
                COMMENT "Running ${TARGET_BINARY} in QEMU (mps2-an500 / cortex-m7)..."
                WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
            )
            message(STATUS "QEMU: added target 'qemu-${TARGET_BINARY}' using ${QEMU_SYSTEM_ARM_EXECUTABLE} (-machine mps2-an500, -cpu cortex-m7)")
        else()
            message(STATUS "QEMU: skipping target 'qemu-${TARGET_BINARY}': qemu-system-arm not found (set QEMU_ARM_PATH)")
        endif()
    else()
        message(STATUS "QEMU: skipping target 'qemu-${TARGET_BINARY}': Cortex-M7 runs in QEMU on machine mps2-an500, configure with -DSTK_QEMU_MPS2=ON")
    endif()
endif()

# Define a custom build target for running in QEMU with semihosting
if (VENDOR_STM32 AND NOT TARGET_CORTEX_M7)
    # Map Cortex-M target family to QEMU board and MCU defaults
    set(_qemu_default_board "")
    set(_qemu_default_mcu "")

    if (TARGET_CORTEX_M0)
        set(_qemu_default_board "STM32F0-Discovery")
        set(_qemu_default_mcu "STM32F051R8")
    elseif (TARGET_CORTEX_M3)
        set(_qemu_default_board "NUCLEO-F103RB")
        set(_qemu_default_mcu "STM32F103RB")
    elseif (TARGET_CORTEX_M4)
        set(_qemu_default_board "STM32F4-Discovery")
        set(_qemu_default_mcu "STM32F407VG")
    endif()

    set(_qemu_target_key "${_qemu_default_board}|${_qemu_default_mcu}")
    if (NOT DEFINED _qemu_last_target_key OR NOT "${_qemu_last_target_key}" STREQUAL "${_qemu_target_key}")
        set(QEMU_STM32_BOARD "${_qemu_default_board}" CACHE STRING "QEMU board name for STM32 targets" FORCE)
        set(QEMU_STM32_MCU "${_qemu_default_mcu}" CACHE STRING "QEMU MCU name for STM32 targets" FORCE)
        set(_qemu_last_target_key "${_qemu_target_key}" CACHE INTERNAL "Last target key used for QEMU defaults")
    endif()

    find_program(QEMU_ARM_EXECUTABLE
        NAMES qemu-system-gnuarmeclipse qemu-system-gnuarmeclipse.exe
        HINTS
            "$ENV{QEMU_ARM_PATH}"
            "/usr/local/bin"
    )

    # Optionally download xPack QEMU if qemu-system-gnuarmeclipse is not installed
    # note: 8.2.6-1 is pinned as it ships qemu-system-gnuarmeclipse (STM32 boards), 9.x does not
    if (QEMU_ARM_DOWNLOAD AND NOT QEMU_ARM_EXECUTABLE)
        set(_xpack_ver "8.2.6-1")
        set(_xpack_ext "tar.gz")
        set(_xpack_host "")
        set(_xpack_sha256 "")

        # note: the darwin-arm64 archive has no qemu-system-gnuarmeclipse, Apple Silicon runs darwin-x64 with Rosetta 2
        if (CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
            set(_xpack_host "darwin-x64")
            set(_xpack_sha256 "3f3a5e5de6e53096df083da3cb59b276d02154401913afe8576a4c169310de3c")
        elseif (CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
            set(_xpack_host "win32-x64")
            set(_xpack_ext "zip")
            set(_xpack_sha256 "ac08e5c258652ab8dd959ecc8a7ef94e29b2bc8232548bc32572358d453bfab0")
        elseif (CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
            if (CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
                set(_xpack_host "linux-x64")
                set(_xpack_sha256 "cda4027bba825d7974a047e8c02bcbc263f39ea91ac34e4955fe0de8c5d509f7")
            elseif (CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
                set(_xpack_host "linux-arm64")
                set(_xpack_sha256 "e1f437379fe4acbbed11417ed991bfc504714c468cc61ea2291ca3d045a5e699")
            elseif (CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^armv[78]")
                set(_xpack_host "linux-arm")
                set(_xpack_sha256 "d06182dcc1fec359a4b90aeca37c48f5f0882fdd83351cb8eea7caa25a63a5e0")
            endif()
        endif()

        if (_xpack_host)
            set(_xpack_name "xpack-qemu-arm-${_xpack_ver}")
            set(_xpack_dir "${CMAKE_BINARY_DIR}/_qemu")
            set(_xpack_archive "${_xpack_dir}/${_xpack_name}-${_xpack_host}.${_xpack_ext}")
            set(_xpack_exe "${_xpack_dir}/${_xpack_name}/bin/qemu-system-gnuarmeclipse")
            if (CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
                set(_xpack_exe "${_xpack_exe}.exe")
            endif()

            if (NOT EXISTS "${_xpack_exe}")
                message(STATUS "QEMU: downloading ${_xpack_name} (${_xpack_host})...")
                file(DOWNLOAD
                    "https://github.com/xpack-dev-tools/qemu-arm-xpack/releases/download/v${_xpack_ver}/${_xpack_name}-${_xpack_host}.${_xpack_ext}"
                    "${_xpack_archive}"
                    EXPECTED_HASH SHA256=${_xpack_sha256}
                    STATUS _xpack_status
                )
                list(GET _xpack_status 0 _xpack_error)
                if (_xpack_error)
                    file(REMOVE "${_xpack_archive}")
                    message(WARNING "QEMU: download failed: ${_xpack_status}")
                else()
                    # extract aside and rename, so that an interrupted run can't leave a partial installation
                    file(REMOVE_RECURSE "${_xpack_dir}/tmp" "${_xpack_dir}/${_xpack_name}")
                    file(MAKE_DIRECTORY "${_xpack_dir}/tmp")
                    execute_process(
                        COMMAND ${CMAKE_COMMAND} -E tar xf "${_xpack_archive}"
                        WORKING_DIRECTORY "${_xpack_dir}/tmp"
                        RESULT_VARIABLE _xpack_error
                    )
                    if (_xpack_error)
                        message(WARNING "QEMU: extraction failed: ${_xpack_error}")
                    else()
                        file(RENAME "${_xpack_dir}/tmp/${_xpack_name}" "${_xpack_dir}/${_xpack_name}")
                    endif()
                endif()
            endif()

            if (EXISTS "${_xpack_exe}")
                set(QEMU_ARM_EXECUTABLE "${_xpack_exe}" CACHE FILEPATH "QEMU executable for STM32 targets" FORCE)
            endif()
        else()
            message(WARNING "QEMU: no xPack download for host ${CMAKE_HOST_SYSTEM_NAME}/${CMAKE_HOST_SYSTEM_PROCESSOR}")
        endif()
    endif()

    # The board window is hidden unless QEMU_SHOW_GUI is ON (requires a desktop session)
    set(_qemu_display_args --nographic)
    if (QEMU_SHOW_GUI)
        set(_qemu_display_args "")
    endif()

    if (QEMU_ARM_EXECUTABLE AND QEMU_STM32_BOARD AND QEMU_STM32_MCU)
        add_custom_target(qemu-${TARGET_BINARY}
            COMMAND ${QEMU_ARM_EXECUTABLE}
                    --board ${QEMU_STM32_BOARD}
                    --mcu ${QEMU_STM32_MCU}
                    ${_qemu_display_args}
                    --semihosting-config enable=on,target=native
                    --image $<TARGET_FILE:${TARGET_BINARY}>
            DEPENDS ${TARGET_BINARY}
            USES_TERMINAL
            COMMENT "Running ${TARGET_BINARY} in QEMU (${QEMU_STM32_BOARD} / ${QEMU_STM32_MCU})..."
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        )
        message(STATUS "QEMU: added target 'qemu-${TARGET_BINARY}' using ${QEMU_ARM_EXECUTABLE} (--board ${QEMU_STM32_BOARD}, --mcu ${QEMU_STM32_MCU})")
    elseif (NOT QEMU_ARM_EXECUTABLE)
        message(STATUS "QEMU: skipping target 'qemu-${TARGET_BINARY}': QEMU executable not found (set QEMU_ARM_EXECUTABLE, QEMU_ARM_PATH or QEMU_ARM_DOWNLOAD=ON)")
    else()
        message(STATUS "QEMU: skipping target 'qemu-${TARGET_BINARY}': QEMU_STM32_BOARD or QEMU_STM32_MCU is not set")
    endif()
endif()

# Define a custom build target for running a Cortex-R82 (Armv8-R AArch64) binary in the Arm FVP with semihosting
# note: QEMU does not model Cortex-R82. FVP_BaseR_AEMv8R is a free "Arm Architecture Models" download (Arm Developer),
#       set FVP_BASER_EXECUTABLE or FVP_PATH. Model parameters differ between FVP versions, add to
#       STK_FVP_EXTRA_ARGS what your version needs (e.g. -C parameters which enable semihosting and quit on exit).
if (ARM_CORTEX_R AND TARGET_CORTEX_R82)
    find_program(FVP_BASER_EXECUTABLE
        NAMES FVP_BaseR_AEMv8R FVP_BaseR_AEMv8R.exe
        HINTS
            "$ENV{FVP_PATH}"
            "/opt/arm/fvp"
    )
    set(STK_FVP_EXTRA_ARGS "" CACHE STRING "Additional command line arguments of FVP_BaseR_AEMv8R")

    if (FVP_BASER_EXECUTABLE)
        separate_arguments(_fvp_extra_args UNIX_COMMAND "${STK_FVP_EXTRA_ARGS}")
        add_custom_target(fvp-${TARGET_BINARY}
            COMMAND ${FVP_BASER_EXECUTABLE}
                    -C cluster0.NUM_CORES=1
                    -C cluster0.has_aarch64=1
                    -C bp.refcounter.non_arch_start_at_default=1
                    #-C bp.vis.disable_visualisation=1
                    -C bp.terminal_0.mode=raw 
                    -C bp.terminal_0.start_telnet=0 
                    -C semihosting-enable=1 
                    -C bp.pl011_uart0.out_file=-
                    ${_fvp_extra_args}
                    --application $<TARGET_FILE:${TARGET_BINARY}>
            DEPENDS ${TARGET_BINARY}
            USES_TERMINAL
            COMMENT "Running ${TARGET_BINARY} in the Arm FVP (${STK_ARM_R_BOARD})..."
        )
    else()
        message(STATUS "FVP: skipping target 'fvp-${TARGET_BINARY}': FVP_BaseR_AEMv8R not found (set FVP_BASER_EXECUTABLE or FVP_PATH)")
    endif()
endif()

# Define a custom build target for running a Cortex-R binary in QEMU with semihosting
if (ARM_CORTEX_R AND NOT TARGET_CORTEX_R82)
    if (STK_ARM_R_BOARD STREQUAL "mps3-an536")
        set(_qemu_r_args -M mps3-an536)                  # QEMU 9.0 or newer
    else()
        set(_qemu_r_args -M realview-pb-a8 -cpu cortex-r5f)
    endif()

    find_program(QEMU_ARM_R_EXECUTABLE
        NAMES qemu-system-arm qemu-system-arm.exe
        HINTS
            "$ENV{QEMU_ARM_PATH}"
            "/usr/local/bin"
    )

    if (QEMU_ARM_R_EXECUTABLE)
        add_custom_target(qemu-${TARGET_BINARY}
            COMMAND ${QEMU_ARM_R_EXECUTABLE} ${_qemu_r_args}
                    -display none 
                    -monitor none 
                    -serial null
                    -semihosting-config enable=on,target=native,userspace=on
                    -kernel $<TARGET_FILE:${TARGET_BINARY}>
            DEPENDS ${TARGET_BINARY}
            USES_TERMINAL
            COMMENT "Running ${TARGET_BINARY} in QEMU (${STK_ARM_R_BOARD})..."
        )
    else()
        message(STATUS "QEMU: skipping target 'qemu-${TARGET_BINARY}': qemu-system-arm not found (set QEMU_ARM_R_EXECUTABLE or QEMU_ARM_PATH)")
    endif()
endif()

# Define a custom build target for running a Cortex-A binary in QEMU with semihosting
if (ARM_CORTEX_A AND (STK_ARM_A_BOARD STREQUAL "virt" OR STK_ARM_A_BOARD STREQUAL "realview-pb-a8"))
    if (STK_ARM_A_BOARD STREQUAL "virt")
        # -cpu: cortex-a15 (default), cortex-a7. Set STK_QEMU_VIRT_CPU to change, STK_QEMU_VIRT_EXTRA for more
        # machine options, e.g. "virtualization=on" to enter the image in Hyp mode
        if (NOT STK_QEMU_VIRT_CPU)
            if (TARGET_CORTEX_A7)
                set(STK_QEMU_VIRT_CPU cortex-a7)
            elseif (TARGET_CORTEX_A53)
                set(STK_QEMU_VIRT_CPU max)      # QEMU has no 32-bit Cortex-A53 model, "max" is an ARMv8-A core
            else()
                set(STK_QEMU_VIRT_CPU cortex-a15)
            endif()
        endif()
        if (STK_QEMU_VIRT_EXTRA)
            set(_qemu_a_args -M virt,${STK_QEMU_VIRT_EXTRA} -cpu ${STK_QEMU_VIRT_CPU})
        else()
            set(_qemu_a_args -M virt -cpu ${STK_QEMU_VIRT_CPU})
        endif()
    else()
        set(_qemu_a_args -M realview-pb-a8 -cpu cortex-a8)
    endif()

    if (AARCH64)
        # AArch64 images run on the 64-bit QEMU, "virt" machine only; Cortex-A53 by default
        if (NOT STK_QEMU_VIRT_CPU_A64)
            set(STK_QEMU_VIRT_CPU_A64 cortex-a53)
        endif()
        if (TARGET_CORTEX_A55)
            set(STK_QEMU_VIRT_CPU_A64 cortex-a55)
        elseif (TARGET_CORTEX_A57)
            set(STK_QEMU_VIRT_CPU_A64 cortex-a57)
        elseif (TARGET_CORTEX_A72)
            set(STK_QEMU_VIRT_CPU_A64 cortex-a72)
        elseif (TARGET_CORTEX_A76)
            set(STK_QEMU_VIRT_CPU_A64 cortex-a76)
        endif()
        if (STK_QEMU_VIRT_EXTRA)
            set(_qemu_a_args -M virt,${STK_QEMU_VIRT_EXTRA} -cpu ${STK_QEMU_VIRT_CPU_A64})
        else()
            set(_qemu_a_args -M virt -cpu ${STK_QEMU_VIRT_CPU_A64})
        endif()
        set(_qemu_a_names qemu-system-aarch64 qemu-system-aarch64.exe)
    else()
        set(_qemu_a_names qemu-system-arm qemu-system-arm.exe)
    endif()

    find_program(QEMU_ARM_A_EXECUTABLE
        NAMES ${_qemu_a_names}
        HINTS
            "$ENV{QEMU_ARM_PATH}"
            "/usr/local/bin"
    )

    if (QEMU_ARM_A_EXECUTABLE)
        add_custom_target(qemu-${TARGET_BINARY}
            COMMAND ${QEMU_ARM_A_EXECUTABLE} ${_qemu_a_args}
                    -display none
                    -monitor none
                    -serial null
                    -semihosting-config enable=on,target=native,userspace=on
                    -kernel $<TARGET_FILE:${TARGET_BINARY}>
            DEPENDS ${TARGET_BINARY}
            USES_TERMINAL
            COMMENT "Running ${TARGET_BINARY} in QEMU (${STK_ARM_A_BOARD})..."
        )
    else()
        message(STATUS "QEMU: skipping target 'qemu-${TARGET_BINARY}': qemu-system-arm not found (set QEMU_ARM_A_EXECUTABLE or QEMU_ARM_PATH)")
    endif()
endif()

# Define a custom build target for running a RISC-V binary in QEMU with semihosting
if (RISCV)
    set(_qemu_riscv_args -M virt)

    if (TARGET_RV64I)
        set(_qemu_riscv_names qemu-system-riscv64 qemu-system-riscv64.exe)
        set(_qemu_riscv_board_desc "virt (rv64)")
        list(APPEND _qemu_riscv_args -cpu rv64)
    else()
        set(_qemu_riscv_names qemu-system-riscv32 qemu-system-riscv32.exe)
        set(_qemu_riscv_board_desc "virt (rv32)")
        list(APPEND _qemu_riscv_args -cpu rv32)
    endif()
    
    # RTOS/firmware boots directly in M-mode instead of via OpenSBI:
    list(APPEND _qemu_riscv_args -bios none)

    find_program(QEMU_RISCV_EXECUTABLE
        NAMES ${_qemu_riscv_names}
        HINTS
            "$ENV{QEMU_RISCV_PATH}"
            "/usr/local/bin"
    )

    if (QEMU_RISCV_EXECUTABLE)
        add_custom_target(qemu-${TARGET_BINARY}
            COMMAND ${QEMU_RISCV_EXECUTABLE} ${_qemu_riscv_args}
                    -display none
                    -monitor none
                    -serial null
                    -semihosting
                    -device loader,file=$<TARGET_FILE:${TARGET_BINARY}>,cpu-num=0                    
            DEPENDS ${TARGET_BINARY}
            USES_TERMINAL
            COMMENT "Running ${TARGET_BINARY} in QEMU (${_qemu_riscv_board_desc})..."
        )
    else()
        list(GET _qemu_riscv_names 0 _qemu_primary_name)
        message(STATUS "QEMU: skipping target 'qemu-${TARGET_BINARY}': ${_qemu_primary_name} not found (set QEMU_RISCV_EXECUTABLE, QEMU_RISCV_PATH)")
    endif()
endif()

install(TARGETS ${TARGET_BINARY} DESTINATION ${LIBRARY_OUTPUT_PATH})