/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef TX_USER_H
#define TX_USER_H

/* ThreadX configuration of the benchmark, picked up with TX_INCLUDE_USER_DEFINE_FILE.
   Note: this file is also included by the assembly sources of the port, keep it to preprocessor directives.
   Everything which is not listed here keeps the ThreadX default. */

/* 1 ms tick, as in the FreeRTOS and STK benchmarks. */
#define TX_TIMER_TICKS_PER_SECOND       (1000UL)

/* No system timer thread (FreeRTOS counterpart: configUSE_TIMERS = 0). */
#define TX_TIMER_PROCESS_IN_ISR

/* Sleep with WFI when no thread is ready, as the idle hook of the FreeRTOS benchmark does. */
#define TX_ENABLE_WFI

/* No run-time checks in any kernel (FreeRTOS counterpart: configASSERT, STK counterpart: STK_STACK_GUARD), see
   BENCHMARK_NO_CHECKS. STK_BENCH_NO_CHECKS is not defined in the Eclipse projects, which keep the ThreadX defaults. */
#if defined(STK_BENCH_NO_CHECKS) && STK_BENCH_NO_CHECKS
#define TX_DISABLE_ERROR_CHECKING
#define TX_DISABLE_NOTIFY_CALLBACKS
#endif

#endif /* TX_USER_H */
