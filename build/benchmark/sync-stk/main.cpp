/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#include <stdio.h>

#include <stk_config.h>
#include <stk.h>
#include <sync/stk_sync.h>
#include "sync.h"

using namespace stk;

#define STK_BENCH_USE_PT32 (0)
#define STK_BENCH_USE_FP32 (1)

#if STK_BENCH_USE_PT32
    typedef sched::SwitchStrategyPT32_TS StrategyType;
#elif STK_BENCH_USE_FP32
    typedef sched::SwitchStrategyFP32_NSY StrategyType;
#else
    typedef sched::SwitchStrategyRR_NSY StrategyType;
#endif

// Convoy diagnostics of the shared mutex tests (build with -D_STK_BENCH_MUTEX_STATS=1). Off by default: it adds a
// TryLock(), an atomic increment and a division to every Lock() of STK only, which skews the comparison. Counts
// Lock() calls which had to block (found the mutex taken), in 10 equal slices of the window. A lock convoy shows up
// as ~100% of locks blocking from some slice onwards, the slice where it starts is where the result is lost.
#ifndef _STK_BENCH_MUTEX_STATS
    #define _STK_BENCH_MUTEX_STATS (0)
#endif

using namespace stk;

#define SLEEP_GRANULARITY (_STK_BENCH_WINDOW + 2)

const uint8_t KernelMode =
    KERNEL_DYNAMIC |
    KERNEL_SYNC
#if STK_TICKLESS_IDLE
    | KERNEL_TICKLESS
#endif
#if STK_BENCH_USE_PT32
    | KERNEL_TIMESLICE
#endif
;

static Kernel<KernelMode, _STK_BENCH_TASK_MAX + 1, StrategyType, PlatformDefault> g_Kernel;
static volatile uint32_t g_Ticks  = 0;
static volatile uint32_t g_Done   = 0;  // number of workers which have finished the current test
static volatile int32_t  g_Phase  = -1; // current test (ESyncTest), set by the controller
static volatile bool     g_Enable = false;

extern "C" void SysTick_Handler()
{
    if (g_Enable)
        ++g_Ticks;

    if (g_Kernel.GetState() == stk::IKernel::KSTATE_RUNNING)
        g_Kernel.GetPlatform()->ProcessTick();
}

// Synchronization objects, each test has its own set
static sync::Mutex      g_MutexFast[_STK_BENCH_TASK_MAX];       // private, SYNC_MUTEX
static sync::FastMutex  g_FastMutexFast[_STK_BENCH_TASK_MAX];   // private, SYNC_FASTMUTEX
static sync::Event      g_EventFast[_STK_BENCH_TASK_MAX];       // private, SYNC_EVENT (auto-reset)
static sync::EventFlags g_FlagsFast[_STK_BENCH_TASK_MAX];       // private, SYNC_EVENTFLAGS
static sync::Semaphore  g_SemFast[_STK_BENCH_TASK_MAX];         // private, SYNC_SEMAPHORE

static sync::UnfairMutex g_UnfairMutexFast[_STK_BENCH_TASK_MAX]; // private, SYNC_UNFAIRMUTEX
static sync::UnfairFastMutex g_UnfairFastMutexFast[_STK_BENCH_TASK_MAX]; // private, SYNC_UNFAIRFASTMUTEX
static sync::Mutex       g_MutexShared;                          // SYNC_MUTEX_SHARED (fair: direct hand-off on Unlock())
static sync::FastMutex   g_MutexFastShared;                      // SYNC_MUTEX_SHARED (fair: direct hand-off on Unlock())
static sync::UnfairMutex g_UnfairMutexShared;                    // SYNC_UNFAIRMUTEX_SHARED (Unlock() only frees the lock)
static sync::UnfairFastMutex g_UnfairFastMutexShared;            // SYNC_UNFAIRFASTMUTEX_SHARED (Unlock() only frees the lock)
static sync::Event       g_EventRing[_STK_BENCH_TASK_MAX];       // SYNC_EVENT_HANDOFF (auto-reset)
static sync::EventFlags  g_FlagsRing;                            // SYNC_EVENTFLAGS_HANDOFF, bit N is for the worker N
static sync::Semaphore   g_SemRing[_STK_BENCH_TASK_MAX];         // SYNC_SEMAPHORE_HANDOFF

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
    sync::Mutex &m = g_MutexFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        m.Lock();

        g_Bench[index].Process();

        m.Unlock();
    }
}

static void RunUnfairMutex(uint32_t index)
{
    sync::UnfairMutex &m = g_UnfairMutexFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        m.Lock();

        g_Bench[index].Process();

        m.Unlock();
    }
}

static void RunFastMutex(uint32_t index)
{
    sync::FastMutex &m = g_FastMutexFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        m.Lock();

        g_Bench[index].Process();

        m.Unlock();
    }
}

static void RunUnfairFastMutex(uint32_t index)
{
    sync::UnfairFastMutex &m = g_UnfairFastMutexFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        m.Lock();

        g_Bench[index].Process();

        m.Unlock();
    }
}

static void RunEvent(uint32_t index)
{
    sync::Event &e = g_EventFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        (void)e.Set();

        g_Bench[index].Process();

        (void)e.Wait();
    }
}

static void RunEventFlags(uint32_t index)
{
    sync::EventFlags &f = g_FlagsFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        (void)f.Set(1U);

        g_Bench[index].Process();

        (void)f.Wait(1U); // default options: wait for any bit, clear it on exit
    }
}

static void RunSemaphore(uint32_t index)
{
    sync::Semaphore &s = g_SemFast[index];

    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        s.Signal();

        g_Bench[index].Process();

        (void)s.Wait();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Contention: shared mutexes (fair and unfair)
// ---------------------------------------------------------------------------------------------------------------------

#if _STK_BENCH_MUTEX_STATS
#define MS_SLICES 10U
static volatile uint32_t g_MsBlocked[MS_SLICES]; // blocked Lock() calls per slice of the window
static volatile uint32_t g_MsLocks[MS_SLICES];   // all Lock() calls per slice of the window

static void MutexSharedStatsReset()
{
    for (uint32_t i = 0; i < MS_SLICES; ++i)
    {
        g_MsBlocked[i] = 0U;
        g_MsLocks[i]   = 0U;
    }
}

static void MutexSharedStatsShow(const char *name)
{
    uint32_t blocked = 0U, locks = 0U;
    for (uint32_t i = 0; i < MS_SLICES; ++i)
    {
        blocked += g_MsBlocked[i];
        locks   += g_MsLocks[i];
    }

    printf("%-19s stats | locks=%u blocked=%u (%u%%) | blocked%% per 1/%u of window:", name, (unsigned)locks,
        (unsigned)blocked, (unsigned)(locks ? (blocked * 100U / locks) : 0U), (unsigned)MS_SLICES);
    for (uint32_t i = 0; i < MS_SLICES; ++i)
    {
        printf(" %u", (unsigned)(g_MsLocks[i] ? (g_MsBlocked[i] * 100U / g_MsLocks[i]) : 0U));
    }
    printf("\n");
}

template <class TMutex>
static inline void MutexSharedLock(TMutex &mutex)
{
    uint32_t slice = (g_Ticks * MS_SLICES) / _STK_BENCH_WINDOW;
    if (slice >= MS_SLICES)
        slice = MS_SLICES - 1U;

    __atomic_fetch_add(&g_MsLocks[slice], 1U, __ATOMIC_RELAXED);

    if (!mutex.TryLock())
    {
        __atomic_fetch_add(&g_MsBlocked[slice], 1U, __ATOMIC_RELAXED);
        mutex.Lock();
    }
}
#else
template <class TMutex>
static inline void MutexSharedLock(TMutex &mutex) { mutex.Lock(); }
static inline void MutexSharedStatsReset() {}
static inline void MutexSharedStatsShow(const char *) {}
#endif

template <class TMutex>
static void RunMutexShared(uint32_t index, TMutex &mutex)
{
    g_Enable = true;

    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        g_Bench[index].Process();

        MutexSharedLock(mutex);
        {
            const uint32_t v = SyncBench::g_Shared;
            SyncBench::g_Shared = v + 1;
        }
        mutex.Unlock();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Hand-off: token ring, every step blocks and wakes up the next task
// ---------------------------------------------------------------------------------------------------------------------

static void RunEventHandoff(uint32_t index)
{
    sync::Event &mine = g_EventRing[index];
    sync::Event &next = g_EventRing[Next(index)];

    if (index == 0)
        g_Enable = true;

    for (;;)
    {
        (void)mine.Wait();

        const bool open = (g_Ticks < _STK_BENCH_WINDOW);
        if (open)
            g_Bench[index].Process();

        (void)next.Set();

        if (!open)
            break;
    }
}

static void RunEventFlagsHandoff(uint32_t index)
{
    const uint32_t mine = (1U << index);
    const uint32_t next = (1U << Next(index));

    if (index == 0)
        g_Enable = true;

    for (;;)
    {
        (void)g_FlagsRing.Wait(mine); // default options: wait for any bit, clear it on exit

        const bool open = (g_Ticks < _STK_BENCH_WINDOW);
        if (open)
            g_Bench[index].Process();

        (void)g_FlagsRing.Set(next);

        if (!open)
            break;
    }
}

static void RunSemaphoreHandoff(uint32_t index)
{
    sync::Semaphore &mine = g_SemRing[index];
    sync::Semaphore &next = g_SemRing[Next(index)];

    if (index == 0)
        g_Enable = true;

    for (;;)
    {
        (void)mine.Wait();

        const bool open = (g_Ticks < _STK_BENCH_WINDOW);
        if (open)
            g_Bench[index].Process();

        next.Signal();

        if (!open)
            break;
    }
}

// Give the token to the worker 0 (the ring is started by it)
static void Prime(int32_t test)
{
    switch (test)
    {
    case SYNC_EVENT_HANDOFF:      (void)g_EventRing[0].Set(); break;
    case SYNC_EVENTFLAGS_HANDOFF: (void)g_FlagsRing.Set(1U);  break;
    case SYNC_SEMAPHORE_HANDOFF:  g_SemRing[0].Signal();      break;
    default: break;
    }
}

class WorkerTask final : public Task<_STK_BENCH_STACK_SIZE, ACCESS_PRIVILEGED>
{
    Timeout GetWeight() const override
    {
        constexpr stk::Weight weight = 31;

    #if STK_BENCH_USE_PT32
        return stk::sched::SwitchStrategyPT32_TS::MakeWeight(weight, weight);
    #else
        return static_cast<stk::Weight>(weight);
    #endif
    }

#if STK_BENCH_USE_PT32
    stk::Timeout GetTimeSlice() const override
    {
        return static_cast<stk::Timeout>(stk::GetTicksFromMs(1));
    }
#endif

public:
    WorkerTask() : m_id(~0U) {}

    void Initialize(uint32_t id) { m_id = id; }

private:
    void Run() override
    {
        for (int32_t test = 0; test < SYNC_COUNT; ++test)
        {
            // wait until the controller starts this test
            while (g_Phase != test)
            {
                stk::Sleep(1);
            }

            switch (test)
            {
            case SYNC_BASELINE:               RunBaseline(m_id);                             break;
            case SYNC_MUTEX:                  RunMutex(m_id);                                break;
            case SYNC_FASTMUTEX:              RunFastMutex(m_id);                            break;
            case SYNC_UNFAIRMUTEX:            RunUnfairMutex(m_id);                          break;
            case SYNC_UNFAIRFASTMUTEX:        RunUnfairFastMutex(m_id);                      break;
            case SYNC_EVENT:                  RunEvent(m_id);                                break;
            case SYNC_EVENTFLAGS:             RunEventFlags(m_id);                           break;
            case SYNC_SEMAPHORE:              RunSemaphore(m_id);                            break;
            case SYNC_MUTEX_SHARED:           RunMutexShared(m_id, g_MutexShared);           break;
            case SYNC_FASTMUTEX_SHARED:       RunMutexShared(m_id, g_MutexFastShared);       break;
            case SYNC_UNFAIRMUTEX_SHARED:     RunMutexShared(m_id, g_UnfairMutexShared);     break;
            case SYNC_UNFAIRFASTMUTEX_SHARED: RunMutexShared(m_id, g_UnfairFastMutexShared); break;
            case SYNC_EVENT_HANDOFF:          RunEventHandoff(m_id);                         break;
            case SYNC_EVENTFLAGS_HANDOFF:     RunEventFlagsHandoff(m_id);                    break;
            case SYNC_SEMAPHORE_HANDOFF:      RunSemaphoreHandoff(m_id);                     break;
            default: break;
            }

            __atomic_fetch_add(&g_Done, 1U, __ATOMIC_SEQ_CST);
        }
    }

    uint32_t m_id;
};
static WorkerTask g_Workers[_STK_BENCH_TASK_MAX];

class ControllerTask final : public Task<_STK_BENCH_STACK_SIZE, ACCESS_PRIVILEGED>
{
    Timeout GetWeight() const override
    {
        constexpr stk::Weight weight = 30;

    #if STK_BENCH_USE_PT32
        return stk::sched::SwitchStrategyPT32_TS::MakeWeight(weight, weight);
    #else
        return static_cast<stk::Weight>(weight);
    #endif
    }

#if STK_BENCH_USE_PT32
    stk::Timeout GetTimeSlice() const override
    {
        return static_cast<stk::Timeout>(stk::GetTicksFromMs(1));
    }
#endif

private:
    void Run() override
    {
        for (int32_t test = 0; test < SYNC_COUNT; ++test)
        {
            SyncBench::Begin(test);
            if (IsSharedMutexTest(test))
                MutexSharedStatsReset();
            Prime(test);

            g_Enable = false;
            g_Ticks  = 0;
            g_Done   = 0;
            g_Phase  = test; // start the test

            stk::Sleep(SLEEP_GRANULARITY);

            while (g_Done != _STK_BENCH_TASK_MAX)
            {
                stk::Sleep(1);
            }

            SyncBench::End(test);
            if (IsSharedMutexTest(test))
                MutexSharedStatsShow(SyncBench::Name(test));
        }

        SyncBench::ShowResults();
    }
};
static ControllerTask g_Controller;

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    g_Kernel.Initialize();

    for (int32_t i = 0; i < _STK_BENCH_TASK_MAX; ++i)
    {
        g_Workers[i].Initialize(i);
        g_Kernel.AddTask(&g_Workers[i]);
    }

    g_Kernel.AddTask(&g_Controller);

    g_Kernel.Start();
    for (;;);
    return 0;
}
