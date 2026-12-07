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

#define _STK_MUTEXPRIO_STACK_SIZE 384

namespace stk {
namespace test {
namespace mutexprio {

static const Weight W_LOW  = 1;  // task 0: owner of the mutex
static const Weight W_HIGH = 10; // task 1: first waiter
static const Weight W_MID  = 8;  // task 2: second waiter

enum EScenario
{
    SC_BOOST          = 0, // a waiter boosts the owner, the boost is dropped by Unlock() (both policies)
    SC_RELEASE_RETAKE = 1, // release: the unlocker takes the lock again ahead of the woken waiter, the waiter re-waits and boosts it
    SC_RELEASE_FAST   = 2  // release: the unlocker takes the lock again while another waiter is still waiting, boost from it at once
};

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

// observations, -1 = not set
static volatile int32_t g_Boosted    = -1; // owner weight while a waiter is blocked on the mutex
static volatile int32_t g_Restored   = -1; // owner weight after the final Unlock()
static volatile int32_t g_Retaken    = -1; // unlocker took the lock again before the woken waiter (1) or not (0)
static volatile int32_t g_RetakeW    = -1; // owner weight right after it took the lock again
static volatile int32_t g_Waiter1Own = 0;  // task 1 owned the mutex at depth 1 after Lock()
static volatile int32_t g_Waiter2Own = 0;  // task 2 owned the mutex at depth 1 after Lock()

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
        g_Mutex->Lock();

        stk::Sleep(50); // task 1 (at 10 ms) and task 2 (at 20 ms) block

        if (m_scenario == SC_BOOST)
        {
            g_Boosted = WeightOfCurrent();

            g_Mutex->Unlock();
            g_Restored = WeightOfCurrent();
            return;
        }

        g_Mutex->Unlock(); // wakes task 1 (highest priority waiter)

        // release policy: nobody owns the lock now, take it again before the woken task runs
        const bool retaken = g_Mutex->TryLock();

        g_Retaken = retaken ? 1 : 0;

        if (retaken)
        {
            g_RetakeW = WeightOfCurrent();

            // task 1 runs while this task sleeps: it finds the lock taken, blocks and boosts this task
            stk::Sleep(30);

            g_Boosted = WeightOfCurrent();

            g_Mutex->Unlock();
        }

        g_Restored = WeightOfCurrent();
    }

    // tasks 1, 2: higher priority, block on the mutex
    void RunWaiter()
    {
        stk::Sleep(m_id == 1 ? 10 : 20);

        g_Mutex->Lock();

        if (m_id == 1)
            g_Waiter1Own = OwnedByCurrent() ? 1 : 0;
        else
            g_Waiter2Own = OwnedByCurrent() ? 1 : 0;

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

    g_Kernel.AddTask(&owner);
    g_Kernel.AddTask(&waiter1);

    if (scenario == SC_RELEASE_FAST)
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
        { "Release_RetakeFast",  &g_MutexRelease, SC_RELEASE_FAST,   true  }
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
