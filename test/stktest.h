/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STKTEST_H_
#define STKTEST_H_

#include <stdio.h>
#include <exception>

//! __stk_relax_cpu handler.
extern void (* g_RelaxCpuHandler)();

//! __stk_relax_cpu interceptor.
static inline void __stktest_relax_cpu()
{
    if (g_RelaxCpuHandler != NULL)
        g_RelaxCpuHandler();
}

// lib: stk
#ifndef _STK_UNDER_TEST
	#define _STK_UNDER_TEST
#endif
#define __stk_relax_cpu __stktest_relax_cpu
#include <stk_config.h>
#undef _STK_ARCH_ARM_CORTEX_M
#undef _STK_ARCH_ARM_CORTEX_R
#undef _STK_ARCH_ARM_CORTEX_A
#undef _STK_ARCH_RISC_V
#undef _STK_ARCH_X86_WIN32
#include <stk.h>
#include <arch/stk_arch_common.h>
#include <sync/stk_sync.h>
#include <time/stk_time.h>

// lib: cpputest
#include <CppUTest/TestHarness.h>

#include "stktest_context.h"

//! CppUTest string conversion of stk::TId, required by CHECK_EQUAL on task ids.
//! \note Declared in the global namespace next to the other CppUTest StringFrom() overloads (declaring
//!       it inside namespace stk would hide them for the code in that namespace).
inline SimpleString StringFrom(const stk::TId &id)
{
    return StringFrom(static_cast<unsigned long>(id.Value));
}

namespace stk {

/*! \namespace stk::test
    \brief     Namespace of the test inventory.
 */
namespace test {

extern IKernelService *g_KernelService;

//! Critical section state.
extern int32_t g_CriticalSectionState;

//! ISR state.
extern bool g_InsideISR;

//! One-shot hook run at the next hw::CriticalSection::Enter() (cleared before it runs), NULL if none. Lets a test
//! change the state of an object between its unlocked check and the locked section which follows.
extern void (*g_CriticalSectionEnterHook)();

//! Panic value.
extern EKernelPanicId g_PanicValue;

//! Platform of the most recently initialized kernel (NULL if none), the source of the caller's SP for hw::GetCallerContext().
class PlatformTestMock;
extern PlatformTestMock *g_Platform;

/*! \class TestAssertPassed
    \brief Throwable class for catching assertions from STK_ASSERT_HANDLER().
*/
struct TestAssertPassed : public std::exception
{
    const char *what() const noexcept { return "STK test suite exception (TestAssertPassed) thrown!"; }
};

/*! \class ScopedInsideISR
    \brief Simulates "inside ISR" for hw::IsInsideISR(), restored on scope exit even if a check throws.
*/
struct ScopedInsideISR
{
    ScopedInsideISR()  { g_InsideISR = true; }
    ~ScopedInsideISR() { g_InsideISR = false; }
};

/*! \def   TestExpectAssert
    \brief Test assert condition.
*/
template <class Fn>
static inline void TestExpectAssert(Fn fn)
{
    try
    {
        g_TestContext.ExpectAssert(true);
        fn();
        CHECK(false); // should asssert in a DEBUG build
    }
    catch (TestAssertPassed &pass)
    {
        CHECK(true);
        g_TestContext.ExpectAssert(false);
    }
}

/*! \brief     Call IKernelService::Wait() the way the sync primitives do.
    \note      Contract of IKernelService::Wait() and WaitEventFlags(): the caller holds the critical section and hands
               its session token to the kernel, which exits the critical section for the time the task is suspended and
               re-enters it before returning. The kernel does not enter the critical section itself, therefore it is
               entered here (like the primitives do with their ScopedCriticalSection) and the kernel is checked to hand
               it back in the state it was received (held, with the same nesting level).
*/
static inline EWaitResult TestWait(IKernelService *service, ISyncObject *sobj, Timeout timeout)
{
    const int32_t depth = g_CriticalSectionState;

    EWaitResult result;

    {
        const sync::ScopedCriticalSection cs_;
        const int32_t depth_held = g_CriticalSectionState;

        result = service->Wait(sobj, cs_.GetSession(), timeout);

        // the critical section must be held again when Wait() returns, no matter what the outcome is
        CHECK_EQUAL(depth_held, g_CriticalSectionState);
    }

    CHECK_EQUAL(depth, g_CriticalSectionState);

    return result;
}

/*! \class WaitCriticalSectionRelease
    \brief    Models what the kernel does with the critical section of the caller while it executes IKernelService::Wait().
    \details  The kernel exits the critical section held by the caller (the session token is passed to Wait()) when the
               task is suspended and re-enters it before Wait() returns. Fake kernel services create it on the stack of
               their Wait() so that the actions of "other tasks" run with the critical section released, like on the real
               kernel, and the primitive under test is verified to hold exactly one nesting level when it calls Wait().
*/
class WaitCriticalSectionRelease
{
public:
    explicit WaitCriticalSectionRelease(CriticalSectionSession cs_ses) : m_ses(cs_ses), m_depth(g_CriticalSectionState)
    {
        CHECK_TRUE(m_depth > 0); // API contract: the caller must hold the critical section
        hw::CriticalSection::Exit(m_ses);
    }

    ~WaitCriticalSectionRelease()
    {
        // the critical section must be released by the "other tasks" in the same state as it was left
        CHECK_EQUAL(m_depth - 1, g_CriticalSectionState);

        const hw::CriticalSection::Session ses = hw::CriticalSection::Enter(m_ses);
        CHECK_TRUE(m_ses == ses);
    }

private:
    CriticalSectionSession m_ses;
    int32_t                m_depth;
};

/*! \class PlatformTestMock
    \brief IPlatform mock.
*/
class PlatformTestMock : public IPlatform
{
public:
    struct StackInfo
    {
        Stack        *stack;
        IStackMemory *memory;
        ITask        *task;
    };

    explicit PlatformTestMock()
    {
        m_event_handler     = NULL;
        m_service           = NULL;
        m_started           = false;
        m_hard_fault        = false;
        m_exit_trap         = NULL;
        m_resolution        = 0;
        m_context_switch_nr = 0U;
        m_ticks_count       = 0U;
        m_stack_idle        = NULL;
        m_stack_active      = NULL;
        m_overrider         = NULL;
        m_sleep_ticks       = 1U;
        m_serve_switch      = false;
    }

    virtual ~PlatformTestMock()
    {
        STK_ASSERT(m_service == g_KernelService);
        g_KernelService = NULL;

        if (g_Platform == this)
        {
            g_Platform = NULL;
        }
    }

    void Initialize(IEventHandler *event_handler, IKernelService *service, uint32_t resolution_us, Stack *exit_trap) override
    {
        m_event_handler = event_handler;
        m_service       = service;
        m_started       = false;
        m_resolution    = resolution_us;
        m_exit_trap     = exit_trap;

        g_KernelService = service;
        g_Platform      = this;
    }

    void Start() override
    {
        m_started = true;

        EventStart();
    }

    void Stop() override
    {
    	m_started = false;

    	m_event_handler->OnStop();
    }

    void InitStack(EStackType type, Stack *stack, IStackMemory *stack_memory, ITask *user_task) override
    {
        // if NULL then it is Exit trap is being initialized
        m_stack_info[type].stack  = stack;
        m_stack_info[type].memory = stack_memory;
        m_stack_info[type].task   = user_task;

        // required to pass assertion checks when switching tasks
        PlatformContext::InitStackMemory(stack_memory);

        stack->SP = (size_t)stack_memory->GetStack();
    }

    uint32_t GetTickResolution() const override
    {
        return m_resolution;
    }

    void ProcessHardFault() override
    {
        m_hard_fault = true;
    }

#if STK_TICKLESS_IDLE
    Timeout ProcessTick(Timeout elapsed_ticks) override
    {
        Timeout ticks = elapsed_ticks;

        if (m_event_handler->OnTick(m_stack_idle, m_stack_active, ticks))
        {
            ++m_context_switch_nr;
        }

        m_sleep_ticks = ticks;
        m_ticks_count += elapsed_ticks;

        return ticks;
    }
#endif

    //! Test helper: elapse the period requested by the previous call. Part of IPlatform in non-tickless builds only.
    void ProcessTick()
#if !STK_TICKLESS_IDLE
        override
#endif
    {
    #if STK_TICKLESS_IDLE
        Timeout ticks = m_sleep_ticks;
    #else
        Timeout ticks = 1;
    #endif

        if (m_event_handler->OnTick(m_stack_idle, m_stack_active
        #if STK_TICKLESS_IDLE
            , ticks
        #endif
        ))
        {
            ++m_context_switch_nr;
        }

        m_sleep_ticks = ticks;
        m_ticks_count += ticks;
    }

    void SetEventOverrider(IEventOverrider *overrider, bool non_secure) override
    {
        STK_UNUSED(non_secure);

        m_overrider = overrider;
    }

    // Events generated by test cases:

    void EventStart()
    {
        m_event_handler->OnStart(m_stack_active);
    }

    void EventTaskExit(Stack *stack)
    {
        m_event_handler->OnTaskExit(stack);
    }

    //! SP of the "calling task": the active one, see hw::GetCallerContext() in stktest.cpp.
    size_t GetCallerSP() const
    {
        return ((m_stack_active != NULL) ? m_stack_active->SP : 0U);
    }

    Timeout Suspend() override
    {
        m_event_handler->OnSuspend(true);
        return m_sleep_ticks;
    }

    void Resume(Timeout elapsed_ticks) override
    {
        m_event_handler->OnSuspend(false);
    }

    void SetCpuFrequency(uint8_t core_id, uint32_t frequency) override
    {
        STK_ASSERT(core_id < STK_STATIC_ARRAY_SIZE(m_core_freq));
        m_core_freq[core_id] = frequency;
    }

    void ForceContextSwitch(TId id) override
    {
        // contract of IPlatform::ForceContextSwitch(): the kernel calls it with the critical section held
        STK_ASSERT(g_CriticalSectionState != 0);

        // by default the switch is left to the test, see m_serve_switch
        if (m_serve_switch && m_event_handler->OnForceContextSwitch(id, m_stack_idle, m_stack_active))
        {
            ++m_context_switch_nr;
        }
    }

    IKernelService  *m_service;
    Stack           *m_exit_trap;
    int32_t          m_resolution;
    uint32_t         m_context_switch_nr;
    uint32_t         m_ticks_count;
    bool             m_started;
    bool             m_hard_fault;
    IEventOverrider *m_overrider;
    Stack           *m_stack_idle;
    Stack           *m_stack_active;
    StackInfo        m_stack_info[STACK_EXIT_TRAP + 1];
    uint32_t         m_sleep_ticks;
    bool             m_serve_switch; //!< serve ForceContextSwitch() right away, as the Cortex-M driver does
    uint32_t         m_core_freq[STK_ARCH_CPU_COUNT] = {};

protected:
    IEventHandler *m_event_handler;
};

/*! \class KernelServiceMock
    \brief IKernelService mock.
*/
class KernelServiceMock : public IKernelService
{
public:
    KernelServiceMock()
    {
        m_inc_ticks         = false;
        m_switch_to_next    = false;
        m_exit_task         = false;
        m_ticks             = 0;
        m_resolution        = 0;
        m_tid               = TID_NONE;
        m_wake_deleted_nr   = 0;
        m_wake_deleted_sobj = nullptr;
    }
    virtual ~KernelServiceMock()
    {}

    TId GetTid() const override
    {
        return m_tid;
    }

    int64_t GetTicks() const override
    {
        if (m_inc_ticks)
            const_cast<int64_t &>(m_ticks) = m_ticks + 1;

        return m_ticks;
    }

    uint32_t GetTickResolution() const override
    {
        return m_resolution;
    }

    void Delay(Timeout ticks) override
    {
        (void)ticks;
    }

    bool Sleep(Timeout ticks) override
    {
        (void)ticks;
        return false;
    }

    bool SleepUntil(Ticks timestamp) override
    {
        (void)timestamp;
        return false;
    }

    void SleepCancel(TId task_id) override
    {
        (void)task_id;
    }

    void SwitchToNext() override
    {
        m_switch_to_next = true;
    }

    void ExitTask() override
    {
        m_exit_task = true;
    }

    EWaitResult Wait(ISyncObject *sobj, CriticalSectionSession cs_ses, Timeout timeout) override
    {
        STK_UNUSED(sobj);
        STK_UNUSED(cs_ses);
        STK_UNUSED(timeout);
        return WAIT_RESULT_FAIL;
    }

    EWaitResult WaitEventFlags(ISyncObject *sobj, CriticalSectionSession cs_ses, Timeout timeout, EventFlagsType flags,
            uint32_t options) override
        {
            STK_UNUSED(flags);
            STK_UNUSED(options);
            return Wait(sobj, cs_ses, timeout);
        }

        void WakeSatisfied(ISyncObject *sobj, EventFlagsType flags_word) override
        {
            STK_UNUSED(flags_word);
            Wake(sobj, true);
        }

    TId Wake(ISyncObject *sobj, bool all) override
    {
        STK_UNUSED(sobj);
        STK_UNUSED(all);

        return TID_NONE;
    }

    void WakeDeleted(ISyncObject *sobj) override
    {
        ++m_wake_deleted_nr;
        m_wake_deleted_sobj = sobj;
    }

    Timeout Suspend() override
    {
        return 1;
    }

    void Resume(Timeout elapsed_ticks) override
    {
        (void)elapsed_ticks;
    }

    bool InheritWeight(TId tid, TId donor_tid) override
    {
        (void)tid;
        (void)donor_tid;
        return false;
    }

    bool InheritWeight(TId tid, const ISyncObject *sobj) override
    {
        (void)tid;
        (void)sobj;
        return false;
    }

    void RestoreWeight(TId tid, ISyncObject *sobj) override
    {
        (void)tid;
        (void)sobj;
    }

    Weight SetWeight(TId tid, Weight weight) override
    {
        (void)tid;
        (void)weight;

        return weight;
    }

    Weight GetWeight(TId tid) const
    {
        (void)tid;

        return NO_WEIGHT;
    }

    Timeout SetTimeSlice(TId tid, Timeout ticks) override
    {
        (void)tid;
        (void)ticks;

        return NO_TIME_SLICE;
    }

    ELockResult LockScheduler() override { return LOCK_FAIL; }
    ELockResult UnlockScheduler() override { return LOCK_FAIL; }
    ELockResult RestoreSchedulerLock(bool locked) override
    {
        STK_UNUSED(locked);
        return LOCK_FAIL;
    }

    IWaitObject *SelectWaiter(IWaitObject::ListHeadType &wlist, EWaitOrder order) override
    {
        return nullptr;
    }

    bool         m_inc_ticks;
    bool         m_switch_to_next;
    bool         m_exit_task;
    int64_t      m_ticks;
    int32_t      m_resolution;
    TId          m_tid;
    uint32_t     m_wake_deleted_nr;   //!< number of WakeDeleted() calls
    ISyncObject *m_wake_deleted_sobj; //!< object passed to the last WakeDeleted() call
};

/*! \class TaskMock
    \brief Task mock.
    \note  QEMU allocates small stack for the function, therefore stack size is limited to STACK_SIZE_MIN for tests to pass (256 was causing a hard fault).
*/
template <EAccessMode _AccessMode>
class TaskMock : public Task<STACK_SIZE_MIN, _AccessMode>
{
public:
    TaskMock() : m_deadline_missed(0)
    {}

    uint32_t m_deadline_missed; //!< duration of workload if deadline is missed in HRT mode

private:
    void Run() override {}

    void OnDeadlineMissed(uint32_t duration) override
    {
        // call base (to achieve full coverage)
        Task<STACK_SIZE_MIN, _AccessMode>::OnDeadlineMissed(duration);

        m_deadline_missed = duration;
    }
};

/*! \class TaskMockW
    \brief Task mock for SwitchStrategySmoothWeightedRoundRobin and similar algorithms.
    \note  QEMU allocates small stack for the function, therefore stack size is limited to STACK_SIZE_MIN for tests to pass (256 was causing a hard fault).
*/
template <Weight _Weight, EAccessMode _AccessMode>
class TaskMockW : public TaskW<_Weight, STACK_SIZE_MIN, _AccessMode>
{
private:
    void Run() override {}
};

struct MutexMock : public IMutex
{
    explicit MutexMock() : m_nesting(0), m_locked(false)
    {}

    uint32_t m_nesting;
    bool     m_locked;

    void Lock() override
    {
        if (m_nesting == 0)
            m_locked = true;

        ++m_nesting;
    }

    void Unlock() override
    {
        STK_ASSERT(m_nesting != 0);

        if (--m_nesting == 0)
            m_locked = false;
    }

    bool TryLock() override
    {
        if (m_locked)
            return false;

        Lock();
        return true;
    }
};

struct SyncObjectMock : public SyncObjectBase
{
    void WakeOne() override { SyncObjectBase::WakeOne(); }
    void WakeAll() override { SyncObjectBase::WakeAll(); }
};

template <uint8_t TMode, uint32_t TSize, class TStrategy, class TPlatform>
class KernelMock : public Kernel<TMode, TSize, TStrategy, TPlatform>
{
    typedef Kernel<TMode, TSize, TStrategy, TPlatform> BaseType;

protected:
    // Counts every task switch, whether it comes from KernelService::SwitchToNext() or from a test calling EventTaskSwitch() directly
    void OnTaskSwitch(Word sp) override
    {
        ++m_switch_to_next_nr;
        BaseType::OnTaskSwitch(sp);
    }

public:
    uint8_t m_fsm_state_mock = KernelMock::FSM_STATE_NONE;
    uint32_t m_switch_to_next_nr = 0U;

    // Override the getter to bypass the ROM table during tests
    typename BaseType::EFsmState GetNewFsmState(typename BaseType::KernelTask *&next) override
    {
        if (m_fsm_state_mock != (uint8_t)KernelMock::FSM_STATE_NONE)
            return static_cast<typename BaseType::EFsmState>(m_fsm_state_mock);

        return BaseType::GetNewFsmState(next);
    }

    void ForceUpdateInvalidFsmState(bool max_val)
    {
        m_fsm_state_mock = KernelMock::FSM_STATE_MAX + (max_val ? 0 : 1);

        Stack *idle = nullptr, *active = nullptr;
        KernelMock::UpdateFsmState(idle, active);
    }

    // Expose protected Kernel::OnForceContextSwitch() so it can be driven directly,
    // simulating the ISR callback issued by the platform driver's ForceContextSwitch()
    bool CallForceContextSwitch(TId id, Stack *&idle, Stack *&active)
    {
        return KernelMock::OnForceContextSwitch(id, idle, active);
    }

    // Expose protected Kernel::TryAllocateNewTask() so it can be driven directly (both AddTask() overloads use it,
    // it always validates the collision with the already added tasks).
    // Returns the result, 'bound' receives the user task bound to the allocated slot (nullptr if none).
    EAddResult CallTryAllocateNewTask(ITask *user_task, ITask **bound = nullptr)
    {
        EAddResult result = ADD_FAIL_INVALID;

        typename BaseType::KernelTask *const task = BaseType::TryAllocateNewTask(user_task, result);

        if (bound != nullptr)
        {
            *bound = (task != nullptr) ? task->GetUserTask() : nullptr;
        }

        return result;
    }

    // Put the currently running task into a pending-sleep state directly (bypasses
    // KernelTask::BusyWaitWhileSleeping()'s spin-loop, which is not applicable in this
    // single-threaded test harness)
    void ScheduleSleepOnActiveTask(Timeout ticks)
    {
        BaseType::ScheduleSleepOnActiveTask(ticks);
    }

    void EventTaskSwitch(Word sp)
    {
        KernelMock::OnTaskSwitch(sp); // counted once, inside the override
    }

    bool EventTaskSleep(Word sp, Timeout t)
    {
        return BaseType::OnTaskSleep(sp, t);
    }

    bool EventTaskSleepUntil(Word sp, Ticks ts)
    {
        return BaseType::OnTaskSleepUntil(sp, ts);
    }

    // contract of OnTaskWait(): the caller holds the critical section and passes its session token (cs_ses)
    EWaitResult EventTaskWait(Word sp, ISyncObject *s, CriticalSectionSession cs_ses, Timeout t)
    {
        return BaseType::OnTaskWait(sp, s, cs_ses, t, 0U, 0U);
    }
};

} // namespace test
} // namespace stk

#endif /* STKTEST_H_ */
