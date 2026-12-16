/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#include <stk_config.h>
#include <stk.h>
#include <sync/stk_sync.h>
#include <assert.h>
#include <stdio.h>

#include "stktest_context.h"

using namespace stk;
using namespace stk::test;

STK_TEST_DECL_ASSERT;

/*! \file  test_preempt.cpp
    \brief A task woken by a sync object preempts the signaling task right away if the strategy says so
           (ITaskSwitchStrategy::IsPreemptedBy), not on the next tick.
    \note  The signaling task aligns itself to a tick boundary with Sleep() before it signals, so that a tick can not
           switch tasks between the signal and the check which follows it.
*/

#if defined(__aarch64__)
#define _STK_PREEMPT_STACK_SIZE 512
#elif defined(__ARM_ARCH_6M__) // 8 KB of RAM on the STM32F0 board, the tasks of a case live on the main stack
#define _STK_PREEMPT_STACK_SIZE 128
#else
#define _STK_PREEMPT_STACK_SIZE 384
#endif

namespace stk {
namespace test {
namespace preempt {

enum EScenario
{
    SC_MUTEX = 0,
    SC_FASTMUTEX,
    SC_UNFAIRMUTEX,
    SC_SEMAPHORE,
    SC_EVENT,
    SC_EVENTFLAGS,
    SC_CONDVAR,
    SC_OUTER_CS,     // switch is deferred until the outermost critical section is left
    SC_SCHED_LOCK,   // no switch while the scheduler is locked
    SC_DOUBLE_WAKE,  // two waiters woken one by one inside one critical section
    SC_LOWER_WAITER, // a lower priority waiter does not preempt
    SC_SIGNAL_WAIT,  // signal, then block inside the same critical section, while the switch is still pending
    SC_COUNT
};

static const char *const NAMES[SC_COUNT] =
{
    "Mutex", "FastMutex", "UnfairMutex", "Semaphore", "Event", "EventFlags", "CondVar",
    "OuterCriticalSection", "SchedulerLock", "DoubleWake", "LowerWaiter", "SignalThenWait"
};

static sync::Mutex             g_Mutex;
static sync::FastMutex         g_FastMutex;
static sync::UnfairMutex       g_UnfairMutex;
static sync::Semaphore         g_SemA;
static sync::Semaphore         g_SemB;
static sync::Event             g_Event;
static sync::EventFlags        g_Flags;
static sync::ConditionVariable g_Cond;
static sync::Mutex             g_CondMutex;

static volatile int32_t g_Ran;    // bit 0: waiter A resumed, bit 1: waiter B resumed
static volatile int32_t g_Inside; // value of g_Ran while the switch must be held off
static volatile int32_t g_After;  // value of g_Ran right after it must have happened
static volatile int32_t g_Stack;  // locals of the signaling task survived the switches

static const int32_t ROUNDS = 8;  // each scenario repeats to exercise the context save/restore

static void WaiterBlock(int32_t scenario, uint8_t id)
{
    switch (scenario)
    {
    case SC_MUTEX:       g_Mutex.Lock(); break;
    case SC_FASTMUTEX:   g_FastMutex.Lock(); break;
    case SC_UNFAIRMUTEX: g_UnfairMutex.Lock(); break;
    case SC_EVENT:       g_Event.Wait(); break;
    case SC_EVENTFLAGS:  g_Flags.Wait(1U); break;
    case SC_CONDVAR:     g_CondMutex.Lock(); g_Cond.Wait(g_CondMutex); break;
    default:             (id == 1 ? g_SemB : g_SemA).Wait(); break;
    }
}

static void WaiterRelease(int32_t scenario)
{
    switch (scenario)
    {
    case SC_MUTEX:       g_Mutex.Unlock(); break;
    case SC_FASTMUTEX:   g_FastMutex.Unlock(); break;
    case SC_UNFAIRMUTEX: g_UnfairMutex.Unlock(); break;
    case SC_CONDVAR:     g_CondMutex.Unlock(); break;
    default:             break;
    }
}

static void OwnerAcquire(int32_t scenario)
{
    switch (scenario)
    {
    case SC_MUTEX:       g_Mutex.Lock(); break;
    case SC_FASTMUTEX:   g_FastMutex.Lock(); break;
    case SC_UNFAIRMUTEX: g_UnfairMutex.Lock(); break;
    default:             break;
    }
}

static void Signal(int32_t scenario)
{
    switch (scenario)
    {
    case SC_MUTEX:       g_Mutex.Unlock(); break;
    case SC_FASTMUTEX:   g_FastMutex.Unlock(); break;
    case SC_UNFAIRMUTEX: g_UnfairMutex.Unlock(); break;
    case SC_EVENT:       g_Event.Set(); break;
    case SC_EVENTFLAGS:  g_Flags.Set(1U); break;
    case SC_CONDVAR:     g_Cond.NotifyOne(); break;
    default:             g_SemA.Signal(); break;
    }
}

// id 0: signaling task, ids 1 and 2: waiters (2 is used by SC_DOUBLE_WAKE only)
template <EAccessMode _AccessMode>
class PreemptTask : public Task<_STK_PREEMPT_STACK_SIZE, _AccessMode>
{
    uint8_t m_id;
    int32_t m_scenario;

public:
    PreemptTask(uint8_t id, int32_t scenario) : m_id(id), m_scenario(scenario)
    {}

    Weight GetWeight() const override
    {
        const bool lower = (m_scenario == SC_LOWER_WAITER);

        if (m_id == 0)
            return (lower ? 10 : 1);

        // SC_DOUBLE_WAKE: waiter A (id 1) is above the signaling task, waiter B (id 2) is above A
        if (m_scenario == SC_DOUBLE_WAKE)
            return (m_id == 1 ? 5 : 10);

        return (lower ? 1 : 10);
    }

private:
    void Run() override
    {
        if (m_id == 0)
            RunSignaler();
        else
            RunWaiter();
    }

    void RunWaiter()
    {
        const int32_t bit = (m_id == 1 ? 1 : 2);

        for (int32_t i = 0; i < ROUNDS; ++i)
        {
            stk::Sleep(5); // the signaling task takes the object first

            // SC_DOUBLE_WAKE: id 1 waits on A, id 2 on B
            WaiterBlock(m_scenario, static_cast<uint8_t>(m_id - 1));

            g_Ran |= bit;

            WaiterRelease(m_scenario);
        }
    }

    void RunSignaler()
    {
        volatile uint32_t canary = 0xC0FFEE00U;

        for (int32_t i = 0; i < ROUNDS; ++i)
        {
            OwnerAcquire(m_scenario);

            stk::Sleep(10); // waiters block; wakes up right after a tick

            g_Ran = 0;

            if (m_scenario == SC_OUTER_CS)
            {
                {
                    const hw::CriticalSection::ScopedLock cs_;
                    Signal(m_scenario);
                    g_Inside |= g_Ran;
                }
                g_After &= g_Ran;
            }
            else
            if (m_scenario == SC_SCHED_LOCK)
            {
                {
                    const ScopedSchedulerLock lock_;
                    Signal(m_scenario);
                    g_Inside |= g_Ran;
                }
                stk::Sleep(2);
                g_After &= g_Ran;
            }
            else
            if (m_scenario == SC_DOUBLE_WAKE)
            {
                {
                    const hw::CriticalSection::ScopedLock cs_;
                    g_SemA.Signal(); // pends a switch to A
                    g_SemB.Signal(); // must not run the FSM a second time
                    g_Inside |= g_Ran;
                }
                stk::Sleep(2);
                g_After &= g_Ran;
            }
            else
            if (m_scenario == SC_LOWER_WAITER)
            {
                Signal(m_scenario);
                g_Inside |= g_Ran;
                stk::Sleep(2);
                g_After &= g_Ran;
            }
            else
            if (m_scenario == SC_SIGNAL_WAIT)
            {
                sync::ScopedCriticalSection cs_;
                g_SemA.Signal();
                if (g_Cond.Wait(cs_, 5)) // nobody notifies: must time out
                    g_Stack = 0;
                g_After &= g_Ran;
            }
            else
            {
                Signal(m_scenario);
                g_After &= g_Ran; // no tick in between: true only if the waiter preempted this task
            }

            if (canary != 0xC0FFEE00U)
                g_Stack = 0;
        }
    }
};

static Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, 3, sched::SwitchStrategyFP32, PlatformDefault> g_Kernel;

template <EAccessMode _AccessMode>
static bool RunCase(int32_t scenario, const char *mode)
{
    static PreemptTask<_AccessMode> *tasks[3];

    PreemptTask<_AccessMode> t0(0, scenario), t1(1, scenario), t2(2, scenario);
    tasks[0] = &t0;
    tasks[1] = &t1;
    tasks[2] = &t2;

    const bool two = (scenario == SC_DOUBLE_WAKE);

    g_Ran    = 0;
    g_Inside = 0;
    g_After  = (two ? 3 : 1);
    g_Stack  = 1;

    g_Kernel.AddTask(tasks[0]);
    g_Kernel.AddTask(tasks[1]);
    if (two)
        g_Kernel.AddTask(tasks[2]);

    g_Kernel.Start();

    const bool passed = (g_Inside == 0) && (g_After == (two ? 3 : 1)) && (g_Stack == 1);

    printf("Test: %s (%s): inside=%d after=%d stack=%d %s\n", NAMES[scenario], mode,
        (int)g_Inside, (int)g_After, (int)g_Stack, (passed ? "PASS" : "FAIL"));

    return passed;
}

// preemption-threshold: only a priority above the threshold of the running task preempts it
typedef sched::SwitchStrategyPT32 Pt;

static Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, 2, Pt, PlatformDefault> g_KernelPt;
static volatile int32_t g_PtSeen;

class PtTask : public Task<_STK_PREEMPT_STACK_SIZE, ACCESS_PRIVILEGED>
{
    uint8_t  m_id;
    uint16_t m_prio;

public:
    PtTask(uint8_t id, uint16_t prio) : m_id(id), m_prio(prio)
    {}

    Weight GetWeight() const override
    {
        return (m_id == 0 ? Pt::MakeWeight(1, 9) : Pt::MakeWeight(m_prio, m_prio));
    }

private:
    void Run() override
    {
        if (m_id == 0)
        {
            stk::Sleep(10);
            g_Ran = 0;
            g_SemA.Signal();
            g_PtSeen = g_Ran;
        }
        else
        {
            g_SemA.Wait();
            g_Ran = 1;
        }
    }
};

static bool RunPtCase(const char *name, uint16_t prio, int32_t expected)
{
    PtTask owner(0, 0), waiter(1, prio);

    g_PtSeen = -1;

    g_KernelPt.AddTask(&owner);
    g_KernelPt.AddTask(&waiter);
    g_KernelPt.Start();

    const bool passed = (g_PtSeen == expected);

    printf("Test: %s: seen=%d expected=%d %s\n", name, (int)g_PtSeen, (int)expected, (passed ? "PASS" : "FAIL"));

    return passed;
}

} // namespace preempt
} // namespace test
} // namespace stk

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    using namespace stk::test::preempt;

    TestContext::ShowTestSuitePrologue();

    int failures = 0, total = 0;

    g_Kernel.Initialize();

    for (int32_t sc = 0; sc < SC_COUNT; ++sc)
    {
        total += 2;
        failures += (RunCase<ACCESS_PRIVILEGED>(sc, "privileged") ? 0 : 1);
        failures += (RunCase<ACCESS_USER>(sc, "user") ? 0 : 1);
    }

    // one kernel per core: the second one takes over the platform once the first is done with it
    g_KernelPt.Initialize();

    total += 2;
    failures += (RunPtCase("PT32_BelowThreshold", 8, 0) ? 0 : 1);
    failures += (RunPtCase("PT32_AboveThreshold", 10, 1) ? 0 : 1);

    const int32_t result = (failures == 0 ? TestContext::SUCCESS_EXIT_CODE : TestContext::DEFAULT_FAILURE_EXIT_CODE);

    printf("##############\n");
    printf("Total tests: %d\n", total);
    printf("Failures: %d\n", failures);

    TestContext::ShowTestSuiteEpilogue(result);
    return result;
}
