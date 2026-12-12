/*
 * SuperTinyKernel™ (STK): Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#include <stk_config.h>
#include <stk.h>
#include <sync/stk_sync_event.h>
#include <assert.h>
#include <string.h>

#include "stktest_context.h"

using namespace stk;
using namespace stk::test;

STK_TEST_DECL_ASSERT;

#define _STK_EVT_TEST_TASKS_MAX   5
#define _STK_EVT_TEST_TIMEOUT     300
#define _STK_EVT_TEST_SHORT_SLEEP 10
#define _STK_EVT_TEST_LONG_SLEEP  100

#ifdef __ARM_ARCH_6M__
    #define _STK_EVT_STACK_SIZE   128 // ARM Cortex-M0
    #define STK_TASK
#elif defined(_STK_ARCH_RISC_V)
    #define _STK_EVT_STACK_SIZE   Max<uint32_t>(384U, STK_STACK_SIZE_MIN)
    #define STK_TASK              static
#elif defined(__aarch64__) // 31 x 64-bit GPRs + 32 Advanced SIMD registers are saved on the stack of a task, printf() needs more
    #define _STK_EVT_STACK_SIZE   512
    #define STK_TASK              static
#else
    #define _STK_EVT_STACK_SIZE   256
    #define STK_TASK              static
#endif

#ifndef _NEW
inline void *operator new(std::size_t, void *ptr) noexcept { return ptr; }
inline void operator delete(void *, void *) noexcept { /* nothing for placement delete */ }
#endif

namespace stk {
namespace test {

/*! \namespace stk::test::event
    \brief     Namespace of Event test.
 */
namespace event {

// Test results storage
static volatile int32_t g_TestResult = 0;
static volatile int32_t g_SharedCounter = 0;
static volatile int32_t g_AcquisitionOrder[_STK_EVT_TEST_TASKS_MAX] = {0};
static volatile int32_t g_OrderIndex = 0;
static volatile bool    g_TestComplete = false;

// Kernel
static Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, _STK_EVT_TEST_TASKS_MAX, sched::SwitchStrategyRR, PlatformDefault> g_Kernel;

// Test event (re-constructed per test via ResetTestState)
static sync::Event g_TestEvent;

// Delete-with-waiter test state (see DeleteWithWaiterTask): a dedicated event which is destroyed while a task waits
// for it, g_TestEvent must stay untouched
alignas(sync::Event) static uint8_t g_DeleteEventStorage[sizeof(sync::Event)];
static sync::Event *volatile        g_DeleteEvent = nullptr;

// Cancellation test state (see CancelWaitTask)
static ITask * volatile g_Victim                 = nullptr;     // task whose wait gets cancelled (task 1)
static volatile TId::ValueType     g_VictimTid              = TID_NONE.Value;    // same, as TId (for SleepCancel)
static volatile int32_t g_VictimResult[2]        = {-100, -100}; // EWaitResult of task 1 / task 2 (-100 = not set)
static volatile int64_t g_VictimElapsed[2]       = {0, 0};      // ms spent in WaitEx() by task 1 / task 2
static volatile int64_t g_VictimSleepElapsed     = 0;           // ms spent in Sleep() by task 1 after its wait ended

// Scenario selector of CancelWaitTask. It is a global, not a constructor argument, because RunTest() declares
// tasks 0-2 as 'static': a static local is constructed only once per template instantiation (on the first
// RunTest<CancelWaitTask> call), so a constructor argument would silently keep the value of the first case.
// Set by main() before each RunTest() call.
static volatile int32_t g_CancelParam            = 0;

// Cancel the wait of g_Victim either via IKernel::CancelTaskWait() or via stk::SleepCancel()
static void CancelVictim(bool use_sleep_cancel)
{
    if (use_sleep_cancel)
        stk::SleepCancel(TId(g_VictimTid));
    else
        g_Kernel.CancelTaskWait(g_Victim);
}

/*! \class AutoResetBasicTask
    \brief Tests auto-reset event: Set() wakes exactly one waiting task then resets.
    \note  Verifies that after Set() the event returns to non-signaled state so that
           subsequent Wait() calls block. Only one of the four waiting tasks must be
           woken per Set(); the total woken count must equal the number of Set() calls.
*/
template <EAccessMode _AccessMode>
class AutoResetBasicTask : public Task<_STK_EVT_STACK_SIZE, _AccessMode>
{
    uint8_t m_task_id;
    int32_t m_iterations;

public:
    AutoResetBasicTask(uint8_t task_id, int32_t iterations) : m_task_id(task_id), m_iterations(iterations)
    {}

private:
    void Run()
    {
        if (m_task_id == 0)
        {
            // Task 0: producer - fire one Set() per iteration; each must wake exactly one consumer
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP); // let consumers block first

            for (int32_t i = 0; i < m_iterations; ++i)
            {
                g_TestEvent.Set();
                stk::Delay(1); // pace so consumer can unblock between signals
            }

            stk::Sleep(_STK_EVT_TEST_LONG_SLEEP);

            printf("auto-reset basic: counter=%d (expected %d)\n",
                (int)g_SharedCounter, (int)m_iterations);

            if (g_SharedCounter == m_iterations)
                g_TestResult = 1;
        }
        else
        {
            // Tasks 1-4: consumers - each loops waiting for the event
            for (int32_t i = 0; i < m_iterations; ++i)
            {
                if (g_TestEvent.Wait(_STK_EVT_TEST_TIMEOUT))
                    ++g_SharedCounter;
            }
        }
    }
};

/*! \class ManualResetBasicTask
    \brief Tests manual-reset event: Set() wakes all waiting tasks and state stays signaled.
    \note  Verifies that one Set() releases all four consumer tasks and that the event
           remains signaled (so a late-arriving Wait() on the still-set event also succeeds),
           and that Reset() then clears the state.
*/
template <EAccessMode _AccessMode>
class ManualResetBasicTask : public Task<_STK_EVT_STACK_SIZE, _AccessMode>
{
    uint8_t m_task_id;

public:
    ManualResetBasicTask(uint8_t task_id, int32_t) : m_task_id(task_id)
    {}

private:
    void Run()
    {
        if (m_task_id == 0)
        {
            // Task 0: let all consumers block, then fire a single Set()
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP);

            g_TestEvent.Set();

            stk::Sleep(_STK_EVT_TEST_LONG_SLEEP);

            // All 4 consumers must have woken; event still signaled before Reset()
            bool still_signaled = g_TestEvent.TryWait(); // fast-path check, does NOT reset (manual-reset)
            g_TestEvent.Reset();

            printf("manual-reset basic: counter=%d (expected %d), still_signaled=%d (expected 1)\n",
                (int)g_SharedCounter, (int)(_STK_EVT_TEST_TASKS_MAX - 1), (int)still_signaled);

            if ((g_SharedCounter == (_STK_EVT_TEST_TASKS_MAX - 1)) && still_signaled)
                g_TestResult = 1;
        }
        else
        {
            // Tasks 1-4: each waits for the single Set(); all should be released
            if (g_TestEvent.Wait(_STK_EVT_TEST_TIMEOUT))
                ++g_SharedCounter;
        }
    }
};

/*! \class InitialStateTask
    \brief Tests event constructed with initial_state=true.
    \note  Verifies that Wait() returns immediately on the fast path without any
           preceding Set(), and that the auto-reset clears the state so the next
           Wait() blocks as expected.
*/
template <EAccessMode _AccessMode>
class InitialStateTask : public Task<_STK_EVT_STACK_SIZE, _AccessMode>
{
    uint8_t m_task_id;

public:
    InitialStateTask(uint8_t task_id, int32_t) : m_task_id(task_id)
    {}

private:
    void Run()
    {
        if (m_task_id == 1)
        {
            // First Wait() must succeed immediately (initial_state=true, auto-reset clears it)
            if (g_TestEvent.Wait(_STK_EVT_TEST_SHORT_SLEEP))
                ++g_SharedCounter;

            // Second Wait() must time out: event was auto-reset by the first Wait()
            bool second = g_TestEvent.Wait(_STK_EVT_TEST_SHORT_SLEEP);

            if (!second)
                ++g_SharedCounter;
        }

        if (m_task_id == 0)
        {
            stk::Sleep(_STK_EVT_TEST_LONG_SLEEP);

            printf("initial state: counter=%d (expected 2)\n", (int)g_SharedCounter);

            if (g_SharedCounter == 2)
                g_TestResult = 1;
        }
    }
};

/*! \class TimeoutWaitTask
    \brief Tests Wait() timeout behavior.
    \note  Verifies that Wait() returns false within the expected time window when
           no Set() is called, and that a subsequent Wait() succeeds once Set() fires.
*/
template <EAccessMode _AccessMode>
class TimeoutWaitTask : public Task<_STK_EVT_STACK_SIZE, _AccessMode>
{
    uint8_t m_task_id;

public:
    TimeoutWaitTask(uint8_t task_id, int32_t) : m_task_id(task_id)
    {}

private:
    void Run()
    {
        if (m_task_id == 0)
        {
            // Task 0: withhold Set() well past the timeout window, then fire it
            stk::Sleep(200);
            g_TestEvent.Set();
        }
        else
        if (m_task_id == 1)
        {
            // Task 1: Wait with 50-tick timeout; must expire before task 0 fires Set()
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP);

            int64_t start   = GetTimeNowMs();
            bool acquired   = g_TestEvent.Wait(50);
            int64_t elapsed = GetTimeNowMs() - start;

            if (!acquired && elapsed >= 45 && elapsed <= 60)
                ++g_SharedCounter;

            if (acquired)
                g_TestEvent.Reset(); // return state to non-signaled if unexpectedly acquired
        }
        else
        if (m_task_id == 2)
        {
            // Task 2: Wait with generous timeout after task 0 fires Set()
            stk::Sleep(210);

            if (g_TestEvent.Wait(100))
                ++g_SharedCounter;
        }

        if (m_task_id == 2)
        {
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP);

            printf("timeout wait: counter=%d (expected 2)\n", (int)g_SharedCounter);

            if (g_SharedCounter == 2)
                g_TestResult = 1;
        }
    }
};

/*! \class TryWaitTask
    \brief Tests TryWait() non-blocking poll behavior.
    \note  Verifies that TryWait() returns false immediately on a non-signaled event,
           and returns true (and auto-resets) when the event is already signaled.
*/
template <EAccessMode _AccessMode>
class TryWaitTask : public Task<_STK_EVT_STACK_SIZE, _AccessMode>
{
    uint8_t m_task_id;

public:
    TryWaitTask(uint8_t task_id, int32_t) : m_task_id(task_id)
    {}

private:
    void Run()
    {
        if (m_task_id == 1)
        {
            // TryWait on a non-signaled event must return false immediately
            int64_t start   = GetTimeNowMs();
            bool acquired   = g_TestEvent.TryWait();
            int64_t elapsed = GetTimeNowMs() - start;

            if (!acquired && elapsed < _STK_EVT_TEST_SHORT_SLEEP)
                ++g_SharedCounter;
        }
        else
        if (m_task_id == 2)
        {
            // Signal the event, then TryWait must return true and auto-reset it
            g_TestEvent.Set();

            int64_t start   = GetTimeNowMs();
            bool acquired   = g_TestEvent.TryWait();
            int64_t elapsed = GetTimeNowMs() - start;

            if (acquired && elapsed < _STK_EVT_TEST_SHORT_SLEEP)
                ++g_SharedCounter;

            // Verify auto-reset: a second TryWait must now return false
            if (!g_TestEvent.TryWait())
                ++g_SharedCounter;
        }

        if (m_task_id == 0)
        {
            stk::Sleep(_STK_EVT_TEST_LONG_SLEEP);

            printf("try-wait: counter=%d (expected 3)\n", (int)g_SharedCounter);

            if (g_SharedCounter == 3)
                g_TestResult = 1;
        }
    }
};

/*! \class ResetManualTask
    \brief Tests Reset() on a manual-reset event.
    \note  Verifies that Reset() clears the signaled state and that subsequent Wait()
           calls block correctly; also verifies Reset() return value (true on actual
           state change, false if already non-signaled).
*/
template <EAccessMode _AccessMode>
class ResetManualTask : public Task<_STK_EVT_STACK_SIZE, _AccessMode>
{
    uint8_t m_task_id;

public:
    ResetManualTask(uint8_t task_id, int32_t) : m_task_id(task_id)
    {}

private:
    void Run()
    {
        if (m_task_id == 0)
        {
            // Set the event (manual-reset), verify state, then Reset() and verify block
            bool set_changed   = g_TestEvent.Set();
            bool reset_changed = g_TestEvent.Reset();
            bool reset_again   = g_TestEvent.Reset(); // already non-signaled: must return false

            // Both tasks 1 and 2 were sleeping during Set/Reset; they should now time out
            stk::Sleep(_STK_EVT_TEST_LONG_SLEEP);

            printf("reset manual: set_changed=%d (expected 1), reset_changed=%d (expected 1), "
                "reset_again=%d (expected 0), counter=%d (expected 0)\n",
                (int)set_changed, (int)reset_changed, (int)reset_again, (int)g_SharedCounter);

            if (set_changed && reset_changed && !reset_again && (g_SharedCounter == 0))
                g_TestResult = 1;
        }
        else
        if (m_task_id == 1)
        {
            // Wait after Reset(); must time out because event was reset before we got here
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP); // ensure task 0 has Set+Reset'd by now

            bool acquired = g_TestEvent.Wait(_STK_EVT_TEST_SHORT_SLEEP);

            if (!acquired)
                ; // expected; do not count
            else
                ++g_SharedCounter; // unexpected wake counts as a failure
        }
        else
        if (m_task_id == 2)
        {
            // Same as task 1: must also time out
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP);

            bool acquired = g_TestEvent.Wait(_STK_EVT_TEST_SHORT_SLEEP);

            if (acquired)
                ++g_SharedCounter; // unexpected wake counts as a failure
        }
    }
};

/*! \class PulseAutoResetTask
    \brief Tests Pulse() on an auto-reset event.
    \note  Verifies that Pulse() releases exactly one waiting task then resets the
           event to non-signaled regardless of whether a waiter was present.
*/
template <EAccessMode _AccessMode>
class PulseAutoResetTask : public Task<_STK_EVT_STACK_SIZE, _AccessMode>
{
    uint8_t m_task_id;
    int32_t m_iterations;

public:
    PulseAutoResetTask(uint8_t task_id, int32_t iterations) : m_task_id(task_id), m_iterations(iterations)
    {}

private:
    void Run()
    {
        if (m_task_id == 0)
        {
            // Producer: one Pulse() per iteration wakes exactly one consumer
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP); // let consumers block first

            for (int32_t i = 0; i < m_iterations; ++i)
            {
                g_TestEvent.Pulse();
                stk::Delay(1);
            }

            stk::Sleep(_STK_EVT_TEST_LONG_SLEEP);

            // Pulse with no waiters must leave event non-signaled
            g_TestEvent.Pulse(); // no one waiting
            bool still_signaled = g_TestEvent.TryWait();

            printf("pulse auto-reset: counter=%d (expected %d), still_signaled=%d (expected 0)\n",
                (int)g_SharedCounter, (int)m_iterations, (int)still_signaled);

            if ((g_SharedCounter == m_iterations) && !still_signaled)
                g_TestResult = 1;
        }
        else
        {
            // Tasks 1-4: consume Pulse events; each loop iteration waits for one pulse
            int32_t share = m_iterations / (_STK_EVT_TEST_TASKS_MAX - 1);

            for (int32_t i = 0; i < share; ++i)
            {
                if (g_TestEvent.Wait(_STK_EVT_TEST_TIMEOUT))
                    ++g_SharedCounter;
            }
        }
    }
};

/*! \class PulseManualResetTask
    \brief Tests Pulse() on a manual-reset event.
    \note  Verifies that Pulse() releases all waiting tasks and always resets the event
           to non-signaled, even if no tasks are waiting at the time of the call.
*/
template <EAccessMode _AccessMode>
class PulseManualResetTask : public Task<_STK_EVT_STACK_SIZE, _AccessMode>
{
    uint8_t m_task_id;

public:
    PulseManualResetTask(uint8_t task_id, int32_t) : m_task_id(task_id)
    {}

private:
    void Run()
    {
        if (m_task_id == 0)
        {
            // Let all consumers block, then fire a single Pulse()
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP);

            g_TestEvent.Pulse(); // must wake all 4 waiters and reset

            stk::Sleep(_STK_EVT_TEST_LONG_SLEEP);

            // Event must be non-signaled after Pulse()
            bool still_signaled = g_TestEvent.TryWait();

            // Pulse() with no waiters must also leave event non-signaled
            g_TestEvent.Pulse();
            bool after_empty_pulse = g_TestEvent.TryWait();

            printf("pulse manual-reset: counter=%d (expected %d), "
                "still_signaled=%d (expected 0), after_empty_pulse=%d (expected 0)\n",
                (int)g_SharedCounter, (int)(_STK_EVT_TEST_TASKS_MAX - 1),
                (int)still_signaled, (int)after_empty_pulse);

            if ((g_SharedCounter == (_STK_EVT_TEST_TASKS_MAX - 1)) &&
                !still_signaled && !after_empty_pulse)
                g_TestResult = 1;
        }
        else
        {
            // Tasks 1-4: all block and must all be released by the single Pulse()
            if (g_TestEvent.Wait(_STK_EVT_TEST_TIMEOUT))
                ++g_SharedCounter;
        }
    }
};

static const int32_t CW_INFINITE        = 1;
static const int32_t CW_NOT_TIMEOUT     = 2;
static const int32_t CW_NO_STALE_WAITER = 3;
static const int32_t CW_MANUAL_RESET    = 4;
static const int32_t CW_TWO_WAITERS     = 5;
static const int32_t CW_SIGNAL_WINS     = 6;
static const int32_t CW_VIA_SLEEPCANCEL = 100;

/*! \class CancelWaitTask
    \brief Tests cancelability of Event waits (IKernel::CancelTaskWait() and stk::SleepCancel()).
    \note  Task 0 is the canceller/checker, task 1 is the victim (blocked in WaitEx()), task 2 is a
           second waiter used by the two-waiters scenario. The scenario is selected by g_CancelParam:
           1 = cancel an infinite wait, 2 = cancel is not reported as a timeout, 3 = cancel leaves
           no stale waiter behind (auto-reset), 4 = cancel does not change a manual-reset event,
           5 = cancelling one of two waiters leaves the other intact, 6 = a signal that arrived
           first wins over a late cancel. Adding 100 to g_CancelParam cancels via stk::SleepCancel()
           instead of IKernel::CancelTaskWait().
*/
template <EAccessMode _AccessMode>
class CancelWaitTask : public Task<_STK_EVT_STACK_SIZE, _AccessMode>
{
    uint8_t m_task_id;
    int32_t m_scenario;
    bool    m_use_sleep_cancel;

public:
    CancelWaitTask(uint8_t task_id, int32_t) // scenario is taken from g_CancelParam in Run(), see g_CancelParam
        : m_task_id(task_id), m_scenario(0), m_use_sleep_cancel(false)
    {}

private:
    void Run()
    {
        m_scenario         = g_CancelParam % CW_VIA_SLEEPCANCEL;
        m_use_sleep_cancel = (g_CancelParam >= CW_VIA_SLEEPCANCEL);

        if (m_task_id == 0)
            RunCanceller();
        else
        if (m_task_id == 1)
            RunVictim();
        else
            RunSecondWaiter();
    }

    // Task 1: block on the event, record how the wait ended
    void RunVictim()
    {
        stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP);

        g_Victim    = static_cast<ITask *>(this);
        g_VictimTid = stk::GetTid().Value;

        const Timeout timeout = (m_scenario == CW_NOT_TIMEOUT ? 300 : WAIT_INFINITE);

        const int64_t start = GetTimeNowMs();
        const EWaitResult r = g_TestEvent.WaitEx(timeout);

        g_VictimElapsed[0] = GetTimeNowMs() - start;
        g_VictimResult[0]  = static_cast<int32_t>(r);

        if (m_scenario == CW_NO_STALE_WAITER)
        {
            // a stale wait entry left behind by the cancel would cut this sleep short
            const int64_t sleep_start = GetTimeNowMs();
            stk::Sleep(60);
            g_VictimSleepElapsed = GetTimeNowMs() - sleep_start;
        }
    }

    // Task 2: second waiter, queued behind task 1
    void RunSecondWaiter()
    {
        if (m_scenario != CW_TWO_WAITERS)
            return;

        stk::Sleep(2 * _STK_EVT_TEST_SHORT_SLEEP); // block after task 1

        const int64_t start = GetTimeNowMs();
        const EWaitResult r = g_TestEvent.WaitEx(WAIT_INFINITE);

        g_VictimElapsed[1] = GetTimeNowMs() - start;
        g_VictimResult[1]  = static_cast<int32_t>(r);
    }

    // Task 0: cancel and verify
    void RunCanceller()
    {
        bool pass = false;

        stk::Sleep(60); // task 1 (and task 2) are blocked in WaitEx() by now

        if (m_scenario == CW_INFINITE)
        {
            CancelVictim(m_use_sleep_cancel);
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP * 2);

            // started waiting at ~10 ms, cancelled at ~60 ms
            pass = (g_VictimResult[0] == WAIT_RESULT_CANCELED) &&
                   (g_VictimElapsed[0] >= 35) && (g_VictimElapsed[0] <= 75);
        }
        else
        if (m_scenario == CW_NOT_TIMEOUT)
        {
            CancelVictim(m_use_sleep_cancel);
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP * 2);

            // 300 ms timeout is far away: the wait must end early and as CANCELED, not TIMEOUT
            pass = (g_VictimResult[0] == WAIT_RESULT_CANCELED) && (g_VictimElapsed[0] < 150);
        }
        else
        if (m_scenario == CW_NO_STALE_WAITER)
        {
            CancelVictim(m_use_sleep_cancel);
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP); // victim returns and starts its Sleep(60)

            const bool signaled_changed = g_TestEvent.Set(); // nobody waits: state must become signaled
            const bool poll1            = g_TestEvent.TryWait(); // consumes the signal (auto-reset)
            const bool poll2            = g_TestEvent.TryWait(); // nothing left

            stk::Sleep(70); // let the victim finish its sleep

            printf("cancel no stale waiter: result=%d set=%d poll1=%d poll2=%d victim_sleep=%d ms\n",
                (int)g_VictimResult[0], (int)signaled_changed, (int)poll1, (int)poll2, (int)g_VictimSleepElapsed);

            pass = (g_VictimResult[0] == WAIT_RESULT_CANCELED) &&
                   signaled_changed && poll1 && !poll2 &&
                   (g_VictimSleepElapsed >= 55); // not woken early by a ghost wait entry
        }
        else
        if (m_scenario == CW_MANUAL_RESET)
        {
            CancelVictim(m_use_sleep_cancel);
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP);

            const bool poll_after_cancel = g_TestEvent.TryWait();   // the cancel must not signal the event
            const bool set_changed       = g_TestEvent.Set();
            const bool poll1             = g_TestEvent.TryWait();   // manual-reset: stays signaled
            const bool poll2             = g_TestEvent.TryWait();
            const bool reset_changed     = g_TestEvent.Reset();
            const bool poll3             = g_TestEvent.TryWait();

            pass = (g_VictimResult[0] == WAIT_RESULT_CANCELED) &&
                   !poll_after_cancel && set_changed && poll1 && poll2 && reset_changed && !poll3;
        }
        else
        if (m_scenario == CW_TWO_WAITERS)
        {
            CancelVictim(m_use_sleep_cancel);              // cancel the first waiter only
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP);

            const bool set_changed = g_TestEvent.Set();    // must wake the second waiter (auto-reset)
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP * 2);

            const bool leftover = g_TestEvent.TryWait();   // the second waiter consumed the signal

            printf("cancel two waiters: first=%d second=%d set=%d leftover=%d\n",
                (int)g_VictimResult[0], (int)g_VictimResult[1], (int)set_changed, (int)leftover);

            pass = (g_VictimResult[0] == WAIT_RESULT_CANCELED) &&
                   (g_VictimResult[1] == WAIT_RESULT_SIGNAL) &&
                   set_changed && !leftover;
        }
        else
        if (m_scenario == CW_SIGNAL_WINS)
        {
            // back to back, no scheduling point in between: the waiter is already signaled and removed
            // from the wait list when the cancel arrives, so the cancel must be a no-op
            g_TestEvent.Set();
            CancelVictim(m_use_sleep_cancel);
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP * 2);

            const bool leftover = g_TestEvent.TryWait(); // auto-reset was applied for the woken waiter

            pass = (g_VictimResult[0] == WAIT_RESULT_SIGNAL) && !leftover;
        }

        // Safety net: if the cancel did not work a waiter is still blocked forever and the kernel would
        // never stop, release any such waiter so that the test fails instead of hanging.
        if (!pass)
        {
            g_TestEvent.Set();
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP);
            g_TestEvent.Set();
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP);
        }

        printf("cancel wait (scenario=%d, via %s): result[0]=%d elapsed[0]=%d ms\n",
            (int)m_scenario, m_use_sleep_cancel ? "SleepCancel" : "CancelTaskWait",
            (int)g_VictimResult[0], (int)g_VictimElapsed[0]);

        if (pass)
            g_TestResult = 1;
    }
};

/*! \class DeleteWithWaiterTask
    \brief Tests destruction of an event which a task is blocked on (WAIT_RESULT_DELETED).
    \note  Task 0 creates a dedicated event and destroys it while task 1 waits for it without a timeout. Only the
           destruction can end that wait: task 1 must get WAIT_RESULT_DELETED (neither a signal, a timeout nor a
           cancellation) without touching the destroyed object. The storage of the object is overwritten after the
           destruction, so a stray access by the woken waiter would read garbage. Afterwards the kernel and
           g_TestEvent must be fully usable: the stale wait entry must not be left behind, which is checked by a timed
           wait on g_TestEvent that must run to its deadline. Task 2 is added by RunTest() but stays idle.
*/
template <EAccessMode _AccessMode>
class DeleteWithWaiterTask : public Task<_STK_EVT_STACK_SIZE, _AccessMode>
{
    uint8_t m_task_id;

public:
    DeleteWithWaiterTask(uint8_t task_id, int32_t) : m_task_id(task_id)
    {}

private:
    void Run()
    {
        if (m_task_id == 0)
        {
            sync::Event *const evt = ::new (g_DeleteEventStorage) sync::Event(false, false);
            g_DeleteEvent = evt;

            stk::Sleep(60); // task 1 blocks on it (at ~10 ms) in the meantime

            // destroy the event which is waited for: the waiter is released by the destructor
            evt->~Event();
            memset(g_DeleteEventStorage, 0xDD, sizeof(g_DeleteEventStorage));
            g_DeleteEvent = nullptr;

            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP * 4); // let task 1 resume and finish its check on g_TestEvent

            // safety net: if the waiter was not released it would block forever and the kernel would never stop,
            // cancel it so that the test fails instead of hanging
            const bool released = (g_VictimResult[0] != -100);
            if (!released)
            {
                ITask *const victim = g_Victim;
                if (victim != nullptr)
                    g_Kernel.CancelTaskWait(victim);

                stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP * 5);
            }

            printf("delete with waiter: result=%d elapsed=%d ms, g_TestEvent wait: result=%d elapsed=%d ms\n",
                (int)g_VictimResult[0], (int)g_VictimElapsed[0], (int)g_VictimResult[1], (int)g_VictimElapsed[1]);

            // started waiting at ~10 ms, destroyed at ~60 ms; the other event was not affected: a 20 ms wait on it
            // still runs to its deadline (a stale wait entry would cut it short)
            const bool pass = released &&
                              (g_VictimResult[0] == WAIT_RESULT_DELETED) &&
                              (g_VictimElapsed[0] >= 35) && (g_VictimElapsed[0] <= 75) &&
                              (g_VictimResult[1] == WAIT_RESULT_TIMEOUT) && (g_VictimElapsed[1] >= 15) &&
                              !g_TestEvent.TryWait();

            if (pass)
                g_TestResult = 1;
        }
        else
        if (m_task_id == 1)
        {
            stk::Sleep(_STK_EVT_TEST_SHORT_SLEEP);

            g_Victim = static_cast<ITask *>(this);

            sync::Event *const evt = g_DeleteEvent; // created by task 0 before it went to sleep

            const int64_t start = GetTimeNowMs();

            // blocks until the event is destroyed; nothing but the result is read afterwards
            const EWaitResult r = (evt != nullptr ? evt->WaitEx(WAIT_INFINITE) : WAIT_RESULT_FAIL);

            g_VictimElapsed[0] = GetTimeNowMs() - start;
            g_VictimResult[0]  = static_cast<int32_t>(r);

            // the kernel is in a sane state: a wait on another event works and the task is not stuck in a wait
            const int64_t start2 = GetTimeNowMs();
            const EWaitResult r2 = g_TestEvent.WaitEx(20);

            g_VictimElapsed[1] = GetTimeNowMs() - start2;
            g_VictimResult[1]  = static_cast<int32_t>(r2);
        }
    }
};

// Helper function to reset test state
static void ResetTestState(bool manual_reset = false, bool initial_state = false)
{
    g_TestResult    = 0;
    g_SharedCounter = 0;
    g_OrderIndex    = 0;
    g_TestComplete  = false;

    for (int32_t i = 0; i < _STK_EVT_TEST_TASKS_MAX; ++i)
        g_AcquisitionOrder[i] = 0;

    g_Victim             = nullptr;
    g_VictimTid = TID_NONE.Value;
    g_VictimSleepElapsed = 0;

    for (int32_t i = 0; i < 2; ++i)
    {
        g_VictimResult[i]  = -100;
        g_VictimElapsed[i] = 0;
    }

    // Re-construct the event in-place with the requested mode and initial state
    g_TestEvent.~Event();
    new (&g_TestEvent) sync::Event(manual_reset, initial_state);
}

} // namespace event
} // namespace test
} // namespace stk

static bool NeedsExtendedTasks(const char *test_name)
{
    return  (strcmp(test_name, "InitialState")  != 0) &&
            (strcmp(test_name, "TimeoutWait")   != 0) &&
            (strcmp(test_name, "TryWait")       != 0) &&
            (strcmp(test_name, "ResetManual")   != 0) &&
            (strcmp(test_name, "DeleteWithWaiter") != 0) &&
            (strncmp(test_name, "CancelWait", 10) != 0); // cancel tests use tasks 0-2 only
}

/*! \fn    RunTest
    \brief Helper function to run a single test case.
*/
template <class TaskType>
static int32_t RunTest(const char *test_name, int32_t param = 0,
    bool manual_reset = false, bool initial_state = false)
{
    using namespace stk;
    using namespace stk::test;
    using namespace stk::test::event;

    printf("Test: %s\n", test_name);

    ResetTestState(manual_reset, initial_state);

    // Create tasks based on test type
    STK_TASK TaskType task0(0, param);
    STK_TASK TaskType task1(1, param);
    STK_TASK TaskType task2(2, param);
    TaskType task3(3, param);
    TaskType task4(4, param);

    g_Kernel.AddTask(&task0);
    g_Kernel.AddTask(&task1);
    g_Kernel.AddTask(&task2);

    if (NeedsExtendedTasks(test_name))
    {
        g_Kernel.AddTask(&task3);
        g_Kernel.AddTask(&task4);
    }

    g_Kernel.Start();

    int32_t result = (g_TestResult ? TestContext::SUCCESS_EXIT_CODE : TestContext::DEFAULT_FAILURE_EXIT_CODE);

    printf("Result: %s\n", result == TestContext::SUCCESS_EXIT_CODE ? "PASS" : "FAIL");
    printf("--------------\n");

    return result;
}

/*! \fn    main
    \brief Entry to the test suite.
*/
int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    using namespace stk::test::event;

    TestContext::ShowTestSuitePrologue();

    int total_failures = 0, total_success = 0;

    printf("--------------\n");

    g_Kernel.Initialize();

    // Test 1: Auto-reset event wakes exactly one waiter per Set()
    if (RunTest<AutoResetBasicTask<ACCESS_PRIVILEGED>>("AutoResetBasic", 20) != TestContext::SUCCESS_EXIT_CODE)
        total_failures++;
    else
        total_success++;

#ifndef __ARM_ARCH_6M__

    // Test 2: Manual-reset event wakes all waiters and stays signaled until Reset()
    if (RunTest<ManualResetBasicTask<ACCESS_PRIVILEGED>>("ManualResetBasic", 0, true) != TestContext::SUCCESS_EXIT_CODE)
        total_failures++;
    else
        total_success++;

    // Test 3: initial_state=true provides immediate fast-path Wait(), then auto-resets (tasks 0-2 only)
    if (RunTest<InitialStateTask<ACCESS_PRIVILEGED>>("InitialState", 0, false, true) != TestContext::SUCCESS_EXIT_CODE)
        total_failures++;
    else
        total_success++;

    // Test 4: Wait() times out correctly when no Set() fires (tasks 0-2 only)
    if (RunTest<TimeoutWaitTask<ACCESS_PRIVILEGED>>("TimeoutWait") != TestContext::SUCCESS_EXIT_CODE)
        total_failures++;
    else
        total_success++;

    // Test 5: TryWait() returns immediately and auto-resets on success (tasks 0-2 only)
    if (RunTest<TryWaitTask<ACCESS_PRIVILEGED>>("TryWait") != TestContext::SUCCESS_EXIT_CODE)
        total_failures++;
    else
        total_success++;

    // Test 6: Reset() clears manual-reset event; return value reflects actual state change (tasks 0-2 only)
    if (RunTest<ResetManualTask<ACCESS_PRIVILEGED>>("ResetManual", 0, true) != TestContext::SUCCESS_EXIT_CODE)
        total_failures++;
    else
        total_success++;

    // Test 7: Pulse() on auto-reset event wakes one waiter and always resets
    if (RunTest<PulseAutoResetTask<ACCESS_PRIVILEGED>>("PulseAutoReset", 20) != TestContext::SUCCESS_EXIT_CODE)
        total_failures++;
    else
        total_success++;

    // Test 8: Pulse() on manual-reset event wakes all waiters and always resets
    if (RunTest<PulseManualResetTask<ACCESS_PRIVILEGED>>("PulseManualReset", 0, true) != TestContext::SUCCESS_EXIT_CODE)
        total_failures++;
    else
        total_success++;

    // Tests 9-18: cancelability of Event waits (tasks 0-2 only), via IKernel::CancelTaskWait()
    // and via stk::SleepCancel() (param + 100)
    {
        struct CancelCase { const char *name; int32_t param; bool manual_reset; };

        static const CancelCase cases[] =
        {
            { "CancelWait_Infinite",            CW_INFINITE,                             false },
            { "CancelWait_NotTimeout",          CW_NOT_TIMEOUT,                          false },
            { "CancelWait_NoStaleWaiter",       CW_NO_STALE_WAITER,                      false },
            { "CancelWait_ManualReset",         CW_MANUAL_RESET,                         true  },
            { "CancelWait_TwoWaiters",          CW_TWO_WAITERS,                          false },
            { "CancelWait_SignalWins",          CW_SIGNAL_WINS,                          false },
            { "CancelWait_SleepCancel",         CW_VIA_SLEEPCANCEL + CW_INFINITE,        false },
            { "CancelWait_SleepCancelNoStale",  CW_VIA_SLEEPCANCEL + CW_NO_STALE_WAITER, false },
            { "CancelWait_SleepCancelTwo",      CW_VIA_SLEEPCANCEL + CW_TWO_WAITERS,     false },
            { "CancelWait_SleepCancelSignal",   CW_VIA_SLEEPCANCEL + CW_SIGNAL_WINS,     false }
        };

        for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); ++i)
        {
            g_CancelParam = cases[i].param;

            if (RunTest<CancelWaitTask<ACCESS_PRIVILEGED>>(cases[i].name, cases[i].param, cases[i].manual_reset) 
                != TestContext::SUCCESS_EXIT_CODE)
                total_failures++;
            else
                total_success++;
        }
    }

    // Test 19: Event destroyed while a task waits for it (WAIT_RESULT_DELETED, tasks 0-2 only, task 2 idle)
    if (RunTest<DeleteWithWaiterTask<ACCESS_PRIVILEGED>>("DeleteWithWaiter") != TestContext::SUCCESS_EXIT_CODE)
        total_failures++;
    else
        total_success++;

#endif // __ARM_ARCH_6M__

    int32_t final_result = (total_failures == 0 ? TestContext::SUCCESS_EXIT_CODE : TestContext::DEFAULT_FAILURE_EXIT_CODE);

    printf("##############\n");
    printf("Total tests: %d\n", total_failures + total_success);
    printf("Failures: %d\n", total_failures);

    TestContext::ShowTestSuiteEpilogue(final_result);
    return final_result;
}
