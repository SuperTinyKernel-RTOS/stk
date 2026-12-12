/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef BENCH_H_
#define BENCH_H_

#include "crc32.h"

#define _STK_BENCH_TASK_MAX   4
#define _STK_BENCH_STACK_SIZE 256
#define _STK_BENCH_WINDOW     1000

// With STK_BENCH_PIN_HOT (BENCHMARK_PIN_HOT_CODE) the workload is placed at a fixed flash address, see the .bench_hot section of sections.ld
#ifdef STK_BENCH_PIN_HOT
    #define _STK_BENCH_HOT_TEXT   __attribute__((section(".bench_hot.text")))
    #define _STK_BENCH_HOT_RODATA __attribute__((section(".bench_hot.rodata")))
#else
    #define _STK_BENCH_HOT_TEXT
    #define _STK_BENCH_HOT_RODATA
#endif

struct Crc32Bench
{
    Crc32Bench();

    void Initialize();
    __attribute__((noinline)) _STK_BENCH_HOT_TEXT void Process();
    static void ShowResults();

    crc32_data_t m_crc;
    uint64_t     m_round;
};

extern Crc32Bench g_Bench[_STK_BENCH_TASK_MAX];

#endif /* BENCH_H_ */
