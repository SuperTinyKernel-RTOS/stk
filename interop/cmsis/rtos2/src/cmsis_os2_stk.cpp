/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

/*
 * MISRA C++ notes for this translation unit:
 *  - Every function has a single point of exit (Rule 6-6-5). Error paths are expressed with
 *    a 'result' variable and nested if/else, never early return.
 *  - No 'continue' is used and 'break' only terminates 'switch' cases (Rules 6-6-3, 6-6-4):
 *    loop exit conditions are expressed in the loop condition itself.
 *  - Every 'else if' chain is terminated by an 'else' (Rule 6-4-2).
 *  - Objects and functions private to this file have internal linkage (Rule 3-3-1). The CMSIS API
 *    functions, the weak user handlers (osWatchdogAlarm_Handler(), osZoneSetup_Callback()) and
 *    are the only externally visible symbols (stk::memory::MemoryAllocator is supplied by the application).
 *  - Remaining, intentional deviations:
 *      Rule 1-0-1   : weak linkage attribute (__stk_weak) and __NO_RETURN are compiler extensions.
 *      Rule 5-2-7/8/9 : reinterpret_cast in StkThread::ConvertTIdToThreadId() (the STK task id is the
 *                     task address), in the stack alignment check of osThreadNew() and in
 *                     osThreadEnumerate() (thread ids are returned as ITask pointers).
 *      Rule 18-4-1  : dynamic memory (via stk::memory::MemoryAllocator) and placement new for control
 *                     blocks, stacks and queue buffers (the CMSIS API mandates both user-provided and
 *                     kernel-allocated objects).
 *      Rule 7-3-1   : the control block classes live in the global namespace of this file.
 *      Rule 0-1-1   : the loop after stk::ExitTask() in osThreadExit() is unreachable by design
 *                     (the function is __NO_RETURN).
 */

#include "stk.h"
#include "sync/stk_sync.h"
#include "time/stk_time.h"
#include "memory/stk_memory.h"
#include "memory/stk_memory_allocator_default.h" // use STK's BytePool for dynamic memory

// See design notes, API coverage and other details in cmsis_os2.h.

#include "cmsis_os2.h"

// -----------------------------------------------------------------------------
// Kernel version / identification
// -----------------------------------------------------------------------------

#define STK_WRAPPER_API_VERSION     20030000UL // 2.3.0
#define STK_WRAPPER_KERNEL_VERSION  STK_VERSION_CMSIS_RTOS2
#define STK_WRAPPER_KERNEL_ID       "STK " STK_VERSION_STRING

// -----------------------------------------------------------------------------
// Kernel configuration
// -----------------------------------------------------------------------------

// Number of task slots in the global kernel instance.
// Increase if more concurrent threads are needed.
#ifndef CMSIS_STK_MAX_THREADS
#define CMSIS_STK_MAX_THREADS (16U)
#endif

// Default stack size (in Words) when the caller passes stack_size == 0.
#ifndef CMSIS_STK_DEFAULT_STACK_WORDS
#define CMSIS_STK_DEFAULT_STACK_WORDS (256U)
#endif

// Minimum stack size (in Words) – mirrors STK's own STACK_SIZE_MIN.
#define CMSIS_STK_MIN_STACK_WORDS (STK_STACK_SIZE_MIN)

// Dynamic memory: every heap allocation made by this file (control blocks, thread stacks, message queue
// buffers) goes through stk::memory::MemoryAllocator. The application must provide its implementation
// (Allocate/Free, e.g. by compiling stk_memory_allocator_default.h in one translation unit or by
// defining its own): it is intentionally NOT defined here.
#if !STK_MEMORY_HAS_HEAP
#error "CMSIS-RTOS2 wrapper requires heap support: STK_MEMORY_PLACEMENT_NEW=1 and STK_MEMORY_NO_HEAP=0"
#endif

// Types.
uint32_t osWatchdogAlarm_Handler(osThreadId_t thread_id);

// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
// Anonymous namespace to make local functions file-local.
namespace {
// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++

// Returns a size of memory in stk::Word elements required for object allocation.
template <typename T> __stk_forceinline constexpr size_t StkGetWordCountForType()
{
    return ((sizeof(T) + sizeof(stk::Word) - 1U) / sizeof(stk::Word));
}

// Custom strlen replacement.
size_t CmsisStrlen(const char str[]) // MISRA: declared as array, not pointer to allow indexed access
{
    size_t total_len = 0U;
    
    while (str[total_len] != '\0')
    {
        total_len++;
    }
    
    return total_len;
}

// -----------------------------------------------------------------------------
// Priority mapping:
//   CMSIS range: osPriorityIdle(1) .. osPriorityISR(56)  ->  56 distinct levels (osPriorityNone(0) is
//                                                            "use default" and is never stored)
//   STK FP64 range: 0 .. 63                              ->  64 levels
// Identity map: stk_prio = cmsis_prio. Every CMSIS priority owns a dedicated STK priority level, so the
// complete CMSIS priority space (including the "+1..+7" steps between the named values) is preserved
// exactly: no two CMSIS priorities share a level and the relative order is never changed. STK levels 0
// and 57..63 are not used by CMSIS threads.
// -----------------------------------------------------------------------------
using StkSwitchingStrategy = stk::sched::SwitchStrategyFP64_NSY;

STK_STATIC_ASSERT_DESC(static_cast<int32_t>(osPriorityISR) <= static_cast<int32_t>(StkSwitchingStrategy::PRIORITY_HIGHEST),
    "STK switch strategy must provide a dedicated priority level for every CMSIS priority");

// Clamps a priority value into the CMSIS thread priority range [osPriorityIdle, osPriorityISR].
__stk_forceinline int32_t ClampCmsisPrio(int32_t p)
{
    int32_t result = p;

    if (result < static_cast<int32_t>(osPriorityIdle))
    {
        result = static_cast<int32_t>(osPriorityIdle);
    }
    else if (result > static_cast<int32_t>(osPriorityISR))
    {
        result = static_cast<int32_t>(osPriorityISR);
    }
    else
    {
        // already in range
    }

    return result;
}
__stk_forceinline int32_t CmsisPrioToStk(osPriority_t p)
{
    return ClampCmsisPrio(static_cast<int32_t>(p));
}
__stk_forceinline osPriority_t StkPrioToCmsis(int32_t p)
{
    // Inverse of CmsisPrioToStk(): exact for every priority a CMSIS thread can have.
    return static_cast<osPriority_t>(ClampCmsisPrio(p));
}

// -----------------------------------------------------------------------------
// Convert CMSIS timeout (ticks) -> STK timeout (ticks / milliseconds).
//
// CMSIS ticks == STK ticks when tick resolution is 1 ms (PERIODICITY_DEFAULT).
// For other resolutions the conversion uses the kernel's tick resolution.
// osWaitForever -> WAIT_INFINITE.
// -----------------------------------------------------------------------------
__stk_forceinline stk::Timeout CmsisTimeoutToStk(uint32_t ticks)
{
    stk::Timeout result;

    if (ticks > static_cast<uint32_t>(stk::WAIT_INFINITE))
    {
        result = stk::WAIT_INFINITE;
    }
    else if (ticks == 0U)
    {
        result = stk::NO_WAIT;
    }
    else
    {
        // CMSIS ticks are kernel ticks – pass through directly as STK ticks
        result = static_cast<stk::Timeout>(ticks);
    }

    return result;
}

// -----------------------------------------------------------------------------
// Map a failed timed wait to a CMSIS status: NO_WAIT -> osErrorResource (resource
// not available), any other timeout -> osErrorTimeout.
// -----------------------------------------------------------------------------
__stk_forceinline osStatus_t StkWaitFailToCmsis(stk::Timeout timeout)
{
    return ((timeout == stk::NO_WAIT) ? osErrorResource : osErrorTimeout);
}

// -----------------------------------------------------------------------------
// Map the full outcome of an STK wait (the *Ex() APIs) to a CMSIS status.
//
// CMSIS has no "canceled" status, so a wait cancelled via IKernel::CancelTaskWait(),
// or IKernelService::SleepCancel() and a wait rejected by the kernel (WAIT_RESULT_FAIL)
// are both reported as the generic osError instead of being disguised as a timeout.
// A timeout keeps the usual mapping: NO_WAIT -> osErrorResource, otherwise -> osErrorTimeout.
//
// A wait released because the object was deleted (WAIT_RESULT_DELETED) is reported as
// osErrorResource, as the Arm RTX reference implementation does for threads blocked on a deleted
// mutex, semaphore or message queue. The caller must not use the object any more.
// -----------------------------------------------------------------------------
__stk_forceinline osStatus_t StkWaitResultToCmsis(stk::EWaitResult wr, stk::Timeout timeout)
{
    osStatus_t result;

    switch (wr)
    {
    case stk::WAIT_RESULT_SIGNAL:
        result = osOK;
        break;

    case stk::WAIT_RESULT_TIMEOUT:
        result = StkWaitFailToCmsis(timeout);
        break;

    case stk::WAIT_RESULT_DELETED:
        result = osErrorResource;
        break;

    case stk::WAIT_RESULT_CANCELED:
    case stk::WAIT_RESULT_FAIL:
    default:
        result = osError;
        break;
    }

    return result;
}

// -----------------------------------------------------------------------------
// ISR context check
// -----------------------------------------------------------------------------
__stk_forceinline bool IsIrqContext()
{
    return stk::hw::IsInsideISR();
}

// -----------------------------------------------------------------------------
// Global kernel type alias
// -----------------------------------------------------------------------------
using StkKernel = stk::Kernel<stk::KERNEL_DYNAMIC | stk::KERNEL_SYNC
#if STK_TICKLESS_IDLE
    | stk::KERNEL_TICKLESS
#endif
    , CMSIS_STK_MAX_THREADS, StkSwitchingStrategy, stk::PlatformDefault>;

StkKernel g_StkKernel;

// Clock behind osKernelGetSysTimerCount/64(). It is shared by all threads and ISRs, while a HiResClock
// instance is not re-entrant, therefore access it only through StkGetSysTimerCycles().
stk::hw::HiResClock g_SysTimerClock;

// Safety class / privileged protection state (no MPU is used: the state is recorded and the class based
// operations are implemented on top of the thread list)
uint32_t g_KernelProtectClass       = 0U;     // class passed to osKernelProtect()
bool     g_KernelProtected          = false;
bool     g_PrivilegedThreadsBlocked = false;  // osThreadProtectPrivileged() was called

// True only while the scheduler is running (not before osKernelStart(), where kernel services such as
// GetTicks(), Sleep() or GetTid() are not available). A locked scheduler (osKernelLock) is running too.
__stk_forceinline bool IsKernelRunning()
{
    const stk::IKernel::EKernelState state = g_StkKernel.GetState();

    return ((state == stk::IKernel::KSTATE_RUNNING) || (state == stk::IKernel::KSTATE_LOCKED));
}

// 64-bit system timer value, 0 if the kernel was not started yet (Cortex-M0 derives it from the tick count).
// ISR-safe. On Cortex-M3+ it must be called at least once per 2^32 CPU cycles, otherwise the upper
// 32 bits miss a DWT->CYCCNT wrap (the lower 32 bits stay correct).
uint64_t StkGetSysTimerCycles()
{
    uint64_t result = 0U;
    const stk::IKernel::EKernelState state = g_StkKernel.GetState();

    if ((state != stk::IKernel::KSTATE_INACTIVE) && (state != stk::IKernel::KSTATE_READY))
    {
        const stk::hw::CriticalSection::ScopedLock guard;
        result = g_SysTimerClock.GetCycles();
    }

    return result;
}

// CMSIS kernel lock is a binary state (not a counter): osKernelLock() returns the PREVIOUS state, nesting is
// emulated by the caller with osKernelRestoreLock(). Maps the STK result to the CMSIS return value.
__stk_forceinline int32_t StkLockResultToCmsis(stk::ELockResult result)
{
    int32_t value;

    if (result >= stk::LOCK_WAS_UNLOCKED)
    {
        value = static_cast<int32_t>(result); // 0 - was not locked, 1 - was locked
    }
    else if (result == stk::LOCK_FAIL_ISR)
    {
        value = static_cast<int32_t>(osErrorISR);
    }
    else
    {
        value = static_cast<int32_t>(osError); // kernel is not running, suspended or in HRT mode
    }

    return value;
}

// -----------------------------------------------------------------------------
// Thread control block
//
// StkThread wraps a single CMSIS thread.
//
//   Stack memory is provided either by the caller (allocation) or
//   allocated dynamically from operator new[] (heap allocation).
//
//   The CMSIS function pointer + argument are stored here; the STK task's
//   Run() method simply calls func(argument).
//
//   Priority is stored as STK weight (0..63, equal to the CMSIS priority) and returned via GetWeight().
// -----------------------------------------------------------------------------

// Detached threads which the kernel has already removed (OnExit() fired) and which are waiting to be freed
// from task context by StkReapZombieThreads(). Chained via StkThread::m_argument. Pushed only from the
// kernel tick (OnExit()), detached only inside a critical section, which masks the tick.
//
// Limitation: for a detached thread created with osThreadAttr_t::cb_mem, that memory is NOT safe to reuse until
// the zombie has been reaped, because the list link (m_argument) lives inside the control block. osThreadNew()
// reaps before it placement-news, so reusing the same cb_mem for another thread is fine; reusing it for anything
// else before the reap corrupts the list. Reaping is also done in osThreadTerminate(), osThreadGetCount() and
// osThreadEnumerate(), which narrows the window but does not close it.
class StkThread;
StkThread *g_ZombieThreads = nullptr;
void StkWatchdogRelease(StkThread *th); // defined after the timer host support

class StkThread final : public stk::ITask
{
    STK_NONCOPYABLE_CLASS(StkThread);
    
public:
    // --- Join support ---
    enum class JoinState : uint8_t
    {
        Detached, // osThreadDetach() was called, or created with osThreadDetached
        Joinable, // created with osThreadJoinable, not yet joined or exited
        Exited,   // Run() has returned; OnExit() has fired; not yet joined
        Joined,   // a joiner has already collected the result; further joins are errors
    };

    explicit StkThread()
        : m_func(nullptr), m_argument(nullptr), m_name(nullptr),
          m_stk_priority(CmsisPrioToStk(osPriorityNormal)), m_cmsis_priority(osPriorityNormal),
          m_safety_class(0U), m_zone(0U), m_wd_slot(-1),
          m_stack(nullptr), m_stack_size(0U), m_join_state(JoinState::Detached),
          m_stack_owned(false), m_suspended(false), m_cb_owned(true)
    {}

    virtual ~StkThread()
    {
        if (m_stack_owned && (m_stack != nullptr))
        {
            stk::memory::MemoryAllocator::FreeArrayT(m_stack, m_stack_size);
            m_stack = nullptr;
        }
    }

    void Run() override
    {
        m_func(m_argument);

        // KERNEL_DYNAMIC: returning from Run() removes the task automatically.
    }

    void OnExit() override
    {
        // Called by the kernel from the tick ISR when the task is removed.
        StkWatchdogRelease(this);

        if (m_join_state == JoinState::Detached)
        {
            // Nobody will join: do not free here (heap is not ISR-safe), queue for StkReapZombieThreads().
            // The thread will never run again (its function returned, or it was terminated/exited via
            // osThreadTerminate()/osThreadExit()), so m_argument is safe to reuse as the list link.
            m_argument      = g_ZombieThreads;
            g_ZombieThreads = this;
        }
        else
        {
            m_join_state = JoinState::Exited;

            // wake any osThreadJoin() caller
            m_join_cv.NotifyAll();
        }
    }

    // ---- IStackMemory ----
    const stk::Word *GetStack()      const override { return m_stack; }
    size_t GetStackSize()            const override { return m_stack_size; }

    // ---- ITask ----
    stk::EAccessMode GetAccessMode() const override { return stk::ACCESS_PRIVILEGED; }
    void OnDeadlineMissed(uint32_t)  override       {}
    int32_t GetWeight()              const override { return m_stk_priority; }
    const char *GetTraceName()       const override { return m_name; }
    
    static __stk_forceinline osThreadId_t ConvertTIdToThreadId(const stk::TId tid)
    {
        // tid is hw::PtrToWord(this) where 'this' is the StkThread* - cast it back.
        return reinterpret_cast<osThreadId_t>(static_cast<void *>(
            reinterpret_cast<StkThread *>(static_cast<uintptr_t>(tid.Value))));
    }

    // ---- Members ----
    osThreadFunc_t               m_func;
    void                        *m_argument;
    const char                  *m_name;
    volatile int32_t             m_stk_priority; // STK priority level 0..63 (identity map of the CMSIS priority)
    volatile osPriority_t        m_cmsis_priority; // original CMSIS priority (equals m_stk_priority: the mapping is lossless)
    uint8_t                      m_safety_class; // osSafetyClass() from attr_bits (0 if none)
    uint8_t                      m_zone;         // osThreadZone() from attr_bits (0 if none)
    volatile int8_t              m_wd_slot;      // index of the watchdog slot, -1 if the watchdog is not used
    stk::Word                   *m_stack;        // pointer to stack memory (may be owned)
    size_t                       m_stack_size;   // stack size in Words
    volatile JoinState           m_join_state;   // guarded by m_join_mutex between other tasks
    stk::sync::ConditionVariable m_join_cv;      // signaled in OnExit()
    stk::sync::EventFlags        m_thread_flags; // Per-thread event flags - backed by STK's native 32-bit EventFlags primitive.
    bool                         m_stack_owned;  // true if we allocated the stack ourselves
    bool                         m_suspended;    // true if suspended
    bool                         m_cb_owned;     // true -> heap-allocated control block, delete on Terminate(), false -> caller-supplied cb_mem, call destructor explicitly
};

// -----------------------------------------------------------------------------
// Mutex control block
// -----------------------------------------------------------------------------

// Select the STK primitive behind osMutexNew():
//   1 -> mutexes created without osMutexRecursive use sync::FastMutex (non-recursive, smaller and faster, as
//        required by the CMSIS-RTOS2 specification: re-acquiring by the owner returns osErrorResource),
//        mutexes created with osMutexRecursive use sync::Mutex.
//   0 -> all mutexes use sync::Mutex and are always recursive (osMutexRecursive is ignored).
#ifndef STK_CMSIS_USE_FAST_MUTEX
#define STK_CMSIS_USE_FAST_MUTEX 1
#endif

// Common part of both mutex control blocks: osMutexId_t always points to it, virtual calls dispatch to the derived type.
struct StkMutexBase
{
    explicit StkMutexBase() : m_cb_owned(true)
    {}

    virtual ~StkMutexBase()
    {}

    virtual const char *GetTraceName() const = 0;
    virtual stk::TId GetOwner() const = 0;
    virtual osStatus_t Acquire(stk::Timeout timeout) = 0;
    virtual void Unlock() = 0;

    bool m_cb_owned;  // true -> heap-allocated, false -> placement-new in caller memory
};

// Recursive mutex (osMutexRecursive)
struct StkMutex : StkMutexBase
{
    explicit StkMutex(const char *n = nullptr) : StkMutexBase(), m_mutex()
    {
        m_mutex.SetTraceName(n);
    }

    const char *GetTraceName() const override { return m_mutex.GetTraceName(); }
    stk::TId GetOwner() const override { return m_mutex.GetOwner(); }

    osStatus_t Acquire(stk::Timeout timeout) override
    {
        return StkWaitResultToCmsis(m_mutex.TimedLockEx(timeout), timeout);
    }

    void Unlock() override { return m_mutex.Unlock(); }

    // ---- Members ----
    stk::sync::Mutex m_mutex;
};

// Non-recursive mutex
struct StkFastMutex : StkMutexBase
{
    explicit StkFastMutex(const char *n = nullptr) : StkMutexBase(), m_mutex()
    {
        m_mutex.SetTraceName(n);
    }

    const char *GetTraceName() const override { return m_mutex.GetTraceName(); }
    stk::TId GetOwner() const override { return m_mutex.GetOwner(); }

    osStatus_t Acquire(stk::Timeout timeout) override
    {
        osStatus_t result;

        // CMSIS-RTOS2: acquiring a non-recursive mutex already owned by the caller fails with osErrorResource
        // (sync::FastMutex would panic with KERNEL_PANIC_SYNC_DEADLOCK). Only the owner itself can observe
        // itself as the owner, so the check does not need a critical section.
        if (m_mutex.GetOwner() == stk::GetTid())
        {
            result = osErrorResource;
        }
        else
        {
            result = StkWaitResultToCmsis(m_mutex.TimedLockEx(timeout), timeout);
        }

        return result;
    }

    void Unlock() override { return m_mutex.Unlock(); }

    // ---- Members ----
    stk::sync::FastMutex m_mutex;
};

// -----------------------------------------------------------------------------
// Semaphore control block
// -----------------------------------------------------------------------------

struct StkSemaphore
{
    explicit StkSemaphore(uint32_t initial, uint32_t max_count, const char *n = nullptr)
        : m_semaphore(initial, max_count), m_cb_owned(true)
    {
        m_semaphore.SetTraceName(n);
    }

    // ---- Members ----
    stk::sync::SemaphoreT<uint32_t> m_semaphore;
    bool                            m_cb_owned; // true -> heap-allocated, false -> placement-new in caller memory
};

// -----------------------------------------------------------------------------
// Event flags control block
//
// Backed directly by stk::sync::EventFlags - STK's native 32-bit multi-flag
// synchronization primitive (Set/Clear/Get/Wait with ANY/ALL/NO_CLEAR options,
// ISR-safe Set/Clear, absolute-deadline wait loop).
// -----------------------------------------------------------------------------

struct StkEventFlags
{
    explicit StkEventFlags(const char *n = nullptr) : m_ef(0U), m_cb_owned(true)
    {
        m_ef.SetTraceName(n);
    }

    // ---- Members ----
    stk::sync::EventFlags m_ef;
    bool                  m_cb_owned; // true -> heap-allocated, false -> placement-new in caller memory
};

// -----------------------------------------------------------------------------
// Timer control block
//
// CMSIS timers are backed by stk::time::TimerHost.
// A single global TimerHost is created on first osTimerNew().
// -----------------------------------------------------------------------------

stk::time::TimerHost *g_TimerHost = nullptr;
stk::Word             g_TimerHostBuf[StkGetWordCountForType<stk::time::TimerHost>()];

class StkTimer final : public stk::time::Timer
{
    STK_NONCOPYABLE_CLASS(StkTimer);
  
public:
    explicit StkTimer(osTimerFunc_t const func, osTimerType_t tt, void *arg, const char *name)
        : m_func(func), m_argument(arg), m_type(tt), m_name(name), m_period_ticks(0U), m_started(false),
          m_cb_owned(true)
    {}
    virtual ~StkTimer() = default;

    void OnExpired(stk::time::TimerHost * /*host*/) override
    {
        m_func(m_argument);
    }

    // Returns true if the shared TimerHost is ready. Creation is guarded by a critical section so that two
    // threads creating the first timer can not race. On failure (e.g. no free kernel task slots, note that the
    // host occupies TimerHost::TASK_COUNT slots of CMSIS_STK_MAX_THREADS) the host stays unavailable.
    static bool EnsureTimerHostCreated()
    {
        const stk::sync::ScopedCriticalSection cs_;

        // a failed Initialize() may leave tasks registered with the kernel which reference the host buffer,
        // so a failure is final: the buffer must not be reused
        bool s_init_failed = false;

        if ((g_TimerHost == nullptr) && !s_init_failed)
        {
            stk::time::TimerHost *const host = new (g_TimerHostBuf) stk::time::TimerHost();

            // Weights are strategy-specific: the default (1) maps to the lowest priority level and would starve
            // timers whenever a thread is busy. The tick task must be at least as urgent as the handler tasks.
            stk::time::TimerHost::Config cfg;
            cfg.tick_weight    = CmsisPrioToStk(osPriorityHigh);
            cfg.handler_weight = CmsisPrioToStk(osPriorityAboveNormal);
            cfg.tick_mode      = stk::ACCESS_PRIVILEGED;

            if (host->Initialize(&g_StkKernel, stk::ACCESS_PRIVILEGED, cfg) == stk::ADD_OK)
            {
                g_TimerHost = host;
            }
            else
            {
                s_init_failed = true; // do not destroy: registered tasks may still reference it
            }
        }

        return (g_TimerHost != nullptr);
    }

    // ---- Members ----
    osTimerFunc_t  m_func;
    void          *m_argument;
    osTimerType_t  m_type;
    const char    *m_name;
    uint32_t       m_period_ticks; // stored period for restart
    bool           m_started;      // true once osTimerStart() queued a command for this timer (host may reference it)
    bool           m_cb_owned;     // true -> heap-allocated, false -> placement-new in caller memory
};

// True if the task id belongs to a task of the shared TimerHost (tick or handler task, i.e. a timer callback runs
// in it). Such tasks are not StkThread objects and must never be cast to StkThread.
bool StkIsTimerHostTid(const stk::TId tid)
{
    return ((g_TimerHost != nullptr) && g_TimerHost->IsHostTid(tid));
}

// -----------------------------------------------------------------------------
// Thread watchdog (osThreadFeedWatchdog / osWatchdogAlarm_Handler)
//
// Each armed watchdog occupies one slot of a table, the slot is a TimerHost timer. Slots are so
// that the host never references freed memory when a thread exits: StkWatchdogRelease() (called from
// StkThread::OnExit()) only detaches the thread from the slot and queues an asynchronous Stop().
// -----------------------------------------------------------------------------

class StkWatchdog final : public stk::time::Timer
{
public:
    explicit StkWatchdog() : m_thread(nullptr) {}

    void OnExpired(stk::time::TimerHost *host) override
    {
        StkThread *const th = m_thread;

        if (th != nullptr)
        {
            const uint32_t reload = osWatchdogAlarm_Handler(static_cast<osThreadId_t>(th));

            if ((reload != 0U) && (m_thread == th) && (reload <= stk::WAIT_INFINITE))
            {
                (void)host->Restart(*this, reload, 0U);
            }
            else
            {
                m_thread = nullptr; // watchdog stopped (slot is released)
            }
        }
    }

    StkThread *volatile m_thread;
};

StkWatchdog g_Watchdogs[CMSIS_STK_MAX_THREADS];

void StkWatchdogRelease(StkThread *const th)
{
    // may run from the kernel tick: no blocking calls
    const int32_t slot = th->m_wd_slot;

    if (slot >= 0)
    {
        th->m_wd_slot = -1;
        g_Watchdogs[slot].m_thread = nullptr;

        if (g_TimerHost != nullptr)
        {
            (void)g_TimerHost->Stop(g_Watchdogs[slot]);
        }
    }
}

// -----------------------------------------------------------------------------
// Memory pool control block
//
// Backed directly by stk::memory::BlockMemoryPool.
// -----------------------------------------------------------------------------

class StkMemPool
{
    STK_NONCOPYABLE_CLASS(StkMemPool);
  
public:
    // Construct with caller-supplied pool storage (storage_owned = false).
    explicit StkMemPool(uint32_t cap, uint32_t raw_block_size,
                        const char *name, uint8_t *ext_storage)
        : m_mpool(static_cast<size_t>(cap),
                  static_cast<size_t>(raw_block_size),
                  ext_storage,
                  cap * stk::memory::BlockMemoryPool::AlignBlockSize(raw_block_size),
                  name),
          m_cb_owned(true)
    {}

    // Construct with heap-allocated pool storage (storage_owned = true).
    explicit StkMemPool(uint32_t cap, uint32_t raw_block_size, const char *name)
        : m_mpool(static_cast<size_t>(cap),
                  static_cast<size_t>(raw_block_size),
                  name),
          m_cb_owned(true)
    {}

    // ---- Members ----
    stk::memory::BlockMemoryPool m_mpool;
    bool                         m_cb_owned; // true -> heap-allocated; false -> placement-new in caller memory
};

// -----------------------------------------------------------------------------
// Message queue control block
//
// Backed by stk::sync::MessageQueue - STK's native fixed-capacity, fixed-
// message-size FIFO ring-buffer with integrated blocking semantics (Put/Get
// with WAIT_INFINITE / NO_WAIT / timed variants, ISR-safe TryPut/TryGet).
//
// Two independent memory regions are managed:
//
//   Control block (cb_mem / cb_size in osMessageQueueAttr_t):
//     Policy identical to all other object types - PlacementNewOrHeap selects
//     placement-new into caller memory when cb_mem != nullptr and cb_size is
//     sufficient, otherwise heap. m_cb_owned tracks whether to free on Delete().
//
//   Data buffer (mq_mem / mq_size in osMessageQueueAttr_t):
//     1. Caller-supplied: attr->mq_mem / attr->mq_size are used as-is when the
//        region is large enough to hold (msg_count * msg_size) bytes.
//     2. Dynamic fallback: heap buffer of (msg_count * msg_size) bytes.
//        Allocated buffer is freed in the destructor.
// -----------------------------------------------------------------------------

class StkMessageQueue
{
    STK_NONCOPYABLE_CLASS(StkMessageQueue);
  
public:
    // Construct with a caller-supplied data buffer.
    explicit StkMessageQueue(uint32_t cap, uint32_t msz, const char *name,uint8_t *ext_buf)
        : m_mq(ext_buf, static_cast<size_t>(cap), static_cast<size_t>(msz)),
          m_bf_owned(false), m_cb_owned(true)
    {
        m_mq.SetTraceName(name);
    }

    // Construct with a heap-allocated data buffer.
    explicit StkMessageQueue(uint32_t cap, uint32_t msz, const char *name)
        : m_mq(AllocBuffer(cap, msz), static_cast<size_t>(cap), static_cast<size_t>(msz)),
          m_bf_owned(m_mq.IsStorageValid()), m_cb_owned(true)
    {
        m_mq.SetTraceName(name);
    }

    ~StkMessageQueue()
    {
        if (m_bf_owned)
        {
            stk::memory::MemoryAllocator::Free(const_cast<uint8_t *>(m_mq.GetBuffer()));
        }
    }

    uint8_t *AllocBuffer(uint32_t cap, uint32_t msz)
    {
        uint8_t *const ret = static_cast<uint8_t *>(
            stk::memory::MemoryAllocator::Allocate(static_cast<size_t>(cap) * msz));
        STK_ASSERT(ret != nullptr); // fail in Debug: increase the heap size of your MemoryAllocator
        return ret;
    }
    
    // ---- Members ----
    stk::sync::MessageQueue m_mq;       // STK native message queue (owns blocking semantics)
    bool                    m_bf_owned; // true  -> when we heap-allocated the data buffer, false otherwise
    bool                    m_cb_owned; // true  -> heap-allocated control block (delete on Delete())
                                        // false -> placement-new in caller memory (call dtor only)
};

// -----------------------------------------------------------------------------
// Internal helpers
// -----------------------------------------------------------------------------

// Placement-new helper: construct T in caller-supplied memory when the block
// is large enough; otherwise fall back to heap (operator new).
// Sets obj->m_cb_owned = false for caller-supplied, true for heap.
// Returns nullptr if heap fallback is needed but allocation fails.
template <typename T, typename... Args>
T *PlacementNewOrHeap(void *mem, size_t size, const Args &... args)
{
    T *obj;

    if ((mem != nullptr) && (size >= sizeof(T)))
    {
        // ensure the memory pointer meets the alignment requirements of T
        STK_ASSERT((reinterpret_cast<size_t>(mem) % alignof(T)) == 0);

        obj = new (mem) T(args...);
        obj->m_cb_owned = false;
    }
    else
    {
        obj = stk::memory::MemoryAllocator::AllocateOneT<T>(args...);
        // m_cb_owned is already true from the constructor default
        STK_ASSERT(obj != nullptr);
    }

    return obj;
}

// Destroy an object created by PlacementNewOrHeap:
//   - m_cb_owned == false -> call destructor only (memory is caller's)
//   - m_cb_owned == true  -> delete (destructor + free)
template <typename T>
void ObjDestroy(T *obj)
{
    if (obj->m_cb_owned)
    {
        stk::memory::MemoryAllocator::FreeOneT(obj); // virtual destructor + Free()
    }
    else
    {
        obj->~T();
    }
}

// Free detached threads that the kernel has finished removing (see StkThread::OnExit()). Task context only.
void StkReapZombieThreads()
{
    StkThread *list;

    {
        const stk::sync::ScopedCriticalSection cs_;

        list            = g_ZombieThreads;
        g_ZombieThreads = nullptr;
    }

    while (list != nullptr)
    {
        StkThread *const next = static_cast<StkThread *>(list->m_argument);
        ObjDestroy(list);
        list = next;
    }
}

// Helper: map CMSIS flags options -> STK EventFlags options bitmask.
__stk_forceinline uint32_t CmsisFlagsOptionsToStk(uint32_t options)
{
    uint32_t stk_opts = stk::sync::EventFlags::OPT_WAIT_ANY; // default

    if ((options & osFlagsWaitAll) != 0U)
    {
        stk_opts |= stk::sync::EventFlags::OPT_WAIT_ALL;
    }

    if ((options & osFlagsNoClear) != 0U)
    {
        stk_opts |= stk::sync::EventFlags::OPT_NO_CLEAR;
    }

    return stk_opts;
}

// Helper: map STK EventFlags error sentinel -> CMSIS flags error code.
__stk_forceinline uint32_t StkFlagsResultToCmsis(uint32_t result)
{
    uint32_t cmsis_result;

    if (!stk::sync::EventFlags::IsError(result))
    {
        cmsis_result = result;
    }
    else if (result == stk::sync::EventFlags::ERROR_TIMEOUT)
    {
        cmsis_result = osFlagsErrorTimeout;
    }
    else if (result == stk::sync::EventFlags::ERROR_PARAMETER)
    {
        cmsis_result = osFlagsErrorParameter;
    }
    else if (result == stk::sync::EventFlags::ERROR_ISR)
    {
        cmsis_result = osFlagsErrorISR;
    }
    else if (result == stk::sync::EventFlags::ERROR_DELETED)
    {
        // the event flags object was deleted while the thread was waiting (as Arm RTX reports it)
        cmsis_result = osFlagsErrorResource;
    }
    else if ((result == stk::sync::EventFlags::ERROR_CANCELED) ||
             (result == stk::sync::EventFlags::ERROR_FAIL))
    {
        // CMSIS has no "canceled" flags status: report cancellation and a kernel-rejected wait explicitly
        cmsis_result = osFlagsErrorUnknown;
    }
    else
    {
        cmsis_result = osFlagsErrorUnknown;
    }

    return cmsis_result;
}

// Helper: wait on an STK EventFlags object with CMSIS semantics.
//
// Uses EventFlags::WaitEx(), which reports the status and the flags word
// separately: on success the result is the WHOLE flags word as it was before the matched bits were
// cleared, which is what osEventFlagsWait()/osThreadFlagsWait() are specified to return.
// Argument and ISR checks are done here because the overload folds them into WAIT_RESULT_FAIL.
uint32_t CmsisFlagsWait(stk::sync::EventFlags &ef, uint32_t flags, uint32_t options, uint32_t timeout)
{
    uint32_t result;
    const stk::Timeout stk_timeout = CmsisTimeoutToStk(timeout);

    if ((flags == 0U) || ((flags & osFlagsError) != 0U))
    {
        result = osFlagsErrorParameter;
    }
    else if (IsIrqContext() && (stk_timeout != stk::NO_WAIT))
    {
        result = osFlagsErrorISR;
    }
    else
    {
        uint32_t actual = 0U;

        switch (ef.WaitEx(flags, CmsisFlagsOptionsToStk(options), stk_timeout, actual))
        {
        case stk::WAIT_RESULT_SIGNAL:
            result = actual;
            break;

        case stk::WAIT_RESULT_TIMEOUT:
            result = osFlagsErrorTimeout;
            break;

        case stk::WAIT_RESULT_DELETED: // object deleted while waiting: 'ef' is gone, do not touch it
            result = osFlagsErrorResource;
            break;

        case stk::WAIT_RESULT_CANCELED: // CMSIS has no "canceled" flags status
        case stk::WAIT_RESULT_FAIL:
        default:
            result = osFlagsErrorUnknown;
            break;
        }
    }

    return result;
}

// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
} // anonymous namespace
// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++

// ===========================================================================
// ==== Kernel Management Functions ====
// ===========================================================================

osStatus_t osKernelInitialize(void)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (osKernelGetState() != osKernelInactive)
    {
        result = osError;
    }
    else
    {
        g_StkKernel.Initialize(); // default 1 ms tick resolution
        result = osOK;
    }

    return result;
}

osStatus_t osKernelGetInfo(osVersion_t *version, char *id_buf, uint32_t id_size)
{
    if (version != nullptr)
    {
        version->api    = STK_WRAPPER_API_VERSION;
        version->kernel = STK_WRAPPER_KERNEL_VERSION;
    }

    if ((id_buf != nullptr) && (id_size > 0U))
    {
        const char *const id = STK_WRAPPER_KERNEL_ID;
        size_t copy_len      = id_size - 1U;
        const size_t id_len  = CmsisStrlen(id);
        if (copy_len > id_len)
        {
            copy_len = id_len;
        }

        stk::MemCpy(id_buf, id, copy_len);
        id_buf[copy_len] = '\0';
    }

    return osOK;
}

osKernelState_t osKernelGetState(void)
{
    osKernelState_t state;

    switch (g_StkKernel.GetState())
    {
    case stk::IKernel::KSTATE_INACTIVE:
        state = osKernelInactive;
        break;
    case stk::IKernel::KSTATE_READY:
        state = osKernelReady;
        break;
    case stk::IKernel::KSTATE_RUNNING:
        state = osKernelRunning;
        break;
    case stk::IKernel::KSTATE_LOCKED:
        state = osKernelLocked;
        break;
    case stk::IKernel::KSTATE_SUSPENDED:
        state = osKernelSuspended;
        break;
    default:
        state = osKernelError;
        break;
    }

    return state;
}

osStatus_t osKernelStart(void)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (osKernelGetState() != osKernelReady)
    {
        result = osError;
    }
    else
    {
        // Start() does not return for KERNEL_STATIC;
        // for KERNEL_DYNAMIC it returns when all tasks exit.
        g_StkKernel.Start();
        result = osOK;
    }

    return result;
}

// Only task switching is disabled by the lock: the tick, timeouts and ISRs keep running. The lock holder must not
// block, yield or exit (see stk::IKernelService::LockScheduler()).
int32_t osKernelLock(void)
{
    // returns the previous state (0/1) or a negative error code
    return StkLockResultToCmsis(g_StkKernel.SetSchedulerLock(true));
}

int32_t osKernelUnlock(void)
{
    // returns the previous state (0/1) or a negative error code
    return StkLockResultToCmsis(g_StkKernel.SetSchedulerLock(false));
}

int32_t osKernelRestoreLock(int32_t lock)
{
    int32_t result;

    if ((lock == 0) || (lock == 1))
    {
        // bring the kernel to the requested state, return the NEW state (0/1)
        result = StkLockResultToCmsis(g_StkKernel.SetSchedulerLock(lock == 1));

        if (result >= 0)
        {
            result = lock;
        }
    }
    else if (IsIrqContext())
    {
        result = static_cast<int32_t>(osErrorISR);
    }
    else
    {
        // any other value is treated as "unchanged": report the current state
        switch (g_StkKernel.GetState())
        {
        case stk::IKernel::KSTATE_LOCKED:
            result = 1;
            break;
        case stk::IKernel::KSTATE_RUNNING:
            result = 0;
            break;
        default:
            result = static_cast<int32_t>(osError);
            break;
        }
    }

    return result;
}

uint32_t osKernelSuspend(void)
{
    uint32_t result;

#if STK_TICKLESS_IDLE
    if (osKernelGetState() == osKernelInactive)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<uint32_t>(stk::IKernelService::GetInstance()->Suspend());
    }
#else
    // Not supported in non-tickless kernel.
    result = 0U;
#endif

    return result;
}

void osKernelResume(uint32_t sleep_ticks)
{
#if STK_TICKLESS_IDLE
    if (osKernelGetState() != osKernelInactive)
    {
        stk::IKernelService::GetInstance()->Resume(sleep_ticks);
    }
#else
    // Not supported in non-tickless kernel.
    STK_UNUSED(sleep_ticks);
#endif
}

uint32_t osKernelGetTickCount(void)
{
    uint32_t result;

    if (!IsKernelRunning())
    {
        result = 0U;
    }
    else
    {
        result = static_cast<uint32_t>(stk::GetTicks());
    }

    return result;
}

uint32_t osKernelGetTickFreq(void)
{
    uint32_t result;

    if (!IsKernelRunning())
    {
        result = 1000U; // default 1 kHz
    }
    else
    {
        const int32_t res_us = stk::GetTickResolution(); // us per tick
        if (res_us <= 0)
        {
            result = 1000U;
        }
        else
        {
            result = (1000000U / static_cast<uint32_t>(res_us));
        }
    }

    return result;
}

uint32_t osKernelGetSysTimerCount(void)
{
    return static_cast<uint32_t>(StkGetSysTimerCycles());
}

uint64_t osKernelGetSysTimerCount64(void)
{
    return StkGetSysTimerCycles();
}

uint32_t osKernelGetSysTimerFreq(void)
{
    return g_SysTimerClock.GetFrequency();
}


// ===========================================================================
// ==== Thread Management Functions ====
// ===========================================================================

osThreadId_t osThreadNew(osThreadFunc_t func, void *argument, const osThreadAttr_t *attr)
{
    osThreadId_t result = nullptr;

    const bool          is_irq         = IsIrqContext();
    const osKernelState_t kernel_state = osKernelGetState();

    // validate environment and arguments
    bool is_valid = (!is_irq && (func != nullptr) && (kernel_state != osKernelInactive));

    // validate priority value
    osPriority_t cmsis_prio = osPriorityNormal;
    if (is_valid && (attr != nullptr))
    {
        if (attr->priority != osPriorityNone)
        {
            cmsis_prio = attr->priority;
        }

        if ((cmsis_prio < osPriorityIdle) || (cmsis_prio > osPriorityISR))
        {
            is_valid = false; // invalidate object creation
        }
    }

    // validate stack configuration:
    //   - caller-supplied stack (stack_mem != nullptr): used as-is, never silently enlarged beyond the buffer
    //     the caller gave us, so a zero/too small size or a misaligned address fails the call;
    //   - otherwise heap-allocated: stack_size is honored (never below the minimum), 0 -> default size.
    stk::Word *stack_mem   = nullptr;
    size_t     stack_words = CMSIS_STK_DEFAULT_STACK_WORDS;
    if (is_valid && (attr != nullptr))
    {
        const size_t req_words = (attr->stack_size / sizeof(stk::Word)); // rounds down: never exceeds the buffer

        if (attr->stack_mem != nullptr)
        {
            if ((req_words < static_cast<size_t>(CMSIS_STK_MIN_STACK_WORDS)) ||
                ((reinterpret_cast<uintptr_t>(attr->stack_mem) % alignof(stk::Word)) != 0U))
            {
                is_valid = false; // invalidate object creation
            }
            else
            {
                stack_mem   = static_cast<stk::Word *>(attr->stack_mem);
                stack_words = req_words;
            }
        }
        else if (attr->stack_size != 0U)
        {
            stack_words = stk::Max<size_t>(req_words, CMSIS_STK_MIN_STACK_WORDS);
        }
        else
        {
            // noop: default heap-allocated stack size
        }
    }

    if (is_valid)
    {
        // release resources of detached threads that have exited since the last call
        StkReapZombieThreads();

        const bool    is_joinable = (attr != nullptr) && ((attr->attr_bits & osThreadJoinable) != 0U);
        void *const   cb_mem      = ((attr != nullptr) ? attr->cb_mem  : nullptr);
        const uint32_t cb_size    = ((attr != nullptr) ? attr->cb_size : 0U);

        // osThreadProtectPrivileged(): creation of privileged threads is no longer allowed
        const bool priv_blocked = g_PrivilegedThreadsBlocked && (attr != nullptr) &&
                                  ((attr->attr_bits & osThreadPrivileged) != 0U);

        StkThread *th = (priv_blocked ? nullptr : PlacementNewOrHeap<StkThread>(cb_mem, cb_size));
        if (th != nullptr)
        {
            if (attr != nullptr)
            {
                if ((attr->attr_bits & osSafetyClass_Valid) != 0U)
                {
                    th->m_safety_class = static_cast<uint8_t>((attr->attr_bits & osSafetyClass_Msk) >> osSafetyClass_Pos);
                }
                if ((attr->attr_bits & osThreadZone_Valid) != 0U)
                {
                    th->m_zone = static_cast<uint8_t>((attr->attr_bits & osThreadZone_Msk) >> osThreadZone_Pos);
                }
            }

            th->m_func       = func;
            th->m_argument   = argument;
            th->m_name       = (attr != nullptr) ? attr->name : nullptr;
            th->m_join_state = (is_joinable ? StkThread::JoinState::Joinable : StkThread::JoinState::Detached);

            // stack configuration (validated above)
            if (stack_mem != nullptr)
            {
                th->m_stack       = stack_mem;
                th->m_stack_size  = stack_words;
                th->m_stack_owned = false;
            }
            // allocate stack memory if not caller-provided
            else
            {
                th->m_stack = stk::memory::MemoryAllocator::AllocateArrayT<stk::Word>(stack_words);
                STK_ASSERT(th->m_stack != nullptr);
                
                if (th->m_stack == nullptr)
                {
                    ObjDestroy(th);
                    th = nullptr;
                }
                else
                {
                    th->m_stack_size  = stack_words;
                    th->m_stack_owned = true;
                }
            }

            // finalize and register the thread
            if (th != nullptr)
            {
                th->m_stk_priority   = CmsisPrioToStk(cmsis_prio);
                th->m_cmsis_priority = cmsis_prio;

                // KERNEL_DYNAMIC: a failure (e.g. out of kernel task slots: increase CMSIS_STK_MAX_THREADS)
                // is returned and not asserted, CMSIS requires NULL to be returned in this case
                if (g_StkKernel.AddTask(th) == stk::ADD_OK)
                {
                    result = static_cast<osThreadId_t>(th);
                }
                else
                {
                    // the kernel is not changed and never referenced the thread: release the control block
                    // and the stack (if owned) right away
                    ObjDestroy(th);
                }
            }
        }
    }

    return result; // The solitary exit point
}

const char *osThreadGetName(osThreadId_t thread_id)
{
    const char *result;

    if (thread_id == nullptr)
    {
        result = nullptr;
    }
    else
    {
        result = static_cast<StkThread *>(thread_id)->m_name;
    }

    return result;
}

osThreadId_t osThreadGetId(void)
{
    osThreadId_t threadId = nullptr;

    if (IsKernelRunning() && !IsIrqContext())
    {
        // STK's GetTid() returns the ITask pointer cast to Word.
        const stk::TId tid = stk::GetTid();

        // a timer callback runs in a TimerHost task which is not a CMSIS thread: report "no thread"
        if (!StkIsTimerHostTid(tid))
        {
            threadId = StkThread::ConvertTIdToThreadId(tid);
        }
    }

    return threadId;
}

osThreadState_t osThreadGetState(osThreadId_t thread_id)
{
    osThreadState_t threadState = osThreadError;

    if (!IsIrqContext() && (thread_id != nullptr))
    {
        const StkThread *const th = static_cast<StkThread *>(thread_id);

        if (th->m_suspended)
        {
            threadState = osThreadBlocked;
        }
        else if (thread_id == osThreadGetId())
        {
            threadState = osThreadRunning;
        }
        else
        {
            threadState = osThreadReady;
        }
    }

    return threadState;
}

uint32_t osThreadGetStackSize(osThreadId_t thread_id)
{
    uint32_t result;

    if (thread_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        StkThread *const th = static_cast<StkThread *>(thread_id);
        result = static_cast<uint32_t>(th->GetStackSize()) * sizeof(stk::Word);
    }

    return result;
}

uint32_t osThreadGetStackSpace(osThreadId_t thread_id)
{
    uint32_t result;

    if (thread_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        StkThread *const th = static_cast<StkThread *>(thread_id);
        result = static_cast<uint32_t>(th->GetStackSpace() * sizeof(stk::Word));
    }

    return result;
}

osStatus_t osThreadSetPriority(osThreadId_t thread_id, osPriority_t priority)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (thread_id == nullptr)
    {
        result = osErrorParameter;
    }
    else if ((priority < osPriorityIdle) || (priority > osPriorityISR))
    {
        result = osErrorParameter;
    }
    else
    {
        StkThread *const th = static_cast<StkThread *>(thread_id);
        const int32_t new_weight = CmsisPrioToStk(priority);

        if (IsKernelRunning())
        {
            // applies at run-time (requires a strategy with WEIGHT_API and PRIORITY_INHERITANCE_API)
            stk::SetWeight(stk::GetTidFromUserTask(th), static_cast<stk::Weight>(new_weight));
            th->m_stk_priority   = new_weight;
            th->m_cmsis_priority = priority;
            result = osOK;
        }
        else
        {
            // kernel is not running: re-register the task so that the strategy picks up the new weight
            const int32_t old_weight = th->m_stk_priority;

            g_StkKernel.RemoveTask(th);
            th->m_stk_priority = new_weight;

            if (g_StkKernel.AddTask(th) == stk::ADD_OK)
            {
                th->m_cmsis_priority = priority;
                result = osOK;
            }
            else
            {
                th->m_stk_priority = old_weight;
                (void)g_StkKernel.AddTask(th); // restore, a slot has just been freed
                result = osError;
            }
        }
    }

    return result;
}

osPriority_t osThreadGetPriority(osThreadId_t thread_id)
{
    osPriority_t result;

    if (IsIrqContext() || (thread_id == nullptr))
    {
        result = osPriorityError;
    }
    else
    {
        StkThread *const th = static_cast<StkThread *>(thread_id);
        result = th->m_cmsis_priority;
    }

    return result;
}

osStatus_t osThreadYield(void)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (!IsKernelRunning())
    {
        result = osError;
    }
    else
    {
        stk::Yield();
        result = osOK;
    }

    return result;
}

osStatus_t osThreadSuspend(osThreadId_t thread_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (thread_id == nullptr)
    {
        result = osErrorParameter;
    }
    else if (!IsKernelRunning())
    {
        result = osErrorParameter;
    }
    else
    {
        StkThread *const th = static_cast<StkThread *>(thread_id);

        // Set the flag first: a self-suspend does not return until resumed (and must not be called inside
        // of a critical section), so it can not be set afterwards.
        const bool was_suspended = th->m_suspended;
        th->m_suspended = true;

        const stk::ESuspendResult sr = g_StkKernel.SuspendTask(th);

        if (sr == stk::SUSPEND_FAIL)
        {
            th->m_suspended = was_suspended;
            result = osError;
        }
        else
        {
            // DONE, DEFERRED (sleeping/waiting: parked when the wait ends) and ALREADY are all fine
            result = osOK;
        }
    }

    return result;
}

osStatus_t osThreadResume(osThreadId_t thread_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (thread_id == nullptr)
    {
        result = osErrorParameter;
    }
    else if (!IsKernelRunning())
    {
        result = osErrorParameter;
    }
    else
    {
        StkThread *const th = static_cast<StkThread *>(thread_id);

        const bool was_suspended = th->m_suspended;
        th->m_suspended = false;

        const stk::EResumeResult rr = g_StkKernel.ResumeTask(th);

        if ((rr == stk::RESUME_DONE) || (rr == stk::RESUME_LIFTED))
        {
            result = osOK;
        }
        else
        {
            th->m_suspended = was_suspended;
            result = osErrorResource; // not suspended, or the thread is not bound to the kernel
        }
    }

    return result;
}

osStatus_t osThreadDetach(osThreadId_t thread_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (thread_id == nullptr)
    {
        result = osErrorParameter;
    }
    else
    {
        StkThread *const th = static_cast<StkThread *>(thread_id);
        bool destroy = false;

        {
        const stk::sync::ScopedCriticalSection cs_;

        switch (th->m_join_state)
        {
        case StkThread::JoinState::Detached:
            // already detached - CMSIS spec says this is an error
            result = osError;
            break;

        case StkThread::JoinState::Joined:
            // already joined - cannot detach
            result = osError;
            break;

        case StkThread::JoinState::Exited:
            // thread finished but nobody joined yet, transition to Detached
            // and free the control block now, since no joiner will ever do it
            th->m_join_state = StkThread::JoinState::Detached;
            destroy = true; // safe: task slot already freed by the kernel, freed below outside of the critical section
            result = osOK;
            break;

        case StkThread::JoinState::Joinable:
            // normal case: thread is still running or just hasn't been joined
            th->m_join_state = StkThread::JoinState::Detached;
            result = osOK;
            break;

        default:
            result = osError;
            break;
        }
        }

        if (destroy)
        {
            ObjDestroy(th);
        }
    }

    return result;
}

osStatus_t osThreadJoin(osThreadId_t thread_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (thread_id == nullptr)
    {
        result = osErrorParameter;
    }
    // Self-join is undefined behavior per POSIX / CMSIS spec.
    else if (thread_id == osThreadGetId())
    {
        result = osErrorParameter;
    }
    else
    {
        StkThread *th = static_cast<StkThread *>(thread_id);
        bool destroy = false;

        {
            stk::sync::ScopedCriticalSection cs_;

            // Only joinable threads can be joined.
            if (th->m_join_state == StkThread::JoinState::Detached)
            {
                result = osError;
            }
            // Double-join: second caller always gets an error.
            else if (th->m_join_state == StkThread::JoinState::Joined)
            {
                result = osError;
            }
            else
            {
                // Only wait if the thread has not exited yet: if OnExit() already set Exited, its notification
                // has already happened and waiting for it would block forever.
                if (th->m_join_state == StkThread::JoinState::Joinable)
                {
                    th->m_join_state = StkThread::JoinState::Joined;

                    // Block until OnExit() fires (transitions state to Exited).
                    // m_join_cv.Wait() atomically releases the critical section and suspends.
                    bool wait_ok = true;
                    bool deleted = false;

                    while (wait_ok && (th->m_join_state == StkThread::JoinState::Joined))
                    {
                        // WAIT_INFINITE - CMSIS osThreadJoin has no timeout parameter.
                        // A cancelled wait is harmless (the predicate is re-checked), but a rejected one
                        // (WAIT_RESULT_FAIL) returns at once without releasing cs_: bail out instead of
                        // spinning with interrupts disabled. The state check below turns it into osError.
                        // WAIT_RESULT_DELETED means the control block (and m_join_cv) was destroyed under the
                        // waiter: 'th' must not be touched any more, so leave without reading it again.
                        const stk::EWaitResult wr = th->m_join_cv.WaitEx(cs_, stk::WAIT_INFINITE);

                        deleted = (wr == stk::WAIT_RESULT_DELETED);
                        wait_ok = ((wr != stk::WAIT_RESULT_FAIL) && !deleted);
                    }

                    if (deleted)
                    {
                        th     = nullptr;
                        result = osError;
                    }
                }
                // else Exited: OnExit() already fired, nothing to wait for

                // At this point m_join_state == Exited (or Detached if someone
                // raced osThreadDetach - treat that as an error).
                if (th == nullptr)
                {
                    // control block deleted while joining, result already set
                }
                else if (th->m_join_state != StkThread::JoinState::Exited)
                {
                    result = osError;
                }
                else
                {
                    // Claim the control block: any further join/detach on it now fails with an error
                    // instead of racing with the destruction below.
                    th->m_join_state = StkThread::JoinState::Joined;
                    destroy          = true;
                    result           = osOK;
                }
            }
        }

        if (destroy)
        {
            // Free the control block - the kernel has already freed the slot (the destructor of the condition
            // variable unlinks it from the kernel sync list, so no extra tick delay is needed).
            ObjDestroy(th);
        }
    }

    return result;
}

__NO_RETURN void osThreadExit(void)
{
    // Schedules the removal of the calling thread and switches it out, OnExit() fires when the kernel is done.
    stk::ExitTask();

    for (;;)
    {
        // unreachable: ExitTask() does not return
    }
}

osStatus_t osThreadTerminate(osThreadId_t thread_id)
{
    osStatus_t status = osErrorParameter;

    if (IsIrqContext())
    {
        status = osErrorISR;
    }
    else if ((thread_id != nullptr) && IsKernelRunning())
    {
        // Terminating the calling thread: ScheduleTaskRemoval() only marks it, and the thread would keep
        // running until the next tick, so route it through the exit path instead.
        if (thread_id == osThreadGetId())
        {
            osThreadExit(); // does not return
        }

        // release resources of detached threads that have already been removed by the kernel
        StkReapZombieThreads();

        StkThread *const th = static_cast<StkThread *>(thread_id);

        // avoid race conditions during termination
        const stk::sync::ScopedCriticalSection cs_;

        // RemoveTask triggers the STATE_REMOVE_PENDING path in the kernel,
        // which will call OnExit() before freeing the slot.
        g_StkKernel.ScheduleTaskRemoval(th);

        // Do NOT free here: the kernel still references the control block (and the stack, which may be
        // in use until the task is switched out) and calls OnExit() on it from the tick.
        // Detached threads are queued by OnExit() and freed by StkReapZombieThreads(),
        // for joinable threads OnExit() wakes the joiner, which calls ObjDestroy().
        status = osOK;
    }
    else
    {
        // osErrorParameter: invalid thread id or the kernel is not running
    }

    return status;
}

// ===========================================================================
// ==== Safety / watchdog / zone / affinity extensions (CMSIS-RTOS2 v2.3) ====
// ===========================================================================

osStatus_t osThreadFeedWatchdog(uint32_t ticks)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (!IsKernelRunning() || (ticks > stk::WAIT_INFINITE))
    {
        result = osError;
    }
    else if (!StkTimer::EnsureTimerHostCreated())
    {
        result = osError;
    }
    else
    {
        StkThread *const th = static_cast<StkThread *>(osThreadGetId());

        if (th == nullptr)
        {
            result = osError;
        }
        else
        {
            int32_t slot;

            {
                const stk::sync::ScopedCriticalSection cs_;

                slot = th->m_wd_slot;

                if ((slot < 0) && (ticks != 0U))
                {
                    for (uint32_t i = 0U; (i < CMSIS_STK_MAX_THREADS) && (slot < 0); ++i)
                    {
                        if (g_Watchdogs[i].m_thread == nullptr)
                        {
                            g_Watchdogs[i].m_thread = th;
                            th->m_wd_slot = static_cast<int8_t>(i);
                            slot = static_cast<int32_t>(i);
                        }
                    }
                }
            }

            if (ticks == 0U)
            {
                if (slot >= 0)
                {
                    th->m_wd_slot = -1;
                    g_Watchdogs[slot].m_thread = nullptr;

                    const stk::time::TimerHost::EResult r = g_TimerHost->StopSync(g_Watchdogs[slot]);
                    result = ((r == stk::time::TimerHost::RES_OK) || (r == stk::time::TimerHost::RES_INACTIVE) ||
                              (r == stk::time::TimerHost::RES_QUEUED)) ? osOK : osError;
                }
                else
                {
                    result = osOK; // not armed, nothing to stop
                }
            }
            else if (slot < 0)
            {
                result = osErrorResource; // no free watchdog slot
            }
            else
            {
                const stk::time::TimerHost::EResult r = g_TimerHost->RestartSync(g_Watchdogs[slot], ticks, 0U);
                result = ((r == stk::time::TimerHost::RES_OK) || (r == stk::time::TimerHost::RES_QUEUED)) ? osOK : osError;
            }
        }
    }

    return result;
}

// Default handler: stop the watchdog. Applications override it to take a recovery action.
__stk_weak uint32_t osWatchdogAlarm_Handler(osThreadId_t thread_id)
{
    (void)thread_id;
    return 0U;
}

__stk_weak void osZoneSetup_Callback(uint32_t zone)
{
    (void)zone; // no MPU support: zones are only recorded
}

void osFaultResume(void)
{
    // no MPU / exception fault handling in the wrapper: nothing to resume
}

osStatus_t osKernelProtect(uint32_t safety_class)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (safety_class > 0x0FU)
    {
        result = osErrorParameter;
    }
    else
    {
        // recorded only: there is no MPU to restrict kernel access with
        const stk::sync::ScopedCriticalSection cs_;
        g_KernelProtectClass = safety_class;
        g_KernelProtected    = true;
        result = osOK;
    }

    return result;
}

osStatus_t osThreadProtectPrivileged(void)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else
    {
        g_PrivilegedThreadsBlocked = true;
        result = osOK;
    }

    return result;
}

uint32_t osThreadGetClass(osThreadId_t thread_id)
{
    return ((IsIrqContext() || (thread_id == nullptr)) ? osErrorId :
            static_cast<uint32_t>(static_cast<StkThread *>(thread_id)->m_safety_class));
}

uint32_t osThreadGetZone(osThreadId_t thread_id)
{
    return ((IsIrqContext() || (thread_id == nullptr)) ? osErrorId :
            static_cast<uint32_t>(static_cast<StkThread *>(thread_id)->m_zone));
}

// Visits every thread selected by a predicate. The calling thread is visited last because the action on it
// (suspend / terminate) does not return to the loop.
enum StkThreadAction : uint8_t { ACT_SUSPEND, ACT_RESUME, ACT_TERMINATE };

static osStatus_t StkApplyToThreads(StkThreadAction action, bool by_zone, uint32_t key, uint32_t mode)
{
    osThreadId_t ids[CMSIS_STK_MAX_THREADS];
    osStatus_t   result = osOK;

    if (!IsKernelRunning())
    {
        result = osError;
    }
    else
    {
        const uint32_t count = osThreadEnumerate(ids, CMSIS_STK_MAX_THREADS);
        const osThreadId_t self = osThreadGetId();
        bool self_selected = false;

        for (uint32_t i = 0U; i < count; ++i)
        {
            const StkThread *const th = static_cast<StkThread *>(ids[i]);
            bool selected;

            if (by_zone)
            {
                selected = (th->m_zone == key);
            }
            else
            {
                const uint32_t cls = th->m_safety_class;
                selected = ((((mode & osSafetyWithSameClass)  != 0U) && (cls == key)) ||
                            (((mode & osSafetyWithLowerClass) != 0U) && (cls <  key)));
            }

            if (selected)
            {
                if (ids[i] == self)
                {
                    self_selected = true;
                }
                else
                {
                    osStatus_t r;

                    switch (action)
                    {
                    case ACT_SUSPEND:   r = osThreadSuspend(ids[i]);   break;
                    case ACT_RESUME:    r = osThreadResume(ids[i]);    break;
                    default:            r = osThreadTerminate(ids[i]); break;
                    }

                    // resuming a thread that is not suspended is not an error here
                    if ((r != osOK) && !((action == ACT_RESUME) && (r == osErrorResource)))
                    {
                        result = osError;
                    }
                }
            }
        }

        if (self_selected)
        {
            if (action == ACT_SUSPEND)
            {
                if (osThreadSuspend(self) != osOK)
                {
                    result = osError;
                }
            }
            else if (action == ACT_TERMINATE)
            {
                (void)osThreadTerminate(self); // does not return
            }
            else
            {
                // a running thread is not suspended, nothing to resume
            }
        }
    }

    return result;
}

static osStatus_t StkCheckClassArgs(uint32_t safety_class, uint32_t mode)
{
    osStatus_t result = osOK;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if ((safety_class > 0x0FU) || (mode == 0U) ||
             ((mode & ~(osSafetyWithSameClass | osSafetyWithLowerClass)) != 0U))
    {
        result = osErrorParameter;
    }
    else
    {
        // OK
    }

    return result;
}

osStatus_t osThreadSuspendClass(uint32_t safety_class, uint32_t mode)
{
    const osStatus_t chk = StkCheckClassArgs(safety_class, mode);
    return ((chk != osOK) ? chk : StkApplyToThreads(ACT_SUSPEND, false, safety_class, mode));
}

osStatus_t osThreadResumeClass(uint32_t safety_class, uint32_t mode)
{
    const osStatus_t chk = StkCheckClassArgs(safety_class, mode);
    return ((chk != osOK) ? chk : StkApplyToThreads(ACT_RESUME, false, safety_class, mode));
}

// Only threads are destroyed: the other kernel objects are not tracked per safety class by the wrapper.
osStatus_t osKernelDestroyClass(uint32_t safety_class, uint32_t mode)
{
    const osStatus_t chk = StkCheckClassArgs(safety_class, mode);
    return ((chk != osOK) ? chk : StkApplyToThreads(ACT_TERMINATE, false, safety_class, mode));
}

osStatus_t osThreadTerminateZone(uint32_t zone)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (zone > 0x3FU)
    {
        result = osErrorParameter;
    }
    else
    {
        result = StkApplyToThreads(ACT_TERMINATE, true, zone, 0U);
    }

    return result;
}

// STK runs on a single processor: only processor 0 can be selected (a zero mask means "any").
osStatus_t osThreadSetAffinityMask(osThreadId_t thread_id, uint32_t affinity_mask)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if ((thread_id == nullptr) || ((affinity_mask != 0U) && ((affinity_mask & osThreadProcessor(0)) == 0U)))
    {
        result = osErrorParameter;
    }
    else
    {
        result = osOK;
    }

    return result;
}

uint32_t osThreadGetAffinityMask(osThreadId_t thread_id)
{
    return ((IsIrqContext() || (thread_id == nullptr)) ? 0U : osThreadProcessor(0));
}

uint32_t osThreadGetCount(void)
{
    uint32_t count = 0U;

    if (osKernelGetState() != osKernelInactive)
    {
        // release resources of detached threads that have already been removed by the kernel
        // (task context only: osThreadGetCount() may not be called from ISR per CMSIS, and the reap is skipped there)
        if (!IsIrqContext())
        {
            StkReapZombieThreads();
        }

        // avoid race with OnTick
        const stk::sync::ScopedCriticalSection cs_;

        count = static_cast<uint32_t>(g_StkKernel.GetSwitchStrategy()->GetSize());

        // the TimerHost tasks are kernel tasks but not CMSIS threads
        if (g_TimerHost != nullptr)
        {
            const uint32_t host_tasks = static_cast<uint32_t>(stk::time::TimerHost::TASK_COUNT);
            count = ((count > host_tasks) ? (count - host_tasks) : 0U);
        }
    }

    return count;
}

uint32_t osThreadEnumerate(osThreadId_t *thread_array, uint32_t array_items)
{
    uint32_t result_count = 0U;
    const osKernelState_t kstate = osKernelGetState();

    // kernel must be active and buffer must be valid
    if ((kstate != osKernelInactive) && (thread_array != nullptr) && (array_items != 0U))
    {
        // release resources of detached threads that have already been removed by the kernel
        if (!IsIrqContext())
        {
            StkReapZombieThreads();
        }

        // cast the raw pointer array to the expected ITask* destination type
        stk::ITask **const tasks_destination = reinterpret_cast<stk::ITask **>(
            reinterpret_cast<void *>(thread_array));

        // bind raw destination buffer into a temporary ArrayView object
        const size_t count = g_StkKernel.EnumerateTasks(
            stk::ArrayView<stk::ITask *>(tasks_destination, static_cast<size_t>(array_items)));

        // compact the array in place: drop the TimerHost tasks, they are not CMSIS threads
        for (size_t i = 0U; i < count; ++i)
        {
            if (!StkIsTimerHostTid(stk::GetTidFromUserTask(tasks_destination[i])))
            {
                thread_array[result_count] = thread_array[i];
                ++result_count;
            }
        }
    }

    return result_count;
}

// ===========================================================================
// ==== Thread Flags Functions ====
// ===========================================================================

uint32_t osThreadFlagsSet(osThreadId_t thread_id, uint32_t flags)
{
    uint32_t result;

    if ((thread_id == nullptr) || ((flags & osFlagsError) != 0U))
    {
        result = osFlagsErrorParameter;
    }
    else
    {
        StkThread *th = static_cast<StkThread *>(thread_id);
        result = StkFlagsResultToCmsis(th->m_thread_flags.Set(flags));
    }

    return result;
}

uint32_t osThreadFlagsClear(uint32_t flags)
{
    uint32_t result;

    osThreadId_t const self = osThreadGetId();
    if (self == nullptr)
    {
        result = osFlagsErrorUnknown;
    }
    else
    {
        StkThread *th = static_cast<StkThread *>(self);
        result = StkFlagsResultToCmsis(th->m_thread_flags.Clear(flags));
    }

    return result;
}

uint32_t osThreadFlagsGet(void)
{
    uint32_t result;

    osThreadId_t const self = osThreadGetId();
    if (self == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<StkThread *>(self)->m_thread_flags.Get();
    }

    return result;
}

uint32_t osThreadFlagsWait(uint32_t flags, uint32_t options, uint32_t timeout)
{
    uint32_t result;

    if (IsIrqContext())
    {
        result = osFlagsErrorISR;
    }
    else
    {
        osThreadId_t const self = osThreadGetId();
        if (self == nullptr)
        {
            result = osFlagsErrorUnknown;
        }
        else
        {
            StkThread *th = static_cast<StkThread *>(self);
            result = CmsisFlagsWait(th->m_thread_flags, flags, options, timeout);
        }
    }

    return result;
}


// ===========================================================================
// ==== Generic Wait Functions ====
// ===========================================================================

osStatus_t osDelay(uint32_t ticks)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (!IsKernelRunning())
    {
        result = osError;
    }
    else
    {
        stk::Sleep(CmsisTimeoutToStk(ticks));
        result = osOK;
    }

    return result;
}

osStatus_t osDelayUntil(uint32_t ticks)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (!IsKernelRunning())
    {
        result = osError;
    }
    else
    {
        // 32-bit tick arithmetic: wrap-safe, a target in the past (or now) is a parameter error
        const uint32_t delta = ticks - static_cast<uint32_t>(stk::GetTicks());

        if ((delta == 0U) || (delta >= 0x80000000UL))
        {
            result = osErrorParameter;
        }
        else
        {
            stk::Sleep(static_cast<stk::Ticks>(delta));
            result = osOK;
        }
    }

    return result;
}


// ===========================================================================
// ==== Timer Management Functions ====
// ===========================================================================

osTimerId_t osTimerNew(osTimerFunc_t func, osTimerType_t type, void *argument,
                       const osTimerAttr_t *attr)
{
    osTimerId_t result;

    if (IsIrqContext() || (func == nullptr))
    {
        result = nullptr;
    }
    else  if (osKernelGetState() == osKernelInactive)
    {
        result = nullptr;
    }
    else
    {
        const char *const name   = ((attr != nullptr) ? attr->name    : nullptr);
        void       *const cb_mem = ((attr != nullptr) ? attr->cb_mem  : nullptr);
        const uint32_t    cb_sz  = ((attr != nullptr) ? attr->cb_size : 0U);
        
        if (!StkTimer::EnsureTimerHostCreated())
        {
            result = nullptr; // host could not be created (e.g. no free kernel task slots)
        }
        else
        {
            StkTimer *const tmr = PlacementNewOrHeap<StkTimer>(cb_mem, cb_sz, func, type, argument, name);
            result = static_cast<osTimerId_t>(tmr);
        }
    }

    return result;
}

const char *osTimerGetName(osTimerId_t timer_id)
{
    const char *result;

    if (timer_id == nullptr)
    {
        result = nullptr;
    }
    else
    {
        result = static_cast<StkTimer *>(timer_id)->m_name;
    }

    return result;
}

osStatus_t osTimerStart(osTimerId_t timer_id, uint32_t ticks)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if ((timer_id == nullptr) || (g_TimerHost == nullptr))
    {
        result = osErrorParameter;
    }
    else
    {
        // 0 ticks would turn a periodic timer into a one-shot one, osWaitForever (and anything above
        // WAIT_INFINITE) is not a valid timer interval
        if ((ticks == 0U) || (ticks > static_cast<uint32_t>(stk::WAIT_INFINITE)))
        {
            result = osErrorParameter;
        }
        else
        {
            StkTimer *const tmr = static_cast<StkTimer *>(timer_id);

            const uint32_t period_ticks = ((tmr->m_type == osTimerPeriodic) ? ticks : 0U);
            tmr->m_period_ticks = period_ticks;
            tmr->m_started      = true;

            // RestartSync(): atomic stop + start, the outcome is exact. RES_QUEUED: the caller can not wait (kernel
            // not started yet), the command is queued and executed once the tick task runs.
            const stk::time::TimerHost::EResult res = g_TimerHost->RestartSync(*tmr, ticks, period_ticks);
            result = ((res == stk::time::TimerHost::RES_OK) || (res == stk::time::TimerHost::RES_QUEUED)) ?
                osOK : osError;
        }
    }

    return result;
}

osStatus_t osTimerStop(osTimerId_t timer_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if ((timer_id == nullptr) || (g_TimerHost == nullptr))
    {
        result = osErrorParameter;
    }
    else
    {
        StkTimer *const tmr = static_cast<StkTimer *>(timer_id);

        // StopSync() judges the state in the tick task (no race with an expiring one-shot): RES_INACTIVE means
        // the timer was not running, which CMSIS reports as osErrorResource
        switch (g_TimerHost->StopSync(*tmr))
        {
        case stk::time::TimerHost::RES_OK:
        case stk::time::TimerHost::RES_QUEUED:
            result = osOK;
            break;

        case stk::time::TimerHost::RES_INACTIVE:
            result = osErrorResource;
            break;

        default:
            result = osError;
            break;
        }
    }

    return result;
}

uint32_t osTimerIsRunning(osTimerId_t timer_id)
{
    uint32_t result;

    if (timer_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = (static_cast<StkTimer *>(timer_id)->IsActive() ? 1U : 0U);
    }

    return result;
}

osStatus_t osTimerDelete(osTimerId_t timer_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if ((timer_id == nullptr) || (g_TimerHost == nullptr))
    {
        result = osErrorParameter;
    }
    else
    {
        StkTimer *const tmr = static_cast<StkTimer *>(timer_id);

        result = osOK;

        // A timer which was never started is unknown to the host and can be destroyed right away. Otherwise
        // StopSync() guarantees that no command, ready-list node or running callback references the timer
        // after it returned RES_OK / RES_INACTIVE. RES_QUEUED (the caller can not wait) gives no such
        // guarantee, so the timer must not be destroyed in that case.
        if (tmr->m_started)
        {
            const stk::time::TimerHost::EResult res = g_TimerHost->StopSync(*tmr);

            if ((res != stk::time::TimerHost::RES_OK) && (res != stk::time::TimerHost::RES_INACTIVE))
            {
                result = osError;
            }
        }

        if (result == osOK)
        {
            ObjDestroy(tmr);
        }
    }

    return result;
}


// ===========================================================================
// ==== Event Flags Management Functions ====
// ===========================================================================

osEventFlagsId_t osEventFlagsNew(const osEventFlagsAttr_t *attr)
{
    osEventFlagsId_t result;

    if (IsIrqContext())
    {
        result = nullptr;
    }
    else
    {
        const char *const name   = ((attr != nullptr) ? attr->name    : nullptr);
        void       *const cb_mem = ((attr != nullptr) ? attr->cb_mem  : nullptr);
        const uint32_t    cb_sz  = ((attr != nullptr) ? attr->cb_size : 0U);

        StkEventFlags *const ef = PlacementNewOrHeap<StkEventFlags>(cb_mem, cb_sz, name);
        result = static_cast<osEventFlagsId_t>(ef);
    }

    return result;
}

const char *osEventFlagsGetName(osEventFlagsId_t ef_id)
{
    const char *result;

    if (ef_id == nullptr)
    {
        result = nullptr;
    }
    else
    {
        result = static_cast<StkEventFlags *>(ef_id)->m_ef.GetTraceName();
    }

    return result;
}

uint32_t osEventFlagsSet(osEventFlagsId_t ef_id, uint32_t flags)
{
    uint32_t result;

    if ((ef_id == nullptr) || ((flags & osFlagsError) != 0U))
    {
        result = osFlagsErrorParameter;
    }
    else
    {
        result = StkFlagsResultToCmsis(static_cast<StkEventFlags *>(ef_id)->m_ef.Set(flags));
    }

    return result;
}

uint32_t osEventFlagsClear(osEventFlagsId_t ef_id, uint32_t flags)
{
    uint32_t result;

    if ((ef_id == nullptr) || ((flags & osFlagsError) != 0U))
    {
        result = osFlagsErrorParameter;
    }
    else
    {
        result = StkFlagsResultToCmsis(static_cast<StkEventFlags *>(ef_id)->m_ef.Clear(flags));
    }

    return result;
}

uint32_t osEventFlagsGet(osEventFlagsId_t ef_id)
{
    uint32_t result;

    if (ef_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<StkEventFlags *>(ef_id)->m_ef.Get();
    }

    return result;
}

uint32_t osEventFlagsWait(osEventFlagsId_t ef_id, uint32_t flags, uint32_t options,
                          uint32_t timeout)
{
    uint32_t result;

    if ((ef_id == nullptr) || ((flags & osFlagsError) != 0U))
    {
        result = osFlagsErrorParameter;
    }
    else
    {
        result = CmsisFlagsWait(static_cast<StkEventFlags *>(ef_id)->m_ef, flags, options, timeout);
    }

    return result;
}

osStatus_t osEventFlagsDelete(osEventFlagsId_t ef_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (ef_id == nullptr)
    {
        result = osErrorParameter;
    }
    else
    {
        ObjDestroy(static_cast<StkEventFlags *>(ef_id));
        result = osOK;
    }

    return result;
}


// ===========================================================================
// ==== Mutex Management Functions ====
// ===========================================================================


osMutexId_t osMutexNew(const osMutexAttr_t *attr)
{
    osMutexId_t result;

    if (IsIrqContext())
    {
        result = nullptr;
    }
    else
    {
        // osMutexPrioInherit: ignored, supported by default.
        // osMutexRecursive: sync::Mutex if set, otherwise sync::FastMutex (non-recursive) unless
        //                   STK_CMSIS_USE_FAST_MUTEX is 0, in which case sync::Mutex is always used.
        // osMutexRobust: will assert as unsafe code.
        const char *const name      = ((attr != nullptr) ? attr->name    : nullptr);
        void       *const cb_mem    = ((attr != nullptr) ? attr->cb_mem  : nullptr);
        const uint32_t    cb_sz     = ((attr != nullptr) ? attr->cb_size : 0U);
        const bool        robust    = ((attr != nullptr) && ((attr->attr_bits & osMutexRobust) != 0U));
        const bool        recursive = ((STK_CMSIS_USE_FAST_MUTEX == 0) ||
                                       ((attr != nullptr) && ((attr->attr_bits & osMutexRecursive) != 0U)));

        // disallow osMutexRobust
        STK_ASSERT(!robust);
        if (robust)
        {
            result = nullptr;
        }
        else
        {
            // convert to the common base pointer first: osMutexId_t always holds a StkMutexBase pointer
            StkMutexBase *mb;

            if (recursive)
                mb = PlacementNewOrHeap<StkMutex>(cb_mem, cb_sz, name);
            else
                mb = PlacementNewOrHeap<StkFastMutex>(cb_mem, cb_sz, name);

            result = static_cast<osMutexId_t>(mb);
        }
    }

    return result;
}

const char *osMutexGetName(osMutexId_t mutex_id)
{
    const char *result;

    if (mutex_id == nullptr)
    {
        result = nullptr;
    }
    else
    {
        result = static_cast<const StkMutexBase *>(mutex_id)->GetTraceName();
    }

    return result;
}

osStatus_t osMutexAcquire(osMutexId_t mutex_id, uint32_t timeout)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (mutex_id == nullptr)
    {
        result = osErrorParameter;
    }
    else
    {
        result = static_cast<StkMutexBase *>(mutex_id)->Acquire(CmsisTimeoutToStk(timeout));
    }

    return result;
}

osStatus_t osMutexRelease(osMutexId_t mutex_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (mutex_id == nullptr)
    {
        result = osErrorParameter;
    }
    else
    {
        StkMutexBase *const mb = static_cast<StkMutexBase *>(mutex_id);

        // CMSIS-RTOS2: releasing a mutex which is not owned by the caller fails with osErrorResource
        if (mb->GetOwner() != stk::GetTid())
        {
            result = osErrorResource;
        }
        else
        {
            mb->Unlock();
            result = osOK;
        }
    }

    return result;
}

osThreadId_t osMutexGetOwner(osMutexId_t mutex_id)
{
    osThreadId_t result;

    if (mutex_id == nullptr)
    {
        result = nullptr;
    }
    else
    {
        const stk::TId owner = static_cast<const StkMutexBase *>(mutex_id)->GetOwner();

        // the owner can be a timer callback (TimerHost task), which is not a CMSIS thread
        result = ((owner == stk::TID_NONE) || StkIsTimerHostTid(owner)) ?
            nullptr : StkThread::ConvertTIdToThreadId(owner);
    }

    return result;
}

osStatus_t osMutexDelete(osMutexId_t mutex_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (mutex_id == nullptr)
    {
        result = osErrorParameter;
    }
    else
    {
        ObjDestroy(static_cast<StkMutexBase *>(mutex_id));
        result = osOK;
    }

    return result;
}

// ===========================================================================
// ==== Semaphore Management Functions ====
// ===========================================================================

osSemaphoreId_t osSemaphoreNew(uint32_t max_count, uint32_t initial_count,
                               const osSemaphoreAttr_t *attr)
{
    osSemaphoreId_t result;

    if (IsIrqContext() || (max_count == 0U) || (initial_count > max_count))
    {
        result = nullptr;
    }
    else
    {
        const char *const name   = ((attr != nullptr) ? attr->name    : nullptr);
        void       *const cb_mem = ((attr != nullptr) ? attr->cb_mem  : nullptr);
        const uint32_t    cb_sz  = ((attr != nullptr) ? attr->cb_size : 0U);

        StkSemaphore *const sem = PlacementNewOrHeap<StkSemaphore>(cb_mem, cb_sz, initial_count, max_count, name);
        result = static_cast<osSemaphoreId_t>(sem);
    }

    return result;
}

const char *osSemaphoreGetName(osSemaphoreId_t semaphore_id)
{
    const char *result;

    if (semaphore_id == nullptr)
    {
        result = nullptr;
    }
    else
    {
        result = static_cast<StkSemaphore *>(semaphore_id)->m_semaphore.GetTraceName();
    }

    return result;
}

osStatus_t osSemaphoreAcquire(osSemaphoreId_t semaphore_id, uint32_t timeout)
{
    osStatus_t result;

    if (semaphore_id == nullptr)
    {
        result = osErrorParameter;
    }
    else if (IsIrqContext() && (timeout != 0U))
    {
        result = osErrorISR;
    }
    else
    {
        StkSemaphore *sem = static_cast<StkSemaphore *>(semaphore_id);
        const stk::Timeout stk_timeout = CmsisTimeoutToStk(timeout);

        result = StkWaitResultToCmsis(sem->m_semaphore.WaitEx(stk_timeout), stk_timeout);
    }

    return result;
}

osStatus_t osSemaphoreRelease(osSemaphoreId_t semaphore_id)
{
    osStatus_t result;

    if (semaphore_id == nullptr)
    {
        result = osErrorParameter;
    }
    else
    {
        // TrySignal() reports a saturated semaphore (count == max) instead of asserting
        result = (static_cast<StkSemaphore *>(semaphore_id)->m_semaphore.TrySignal() ? osOK : osErrorResource);
    }

    return result;
}

uint32_t osSemaphoreGetCount(osSemaphoreId_t semaphore_id)
{
    uint32_t result;

    if (semaphore_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<StkSemaphore *>(semaphore_id)->m_semaphore.GetCount();
    }

    return result;
}

osStatus_t osSemaphoreDelete(osSemaphoreId_t semaphore_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (semaphore_id == nullptr)
    {
        result = osErrorParameter;
    }
    else
    {
        ObjDestroy(static_cast<StkSemaphore *>(semaphore_id));
        result = osOK;
    }

    return result;
}


// ===========================================================================
// ==== Memory Pool Management Functions ====
// ===========================================================================

osMemoryPoolId_t osMemoryPoolNew(uint32_t block_count, uint32_t block_size,
                                 const osMemoryPoolAttr_t *attr)
{
    osMemoryPoolId_t result;

    // ISR context: forbidden per CMSIS spec.
    // Zero capacity or zero block size are meaningless.
    if (IsIrqContext() || (block_count == 0U) || (block_size == 0U))
    {
        result = nullptr;
    }
    else
    {
        const char *const name   = ((attr != nullptr) ? attr->name    : nullptr);
        void       *const cb_mem = ((attr != nullptr) ? attr->cb_mem  : nullptr);
        const uint32_t    cb_sz  = ((attr != nullptr) ? attr->cb_size : 0U);
        void       *const mp_mem = ((attr != nullptr) ? attr->mp_mem  : nullptr);
        const uint32_t    mp_sz  = ((attr != nullptr) ? attr->mp_size : 0U);

        // Compute the aligned block size and required storage byte count.
        const uint32_t aligned_blk      = stk::memory::BlockMemoryPool::AlignBlockSize(block_size);
        const uint32_t storage_required = (block_count * aligned_blk);

        StkMemPool *pool;

        if ((mp_mem != nullptr) && (mp_sz >= storage_required))
        {
            // Caller-supplied pool storage - BlockMemoryPool external-storage ctor.
            pool = PlacementNewOrHeap<StkMemPool>(cb_mem, cb_sz,
                block_count, block_size, name, static_cast<uint8_t *>(mp_mem));
        }
        else
        {
            // Heap-allocated pool storage - BlockMemoryPool heap ctor.
            pool = PlacementNewOrHeap<StkMemPool>(cb_mem, cb_sz,
                block_count, block_size, name);

            // If the heap ctor failed to allocate storage, clean up and bail.
            if ((pool != nullptr) && !pool->m_mpool.IsStorageValid())
            {
                ObjDestroy(pool);
                pool = nullptr;
            }
        }

        result = static_cast<osMemoryPoolId_t>(pool);
    }

    return result;
}

const char *osMemoryPoolGetName(osMemoryPoolId_t mp_id)
{
    const char *result;

    if (mp_id == nullptr)
    {
        result = nullptr;
    }
    else
    {
        result = static_cast<StkMemPool *>(mp_id)->m_mpool.GetTraceName();
    }

    return result;
}

void *osMemoryPoolAlloc(osMemoryPoolId_t mp_id, uint32_t timeout)
{
    void *result;

    if (mp_id == nullptr)
    {
        result = nullptr;
    }
    // ISR context is only valid with timeout == 0 (NO_WAIT / TryAlloc).
    else if (IsIrqContext() && (timeout != 0U))
    {
        result = nullptr;
    }
    else
    {
        result = static_cast<StkMemPool *>(mp_id)->m_mpool.TimedAlloc(CmsisTimeoutToStk(timeout));
    }

    return result;
}

osStatus_t osMemoryPoolFree(osMemoryPoolId_t mp_id, void *block)
{
    osStatus_t result;

    if ((mp_id == nullptr) || (block == nullptr))
    {
        result = osErrorParameter;
    }
    else if (!static_cast<StkMemPool *>(mp_id)->m_mpool.Free(block))
    {
        result = osErrorParameter; // ptr not from this pool
    }
    else
    {
        result = osOK;
    }

    return result;
}

uint32_t osMemoryPoolGetCapacity(osMemoryPoolId_t mp_id)
{
    uint32_t result;

    if (mp_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<StkMemPool *>(mp_id)->m_mpool.GetCapacity();
    }

    return result;
}

uint32_t osMemoryPoolGetBlockSize(osMemoryPoolId_t mp_id)
{
    uint32_t result;

    if (mp_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<uint32_t>(static_cast<StkMemPool *>(mp_id)->m_mpool.GetBlockSize());
    }

    return result;
}

uint32_t osMemoryPoolGetCount(osMemoryPoolId_t mp_id)
{
    uint32_t result;

    if (mp_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<StkMemPool *>(mp_id)->m_mpool.GetUsedCount();
    }

    return result;
}

uint32_t osMemoryPoolGetSpace(osMemoryPoolId_t mp_id)
{
    uint32_t result;

    if (mp_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<StkMemPool *>(mp_id)->m_mpool.GetFreeCount();
    }

    return result;
}

osStatus_t osMemoryPoolDelete(osMemoryPoolId_t mp_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (mp_id == nullptr)
    {
        result = osErrorParameter;
    }
    else
    {
        ObjDestroy(static_cast<StkMemPool *>(mp_id));
        result = osOK;
    }

    return result;
}


// ===========================================================================
// ==== Message Queue Management Functions ====
// ===========================================================================

osMessageQueueId_t osMessageQueueNew(uint32_t msg_count, uint32_t msg_size,
                                     const osMessageQueueAttr_t *attr)
{
    osMessageQueueId_t result;

    if (IsIrqContext() || (msg_count == 0U) || (msg_size == 0U) || 
        (msg_count > stk::sync::MessageQueue::CAPACITY_MAX))
    {
        result = nullptr;
    }
    else
    {
        const char      *const name    = ((attr != nullptr) ? attr->name    : nullptr);
        void            *const cb_mem  = ((attr != nullptr) ? attr->cb_mem  : nullptr);
        const uint32_t   cb_sz         = ((attr != nullptr) ? attr->cb_size : 0U);
        void            *const ext_buf = ((attr != nullptr) ? attr->mq_mem  : nullptr);
        const uint32_t   ext_buf_size  = ((attr != nullptr) ? attr->mq_size : 0U);

        const uint32_t buf_required = (msg_count * msg_size);

        StkMessageQueue *mq;

        if ((ext_buf != nullptr) && (ext_buf_size >= buf_required))
        {
            // Data buffer: use caller-supplied memory.
            mq = PlacementNewOrHeap<StkMessageQueue>(cb_mem, cb_sz,
                msg_count, msg_size, name, static_cast<uint8_t *>(ext_buf));
        }
        else
        {
            // Data buffer: heap-allocated inside StkMessageQueue constructor.
            mq = PlacementNewOrHeap<StkMessageQueue>(cb_mem, cb_sz,
                msg_count, msg_size, name);
            
            // Validate
            if (mq != nullptr)
            {
                if (!mq->m_mq.IsStorageValid())
                {
                    ObjDestroy(mq);
                    mq = nullptr;
                }
            }
        }

        result = static_cast<osMessageQueueId_t>(mq);
    }

    return result;
}

const char *osMessageQueueGetName(osMessageQueueId_t mq_id)
{
    const char *result;

    if (mq_id == nullptr)
    {
        result = nullptr;
    }
    else
    {
        result = static_cast<StkMessageQueue *>(mq_id)->m_mq.GetTraceName();
    }

    return result;
}

osStatus_t osMessageQueuePut(osMessageQueueId_t mq_id, const void *msg_ptr,
                             uint8_t /*msg_prio*/, uint32_t timeout)
{
    osStatus_t result;

    if ((mq_id == nullptr) || (msg_ptr == nullptr))
    {
        result = osErrorParameter;
    }
    else if (IsIrqContext() && (timeout != 0U))
    {
        result = osErrorISR;
    }
    else
    {
        const stk::Timeout stk_timeout = CmsisTimeoutToStk(timeout);

        result = StkWaitResultToCmsis(
            static_cast<StkMessageQueue *>(mq_id)->m_mq.PutEx(msg_ptr, stk_timeout), stk_timeout);
    }

    return result;
}

osStatus_t osMessageQueueGet(osMessageQueueId_t mq_id, void *msg_ptr,
                             uint8_t *msg_prio, uint32_t timeout)
{
    osStatus_t result;

    if ((mq_id == nullptr) || (msg_ptr == nullptr))
    {
        result = osErrorParameter;
    }
    else if (IsIrqContext() && (timeout != 0U))
    {
        result = osErrorISR;
    }
    else
    {
        const stk::Timeout stk_timeout = CmsisTimeoutToStk(timeout);

        result = StkWaitResultToCmsis(
            static_cast<StkMessageQueue *>(mq_id)->m_mq.GetEx(msg_ptr, stk_timeout), stk_timeout);

        if ((result == osOK) && (msg_prio != nullptr))
        {
            *msg_prio = 0U; // STK queues have no priority lanes.
        }
    }

    return result;
}

uint32_t osMessageQueueGetCapacity(osMessageQueueId_t mq_id)
{
    uint32_t result;

    if (mq_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<uint32_t>(static_cast<StkMessageQueue *>(mq_id)->m_mq.GetCapacity());
    }

    return result;
}

uint32_t osMessageQueueGetMsgSize(osMessageQueueId_t mq_id)
{
    uint32_t result;

    if (mq_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<uint32_t>(static_cast<StkMessageQueue *>(mq_id)->m_mq.GetMsgSize());
    }

    return result;
}

uint32_t osMessageQueueGetCount(osMessageQueueId_t mq_id)
{
    uint32_t result;

    if (mq_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<uint32_t>(static_cast<StkMessageQueue *>(mq_id)->m_mq.GetCount());
    }

    return result;
}

uint32_t osMessageQueueGetSpace(osMessageQueueId_t mq_id)
{
    uint32_t result;

    if (mq_id == nullptr)
    {
        result = 0U;
    }
    else
    {
        result = static_cast<uint32_t>(static_cast<StkMessageQueue *>(mq_id)->m_mq.GetSpace());
    }

    return result;
}

osStatus_t osMessageQueueReset(osMessageQueueId_t mq_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (mq_id == nullptr)
    {
        result = osErrorParameter;
    }
    else
    {
        static_cast<StkMessageQueue *>(mq_id)->m_mq.Reset();
        result = osOK;
    }

    return result;
}

osStatus_t osMessageQueueDelete(osMessageQueueId_t mq_id)
{
    osStatus_t result;

    if (IsIrqContext())
    {
        result = osErrorISR;
    }
    else if (mq_id == nullptr)
    {
        result = osErrorParameter;
    }
    else
    {
        ObjDestroy(static_cast<StkMessageQueue *>(mq_id));
        result = osOK;
    }

    return result;
}
