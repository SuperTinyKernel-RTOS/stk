/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#include "cmsis_device.h"
#include "perf.h"
#include "tx_api.h"

extern "C" void _tx_timer_interrupt(void);

#define SLEEP_GRANULARITY (_STK_BENCH_WINDOW * TX_TIMER_TICKS_PER_SECOND / 1000 + 2)

// all threads share one priority and are time-sliced with 1 tick, as the tasks of the FreeRTOS benchmark
#define BENCH_PRIORITY   (TX_MAX_PRIORITIES - 1)
#define BENCH_TIME_SLICE 1

static ULONG g_ThreadStack[_STK_BENCH_TASK_MAX + 1][_STK_BENCH_STACK_SIZE] = {};
static TX_THREAD g_Thread[_STK_BENCH_TASK_MAX + 1] = {};
static volatile bool g_Exited[_STK_BENCH_TASK_MAX] = {};
static volatile uint32_t g_Ticks = 0;
static volatile bool g_Enable = false;
static volatile bool g_KernelReady = false;

extern "C" void SysTick_Handler()
{
    //HAL_IncTick();

    if (g_Enable)
        ++g_Ticks;

    if (g_KernelReady)
        _tx_timer_interrupt();
}

static void BenchThread(ULONG index)
{
    // do processing
    g_Enable = true;
    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        g_Bench[index].Process();
    }

    // returning from the entry function puts the thread into the completed state
    g_Exited[index] = true;
}

static void BenchEnd(ULONG arg)
{
    (void)arg;

    while (g_Ticks < _STK_BENCH_WINDOW + 2)
    {
        tx_thread_sleep(SLEEP_GRANULARITY);
    }

wait:
    for (int32_t i = 0; i < _STK_BENCH_TASK_MAX; ++i)
    {
        if (!g_Exited[i])
            goto wait;
    }

    Crc32Bench::ShowResults();
    for (;;);
}

static void CreateThread(int32_t slot, uint32_t prio, void (*entry)(ULONG), ULONG arg)
{
    static CHAR name[] = "";

    UINT result = tx_thread_create(&g_Thread[slot], name, entry, arg,
        g_ThreadStack[slot], sizeof(g_ThreadStack[slot]),
        prio, prio, BENCH_TIME_SLICE, TX_AUTO_START);

    if (result != TX_SUCCESS)
    {
        __disable_irq();
        for (;;);
    }
}

extern "C" void tx_application_define(void *first_unused_memory)
{
    (void)first_unused_memory;

    for (int32_t i = 0; i < _STK_BENCH_TASK_MAX; ++i)
    {
        g_Bench[i].Initialize();
        CreateThread(i, BENCH_PRIORITY, &BenchThread, i);
    }

    CreateThread(_STK_BENCH_TASK_MAX, BENCH_PRIORITY - 1, &BenchEnd, 0);

    // kernel structures are initialized, ticks can be passed to ThreadX (interrupts are still disabled here)
    g_KernelReady = true;
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    tx_kernel_enter();
    return 0;
}
