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
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "event_groups.h"

extern "C" void xPortSysTickHandler(void);

#define SLEEP_GRANULARITY (_STK_BENCH_WINDOW / portTICK_PERIOD_MS + 2)

// Tasks: workers + controller
static StackType_t g_TaskStack[_STK_BENCH_TASK_MAX + 1][_STK_BENCH_STACK_SIZE] = {};
static StaticTask_t g_Task[_STK_BENCH_TASK_MAX + 1] = {};

static volatile uint32_t g_Ticks  = 0;
static volatile uint32_t g_Done   = 0;  // number of workers which have finished the current test
static volatile int32_t  g_Phase  = -1; // current test (ESyncTest), set by the controller
static volatile bool     g_Enable = false;

extern "C" void SysTick_Handler()
{
    if (g_Enable)
        ++g_Ticks;

    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
        xPortSysTickHandler();
}

extern "C" void vApplicationGetIdleTaskMemory(StaticTask_t **ppxIdleTaskTCBBuffer, StackType_t **ppxIdleTaskStackBuffer, uint32_t *pulIdleTaskStackSize)
{
    static StaticTask_t xIdleTaskTCB;
    static StackType_t uxIdleTaskStack[configMINIMAL_STACK_SIZE];

    *ppxIdleTaskTCBBuffer = &xIdleTaskTCB;
    *ppxIdleTaskStackBuffer = uxIdleTaskStack;
    *pulIdleTaskStackSize = configMINIMAL_STACK_SIZE;
}

extern "C" void vApplicationGetTimerTaskMemory(StaticTask_t **ppxTimerTaskTCBBuffer, StackType_t **ppxTimerTaskStackBuffer, uint32_t *pulTimerTaskStackSize)
{
    static StaticTask_t xTimerTaskTCB;
    static StackType_t uxTimerTaskStack[configTIMER_TASK_STACK_DEPTH];

    *ppxTimerTaskTCBBuffer = &xTimerTaskTCB;
    *ppxTimerTaskStackBuffer = uxTimerTaskStack;
    *pulTimerTaskStackSize = configTIMER_TASK_STACK_DEPTH;
}

// Use the same sleep function as in STK to make CPU consumption by a sleep routine comparable
extern "C" void vApplicationIdleHook(void)
{
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk; // disable deep-sleep, go into a WAIT mode (sleep)
    __DSB();                            // ensure store takes effect (see ARM info)
    __WFI();                            // enter sleep mode
}

// FreeRTOS has no standalone event object (only event groups, which are tested as EventFlags), and no fair mutex:
// Give of a mutex does not hand the ownership to the first waiter, the waiter competes for it after wake-up and the
// giver may take it again, i.e. FreeRTOS mutex is an unfair mutex. Recursive mutex is the counterpart of
// stk::sync::UnfairMutex (SYNC_UNFAIRMUTEX*), non-recursive mutex is the counterpart of stk::sync::UnfairFastMutex
// (SYNC_UNFAIRFASTMUTEX*). Fair mutexes (SYNC_MUTEX*, SYNC_FASTMUTEX*) have no FreeRTOS counterpart.
static bool IsSupported(int32_t test)
{
    switch (test)
    {
    case SYNC_BASELINE:
    case SYNC_UNFAIRMUTEX:
    case SYNC_UNFAIRFASTMUTEX:
    case SYNC_EVENTFLAGS:
    case SYNC_SEMAPHORE:
    case SYNC_UNFAIRMUTEX_SHARED:
    case SYNC_UNFAIRFASTMUTEX_SHARED:
    case SYNC_EVENTFLAGS_HANDOFF:
    case SYNC_SEMAPHORE_HANDOFF:
        return true;
    default:
        return false; // whitelist: a test added to sync.h is reported as n/a here, not as a zero result
    }
}

// Synchronization objects, each test has its own set
static StaticSemaphore_t  g_MutexFastBuf[_STK_BENCH_TASK_MAX];
static SemaphoreHandle_t  g_MutexFast[_STK_BENCH_TASK_MAX];  // private recursive mutexes, SYNC_UNFAIRMUTEX (match recursive stk::sync::UnfairMutex)
static StaticSemaphore_t  g_MutexPlainBuf[_STK_BENCH_TASK_MAX];
static SemaphoreHandle_t  g_MutexPlain[_STK_BENCH_TASK_MAX]; // private non-recursive mutexes, SYNC_UNFAIRFASTMUTEX (match stk::sync::UnfairFastMutex)
static StaticEventGroup_t g_FlagsFastBuf[_STK_BENCH_TASK_MAX];
static EventGroupHandle_t g_FlagsFast[_STK_BENCH_TASK_MAX];  // private, SYNC_EVENTFLAGS
static StaticSemaphore_t  g_SemFastBuf[_STK_BENCH_TASK_MAX];
static SemaphoreHandle_t  g_SemFast[_STK_BENCH_TASK_MAX];    // private counting semaphores, SYNC_SEMAPHORE

static StaticSemaphore_t  g_MutexSharedBuf;
static SemaphoreHandle_t  g_MutexShared;                     // SYNC_UNFAIRMUTEX_SHARED (recursive)
static StaticSemaphore_t  g_MutexPlainSharedBuf;
static SemaphoreHandle_t  g_MutexPlainShared;                // SYNC_UNFAIRFASTMUTEX_SHARED (non-recursive)
static StaticEventGroup_t g_FlagsRingBuf;
static EventGroupHandle_t g_FlagsRing;                       // SYNC_EVENTFLAGS_HANDOFF, bit N is for the worker N
static StaticSemaphore_t  g_SemRingBuf[_STK_BENCH_TASK_MAX];
static SemaphoreHandle_t  g_SemRing[_STK_BENCH_TASK_MAX];    // SYNC_SEMAPHORE_HANDOFF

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

static void RunUnfairMutex(uint32_t index)
{
    SemaphoreHandle_t m = g_MutexFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        xSemaphoreTakeRecursive(m, portMAX_DELAY);

        g_Bench[index].Process();

        xSemaphoreGiveRecursive(m);
    }
}

static void RunUnfairFastMutex(uint32_t index)
{
    SemaphoreHandle_t m = g_MutexPlain[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        (void)xSemaphoreTake(m, portMAX_DELAY);

        g_Bench[index].Process();

        (void)xSemaphoreGive(m);
    }
}

static void RunEventFlags(uint32_t index)
{
    EventGroupHandle_t f = g_FlagsFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        (void)xEventGroupSetBits(f, 1U);

        g_Bench[index].Process();

        (void)xEventGroupWaitBits(f, 1U, pdTRUE, pdFALSE, portMAX_DELAY); // wait for any bit, clear it on exit
    }
}

static void RunSemaphore(uint32_t index)
{
    SemaphoreHandle_t s = g_SemFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        (void)xSemaphoreGive(s);

        g_Bench[index].Process();

        (void)xSemaphoreTake(s, portMAX_DELAY);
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

        xSemaphoreTakeRecursive(g_MutexShared, portMAX_DELAY);
        {
            const uint32_t v = SyncBench::g_Shared;
            SyncBench::g_Shared = v + 1;
        }
        xSemaphoreGiveRecursive(g_MutexShared);
    }
}

static void RunUnfairFastMutexShared(uint32_t index)
{
    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        g_Bench[index].Process();

        (void)xSemaphoreTake(g_MutexPlainShared, portMAX_DELAY);
        {
            const uint32_t v = SyncBench::g_Shared;
            SyncBench::g_Shared = v + 1;
        }
        (void)xSemaphoreGive(g_MutexPlainShared);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Hand-off: token ring, every step blocks and wakes up the next task
// ---------------------------------------------------------------------------------------------------------------------

static void RunEventFlagsHandoff(uint32_t index)
{
    const EventBits_t mine = ((EventBits_t)1U << index);
    const EventBits_t next = ((EventBits_t)1U << Next(index));

    if (index == 0)
        g_Enable = true;

    for (;;)
    {
        (void)xEventGroupWaitBits(g_FlagsRing, mine, pdTRUE, pdFALSE, portMAX_DELAY);

        const bool open = (g_Ticks < _STK_BENCH_WINDOW);
        if (open)
            g_Bench[index].Process();

        (void)xEventGroupSetBits(g_FlagsRing, next);

        if (!open)
            break;
    }
}

static void RunSemaphoreHandoff(uint32_t index)
{
    SemaphoreHandle_t mine = g_SemRing[index];
    SemaphoreHandle_t next = g_SemRing[Next(index)];

    if (index == 0)
        g_Enable = true;

    for (;;)
    {
        (void)xSemaphoreTake(mine, portMAX_DELAY);

        const bool open = (g_Ticks < _STK_BENCH_WINDOW);
        if (open)
            g_Bench[index].Process();

        (void)xSemaphoreGive(next);

        if (!open)
            break;
    }
}

// Give the token to the worker 0 (the ring is started by it)
static void Prime(int32_t test)
{
    switch (test)
    {
    case SYNC_EVENTFLAGS_HANDOFF: (void)xEventGroupSetBits(g_FlagsRing, 1U); break;
    case SYNC_SEMAPHORE_HANDOFF:  (void)xSemaphoreGive(g_SemRing[0]);        break;
    default: break;
    }
}

static void BenchTask(void *pvParameter)
{
    const uint32_t index = (uint32_t)pvParameter;

    for (int32_t test = 0; test < SYNC_COUNT; ++test)
    {
        if (!IsSupported(test))
            continue;

        // wait until the controller starts this test
        while (g_Phase != test)
        {
            vTaskDelay(1);
        }

        switch (test)
        {
        case SYNC_BASELINE:                 RunBaseline(index);                 break;
        case SYNC_UNFAIRMUTEX:              RunUnfairMutex(index);              break;
        case SYNC_UNFAIRFASTMUTEX:          RunUnfairFastMutex(index);          break;
        case SYNC_EVENTFLAGS:               RunEventFlags(index);               break;
        case SYNC_SEMAPHORE:                RunSemaphore(index);                break;
        case SYNC_UNFAIRMUTEX_SHARED:       RunMutexShared(index);              break;
        case SYNC_UNFAIRFASTMUTEX_SHARED:   RunUnfairFastMutexShared(index);    break;
        case SYNC_EVENTFLAGS_HANDOFF:       RunEventFlagsHandoff(index);        break;
        case SYNC_SEMAPHORE_HANDOFF:        RunSemaphoreHandoff(index);         break;
        default: break;
        }

        __atomic_fetch_add(&g_Done, 1U, __ATOMIC_SEQ_CST);
    }

    vTaskDelete(NULL);
    for (;;);
}

static void ControllerTask(void *pvParameter)
{
    (void)pvParameter;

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

        vTaskDelay(SLEEP_GRANULARITY);

        while (g_Done != _STK_BENCH_TASK_MAX)
        {
            vTaskDelay(1);
        }

        SyncBench::End(test);
    }

    SyncBench::ShowResults();
    for (;;);
}

// Workers and controller run above the idle task (priority 0), same as in perf-freertos: otherwise the idle task
// takes part in the round-robin and its hook (WFI) wastes whole time slices, which distorts the blocking tests.
#define BENCH_PRIORITY 31

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    g_MutexShared      = xSemaphoreCreateRecursiveMutexStatic(&g_MutexSharedBuf);
    g_MutexPlainShared = xSemaphoreCreateMutexStatic(&g_MutexPlainSharedBuf);
    g_FlagsRing        = xEventGroupCreateStatic(&g_FlagsRingBuf);

    for (int32_t i = 0; i < _STK_BENCH_TASK_MAX; ++i)
    {
        g_MutexFast[i]  = xSemaphoreCreateRecursiveMutexStatic(&g_MutexFastBuf[i]);
        g_MutexPlain[i] = xSemaphoreCreateMutexStatic(&g_MutexPlainBuf[i]);
        g_FlagsFast[i]  = xEventGroupCreateStatic(&g_FlagsFastBuf[i]);
        g_SemFast[i]    = xSemaphoreCreateCountingStatic(0xFFFFU, 0U, &g_SemFastBuf[i]);
        g_SemRing[i]    = xSemaphoreCreateCountingStatic(0xFFFFU, 0U, &g_SemRingBuf[i]);

        xTaskCreateStatic(&BenchTask, "", _STK_BENCH_STACK_SIZE, (void *)i, BENCH_PRIORITY, g_TaskStack[i], &g_Task[i]);
    }

    xTaskCreateStatic(&ControllerTask, "", _STK_BENCH_STACK_SIZE, (void *)-1, BENCH_PRIORITY-1, g_TaskStack[_STK_BENCH_TASK_MAX], &g_Task[_STK_BENCH_TASK_MAX]);

    vTaskStartScheduler();
    return 0;
}
