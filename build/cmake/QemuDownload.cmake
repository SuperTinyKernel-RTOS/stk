#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#

# Downloads the xPack QEMU package into <build>/_qemu and stores the path of exe_name in out_var.
#   arch   : "arm" or "riscv"
#   version: xPack release, a new one needs its checksums below
# note: Arm 8.2.6-1 ships qemu-system-gnuarmeclipse (STM32 boards), 9.x does not. 9.x has no 32-bit Arm Linux build.
function(stk_download_qemu arch version exe_name out_var)
    set(_xpack_ver "${version}")
    set(_xpack_ext "tar.gz")
    set(_xpack_host "")

    # note: the darwin-arm64 archive of QEMU Arm 8.2.6 has no qemu-system-gnuarmeclipse, Apple Silicon runs darwin-x64 with Rosetta 2
    if (CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
        set(_xpack_host "darwin-x64")
        set(_sha_arm_8.2.6-1   "3f3a5e5de6e53096df083da3cb59b276d02154401913afe8576a4c169310de3c")
        set(_sha_arm_9.2.4-1   "c8be02219b4328624f696942aff8d6d5b98dbf07c6f2eb61adca12b7a120a140")
        set(_sha_riscv_9.2.4-1 "138554dd3c18d0663deec33a548a3ea73387d3b46382049f03bbc397cbdfba00")
    elseif (CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
        set(_xpack_ext "zip")
        set(_xpack_host "win32-x64")
        set(_sha_arm_8.2.6-1   "ac08e5c258652ab8dd959ecc8a7ef94e29b2bc8232548bc32572358d453bfab0")
        set(_sha_arm_9.2.4-1   "f029d6549fabe5b0ddce07921832bb97a20f56d54b63c8f4d3d5e82c3c8eae33")
        set(_sha_riscv_9.2.4-1 "05df8a50c2109605c7ab382667aa4680d41cb262383053e5bb07d29de616eb1f")
    elseif (CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        if (CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
            set(_xpack_host "linux-x64")
            set(_sha_arm_8.2.6-1   "cda4027bba825d7974a047e8c02bcbc263f39ea91ac34e4955fe0de8c5d509f7")
            set(_sha_arm_9.2.4-1   "203dc2c71e25fcf97b95181328e9b888cc8092ff404bffd4d267b9defabcb698")
            set(_sha_riscv_9.2.4-1 "7cd69277dcf32bb024351ea225d549577713302cc5141444bad12836d5967b8c")
        elseif (CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
            set(_xpack_host "linux-arm64")
            set(_sha_arm_8.2.6-1   "e1f437379fe4acbbed11417ed991bfc504714c468cc61ea2291ca3d045a5e699")
            set(_sha_arm_9.2.4-1   "50fc7ccace24982bcf964a1b5286a05b63f185421f5e1018fb6cbaf78b42277b")
            set(_sha_riscv_9.2.4-1 "b90f76ebff7ecfa50e77c61a750534bdd0eb41deb793c0253fb3f583002a4aed")
        elseif (CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^armv[78]")
            set(_xpack_host "linux-arm")
            set(_sha_arm_8.2.6-1   "d06182dcc1fec359a4b90aeca37c48f5f0882fdd83351cb8eea7caa25a63a5e0")
        endif()
    endif()

    set(_xpack_sha256 "${_sha_${arch}_${version}}")
    if (NOT _xpack_sha256)
        set(_xpack_host "")
    endif()

    if (_xpack_host)
        set(_xpack_name "xpack-qemu-${arch}-${_xpack_ver}")
        set(_xpack_dir "${CMAKE_BINARY_DIR}/_qemu")
        set(_xpack_archive "${_xpack_dir}/${_xpack_name}-${_xpack_host}.${_xpack_ext}")
        set(_xpack_exe "${_xpack_dir}/${_xpack_name}/bin/${exe_name}")
        if (CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
            set(_xpack_exe "${_xpack_exe}.exe")
        endif()

        if (NOT EXISTS "${_xpack_exe}")
            message(STATUS "QEMU: downloading ${_xpack_name} (${_xpack_host})...")
            file(DOWNLOAD
                "https://github.com/xpack-dev-tools/qemu-${arch}-xpack/releases/download/v${_xpack_ver}/${_xpack_name}-${_xpack_host}.${_xpack_ext}"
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
            set(${out_var} "${_xpack_exe}" CACHE FILEPATH "QEMU executable" FORCE)
        endif()
    else()
        message(WARNING "QEMU: no xPack ${arch} ${version} download for host ${CMAKE_HOST_SYSTEM_NAME}/${CMAKE_HOST_SYSTEM_PROCESSOR}")
    endif()
endfunction()
