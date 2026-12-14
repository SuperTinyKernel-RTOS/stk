/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */


#include "cmsis_device.h"
#include "sync.h"
#include "tx_api.h"

extern "C" void _tx_timer_interrupt(void);

#define SLEEP_GRANULARITY (_STK_BENCH_WINDOW * TX_TIMER_TICKS_PER_SECOND / 1000 + 2)

// all threads share one priority and are time-sliced with 1 tick, as the tasks of the FreeRTOS benchmark
#define BENCH_PRIORITY   (TX_MAX_PRIORITIES - 1)
#define BENCH_TIME_SLICE 1

static ULONG g_ThreadStack[_STK_BENCH_TASK_MAX + 1][_STK_BENCH_STACK_SIZE] = {};
static TX_THREAD g_Thread[_STK_BENCH_TASK_MAX + 1] = {};

static volatile uint32_t g_Ticks        = 0;
static volatile uint32_t g_Done         = 0;  // number of workers which have finished the current test
static volatile int32_t  g_Phase        = -1; // current test (ESyncTest), set by the controller
static volatile bool     g_Enable       = false;
static volatile bool     g_KernelReady  = false;

extern "C" void SysTick_Handler()
{
    if (g_Enable)
        ++g_Ticks;

    if (g_KernelReady)
        _tx_timer_interrupt();
}

// ThreadX has no standalone event object (only event flags, which are tested as EventFlags), and no unfair mutex:
// tx_mutex_put() gives the ownership directly to the first suspended thread, i.e. ThreadX mutex is a fair mutex
// (SYNC_MUTEX and SYNC_MUTEX_SHARED, not SYNC_UNFAIRMUTEX*). ThreadX mutexes are always recursive, therefore
// the non-recursive variants (SYNC_FASTMUTEX*, SYNC_UNFAIRFASTMUTEX*) have no ThreadX counterpart.
static bool IsSupported(int32_t test)
{
    switch (test)
    {
    case SYNC_BASELINE:
    case SYNC_MUTEX:
    case SYNC_EVENTFLAGS:
    case SYNC_SEMAPHORE:
    case SYNC_MUTEX_SHARED:
    case SYNC_EVENTFLAGS_HANDOFF:
    case SYNC_SEMAPHORE_HANDOFF:
        return true;
    default:
        return false; // whitelist: a test added to sync.h is reported as n/a here, not as a zero result
    }
}

// Synchronization objects, each test has its own set
static CHAR g_Name[] = "";

static TX_MUTEX             g_MutexFast[_STK_BENCH_TASK_MAX]; // private, SYNC_MUTEX
static TX_EVENT_FLAGS_GROUP g_FlagsFast[_STK_BENCH_TASK_MAX]; // private, SYNC_EVENTFLAGS
static TX_SEMAPHORE         g_SemFast[_STK_BENCH_TASK_MAX];   // private, SYNC_SEMAPHORE

static TX_MUTEX             g_MutexShared;                    // SYNC_MUTEX_SHARED
static TX_EVENT_FLAGS_GROUP g_FlagsRing;                      // SYNC_EVENTFLAGS_HANDOFF, bit N is for the worker N
static TX_SEMAPHORE         g_SemRing[_STK_BENCH_TASK_MAX];   // SYNC_SEMAPHORE_HANDOFF

static inline uint32_t Next(uint32_t index)
{
    return (index + 1) % _STK_BENCH_TASK_MAX;
}

// ---------------------------------------------------------------------------------------------------------------------
// Fast path: private objects, no blocking
// ---------------------------------------------------------------------------------------------------------------------

static void RunBaseline(uint32_t index)
{
    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        g_Bench[index].Process();
    }
}

static void RunMutex(uint32_t index)
{
    TX_MUTEX *m = &g_MutexFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        (void)tx_mutex_get(m, TX_WAIT_FOREVER);

        g_Bench[index].Process();

        (void)tx_mutex_put(m);
    }
}

static void RunEventFlags(uint32_t index)
{
    TX_EVENT_FLAGS_GROUP *f = &g_FlagsFast[index];
    ULONG actual;

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        (void)tx_event_flags_set(f, 1UL, TX_OR);

        g_Bench[index].Process();

        (void)tx_event_flags_get(f, 1UL, TX_OR_CLEAR, &actual, TX_WAIT_FOREVER); // wait for any bit, clear it on exit
    }
}

static void RunSemaphore(uint32_t index)
{
    TX_SEMAPHORE *s = &g_SemFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        (void)tx_semaphore_put(s);

        g_Bench[index].Process();

        (void)tx_semaphore_get(s, TX_WAIT_FOREVER);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Contention: shared mutex
// ---------------------------------------------------------------------------------------------------------------------

static void RunMutexShared(uint32_t index)
{
    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        g_Bench[index].Process();

        (void)tx_mutex_get(&g_MutexShared, TX_WAIT_FOREVER);
        {
            const uint32_t v = SyncBench::g_Shared;
            SyncBench::g_Shared = v + 1;
        }
        (void)tx_mutex_put(&g_MutexShared);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Hand-off: token ring, every step blocks and wakes up the next thread
// ---------------------------------------------------------------------------------------------------------------------

static void RunEventFlagsHandoff(uint32_t index)
{
    const ULONG mine = (1UL << index);
    const ULONG next = (1UL << Next(index));
    ULONG actual;

    if (index == 0)
        g_Enable = true;

    for (;;)
    {
        (void)tx_event_flags_get(&g_FlagsRing, mine, TX_OR_CLEAR, &actual, TX_WAIT_FOREVER);

        const bool open = (g_Ticks < _STK_BENCH_WINDOW);
        if (open)
            g_Bench[index].Process();

        (void)tx_event_flags_set(&g_FlagsRing, next, TX_OR);

        if (!open)
            break;
    }
}

static void RunSemaphoreHandoff(uint32_t index)
{
    TX_SEMAPHORE *mine = &g_SemRing[index];
    TX_SEMAPHORE *next = &g_SemRing[Next(index)];

    if (index == 0)
        g_Enable = true;

    for (;;)
    {
        (void)tx_semaphore_get(mine, TX_WAIT_FOREVER);

        const bool open = (g_Ticks < _STK_BENCH_WINDOW);
        if (open)
            g_Bench[index].Process();

        (void)tx_semaphore_put(next);

        if (!open)
            break;
    }
}

// Give the token to the worker 0 (the ring is started by it)
static void Prime(int32_t test)
{
    switch (test)
    {
    case SYNC_EVENTFLAGS_HANDOFF: (void)tx_event_flags_set(&g_FlagsRing, 1UL, TX_OR); break;
    case SYNC_SEMAPHORE_HANDOFF:  (void)tx_semaphore_put(&g_SemRing[0]);              break;
    default: break;
    }
}

static void BenchThread(ULONG index)
{
    for (int32_t test = 0; test < SYNC_COUNT; ++test)
    {
        if (!IsSupported(test))
            continue;

        // wait until the controller starts this test
        while (g_Phase != test)
        {
            tx_thread_sleep(1);
        }

        switch (test)
        {
        case SYNC_BASELINE:           RunBaseline(index);          break;
        case SYNC_MUTEX:              RunMutex(index);             break;
        case SYNC_EVENTFLAGS:         RunEventFlags(index);        break;
        case SYNC_SEMAPHORE:          RunSemaphore(index);         break;
        case SYNC_MUTEX_SHARED:       RunMutexShared(index);       break;
        case SYNC_EVENTFLAGS_HANDOFF: RunEventFlagsHandoff(index); break;
        case SYNC_SEMAPHORE_HANDOFF:  RunSemaphoreHandoff(index);  break;
        default: break;
        }

        __atomic_fetch_add(&g_Done, 1U, __ATOMIC_SEQ_CST);
    }

    // returning from the entry function puts the thread into the completed state
}

static void ControllerThread(ULONG arg)
{
    (void)arg;

    for (int32_t test = 0; test < SYNC_COUNT; ++test)
    {
        if (!IsSupported(test))
        {
            SyncBench::Skip(test);
            continue;
        }

        SyncBench::Begin(test);
        Prime(test);

        g_Enable = false;
        g_Ticks  = 0;
        g_Done   = 0;
        g_Phase  = test; // start the test

        tx_thread_sleep(SLEEP_GRANULARITY);

        while (g_Done != _STK_BENCH_TASK_MAX)
        {
            tx_thread_sleep(1);
        }

        SyncBench::End(test);
    }

    SyncBench::ShowResults();
    for (;;);
}

static void CreateThread(int32_t slot, void (*entry)(ULONG), ULONG arg)
{
    UINT result = tx_thread_create(&g_Thread[slot], g_Name, entry, arg,
        g_ThreadStack[slot], sizeof(g_ThreadStack[slot]),
        BENCH_PRIORITY, BENCH_PRIORITY, BENCH_TIME_SLICE, TX_AUTO_START);

    if (result != TX_SUCCESS)
    {
        __disable_irq();
        for (;;);
    }
}

extern "C" void tx_application_define(void *first_unused_memory)
{
    (void)first_unused_memory;

    // TX_INHERIT matches FreeRTOS mutexes (priority inheritance), ThreadX mutexes are always recursive
    (void)tx_mutex_create(&g_MutexShared, g_Name, TX_INHERIT);
    (void)tx_event_flags_create(&g_FlagsRing, g_Name);

    for (int32_t i = 0; i < _STK_BENCH_TASK_MAX; ++i)
    {
        (void)tx_mutex_create(&g_MutexFast[i], g_Name, TX_INHERIT);
        (void)tx_event_flags_create(&g_FlagsFast[i], g_Name);
        (void)tx_semaphore_create(&g_SemFast[i], g_Name, 0);
        (void)tx_semaphore_create(&g_SemRing[i], g_Name, 0);

        CreateThread(i, &BenchThread, i);
    }

    CreateThread(_STK_BENCH_TASK_MAX, &ControllerThread, 0);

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
