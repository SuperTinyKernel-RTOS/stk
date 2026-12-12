/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: Commercial. This file is NOT covered by the MIT License used elsewhere in this
 *          codebase. Use, reproduction, or distribution requires a separate commercial license
 *          agreement with Neutron Code Limited. Contact stk@neutroncode.com for licensing terms.
 */

#ifndef STK_RISCV_SYSTEM_H_
#define STK_RISCV_SYSTEM_H_

#include <stdint.h>

/*! \file  system.h
    \brief System backend.
*/

/*! \brief     End the program: a release build resets the device, a DEBUG build parks the CPU where the debugger
               can see it.
    \param[in] code: Exit code (ignored).
    \note      Weak, can be overridden by the application.
    \note      Used, must survive LTO optimization.
*/
void _exit(int code) __attribute__ ((weak, used, noreturn));

#endif /* STK_RISCV_SYSTEM_H_ */
