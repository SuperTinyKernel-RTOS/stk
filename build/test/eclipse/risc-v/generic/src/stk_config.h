/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

#include "risc-v/encoding.h"

// RISCV-V
//#define _STK_ARCH_RISC_V

// Use TLS.
#define STK_TLS (1)
#define STK_TLS_PREFER_REGISTER (0)

// Use MPU.
#define STK_MPU (1)

// Simulate Secure side build.
#define STK_TZ_SECURE (1)
#define STK_TZ_NON_SECURE (0)

#endif /* STK_CONFIG_H_ */
