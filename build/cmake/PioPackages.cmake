#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#

# Adds the target "pio_packages" which builds the PlatformIO packages of STK: the kernel (library.json) and every
# interoperability layer which has its own library.json (interop/**/library.json), see build/cmake/pio_packages.py.
#
# Usage:
#
#   include(<path>/build/cmake/PioPackages.cmake)
#   stk_add_pio_packages(ROOT <STK repository root>)
#
# Enable with -DBUILD_PLATFORMIO_PACKAGES=ON, then:
#
#   cmake -S . -B build-pio -DBUILD_PLATFORMIO_PACKAGES=ON
#   cmake --build build-pio --target pio_packages
#
# The tarballs (<name>-<version>.tar.gz) are written to <build>/pio-packages (or OUTPUT_DIR). They can be published
# with "pio pkg publish <tarball>". The target is not a part of "all" and it needs only PlatformIO Core (pio), no
# compiler or target toolchain is involved. The target is independent of BUILD_LIB / VENDOR_xxx options.
#
# At configure time the manifests are validated (they must be in sync with version.txt, see update_version.py): a
# package with a wrong version is worse than no package, therefore a mismatch fails the configuration.

set(_STK_PIO_PACKAGES_SCRIPT ${CMAKE_CURRENT_LIST_DIR}/pio_packages.py)

function(stk_add_pio_packages)
    cmake_parse_arguments(ARG "" "ROOT;OUTPUT_DIR" "" ${ARGN})

    if (NOT BUILD_PLATFORMIO_PACKAGES)
        return()
    endif()
    if (NOT ARG_ROOT)
        message(FATAL_ERROR "stk_add_pio_packages: ROOT <STK repository root> is required")
    endif()
    if (NOT ARG_OUTPUT_DIR)
        set(ARG_OUTPUT_DIR ${CMAKE_BINARY_DIR}/pio-packages)
    endif()

    find_package(Python3 COMPONENTS Interpreter)
    if (NOT Python3_FOUND)
        message(FATAL_ERROR "PlatformIO packages: BUILD_PLATFORMIO_PACKAGES requires Python3")
    endif()

    # PlatformIO Core, use -DPLATFORMIO_EXECUTABLE=<path> if it is not in PATH
    find_program(PLATFORMIO_EXECUTABLE NAMES pio platformio DOC "PlatformIO Core executable (pio)")
    if (NOT PLATFORMIO_EXECUTABLE)
        message(FATAL_ERROR "PlatformIO packages: PlatformIO Core (pio) not found. Install it (pip install platformio) "
                            "or pass -DPLATFORMIO_EXECUTABLE=<path to pio>, or disable BUILD_PLATFORMIO_PACKAGES")
    endif()

    # Validate the manifests now, so that errors are reported on configuration and not in the middle of a build
    execute_process(
        COMMAND ${Python3_EXECUTABLE} ${_STK_PIO_PACKAGES_SCRIPT} --root ${ARG_ROOT} --check
        RESULT_VARIABLE _pio_result
        OUTPUT_VARIABLE _pio_output
        ERROR_VARIABLE  _pio_error
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_STRIP_TRAILING_WHITESPACE)
    if (NOT _pio_result EQUAL 0)
        message(FATAL_ERROR "PlatformIO packages: ${_pio_error}")
    endif()
    message(STATUS "PlatformIO packages: ${_pio_output}")

    add_custom_target(pio_packages
        COMMAND ${Python3_EXECUTABLE} ${_STK_PIO_PACKAGES_SCRIPT}
                --root ${ARG_ROOT} --pio ${PLATFORMIO_EXECUTABLE} --output-dir ${ARG_OUTPUT_DIR}
        COMMENT "PlatformIO: building packages"
        USES_TERMINAL
        VERBATIM)

    message(STATUS "PlatformIO packages: build with target 'pio_packages' -> ${ARG_OUTPUT_DIR}")
endfunction()
