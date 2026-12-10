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

/*! \file  test_mutexprio.cpp
    \brief Priority inheritance of sync::Mutex with sched::SwitchStrategyFP32, for both unlock policies
           (Mutex::UNLOCK_HANDOFF and Mutex::UNLOCK_RELEASE).
    \note  The effective weight of a task (IKernelService::GetWeight(tid)) is its priority including the boost donated
           by the tasks blocked on a mutex it owns.
*/

#if defined(__aarch64__) // 31 x 64-bit GPRs + 32 Advanced SIMD registers are saved on the stack of a task, printf() needs more
#define _STK_MUTEXPRIO_STACK_SIZE 512
#else
#define _STK_MUTEXPRIO_STACK_SIZE 384
#endif

namespace stk {
namespace test {
namespace mutexprio {

static const Weight W_LOW  = 1;  // task 0: owner of the mutex
static const Weight W_HIGH = 10; // task 1: first waiter (second in SC_LOW_FIRST)
static const Weight W_MID  = 8;  // task 2: second waiter (first in SC_LOW_FIRST)

enum EScenario
{
    SC_BOOST          = 0, // a waiter boosts the owner, the boost is dropped by Unlock() (both policies)
    SC_RELEASE_RETAKE = 1, // release: the unlocker takes the lock again ahead of the woken waiter, the waiter re-waits and boosts it
    SC_RELEASE_FAST   = 2, // release: the unlocker takes the lock again while another waiter is still waiting, boost from it at once
    SC_LOW_FIRST      = 3, // the lower priority waiter queues first: the boost must follow the highest waiter, not the list
                           // head, and the higher priority waiter must be served first although it arrived later
    SC_LEAVE_TIMEOUT  = 4, // the highest waiter leaves by timeout while a lower one still waits: the owner must drop to the
                           // remaining waiter's weight, not to its base weight (RestoreWeight(tid, sobj) path)
    SC_LEAVE_CANCEL   = 5  // same, the highest waiter leaves by IKernel::CancelTaskWait()
};

static const Timeout LEAVE_TIMEOUT = 15; // SC_LEAVE_TIMEOUT: task 1 waits from 20 to ~35 ticks

static Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, 3, sched::SwitchStrategyFP32, PlatformDefault> g_Kernel;

// both mutexes serve the highest priority waiter first
static sync::Mutex       g_MutexHandoff(WAIT_ORDER_PRIORITY);
static sync::UnfairMutex g_MutexRelease(WAIT_ORDER_PRIORITY);
static stk::IMutex      *g_Mutex = &g_MutexHandoff; // generic interface: Lock(), TryLock(), Unlock() only
static bool              g_Release = false;         // g_Mutex is g_MutexRelease (true) or g_MutexHandoff (false)

// stk::IMutex has no state queries, ask the concrete mutex which g_Mutex points to
static inline TId MutexOwner()
{
    return g_Release ? g_MutexRelease.GetOwner() : g_MutexHandoff.GetOwner();
}

static inline uint16_t MutexDepth()
{
    return g_Release ? g_MutexRelease.GetRecursionCount() : g_MutexHandoff.GetRecursionCount();
}

// stk::IMutex has no timed lock, and Lock() absorbs a cancellation (retries), so the leave scenarios need TimedLockEx()
static inline EWaitResult MutexTimedLockEx(Timeout timeout_ticks)
{
    return g_Release ? g_MutexRelease.TimedLockEx(timeout_ticks) : g_MutexHandoff.TimedLockEx(timeout_ticks);
}

// observations, -1 = not set
static volatile int32_t g_Boosted    = -1; // owner weight while a waiter is blocked on the mutex
static volatile int32_t g_Restored   = -1; // owner weight after the final Unlock()
static volatile int32_t g_Retaken    = -1; // unlocker took the lock again before the woken waiter (1) or not (0)
static volatile int32_t g_RetakeW    = -1; // owner weight right after it took the lock again
static volatile int32_t g_Waiter1Own = 0;  // task 1 owned the mutex at depth 1 after Lock()
static volatile int32_t g_Waiter2Own = 0;  // task 2 owned the mutex at depth 1 after Lock()

// SC_LOW_FIRST observations, -1 = not set
static volatile TId::ValueType g_OwnerTid = 0; // id of task 0, so that a waiter can sample its weight
static volatile int32_t g_BoostEarly = -1; // owner weight with only the lower priority waiter (task 2) blocked
static volatile int32_t g_AcqSeq     = 0;  // acquisition counter
static volatile int32_t g_Acq1       = -1; // order in which task 1 acquired the mutex (1 = first)
static volatile int32_t g_Acq2       = -1; // order in which task 2 acquired the mutex
static volatile int32_t g_Waiter1W   = -1; // task 1 weight while it owns the mutex (task 2 still waiting)
static volatile int32_t g_Waiter2W   = -1; // task 2 weight while it owns the mutex (nobody waiting)

// SC_LEAVE_* observations, -1 = not set
static ITask           *g_Waiter1Task = nullptr; // task 1, target of CancelTaskWait() in SC_LEAVE_CANCEL
static volatile int32_t g_LeaveResult = -1; // EWaitResult of task 1's TimedLockEx()
static volatile int32_t g_LeaveW      = -1; // owner weight sampled by task 1 right after its wait ended
static volatile int32_t g_AfterLeave  = -1; // owner weight sampled by the owner after task 1 left (task 2 still waiting)

static inline Weight WeightOfCurrent()
{
    IKernelService *const svc = IKernelService::GetInstance();
    return svc->GetWeight(svc->GetTid());
}

static inline bool OwnedByCurrent()
{
    return (MutexOwner() == IKernelService::GetInstance()->GetTid()) && (MutexDepth() == 1U);
}

template <EAccessMode _AccessMode>
class PrioTask : public Task<_STK_MUTEXPRIO_STACK_SIZE, _AccessMode>
{
    uint8_t m_id;
    int32_t m_scenario;

public:
    PrioTask(uint8_t id, int32_t scenario) : m_id(id), m_scenario(scenario)
    {}

    Weight GetWeight() const override
    {
        return (m_id == 0 ? W_LOW : (m_id == 1 ? W_HIGH : W_MID));
    }

private:
    void Run() override
    {
        if (m_id == 0)
            RunOwner();
        else
            RunWaiter();
    }

    // task 0: lowest priority, holds the mutex while the others block on it
    void RunOwner()
    {
        g_OwnerTid = IKernelService::GetInstance()->GetTid().Value;

        g_Mutex->Lock();

        if ((m_scenario == SC_LEAVE_TIMEOUT) || (m_scenario == SC_LEAVE_CANCEL))
        {
            RunOwnerLeave(); // has its own timeline (the 50 ms sleep is split there)
            return;
        }

        stk::Sleep(50); // the waiters block at 10 ms and 20 ms (order depends on the scenario)

        if ((m_scenario == SC_BOOST) || (m_scenario == SC_LOW_FIRST))
        {
            // SC_LOW_FIRST: task 2 (W_MID) queued first, task 1 (W_HIGH) later: the boost must be W_HIGH
            g_Boosted = WeightOfCurrent();

            g_Mutex->Unlock(); // must serve task 1 although task 2 is at the head of the wait list
            g_Restored = WeightOfCurrent();
            return;
        }

        bool retaken;

        {
            // without the lock a tick between Unlock(), TryLock() and the reading below lets the woken task run
            // first: it may take the free lock (then task 2 too, and TryLock() finds nobody waiting), or block
            // again after TryLock() and boost this task before g_RetakeW is read. The scheduler lock keeps the
            // sequence in one piece (non-blocking Unlock() and TryLock() are allowed while locked).
            const ScopedSchedulerLock sched_lock_;

            g_Mutex->Unlock(); // wakes task 1 (highest priority waiter)

            // release policy: nobody owns the lock now, take it again before the woken task runs
            retaken = g_Mutex->TryLock();

            if (retaken)
            {
                g_RetakeW = WeightOfCurrent(); // boost of the tasks still waiting (task 2 in SC_RELEASE_FAST)
            }
        }

        g_Retaken = retaken ? 1 : 0;

        if (retaken)
        {
            // task 1 runs while this task sleeps: it finds the lock taken, blocks and boosts this task
            stk::Sleep(30);

            g_Boosted = WeightOfCurrent();

            g_Mutex->Unlock();
        }

        g_Restored = WeightOfCurrent();
    }

    // task 0 in SC_LEAVE_*: task 2 (W_MID) blocks at 10, task 1 (W_HIGH) at 20, task 1 leaves at ~35 (timeout)
    // or at 30 (cancelled by this task), task 2 must keep boosting this task until Unlock()
    void RunOwnerLeave()
    {
        stk::Sleep(25); // both waiters blocked (owner was stk::Sleep(50) in the other scenarios, here it is split)

        g_Boosted = WeightOfCurrent(); // W_HIGH: task 1 is the highest waiter

        if (m_scenario == SC_LEAVE_CANCEL)
        {
            stk::Sleep(5); // 30 ticks

            g_Kernel.CancelTaskWait(g_Waiter1Task); // task 1's TimedLockEx() returns WAIT_RESULT_CANCELED
        }

        stk::Sleep(m_scenario == SC_LEAVE_CANCEL ? 20 : 25); // 50 ticks: task 1 has left and restored this task's weight

        g_AfterLeave = WeightOfCurrent(); // W_MID: task 2 still waits

        g_Mutex->Unlock(); // task 2 gets the lock
        g_Restored = WeightOfCurrent();
    }

    // task 1 in SC_LEAVE_*: waits on the mutex until the timeout expires or the wait is cancelled
    void RunWaiterLeave()
    {
        stk::Sleep(20);

        const EWaitResult res = MutexTimedLockEx((m_scenario == SC_LEAVE_TIMEOUT) ? LEAVE_TIMEOUT : WAIT_INFINITE);

        g_LeaveResult = res;
        g_LeaveW      = IKernelService::GetInstance()->GetWeight(TId(g_OwnerTid));

        if (res == WAIT_RESULT_SIGNAL)
        {
            g_Mutex->Unlock(); // unexpected (Verify() fails), but do not leave the mutex locked
        }
    }

    // tasks 1, 2: higher priority, block on the mutex
    void RunWaiter()
    {
        if (((m_scenario == SC_LEAVE_TIMEOUT) || (m_scenario == SC_LEAVE_CANCEL)) && (m_id == 1))
        {
            RunWaiterLeave();
            return;
        }

        // normally task 1 (W_HIGH) queues first; SC_LOW_FIRST and SC_LEAVE_* reverse the arrival order
        const bool high_first = (m_scenario != SC_LOW_FIRST) && (m_scenario != SC_LEAVE_TIMEOUT) &&
            (m_scenario != SC_LEAVE_CANCEL);
        const bool queue_first = ((m_id == 1) == high_first);

        stk::Sleep(queue_first ? 10 : 20);

        if ((m_scenario == SC_LOW_FIRST) && (m_id == 1))
        {
            // only task 2 (W_MID) is blocked so far: the owner must already carry its boost
            g_BoostEarly = IKernelService::GetInstance()->GetWeight(TId(g_OwnerTid));
        }

        g_Mutex->Lock();

        const int32_t seq = ++g_AcqSeq;

        if (m_id == 1)
        {
            g_Waiter1Own = OwnedByCurrent() ? 1 : 0;
            g_Acq1       = seq;
            g_Waiter1W   = WeightOfCurrent();
        }
        else
        {
            g_Waiter2Own = OwnedByCurrent() ? 1 : 0;
            g_Acq2       = seq;
            g_Waiter2W   = WeightOfCurrent();
        }

        g_Mutex->Unlock();
    }
};

static void Reset(stk::IMutex *mutex, bool release)
{
    g_Mutex      = mutex;
    g_Release    = release;
    g_Boosted    = -1;
    g_Restored   = -1;
    g_Retaken    = -1;
    g_RetakeW    = -1;
    g_Waiter1Own = 0;
    g_Waiter2Own = 0;
    g_OwnerTid   = 0;
    g_BoostEarly = -1;
    g_AcqSeq     = 0;
    g_Acq1       = -1;
    g_Acq2       = -1;
    g_Waiter1W   = -1;
    g_Waiter2W   = -1;
    g_LeaveResult = -1;
    g_LeaveW      = -1;
    g_AfterLeave  = -1;
}

static bool Verify(int32_t scenario, bool release)
{
    bool ok = (g_Restored == W_LOW) && (MutexOwner() == TID_NONE) && (MutexDepth() == 0U);

    printf("  boosted=%d restored=%d retaken=%d retake_w=%d w1_own=%d w2_own=%d\n", (int)g_Boosted, (int)g_Restored,
        (int)g_Retaken, (int)g_RetakeW, (int)g_Waiter1Own, (int)g_Waiter2Own);

    if (scenario == SC_BOOST)
    {
        // task 1 blocks on the mutex: the owner is boosted to its priority, then it gets the lock
        ok = ok && (g_Boosted == W_HIGH) && (g_Waiter1Own == 1);
    }
    else
    if (scenario == SC_LOW_FIRST)
    {
        (void)release;

        printf("  boost_early=%d acq1=%d acq2=%d w1_w=%d w2_w=%d\n", (int)g_BoostEarly, (int)g_Acq1, (int)g_Acq2,
            (int)g_Waiter1W, (int)g_Waiter2W);

        ok = ok &&
            (g_BoostEarly == W_MID) &&                   // first (lower) waiter boosts the owner
            (g_Boosted == W_HIGH) &&                     // later, higher waiter raises the boost further
            (g_Waiter1Own == 1) && (g_Waiter2Own == 1) &&
            (g_Acq1 == 1) && (g_Acq2 == 2) &&            // served by priority, not by arrival
            (g_Waiter1W == W_HIGH) &&                    // new owner is not lowered by the remaining W_MID waiter
            (g_Waiter2W == W_MID);                       // last owner: no waiters left, no boost
    }
    else
    if ((scenario == SC_LEAVE_TIMEOUT) || (scenario == SC_LEAVE_CANCEL))
    {
        const int32_t expected = (scenario == SC_LEAVE_TIMEOUT) ? WAIT_RESULT_TIMEOUT : WAIT_RESULT_CANCELED;

        printf("  leave_result=%d leave_w=%d after_leave=%d w2_w=%d\n", (int)g_LeaveResult, (int)g_LeaveW,
            (int)g_AfterLeave, (int)g_Waiter2W);

        ok = ok &&
            (g_Boosted == W_HIGH) &&             // both waiters blocked: boosted by the highest one
            (g_LeaveResult == expected) &&       // task 1 left without the lock, for the intended reason
            (g_LeaveW == W_MID) &&               // dropped to the remaining waiter, not to W_LOW and not kept at W_HIGH
            (g_AfterLeave == W_MID) &&           // still W_MID when the owner runs again
            (g_Waiter1Own == 0) &&
            (g_Waiter2Own == 1) &&               // task 2 still served after task 1 left
            (g_Waiter2W == W_MID);
    }
    else
    {
        (void)release;

        // if the woken waiter ran first and took the lock there was no re-take: nothing special to check
        const bool retake_ok = (g_Retaken == 0) ? (g_Waiter1Own == 1) : (g_Retaken == 1) && (g_Waiter1Own == 1) &&
            (g_Boosted == W_HIGH); // task 1 re-waited and boosted the owner

        ok = ok && retake_ok;

        if (scenario == SC_RELEASE_FAST)
        {
            // task 2 is still in the wait list when the lock is taken again: the new owner is boosted by it at once
            ok = ok && (g_Waiter2Own == 1) && ((g_Retaken == 0) || (g_RetakeW == W_MID));
        }
    }

    return ok;
}

static bool RunCase(const char *name, stk::IMutex *mutex, int32_t scenario, bool release)
{
    printf("Test: %s\n", name);

    Reset(mutex, release);

    PrioTask<ACCESS_PRIVILEGED> owner(0, scenario);
    PrioTask<ACCESS_PRIVILEGED> waiter1(1, scenario);
    PrioTask<ACCESS_PRIVILEGED> waiter2(2, scenario);

    g_Waiter1Task = &waiter1;

    g_Kernel.AddTask(&owner);
    g_Kernel.AddTask(&waiter1);

    if ((scenario == SC_RELEASE_FAST) || (scenario == SC_LOW_FIRST) || (scenario == SC_LEAVE_TIMEOUT) ||
        (scenario == SC_LEAVE_CANCEL))
        g_Kernel.AddTask(&waiter2);

    g_Kernel.Start();

    const bool ok = Verify(scenario, release);

    printf("Result: %s\n", ok ? "PASS" : "FAIL");
    printf("--------------\n");

    return ok;
}

} // namespace mutexprio
} // namespace test
} // namespace stk

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    using namespace stk::test::mutexprio;

    TestContext::ShowTestSuitePrologue();

    int total_failures = 0, total_success = 0;

    printf("--------------\n");

    g_Kernel.Initialize();

    const struct { const char *name; stk::IMutex *mutex; int32_t scenario; bool release; } cases[] =
    {
        { "Handoff_Boost",       &g_MutexHandoff, SC_BOOST,          false },
        { "Release_Boost",       &g_MutexRelease, SC_BOOST,          true  },
        { "Release_Retake",      &g_MutexRelease, SC_RELEASE_RETAKE, true  },
        { "Release_RetakeFast",  &g_MutexRelease, SC_RELEASE_FAST,   true  },
        { "Handoff_LowFirst",    &g_MutexHandoff, SC_LOW_FIRST,      false },
        { "Release_LowFirst",    &g_MutexRelease, SC_LOW_FIRST,      true  },
        { "Handoff_LeaveTimeout", &g_MutexHandoff, SC_LEAVE_TIMEOUT, false },
        { "Release_LeaveTimeout", &g_MutexRelease, SC_LEAVE_TIMEOUT, true  },
        { "Handoff_LeaveCancel",  &g_MutexHandoff, SC_LEAVE_CANCEL,  false },
        { "Release_LeaveCancel",  &g_MutexRelease, SC_LEAVE_CANCEL,  true  }
    };

    for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); ++i)
    {
        if (RunCase(cases[i].name, cases[i].mutex, cases[i].scenario, cases[i].release))
            total_success++;
        else
            total_failures++;
    }

    int32_t final_result = (total_failures == 0 ? TestContext::SUCCESS_EXIT_CODE : TestContext::DEFAULT_FAILURE_EXIT_CODE);

    printf("##############\n");
    printf("Total tests: %d\n", total_failures + total_success);
    printf("Failures: %d\n", (int)total_failures);

    TestContext::ShowTestSuiteEpilogue(final_result);
    return final_result;
}
