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

#ifndef STK_RISCV_SEMIHOSTING_H_
#define STK_RISCV_SEMIHOSTING_H_

#include <stdint.h>

/*! \file  stk_semihosting.h
    \brief RISC-V semihosting (console output and process exit through a debugger or an emulator).
*/

#ifdef __cplusplus
extern "C" {
#endif

/*! \brief     Write a zero terminated string to the host console.
*/
ssize_t stk_semihosting_puts(const char *str, size_t nbyte);

/*! \brief     Write a label followed by a 32-bit hexadecimal value to the host console.
*/
void stk_semihosting_put_hex(const char *label, uint32_t value);

/*! \brief     Terminate the program with the given exit code.
*/
__attribute__((noreturn)) void stk_semihosting_exit(int code);

#ifdef __cplusplus
}
#endif

#endif /* STK_RISCV_SEMIHOSTING_H_ */
