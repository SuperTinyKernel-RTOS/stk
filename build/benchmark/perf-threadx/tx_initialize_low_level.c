/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#include "cmsis_device.h"
#include "tx_api.h"

/* Low-level initialization of ThreadX, called by tx_kernel_enter(). It replaces the tx_initialize_low_level.S of
   the port's example build: the vector table, the clock and the 1 ms SysTick are already set up by the STK STM32
   target startup (deps/target/stm32), the same as for the FreeRTOS and STK benchmarks. The benchmark allocates
   statically, therefore _tx_initialize_unused_memory is not set. */
VOID _tx_initialize_low_level(VOID)
{
    /* interrupts stay disabled until the scheduler starts the first thread */
    __disable_irq();

    /* context switch takes the lowest priority */
    NVIC_SetPriority(PendSV_IRQn, (1UL << __NVIC_PRIO_BITS) - 1UL);

    /* The tick must be able to preempt PendSV: ThreadX waits for a ready thread inside of the PendSV handler, with an
       equal priority the tick would never be served there. Same value (0x40) as in the port's example build. */
    NVIC_SetPriority(SysTick_IRQn, 0x40UL >> (8U - __NVIC_PRIO_BITS));
}
