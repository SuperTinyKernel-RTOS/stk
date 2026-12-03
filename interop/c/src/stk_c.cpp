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
 *  - 'continue' is not used and no loop has more than one 'break' (Rules 6-6-3, 6-6-4);
 *    where a loop must stop on a found element, the exit condition is expressed in the loop
 *    condition itself ('found' flag) or by a single 'break'. The 'break' statements in
 *    stk_kernel_create() terminate switch cases (Rule 6-4-5), not loops.
 *  - Every 'switch' has a 'default' clause (Rule 6-4-6).
 *  - Objects and functions private to this file have internal linkage (Rule 3-3-1): helper
 *    functions, helper classes, s_Tasks and s_KernelMap are placed into an anonymous namespace.
 *  - Remaining, intentional deviations:
 *      Rule 3-9-2     : 'int32_t' is used in static_cast<int32_t>() of the C/C++ enum consistency checks.
 *      Rule 5-2-5     : const_cast in stk_kernel_is_schedulable() (IKernel::GetSwitchStrategy() is non-const).
 *      Rule 5-2-7/8/9 : reinterpret_cast (via void *) in the Cast*() helpers converting between
 *                       the opaque C handles (stk_kernel_t, stk_task_t) and their C++ objects.
 *      Rule 7-3-1     : stk_task_t is declared in the global namespace; the C API handle must be
 *                       visible to the C header.
 *      Rule 7-3-4     : using-directive (namespace stk).
 *      Rule 10-3-2    : explicit virtual destructor of TaskWrapper / EventOverrider, see [STK-DEV-005].
 *      Rule 16-0-4    : function-like macros (STK_PP_CAT*, STK_KERNEL_*) generate the per-core kernel
 *                       storage and its construction; the number of cores is configured at build time.
 *      Rule 18-4-1    : placement new in stk_kernel_create(), objects are constructed in static
 *                       storage, no dynamic memory is allocated.
 */

#include <stk.h>
#include "stk_c.h"              // must be included AFTER stk.h
#include "stk_c_time.h"
#include "stk_c_memory.h"
#include <sync/stk_sync.h>
#include <time/stk_time.h>      // must be included AFTER stk_c_time.h, see notes in stk_c_time.h
#include <memory/stk_memory.h>  // for placement new

// Check correctness of stk_config.h
// note: STK_C_KERNEL_TYPE_CPU_0 defaults to a static Round-Robin kernel (see stk_c.h) if not defined by the user
#ifndef STK_C_CPU_COUNT
#error "Missing STK_C_CPU_COUNT: CPU count must be defined via stk_config.h or compiler flags."
#endif
#ifndef STK_C_KERNEL_MAX_TASKS
#error "Missing STK_C_KERNEL_MAX_TASKS: max task count must be defined via stk_config.h or compiler flags."
#endif

using namespace stk;

// stk_tid_t is the raw value of stk::TId (see TId::Value), they must match
STK_STATIC_ASSERT_DESC(sizeof(stk_tid_t) == sizeof(TId::ValueType), "stk_tid_t mismatch with TId::ValueType");

#define STK_C_TASKS_MAX (STK_C_KERNEL_MAX_TASKS)

// Forward decl.
struct stk_task_t;

// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
// Anonymous namespace to make local functions file-local.
namespace {
// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++

// Cast from stk_kernel_t to IKernel without a warning.
__stk_forceinline IKernel *CastCToKernelInterface(stk_kernel_t *const k)
{
    return reinterpret_cast<IKernel *>(reinterpret_cast<void *>(k));
}

// Cast from const stk_kernel_t to const IKernel without a warning.
__stk_forceinline const IKernel *CastCToKernelInterfaceConst(const stk_kernel_t *const k)
{
    return reinterpret_cast<const IKernel *>(reinterpret_cast<const void *>(k));
}

// Cast from IKernel to stk_kernel_t without a warning.
__stk_forceinline stk_kernel_t *CastCppKernelInterfaceToC(IKernel *const k)
{
    return reinterpret_cast<stk_kernel_t *>(reinterpret_cast<void *>(k));
}

// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
} // namespace
// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++

// Interop-private helpers
namespace stk {
namespace interop_c_helper {

extern void InitializeTimerHost(stk_kernel_t *kernel, stk::time::TimerHost *th, EAccessMode amode)
{
    th->Initialize(CastCToKernelInterface(kernel), amode);
}

extern EAddResult InitializeTimerHostEx(stk_kernel_t *kernel, stk::time::TimerHost *th, EAccessMode amode,
    const stk::time::TimerHost::Config &cfg)
{
    return th->Initialize(CastCToKernelInterface(kernel), amode, cfg);
}

} // interop_c_helper
} // stk

// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
// Anonymous namespace to make local functions and types file-local.
namespace {
// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++

void FreeTask(const stk_task_t *tsk);

class TaskWrapper final : public ITask
{
public:
    explicit TaskWrapper() : m_func(nullptr), m_user_data(nullptr), m_stack(nullptr), 
        m_stack_size(0U), m_mode(ACCESS_USER), m_weight(DEFAULT_WEIGHT), m_tname(nullptr)
    {}
    
    /*! \brief Destructor.
        \note  MISRA deviation: [STK-DEV-005] Rule 10-3-2.
    */
    STK_VIRT_DTOR ~TaskWrapper() = default;
  
    // ITask
    EAccessMode GetAccessMode() const override { return m_mode; }
    int32_t GetWeight()         const override { return m_weight; }
    const char *GetTraceName()  const override { return m_tname; }

    // IStackMemory
    const Word *GetStack() const override { return m_stack; }
    size_t GetStackSize()  const override { return m_stack_size; }

    void Initialize(stk_task_entry_t const func, void *user_data, stk_word_t *stack,
        size_t stack_size, EAccessMode mode)
    {
        m_func       = func;
        m_user_data  = user_data;
        m_stack      = stack;
        m_stack_size = stack_size;
        m_mode       = mode;
        m_weight     = DEFAULT_WEIGHT;
    }

    void SetWeight(Weight weight) { m_weight = weight; }
    void SetName(const char *tname) { m_tname = tname; }

private:
    STK_NONCOPYABLE_CLASS(TaskWrapper);
  
    void Run() override { m_func(m_user_data); }
    void OnExit() override;

    stk_task_entry_t m_func;
    void            *m_user_data;
    stk_word_t      *m_stack;
    size_t           m_stack_size;
    EAccessMode      m_mode;
    Weight           m_weight;
    const char      *m_tname;
};

// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
} // namespace
// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++

// Opaque C handle, must stay in the global namespace (declared in stk_c.h).
struct stk_task_t
{
    TaskWrapper handle;
};

// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
namespace {
// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++

struct TaskSlot
{
    TaskSlot() : busy(false), task()
    {}

    bool       busy;
    stk_task_t task;
}
s_Tasks[STK_C_TASKS_MAX];

// Cast from stk_task_t to TaskWrapper without a warning.
__stk_forceinline stk_task_t *CastCppTaskInterfaceToC(ITask *const t)
{
    return reinterpret_cast<stk_task_t *>(reinterpret_cast<void *>(t));
}

void TaskWrapper::OnExit() 
{
    FreeTask(CastCppTaskInterfaceToC(this)); 
}

// -----------------------------------------------------------------------------
// EventOverriderWrapper - bridges stk_event_overrider_t callbacks into the
// C++ IPlatform::IEventOverrider interface.
//
// One instance is embedded per kernel slot (indexed by core_nr).  The wrapper
// is stateless when m_c == nullptr, which makes it safe to construct at file
// scope.  SetC(nullptr) is equivalent to removing the overrider.
// -----------------------------------------------------------------------------

class EventOverrider final : public IPlatform::IEventOverrider
{
public:
    EventOverrider() : m_cb(nullptr)
    {}

    /*! \brief Destructor.
        \note  MISRA deviation: [STK-DEV-005] Rule 10-3-2.
    */
    STK_VIRT_DTOR ~EventOverrider() = default;

    /*! \brief     Bind or unbind a C-level overrider struct.
        \param[in] c: Pointer to a caller-owned stk_event_overrider_t, or nullptr
                   to deactivate this wrapper.
    */
    void SetCallback(stk_event_overrider_t *c) { m_cb = c; }

    /*! \brief     Returns true when a C-level struct is currently bound.
    */
    bool IsActive() const { return (m_cb != nullptr); }

    // IPlatform::IEventOverrider
    bool OnSleep(Timeout sleep_ticks) override
    {
        bool is_handled = false;
      
        if ((m_cb != nullptr) && (m_cb->on_sleep != nullptr))
        {
            is_handled = m_cb->on_sleep(static_cast<stk_timeout_t>(sleep_ticks), m_cb->user_data);
        }

        return is_handled;
    }
    bool OnHardFault() override
    {
        bool is_handled = false;
      
        if ((m_cb != nullptr) && (m_cb->on_hard_fault != nullptr))
        {
            is_handled = m_cb->on_hard_fault(m_cb->user_data);
        }

        return is_handled;
    }

private:
    stk_event_overrider_t *m_cb;
};

struct KernelRegistryEntry
{
    KernelRegistryEntry() : kernel(nullptr), event_cb()
    {}

    IKernel       *kernel;
    EventOverrider event_cb;
};
KernelRegistryEntry s_KernelMap[STK_C_CPU_COUNT];

void RegisterKernel(IKernel *k, uint8_t core_nr)
{
    STK_ASSERT(s_KernelMap[core_nr].kernel == nullptr);

    s_KernelMap[core_nr].kernel = k;
}

void UnregisterKernel(const IKernel *k)
{
    for (uint32_t i = 0U; i < STK_C_CPU_COUNT; ++i)
    {
        if (s_KernelMap[i].kernel == k)
        {
            s_KernelMap[i].event_cb.SetCallback(nullptr);
            s_KernelMap[i].kernel = nullptr;
            break;
        }
    }
}

void SetEventOverrider(IKernel *k, stk_event_overrider_t *overrider)
{
    bool found = false;

    for (uint32_t i = 0U; (i < STK_C_CPU_COUNT) && (!found); ++i)
    {
        if (s_KernelMap[i].kernel == k)
        {
            s_KernelMap[i].event_cb.SetCallback(overrider);
            k->GetPlatform()->SetEventOverrider(
                (overrider != nullptr) ? &s_KernelMap[i].event_cb : nullptr);
            found = true;
        }
    }

    // Kernel not found: stk_kernel_set_event_overrider() called before
    // stk_kernel_create() or after stk_kernel_destroy().
    STK_ASSERT(found);
}

// -----------------------------------------------------------------------------
// Helpers
// -----------------------------------------------------------------------------

stk_task_t *AllocateTask(stk_task_entry_t  entry,
                         void             *arg,
                         stk_word_t       *stack,
                         uint32_t          stack_size,
                         EAccessMode       amode)
{
    stk_task_t *tsk = nullptr;

    const sync::ScopedCriticalSection __cs;

    for (uint32_t i = 0U; i < STK_C_TASKS_MAX; ++i)
    {
        if (!s_Tasks[i].busy)
        {
            s_Tasks[i].busy = true;

            tsk = &s_Tasks[i].task;
            tsk->handle.Initialize(entry, arg, stack, stack_size, amode);
            break;
        }
    }

    STK_ASSERT(tsk != nullptr);
    return tsk;
}

void FreeTask(const stk_task_t *tsk)
{
    bool found = false;
    
    const sync::ScopedCriticalSection __cs;

    for (uint32_t i = 0U; ((i < STK_C_TASKS_MAX) && !found); ++i)
    {
        if (s_Tasks[i].busy && (tsk == &s_Tasks[i].task))
        {
            s_Tasks[i].busy = false;
            found = true;
        }
    }

    STK_ASSERT(found);
}

// Clock behind stk_sys_timer_count(). One instance per physical core: the underlying hardware counter
// can be a per-core unit (DWT on ARM Cortex-M) and a HiResClock instance is not re-entrant.
struct SysTimerClock
{
    SysTimerClock() : clock(), is_ready(false)
    {}

    hw::HiResClock clock;
    bool           is_ready; //!< True if the clock was initialized by the owning core.
};
SysTimerClock s_SysTimer[STK_ARCH_CPU_COUNT];

// 64-bit system timer value of the calling core.
uint64_t GetSysTimerCycles()
{
    const hw::CriticalSection::ScopedLock guard;

#if (STK_ARCH_CPU_COUNT > 1) && defined(STK_ARCH_GET_CPU_ID)
    const uint32_t core_nr = STK_ARCH_GET_CPU_ID();
#else
    const uint32_t core_nr = 0U;
#endif
    STK_ASSERT(core_nr < STK_ARCH_CPU_COUNT);

    SysTimerClock &timer = s_SysTimer[core_nr];

    // static initialization runs on one core only, therefore each core initializes its own clock
    // on first use (on ARM Cortex-M3+ this enables the DWT cycle counter of the calling core)
    if (!timer.is_ready)
    {
        timer.clock    = hw::HiResClock();
        timer.is_ready = true;
    }

    return timer.clock.GetCycles();
}

// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
} // namespace
// +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++

// =============================================================================
// C-interface
// =============================================================================
extern "C" {
 
// -----------------------------------------------------------------------------
// Version
// -----------------------------------------------------------------------------
stk_version_info_t stk_get_version(void)
{
    const stk::VersionInfo vi = stk::GetVersion();

    stk_version_info_t ret;
    ret.major    = vi.major;
    ret.minor    = vi.minor;
    ret.patch    = vi.patch;
    ret.code     = vi.code;
    ret.revision = vi.revision;
    ret.string   = vi.string;
    ret.git_hash = vi.git_hash;

    return ret;
}

// -----------------------------------------------------------------------------
// Kernel create/destroy wrappers
// -----------------------------------------------------------------------------
#define STK_PP_CAT(A, B)        A##B
#define STK_PP_CAT_EXPAND(A, B) STK_PP_CAT(A, B)
#define STK_KERNEL_TYPE(X)      STK_PP_CAT(STK_C_KERNEL_TYPE_CPU_, X)
#define STK_KERNEL_MEM(X)       STK_PP_CAT_EXPAND(kernel_, STK_PP_CAT_EXPAND(X, _mem))
#define STK_KERNEL_CASE(X) \
    case X: \
    { \
        using KernelType_ = STK_KERNEL_TYPE(X); \
        STK_STATIC_ASSERT_DESC(((sizeof(KernelType_) % sizeof(Word)) == 0U), \
                               "Kernel memory size must be multiple of Word"); \
        alignas(alignof(KernelType_)) \
        static Word STK_KERNEL_MEM(X)[sizeof(KernelType_) / sizeof(Word)]; \
        k = new (STK_KERNEL_MEM(X)) KernelType_(); \
        RegisterKernel(k, static_cast<uint8_t>(X)); \
        break; \
    }

stk_kernel_t *stk_kernel_create(uint8_t core_nr)
{
    STK_STATIC_ASSERT((STK_C_CPU_COUNT <= 8U)); // switch (core_nr) below handles cases 0..7; STK_C_KERNEL_TYPE_CPU_N is only defined up to N=7
    STK_ASSERT(core_nr < STK_C_CPU_COUNT);

    IKernel *k;

    switch (core_nr)
    {
#ifdef STK_C_KERNEL_TYPE_CPU_0
    STK_KERNEL_CASE(0)
#endif
#ifdef STK_C_KERNEL_TYPE_CPU_1
    STK_KERNEL_CASE(1)
#endif
#ifdef STK_C_KERNEL_TYPE_CPU_2
    STK_KERNEL_CASE(2)
#endif
#ifdef STK_C_KERNEL_TYPE_CPU_3
    STK_KERNEL_CASE(3)
#endif
#ifdef STK_C_KERNEL_TYPE_CPU_4
    STK_KERNEL_CASE(4)
#endif
#ifdef STK_C_KERNEL_TYPE_CPU_5
    STK_KERNEL_CASE(5)
#endif
#ifdef STK_C_KERNEL_TYPE_CPU_6
    STK_KERNEL_CASE(6)
#endif
#ifdef STK_C_KERNEL_TYPE_CPU_7
    STK_KERNEL_CASE(7)
#endif
    default: {
        k = nullptr;
        break; }
    }

    return CastCppKernelInterfaceToC(k);
}

stk::IKernel *stk_kernel_get_instance(uint8_t core_nr)
{
    STK_ASSERT(core_nr < STK_C_CPU_COUNT);

    IKernel *const k = s_KernelMap[core_nr].kernel;

    // Kernel not found: stk_kernel_get_instance() called before
    // stk_kernel_create() or after stk_kernel_destroy().
    STK_ASSERT(k != nullptr);

    return k;
}

void stk_kernel_destroy(stk_kernel_t *k)
{
    STK_ASSERT(k != nullptr);

    // Detach the event overrider and clear the registry entry BEFORE calling
    // the destructor: the platform teardown inside ~IKernel() may still invoke
    // GetPlatform() paths, and we must not leave a dangling overrider pointer
    // registered at that point.
    UnregisterKernel(CastCToKernelInterface(k));
}

// -----------------------------------------------------------------------------
// Kernel control wrappers
// -----------------------------------------------------------------------------
void stk_kernel_init(stk_kernel_t *k, uint32_t tick_period_us)
{
    STK_ASSERT(k != nullptr);

    CastCToKernelInterface(k)->Initialize(tick_period_us);
}

void stk_kernel_start(stk_kernel_t *k)
{
    STK_ASSERT(k != nullptr);

    CastCToKernelInterface(k)->Start();
}

stk_kernel_state_t stk_kernel_get_state(const stk_kernel_t *k)
{
    // C state enum must stay in sync with its C++ counterpart (value is cast directly)
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_KERNEL_STATE_INACTIVE)  == static_cast<int32_t>(stk::IKernel::KSTATE_INACTIVE),  "stk_kernel_state_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_KERNEL_STATE_READY)     == static_cast<int32_t>(stk::IKernel::KSTATE_READY),     "stk_kernel_state_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_KERNEL_STATE_RUNNING)   == static_cast<int32_t>(stk::IKernel::KSTATE_RUNNING),   "stk_kernel_state_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_KERNEL_STATE_SUSPENDED) == static_cast<int32_t>(stk::IKernel::KSTATE_SUSPENDED), "stk_kernel_state_t mismatch");

    STK_ASSERT(k != nullptr);

    return static_cast<stk_kernel_state_t>(CastCToKernelInterfaceConst(k)->GetState());
}

bool stk_kernel_is_schedulable(const stk_kernel_t *k)
{
    STK_ASSERT(k != nullptr);

    return sched::SchedulabilityCheck::IsSchedulableWCRT<STK_C_KERNEL_MAX_TASKS>(
        const_cast<IKernel *>(CastCToKernelInterfaceConst(k))->GetSwitchStrategy());
}

stk_add_result_t stk_kernel_add_task(stk_kernel_t *k, stk_task_t *tsk)
{
    // C result enum must stay in sync with its C++ counterpart (values are cast directly)
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_ADD_FAIL_INVALID)   == static_cast<int32_t>(stk::ADD_FAIL_INVALID),   "stk_add_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_ADD_FAIL_DUPLICATE) == static_cast<int32_t>(stk::ADD_FAIL_DUPLICATE), "stk_add_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_ADD_FAIL_POOL_FULL) == static_cast<int32_t>(stk::ADD_FAIL_POOL_FULL), "stk_add_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_ADD_OK)             == static_cast<int32_t>(stk::ADD_OK),             "stk_add_result_t mismatch");

    STK_ASSERT(k != nullptr);
    STK_ASSERT(tsk != nullptr);

    return static_cast<stk_add_result_t>(CastCToKernelInterface(k)->AddTask(&tsk->handle));
}

void stk_kernel_remove_task(stk_kernel_t *k, stk_task_t *tsk)
{
    STK_ASSERT(k != nullptr);
    STK_ASSERT(tsk != nullptr);

    CastCToKernelInterface(k)->RemoveTask(&tsk->handle);
}

bool stk_kernel_is_started(const stk_kernel_t *k)
{
    STK_ASSERT(k != nullptr);

    const stk::IKernel::EKernelState st = CastCToKernelInterfaceConst(k)->GetState();
    return ((st == stk::IKernel::KSTATE_RUNNING) || (st == stk::IKernel::KSTATE_SUSPENDED));
}

void stk_kernel_schedule_task_removal(stk_kernel_t *k, stk_task_t *tsk)
{
    STK_ASSERT(k != nullptr);
    STK_ASSERT(tsk != nullptr);

    CastCToKernelInterface(k)->ScheduleTaskRemoval(&tsk->handle);
}

stk_suspend_result_t stk_kernel_suspend_task(stk_kernel_t *k, stk_task_t *tsk)
{
    // C result enums must stay in sync with their C++ counterparts (values are cast directly)
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_SUSPEND_FAIL)     == static_cast<int32_t>(stk::SUSPEND_FAIL),     "stk_suspend_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_SUSPEND_DONE)     == static_cast<int32_t>(stk::SUSPEND_DONE),     "stk_suspend_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_SUSPEND_DEFERRED) == static_cast<int32_t>(stk::SUSPEND_DEFERRED), "stk_suspend_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_SUSPEND_ALREADY)  == static_cast<int32_t>(stk::SUSPEND_ALREADY),  "stk_suspend_result_t mismatch");
    
    STK_ASSERT(k != nullptr);
    STK_ASSERT(tsk != nullptr);

    return static_cast<stk_suspend_result_t>(CastCToKernelInterface(k)->SuspendTask(&tsk->handle));
}

stk_resume_result_t stk_kernel_resume_task(stk_kernel_t *k, stk_task_t *tsk)
{
    // C result enums must stay in sync with their C++ counterparts (values are cast directly)
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_RESUME_FAIL)          == static_cast<int32_t>(stk::RESUME_FAIL),          "stk_resume_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_RESUME_NOT_SUSPENDED) == static_cast<int32_t>(stk::RESUME_NOT_SUSPENDED), "stk_resume_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_RESUME_DONE)          == static_cast<int32_t>(stk::RESUME_DONE),          "stk_resume_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_RESUME_LIFTED)        == static_cast<int32_t>(stk::RESUME_LIFTED),        "stk_resume_result_t mismatch");
    
    STK_ASSERT(k != nullptr);
    STK_ASSERT(tsk != nullptr);

    return static_cast<stk_resume_result_t>(CastCToKernelInterface(k)->ResumeTask(&tsk->handle));
}

bool stk_kernel_get_task_state(const stk_kernel_t *k, stk_task_t *tsk, stk_task_state_info_t *info)
{
    // C task state enum must stay in sync with its C++ counterpart (values are cast directly)
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_TASK_STATE_REMOVED)   == static_cast<int32_t>(stk::TASK_STATE_REMOVED),   "stk_task_state_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_TASK_STATE_READY)     == static_cast<int32_t>(stk::TASK_STATE_READY),     "stk_task_state_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_TASK_STATE_SLEEPING)  == static_cast<int32_t>(stk::TASK_STATE_SLEEPING),  "stk_task_state_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_TASK_STATE_WAITING)   == static_cast<int32_t>(stk::TASK_STATE_WAITING),   "stk_task_state_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_TASK_STATE_SUSPENDED) == static_cast<int32_t>(stk::TASK_STATE_SUSPENDED), "stk_task_state_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_TASK_STATE_EXITING)   == static_cast<int32_t>(stk::TASK_STATE_EXITING),   "stk_task_state_t mismatch");

    STK_ASSERT(k != nullptr);
    STK_ASSERT(tsk != nullptr);
    STK_ASSERT(info != nullptr);

    stk::TaskStateInfo si = {};
    const bool ok = CastCToKernelInterfaceConst(k)->GetTaskState(&tsk->handle, si);

    if (ok)
    {
        info->state     = static_cast<stk_task_state_t>(si.state);
        info->wait_obj  = si.wait_obj;
        info->remaining = static_cast<stk_timeout_t>(si.remaining);
    }

    return ok;
}

void stk_kernel_cancel_task_wait(stk_kernel_t *k, stk_task_t *tsk)
{
    STK_ASSERT(k != nullptr);
    STK_ASSERT(tsk != nullptr);

    CastCToKernelInterface(k)->CancelTaskWait(&tsk->handle);
}

size_t stk_kernel_enumerate_tasks(stk_kernel_t *k, stk_task_t **tasks, size_t max_count)
{
    STK_ASSERT(k != nullptr);
    STK_ASSERT(tasks != nullptr);

    stk::ITask *itasks[STK_C_TASKS_MAX] = {};
    
    // Determine the safe upper bound for the temporary buffer
    const size_t requested_size = (max_count < static_cast<size_t>(STK_C_TASKS_MAX)) ? max_count : 
        static_cast<size_t>(STK_C_TASKS_MAX);

    // Pass via ArrayView temporary object
    const size_t ret_count = CastCToKernelInterface(k)->EnumerateTasks(
        ArrayView<stk::ITask *>(itasks, requested_size));

    ArrayView<stk_task_t *> output_view(tasks, max_count);
    for (size_t i = 0U; i < ret_count; ++i)
    {
        output_view[i] = CastCppTaskInterfaceToC(itasks[i]);
    }

    return ret_count;
}

stk_timeout_t stk_kernel_suspend(stk_kernel_t *k)
{
    STK_ASSERT(k != nullptr);

    return static_cast<stk_timeout_t>(CastCToKernelInterface(k)->GetPlatform()->Suspend());
}

void stk_kernel_resume(stk_kernel_t *k, stk_timeout_t elapsed_ticks)
{
    STK_ASSERT(k != nullptr);

    CastCToKernelInterface(k)->GetPlatform()->Resume(static_cast<stk::Timeout>(elapsed_ticks));
}

void stk_kernel_set_cpu_frequency(stk_kernel_t *k, uint8_t core_id, uint32_t frequency)
{
    STK_ASSERT(k != nullptr);

    CastCToKernelInterface(k)->GetPlatform()->SetCpuFrequency(core_id, frequency);
}

void stk_kernel_process_tick(stk_kernel_t *k)
{
    STK_ASSERT(k != nullptr);

    CastCToKernelInterface(k)->GetPlatform()->ProcessTick();
}

void stk_kernel_process_hard_fault(stk_kernel_t *k)
{
    STK_ASSERT(k != nullptr);

    CastCToKernelInterface(k)->GetPlatform()->ProcessHardFault();
}

void stk_kernel_set_event_overrider(stk_kernel_t *k, stk_event_overrider_t *overrider)
{
    STK_ASSERT(k != nullptr);

    SetEventOverrider(CastCToKernelInterface(k), overrider);
}

stk_add_result_t stk_kernel_add_task_hrt(stk_kernel_t *k,
                                         stk_task_t   *tsk,
                                         int32_t       periodicity_ticks,
                                         int32_t       deadline_ticks,
                                         int32_t       start_delay_ticks)
{
    STK_ASSERT(k != nullptr);
    STK_ASSERT(tsk != nullptr);

    return static_cast<stk_add_result_t>(CastCToKernelInterface(k)->AddTask(
        &tsk->handle,
        periodicity_ticks,
        deadline_ticks,
        start_delay_ticks));
}

// -----------------------------------------------------------------------------
// Task creation
// -----------------------------------------------------------------------------
stk_task_t *stk_task_create_privileged(stk_task_entry_t  entry,
                                       void             *arg,
                                       stk_word_t       *stack,
                                       uint32_t          stack_size)
{
    STK_ASSERT(entry != nullptr);
    STK_ASSERT(stack != nullptr);
    STK_ASSERT(stack_size != 0);

    return AllocateTask(entry, arg, stack, stack_size, ACCESS_PRIVILEGED);
}

stk_task_t *stk_task_create_user(stk_task_entry_t  entry,
                                 void             *arg,
                                 stk_word_t       *stack,
                                 uint32_t          stack_size)
{
    STK_ASSERT(entry != nullptr);
    STK_ASSERT(stack != nullptr);
    STK_ASSERT(stack_size != 0);

    return AllocateTask(entry, arg, stack, stack_size, ACCESS_USER);
}

void stk_task_set_weight(stk_task_t *tsk, stk_weight_t weight)
{
    STK_ASSERT(tsk != nullptr);

    tsk->handle.SetWeight(weight);
}

void stk_task_set_priority(stk_task_t *tsk, uint8_t priority)
{
    STK_ASSERT(priority <= 31U);
    
    const stk_weight_t weight = static_cast<stk_weight_t>(priority);

    stk_task_set_weight(tsk, weight);
}

void stk_task_set_name(stk_task_t *tsk, const char *tname)
{
    STK_ASSERT(tsk != nullptr);

    tsk->handle.SetName(tname);
}

const char *stk_task_get_name(const stk_task_t *tsk)
{
    STK_ASSERT(tsk != nullptr);

    return tsk->handle.GetTraceName();
}

stk_tid_t stk_task_get_id(const stk_task_t *tsk)
{
    STK_ASSERT(tsk != nullptr);

    return stk::GetTidFromUserTask(&tsk->handle).Value;
}

size_t stk_task_get_stack_space(const stk_task_t *tsk)
{
    STK_ASSERT(tsk != nullptr);

    return tsk->handle.GetStackSpace();
}

stk::ITask *stk_task_get_instance(stk_task_t *tsk)
{
    STK_ASSERT(tsk != nullptr);

    return &tsk->handle;
}

void stk_task_destroy(stk_task_t *tsk)
{
    STK_ASSERT(tsk != nullptr);

    FreeTask(tsk);
}

// -----------------------------------------------------------------------------
// HiResClock (instance-based, caller-provided storage; wraps hw::HiResClock)
// -----------------------------------------------------------------------------
struct stk_hires_clock_t
{
    stk_hires_clock_t() : handle()
    {}

    hw::HiResClock handle;
};

stk_hires_clock_t *stk_hires_clock_create(stk_hires_clock_mem_t *const membuf)
{
    STK_ASSERT(membuf != nullptr);

    stk_hires_clock_t *result = nullptr;
    if (membuf != nullptr)
    {
        result = ConstructIn<stk_hires_clock_t>(*membuf);
    }

    return result;
}

void stk_hires_clock_destroy(stk_hires_clock_t *clk)
{
    if (clk != nullptr)
    {
        clk->~stk_hires_clock_t();
    }
}

stk_cycle_t stk_hires_cycles(stk_hires_clock_t *clk)
{
    STK_ASSERT(clk != nullptr);

    return clk->handle.GetCycles();
}

uint32_t stk_hires_frequency(const stk_hires_clock_t *clk)
{
    STK_ASSERT(clk != nullptr);

    return clk->handle.GetFrequency();
}

stk_tick_t stk_hires_time_us(stk_hires_clock_t *clk)
{
    STK_ASSERT(clk != nullptr);

    return clk->handle.GetTimeUs();
}

hw::HiResClock *stk_hires_clock_get_instance(stk_hires_clock_t *clk)
{
    STK_ASSERT(clk != nullptr);

    return &clk->handle;
}

// -----------------------------------------------------------------------------
// Kernel services (available inside tasks)
// -----------------------------------------------------------------------------
stk_tid_t     stk_tid(void)                      { return stk::GetTid().Value; }
stk_tick_t    stk_ticks(void)                    { return stk::GetTicks(); }
uint32_t      stk_tick_resolution(void)          { return stk::GetTickResolution(); }
stk_time_t    stk_time_now_ms(void)              { return stk::GetTimeNowMs(); }
stk_tick_t    stk_ticks_from_ms(stk_time_t msec) { return stk_ticks_from_ms_r(msec, stk::GetTickResolution()); }
stk_timeout_t stk_ticks_from_ms_clamped_to_timeout(stk_timeout_t ms) { return static_cast<stk_timeout_t>(stk::GetTicksFromMsClampedToTimeout(static_cast<stk::Timeout>(ms))); }
stk_cycle_t   stk_sys_timer_count(void)          { return GetSysTimerCycles(); }
uint32_t      stk_sys_timer_frequency(void)      { return s_SysTimer[0].clock.GetFrequency(); }
void          stk_delay(stk_timeout_t ticks)     { stk::Delay(ticks); }
void          stk_sleep(stk_timeout_t ticks)     { stk::Sleep(ticks); }
void          stk_delay_ms(stk_timeout_t ms)     { stk::DelayMs(ms); }
void          stk_sleep_ms(stk_timeout_t ms)     { stk::SleepMs(ms); }
bool          stk_sleep_until(stk_tick_t ts)     { return stk::SleepUntil(ts); }
void          stk_sleep_cancel(stk_tid_t tid)    { stk::SleepCancel(stk::TId(tid)); }
void          stk_yield(void)                    { stk::Yield(); }
void          stk_exit_task(void)                { stk::ExitTask(); }

stk_wait_order_t stk_get_default_wait_order(void)
{
    // C wait order enum must stay in sync with its C++ counterpart (values are cast directly)
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_WAIT_ORDER_FIFO)            == static_cast<int32_t>(stk::WAIT_ORDER_FIFO),            "stk_wait_order_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_WAIT_ORDER_PRIORITY)        == static_cast<int32_t>(stk::WAIT_ORDER_PRIORITY),        "stk_wait_order_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_WAIT_ORDER_DEADLINE)        == static_cast<int32_t>(stk::WAIT_ORDER_DEADLINE),        "stk_wait_order_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_WAIT_ORDER_PRIORITY_PACKED) == static_cast<int32_t>(stk::WAIT_ORDER_PRIORITY_PACKED), "stk_wait_order_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_WAIT_ORDER_PERIOD)          == static_cast<int32_t>(stk::WAIT_ORDER_PERIOD),          "stk_wait_order_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_WAIT_ORDER_DEADLINE_FIXED)  == static_cast<int32_t>(stk::WAIT_ORDER_DEADLINE_FIXED),  "stk_wait_order_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_WAIT_ORDER_AUTO)            == static_cast<int32_t>(stk::WAIT_ORDER_AUTO),            "stk_wait_order_t mismatch");

    return static_cast<stk_wait_order_t>(stk::GetDefaultWaitOrder());
}

stk_weight_t stk_get_weight(stk_tid_t tid)
{
    return static_cast<stk_weight_t>(stk::GetWeight(static_cast<stk::TId>(tid)));
}

stk_weight_t stk_get_weight_self(void)
{
    return static_cast<stk_weight_t>(stk::GetWeight());
}

stk_weight_t stk_set_weight(stk_tid_t tid, stk_weight_t weight)
{
    return static_cast<stk_weight_t>(stk::SetWeight(static_cast<stk::TId>(tid), static_cast<stk::Weight>(weight)));
}

stk_weight_t stk_set_weight_self(stk_weight_t weight)
{
    return static_cast<stk_weight_t>(stk::SetWeight(static_cast<stk::Weight>(weight)));
}

stk_timeout_t stk_set_time_slice(stk_tid_t tid, stk_timeout_t ticks)
{
    return static_cast<stk_timeout_t>(stk::SetTimeSlice(static_cast<stk::TId>(tid), static_cast<stk::Timeout>(ticks)));
}

stk_timeout_t stk_set_time_slice_self(stk_timeout_t ticks)
{
    return static_cast<stk_timeout_t>(stk::SetTimeSlice(static_cast<stk::Timeout>(ticks)));
}

stk_lock_result_t stk_lock_scheduler(void)
{
    // C lock result enum must stay in sync with its C++ counterpart (values are cast directly)
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_LOCK_FAIL_ISR)     == static_cast<int32_t>(stk::LOCK_FAIL_ISR),     "stk_lock_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_LOCK_FAIL)         == static_cast<int32_t>(stk::LOCK_FAIL),         "stk_lock_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_LOCK_WAS_UNLOCKED) == static_cast<int32_t>(stk::LOCK_WAS_UNLOCKED), "stk_lock_result_t mismatch");
    STK_STATIC_ASSERT_DESC(static_cast<int32_t>(STK_LOCK_WAS_LOCKED)   == static_cast<int32_t>(stk::LOCK_WAS_LOCKED),   "stk_lock_result_t mismatch");

    return static_cast<stk_lock_result_t>(stk::LockScheduler());
}

stk_lock_result_t stk_unlock_scheduler(void)
{
    return static_cast<stk_lock_result_t>(stk::UnlockScheduler());
}

stk_lock_result_t stk_restore_scheduler_lock(bool locked)
{
    return static_cast<stk_lock_result_t>(stk::RestoreSchedulerLock(locked));
}

// -----------------------------------------------------------------------------
// Thread-Local Storage (TLS) API
// -----------------------------------------------------------------------------
#if STK_TLS
void *stk_tls_get(void)
{
    return hw::GetTlsPtr<void *>();
}

void stk_tls_set(void *ptr)
{
    hw::SetTlsPtr(ptr);
}
#endif

// -----------------------------------------------------------------------------
// Critical Section
// -----------------------------------------------------------------------------

stk_cs_session_t stk_critical_section_enter_ex(stk_cs_session_t ses)
{
    return hw::CriticalSection::Enter(ses);
}

void stk_critical_section_exit_ex(stk_cs_session_t ses)
{
    hw::CriticalSection::Exit(ses);
}

void stk_critical_section_enter()
{
    STK_ASSERT(stk::hw::IsPrivilegedContext());

    STK_UNUSED(hw::CriticalSection::Enter(hw::CriticalSection::DEFAULT_SESSION));
}

void stk_critical_section_exit()
{
    hw::CriticalSection::Exit(hw::CriticalSection::DEFAULT_SESSION);
}

// =============================================================================
} // extern "C"
// =============================================================================
