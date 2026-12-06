/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */
 
#ifndef SEGGER_SYSVIEW_STK_CONF_H
#define SEGGER_SYSVIEW_STK_CONF_H

#ifndef SEGGER_SYSVIEW_RTT_BUFFER_SIZE
    #define SEGGER_SYSVIEW_RTT_BUFFER_SIZE (4096U * 2U) // bytes, override with a compiler define on devices with a small RAM
#endif

#endif  // SEGGER_SYSVIEW_STK_CONF_H
