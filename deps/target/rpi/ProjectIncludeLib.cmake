# 
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
# 
#  Source: https://github.com/SuperTinyKernel-RTOS
# 
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
# 

# Link-time part of the Raspberry Pi target, included by build/cmake/MakeExecutable.cmake (same role as
# deps/target/stm32/ProjectIncludeLib.cmake). The Pico SDK provides the startup code, vectors and linker scripts.

# Note: pico_stdlib is a set of INTERFACE libraries, it must follow the STK library on the link line.
#       cmsis_core provides SystemCoreClock (CMSIS stub of the Pico SDK) which the scheduler port reads on Arm cores.
if (ARM AND TARGET cmsis_core)
    list(APPEND TARGET_LIBS cmsis_core)
endif()
list(APPEND TARGET_LIBS pico_stdlib)
