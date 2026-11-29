#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#

# Code model of RV64 builds.
#
# The default memory map (src/ld/stk.ld, src/ld/stk-mpu.ld) places RAM at 0x80000000. On RV64 this address is
# out of reach of -mcmodel=medlow (absolute lui-based addressing covers only the lowest and highest 2 GiB), so
# RV64 is built with -mcmodel=medany (pc-relative addressing). RV32 does not need a code model option.
#
# STK_RISCV_CMODEL overrides the choice:
#   -DSTK_RISCV_CMODEL=medlow  use only if all code and data are below 0x80000000 (see STK_RISCV_ALLOW_MEDLOW)
#   -DSTK_RISCV_CMODEL=none    do not add any -mcmodel option (pass your own with the compiler flags)
# By default RV64 is detected from -march=rv64*/-mabi=lp64* in the C/C++/ASM flags or from the processor name.
set(STK_RISCV_CMODEL "" CACHE STRING "RISC-V code model: empty (auto: medany for RV64), medany, medlow or none")

set(_STK_RISCV_ALL_FLAGS "${CMAKE_C_FLAGS} ${CMAKE_CXX_FLAGS} ${CMAKE_ASM_FLAGS}")

if (_STK_RISCV_ALL_FLAGS MATCHES "-mcmodel=")
    # code model is already specified by the user flags, keep it
    set(_STK_RISCV_CMODEL_OPT "")
elseif (STK_RISCV_CMODEL STREQUAL "none")
    set(_STK_RISCV_CMODEL_OPT "")
elseif (NOT STK_RISCV_CMODEL STREQUAL "")
    set(_STK_RISCV_CMODEL_OPT "-mcmodel=${STK_RISCV_CMODEL}")
elseif (_STK_RISCV_ALL_FLAGS MATCHES "rv64|lp64" OR CMAKE_SYSTEM_PROCESSOR MATCHES "riscv64|rv64")
    set(_STK_RISCV_CMODEL_OPT "-mcmodel=medany")
else()
    set(_STK_RISCV_CMODEL_OPT "")
endif()

if (_STK_RISCV_CMODEL_OPT)
    message(STATUS "- RISC-V code model: ${_STK_RISCV_CMODEL_OPT}")
    set(CMAKE_C_FLAGS   "${CMAKE_C_FLAGS} ${_STK_RISCV_CMODEL_OPT}")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${_STK_RISCV_CMODEL_OPT}")
    set(CMAKE_ASM_FLAGS "${CMAKE_ASM_FLAGS} ${_STK_RISCV_CMODEL_OPT}")

    # the same option at link time selects the matching multilib of libc/libgcc
    set(CMAKE_C_LINK_FLAGS   "${CMAKE_C_LINK_FLAGS} ${_STK_RISCV_CMODEL_OPT}")
    set(CMAKE_CXX_LINK_FLAGS "${CMAKE_CXX_LINK_FLAGS} ${_STK_RISCV_CMODEL_OPT}")
endif()
