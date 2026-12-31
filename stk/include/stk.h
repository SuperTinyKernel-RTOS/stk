/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STK_H_
#define STK_H_

#include "stk_helper.h"
#include "strategy/stk_strategy_rrobin.h"
#include "strategy/stk_strategy_swrrobin.h"
#include "strategy/stk_strategy_monotonic.h"
#include "strategy/stk_strategy_edf.h"
#include "strategy/stk_strategy_fpriority.h"
#include "strategy/stk_strategy_pthreshold.h"

/*! \file  stk.h
    \brief Top-level STK include. Provides the Kernel class template and all built-in
           task-switching strategies.

    Include this single header in user application code. It transitively pulls in:
     - stk_helper.h             - Task, TaskW, StackMemoryWrapper; and free-function helpers
                                  (GetTid, GetTicks, Sleep, SleepUntil, Yield, Delay, ExitTask,
                                  tick/millisecond conversions, scheduler lock, SetWeight, SetTimeSlice, ...).
     - stk_strategy_rrobin.h    - sched::SwitchStrategyRoundRobin.
     - stk_strategy_swrrobin.h  - sched::SwitchStrategySmoothWeightedRoundRobin.
     - stk_strategy_monotonic.h - sched::SwitchStrategyMonotonic (SRT rate-monotonic).
     - stk_strategy_edf.h       - sched::SwitchStrategyEdf (Earliest Deadline First).
     - stk_strategy_fpriority.h - sched::SwitchStrategyFixedPriority.
     - stk_strategy_pthreshold.h - sched::SwitchStrategyPreemptionThreshold (Fixed-priority preemptive with Preemption-Threshold).
*/

namespace stk {

namespace detail {

// Helper function for Kernel::UpdateTaskState.
template <bool TicklessMode> __stk_forceinline Timeout GetInitialSleepTicks();
template <> __stk_forceinline Timeout GetInitialSleepTicks<true>()  { return STK_TICKLESS_TICKS_MAX; }
template <> __stk_forceinline Timeout GetInitialSleepTicks<false>() { return 1; }

// Smallest unsigned type with a bit per task slot (Kernel::UpdateTaskState tick mask), 64 slots maximum.
template <size_t TSlots, bool TSmall = (TSlots <= 32U)> struct TickMaskSelect { typedef uint32_t Type; };
template <size_t TSlots> struct TickMaskSelect<TSlots, false> { typedef uint64_t Type; };

} // namespace detail

/*! \class Kernel
    \brief Concrete implementation of IKernel.

    All configuration is expressed as template parameters. No virtual dispatch, no heap
    allocation - the entire kernel, tasks, and traps live in statically reserved storage.

    \tparam TMode:     Bitmask of EKernelMode flags that configures kernel features:
                        - KERNEL_STATIC   - fixed task list, no add/remove after Start().
                        - KERNEL_DYNAMIC  - tasks may be added or removed at runtime.
                        - KERNEL_HRT      - Hard Real-Time mode (must combine with STATIC or DYNAMIC).
                        - KERNEL_SYNC     - enables synchronization primitives (Mutex, Event, etc.).
                        - KERNEL_TICKLESS - enables tickless low-power operation. Requires
                                            STK_TICKLESS_IDLE=1 in stk_config.h. Incompatible with
                                            KERNEL_HRT (tickless suppresses the timer, which destroys
                                            the precise periodicity HRT depends on - enforced by the
                                            compile-time assertion TICKLESS_HRT_CONFLICT).
                       - KERNEL_TIMESLICE - enables time-slicing: a running task is rotated behind its
                                            same-priority peers when its quantum (ITask::GetTimeSlice,
                                            IKernelService::SetTimeSlice) expires. Requires a strategy with
                                            TIMESLICE_API == 1 (e.g. SwitchStrategyPT32_TS), incompatible
                                            with KERNEL_HRT (TIMESLICE_HRT_CONFLICT).
                       - KERNEL_TELEMETRY - enables introspection functions for diagnostics / telemetry
                                            (IKernel::GetTaskState). Without it these functions are compiled
                                            out and report failure. Combines with any other mode.
                       KERNEL_STATIC and KERNEL_DYNAMIC are mutually exclusive.
    \tparam TSize:     Maximum number of concurrent tasks. Must be > 0.
    \tparam TStrategy: Task-switching strategy type (e.g. SwitchStrategyRoundRobin). Must inherit ITaskSwitchStrategy.
    \tparam TPlatform: Platform driver type (e.g. PlatformArmCortexM, or PlatformDefault). Must inherit IPlatform.

    \note  At least 1 task is required: TSize must be > 0 (enforced by compile-time assertion).
    \note  KERNEL_HRT is not supported with weighted scheduling strategies (WEIGHT_API == true).
    \note  KERNEL_TICKLESS and KERNEL_TIMESLICE are incompatible with KERNEL_HRT (compile-time assertions).

    Usage example:
    \code
    static stk::Kernel<KERNEL_STATIC, 3, sched::SwitchStrategyRoundRobin, PlatformDefault> kernel;

    static MyTask1<256, ACCESS_PRIVILEGED> task1;
    static MyTask2<512, ACCESS_USER>       task2;
    static MyTask3<512, ACCESS_USER>       task3;

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);
    kernel.Start();
    \endcode
*/
template <uint8_t TMode, uint32_t TSize, class TStrategy, class TPlatform>
class Kernel
#ifndef _STK_UNDER_TEST
final
#endif
: public IKernel, private IPlatform::IEventHandler
{
protected:
    /*! \typedef SleepTrapStackMemory
        \brief   Stack memory wrapper type for the sleep trap.
        \see     SleepTrapStack, STK_SLEEP_TRAP_STACK_SIZE
    */
    typedef StackMemoryWrapper<STK_SLEEP_TRAP_STACK_SIZE> SleepTrapStackMemory;

    /*! \typedef ExitTrapStackMemory
        \brief   Stack memory wrapper type for the exit trap.
        \see     ExitTrapStack, STACK_SIZE_MIN
    */
    typedef StackMemoryWrapper<STACK_SIZE_MIN> ExitTrapStackMemory;

    /*! \brief     Test whether a kernel mode bitmask contains the given EKernelMode flag.
        \param[in] mode: Bitmask of EKernelMode flags (e.g. the \c TMode template parameter of the Kernel).
        \param[in] flag: Flag to test.
        \return    \c true if \a flag is set in \a mode.
        \note      Single place where the EKernelMode enumerators are used as bit masks.
    */
    static constexpr bool HasMode(uint8_t mode, EKernelMode flag) noexcept
    {
        return ((static_cast<uint32_t>(mode) & static_cast<uint32_t>(flag)) != 0U);
    }

    // Kernel modes:
    static constexpr bool IsStaticMode()       { return HasMode(TMode, KERNEL_STATIC); }
    static constexpr bool IsDynamicMode()      { return HasMode(TMode, KERNEL_DYNAMIC); }
    static constexpr bool IsHrtMode()          { return HasMode(TMode, KERNEL_HRT); }
    static constexpr bool IsSyncMode()         { return HasMode(TMode, KERNEL_SYNC); }
    static constexpr bool IsTicklessMode()     { return HasMode(TMode, KERNEL_TICKLESS); }
    static constexpr bool IsTimesliceMode()    { return HasMode(TMode, KERNEL_TIMESLICE); }
    static constexpr bool IsTelemetryMode()    { return HasMode(TMode, KERNEL_TELEMETRY); }
    static constexpr bool IsAmpMode()          { return (STK_ARCH_CPU_COUNT > 1); }
    static constexpr bool IsTzSecureMode()     { return (STK_TZ_SECURE != 0); }
    static constexpr bool IsTickMaskMode()     { return ((TSize <= 64U) && !IsHrtMode() && !IsTicklessMode()); } //! Tick mask (see UpdateTaskState): one bit per slot, up to 64 slots. HRT/tickless need every slot visited.
    static constexpr bool IsSetWeightAllowed() { return ((TStrategy::PRIORITY_INHERITANCE_API && TStrategy::WEIGHT_API) || TStrategy::RUNTIME_WEIGHT_API); }

    /*! \class KernelTask
        \brief Internal per-slot kernel descriptor that wraps a user ITask instance.

        Holds the kernel-side state for one task slot: the Stack descriptor, sleep timer,
        HRT metadata (KERNEL_HRT), wait object (KERNEL_SYNC), time-slice state (KERNEL_TIMESLICE)
        and weights (weighted strategies). The task-switching strategy operates on KernelTask
        pointers rather than ITask pointers directly.

        A slot is "free" when m_user == NULL (IsBusy() == false). The Kernel pre-allocates
        TSize slots in m_task_storage; AddTask() finds a free slot and calls Bind().
    */
    class KernelTask final : public IKernelTask
    {
        friend class Kernel;

        /*! \enum  EStateFlags
            \brief Bitmask of transient state flags. Set by the task or the kernel and
                   consumed (cleared) during UpdateTaskState() on the next tick.
        */
        enum EStateFlags : uint32_t
        {
            STATE_NONE            = 0U,        //!< No pending state flags.
            STATE_REMOVE_PENDING  = (1U << 0), //!< Task returned from its Run function; slot will be freed on the next tick (KERNEL_DYNAMIC only).
            STATE_SLEEP_PENDING   = (1U << 1), //!< Task called Sleep/SleepUntil/Yield; strategy's OnTaskSleep() will be invoked on the next tick (sleep-aware strategies only).
            STATE_WAKE_PENDING    = (1U << 2), //!< Task wake is pending (see Wake).
            STATE_SUSPENDED       = (1U << 3), //!< Task is suspended by SuspendTask.
            STATE_YIELD_PENDING   = (1U << 4), //!< Task called Yield() and the strategy handled it via OnTaskYield() (task stays runnable); cleared by the context switch request or by the next tick, whichever comes first.
            STATE_SUSPEND_PENDING = (1U << 5), //!< SuspendTask() was requested while the task was sleeping/waiting; converted into STATE_SUSPENDED when the sleep/wait ends (deferred suspension).
            STATE_PREEMPT_PENDING = (1U << 6), //!< A woken task preempts this (running) one, set only for the duration of Kernel::PreemptCurrent().
        };

    public:
        /*! \brief Construct a free (unbound) task slot. All fields set to zero/null.
            \note  In KERNEL_SYNC mode the embedded WaitObject back-pointer is wired to this
                   KernelTask at construction so the wait object can wake its owning task.
        */
        constexpr KernelTask() : m_user(nullptr), m_stack_start(0U), m_stack_end(0U), m_stack(),
            m_state(STATE_NONE), m_time_sleep(NO_WAIT), m_hrt(), m_rt_weight(), m_base_weight(),
            m_wait_obj(), m_ts(), m_owner()
        #if STK_TZ_SECURE
            , m_tz_sec()
        #endif
        {}

        /*! \brief  Get bound user task.
            \return Pointer to the ITask.
        */
        ITask *GetUserTask() override { return m_user; }

        /*! \brief  Get bound user task (const).
            \return Pointer to the immutable ITask.
        */
        const ITask *GetUserTask() const { return m_user; }

        /*! \brief  Get stack descriptor for this task slot.
            \return Stack info (SP register value and access mode flags).
        */
        Stack GetUserStack() const override { return m_stack;}

        /*! \brief  Check whether this slot is bound to a user task.
            \return \c true if a user task is assigned (m_user != NULL); \c false if the slot is free.
        */
        bool IsBusy() const { return (m_user != nullptr); }

        /*! \brief  Check whether this task is currently sleeping (waiting for a tick or a wake event).
            \return \c true if time_sleep < 0 (negative value encodes remaining sleep ticks).
        */
        static inline bool IsSleeping(Timeout time_sleep) { return (time_sleep < 0); }

        /*! \brief  Check whether this task is currently sleeping (waiting for a tick or a wake event).
            \return \c true if m_time_sleep < 0 (negative value encodes remaining sleep ticks).
        */
        bool IsSleeping() const override { return IsSleeping(m_time_sleep); }

        /*! \brief  Check whether this task is currently sleeping infinitely.
            \return \c true if time_sleep == -WAIT_INFINITE.
        */
        static inline bool IsSleepInfinite(Timeout time_sleep) { return (time_sleep == -WAIT_INFINITE); }

        /*! \brief  Check whether this task is currently sleeping infinitely.
            \return \c true if m_time_sleep == -WAIT_INFINITE.
        */
        bool IsSleepInfinite() const { return IsSleepInfinite(m_time_sleep); }

        /*! \brief  Check whether this task is blocked in a synchronization object wait.
            \return \c true if the task is registered in a sync object's wait list (always \c false without KERNEL_SYNC).
        */
        bool IsSyncWaiting() const
        {
            bool waiting = false;

            if __stk_constexpr_cpp17 (IsSyncMode())
            {
                waiting = m_wait_obj[0].IsWaiting();
            }

            return waiting;
        }

        /*! \brief  Get task identifier.
            \return TId derived from the bound ITask pointer address (unique per task instance).
        */
        TId GetTid() const { return GetTidFromUserTask(m_user); }

        /*! \brief  Wake this task on the next scheduling tick.
            \note   Sets m_time_sleep to -1 (one tick remaining) so the task exits sleep state
                    on the next UpdateTaskState() pass. Asserts that the task is currently sleeping.
        */
        void Wake() override
        {
            STK_ASSERT(IsSleeping());

            // wakeup on a next cycle
            m_time_sleep = -1;

            // the task may have dropped out of the tick mask while sleeping infinitely
            if __stk_constexpr_cpp17 (IsTickMaskMode())
            {
                STK_ASSERT(m_owner[0] != nullptr);
                m_owner[0]->MarkTickWork(this);
            }

            // notify kernel that this task, even if was going to sleep will be woken on a next tick
            if ((m_state & STATE_SLEEP_PENDING) != 0U)
            {
                m_state |= STATE_WAKE_PENDING;
            }
        }

        /*! \brief  Turn a deferred suspension (STATE_SUSPEND_PENDING) into an effective one.
            \note   Called by UpdateTaskState() at the moment the sleep/wait of the task ends. The task
                    stays asleep infinitely until ResumeTask(). The strategy has already removed the task
                    from its runnable set on OnTaskSleep(), therefore no OnTaskWake() is delivered.
            \note   Must be called with hw::CriticalSection held or from the tick handler.
        */
        void CommitSuspend()
        {
            m_state      = ((m_state & ~STATE_SUSPEND_PENDING) | STATE_SUSPENDED);
            m_time_sleep = -WAIT_INFINITE;

            __stk_full_memfence();
        }

        /*! \brief     Update the run-time scheduling weight (weighted strategies only).
            \param[in] weight: New current weight. Ignored unless TStrategy::WEIGHT_API is true.
        */
        void SetCurrentWeight(Weight weight) override
        {
            if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API)
            {
                m_rt_weight[0] = weight;
            }
        }

        /*! \brief  Get the effective scheduling weight.
            \return The inherited weight while boosted (PRIORITY_INHERITANCE_API strategies only),
                    otherwise GetBaseWeight().
        */
        Weight GetWeight() const override
        {
            Weight static_weight;

            if __stk_constexpr_cpp17 (TStrategy::PRIORITY_INHERITANCE_API)
            {
                if (m_rt_weight[0] != NO_WEIGHT)
                {
                    static_weight = m_rt_weight[0];
                }
                else
                {
                    static_weight = GetBaseWeight();
                }
            }
            else
            {
                static_weight = GetBaseWeight();
            }

            return static_weight;
        }

        /*! \brief  Get base scheduling weight from the user task, ignoring priority inheritance.
            \return ITask::GetWeight() if WEIGHT_API is true; DEFAULT_WEIGHT otherwise.
        */
        Weight GetBaseWeight() const override
        {
            Weight base_weight;

            if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API)
            {
                // sampled from ITask::GetWeight() by Bind(), replaced by IKernelService::SetWeight()
                base_weight = m_base_weight[0];
            }
            else
            {
                base_weight = DEFAULT_WEIGHT;
            }

            return base_weight;
        }

        /*! \brief     Override the base weight at run-time (see IKernelService::SetWeight).
            \param[in] weight: New base weight. Ignored unless TStrategy::WEIGHT_API is true.
        */
        void SetBaseWeight(Weight weight)
        {
            if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API)
            {
                m_base_weight[0] = weight;
            }
            else
            {
                STK_UNUSED(weight);
            }
        }

        /*! \brief  Get current (run-time) scheduling weight.
            \return m_rt_weight[0] if WEIGHT_API is true; DEFAULT_WEIGHT otherwise.
            \note   Strategy-owned dynamic value; with PRIORITY_INHERITANCE_API it holds the inherited
                    weight, NO_WEIGHT meaning no boost.
        */
        Weight GetCurrentWeight() const override
        {
            Weight cur_weight;

            if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API)
            {
                cur_weight = m_rt_weight[0];
            }
            else
            {
                cur_weight = DEFAULT_WEIGHT;
            }

            return cur_weight;
        }

        /*! \brief  Get HRT scheduling periodicity.
            \return Period in ticks between successive activations of this task.
            \note   KERNEL_HRT mode only. Asserts if called outside HRT mode.
        */
        Timeout GetHrtPeriodicity() const override
        {
            STK_ASSERT(IsHrtMode());

            Timeout to;

            if __stk_constexpr_cpp17 (IsHrtMode())
            {
                to = m_hrt[0].periodicity;
            }
            else
            {
                to = 0;
            }

            return to;
        }

        /*! \brief  Get HRT deadline.
            \return Maximum active duration in ticks. The task must complete its work within this many
                    ticks of being switched in, or OnDeadlineMissed() is invoked.
            \note   KERNEL_HRT mode only. Asserts if called outside HRT mode.
        */
        Timeout GetHrtDeadline() const override
        {
            STK_ASSERT(IsHrtMode());

            Timeout deadline;

            if __stk_constexpr_cpp17 (IsHrtMode())
            {
                deadline = m_hrt[0].deadline;
            }
            else
            {
                deadline = 0;
            }

            return deadline;
        }

        /*! \brief  Get remaining HRT deadline (ticks left before the deadline expires).
            \return deadline - duration: ticks remaining before the task must call Yield().
                    Zero means this is the last tick still within the deadline; a negative value
                    means the deadline has already been missed (see HrtIsDeadlineMissed(), which
                    uses a strict duration > deadline comparison).
            \note   KERNEL_HRT mode only. Asserts if called outside HRT mode or while sleeping until the next
                    period. A task blocked in a synchronization object wait is sleeping as well, but it is
                    in the middle of its job: its active time (duration) does not advance while it is blocked,
                    the returned value is the budget left when the wait began and is valid.
        */
        Timeout GetHrtRelativeDeadline() const override
        {
            STK_ASSERT(IsHrtMode());
            STK_ASSERT(!IsSleeping() || IsSyncWaiting());

            Timeout relative_deadline;

            if __stk_constexpr_cpp17 (IsHrtMode())
            {
                const typename KernelTask::HrtInfo &hrt = m_hrt[0];

                relative_deadline = (hrt.deadline - hrt.duration);
            }
            else
            {
                relative_deadline = 0;
            }

            return relative_deadline;
        }

        /*! \brief     Narrow down the tickless idle interval by this task's remaining sleep/wait time.
            \param[in] sleep_ticks: Interval accumulated so far.
            \return    Minimum of \a sleep_ticks and the ticks left until this task wakes (or its sync wait
                       times out), clamped to at least 1.
            \note      KERNEL_TICKLESS only.
        */
        __stk_forceinline Timeout GetSleepTicks(Timeout sleep_ticks)
        {
            // note: task sleep time is negative
            Timeout task_sleep = Max<Timeout>(NO_WAIT, -m_time_sleep);

            if __stk_constexpr_cpp17 (IsSyncMode())
            {
                typename KernelTask::WaitObject &wait_obj = m_wait_obj[0];

                // likely task is sleeping during sync operation (see Wait)
                if (wait_obj.IsWaiting())
                {
                    // note: sync wait time is positive
                    task_sleep = wait_obj.m_time_wait;

                    // we shall account for only valid time (when task is waiting during sync operation)
                    if (task_sleep > NO_WAIT)
                    {
                        sleep_ticks = Min(sleep_ticks, task_sleep);
                    }
                }
                else
                {
                    sleep_ticks = Min(sleep_ticks, task_sleep);
                }
            }
            else
            {
                sleep_ticks = Min(sleep_ticks, task_sleep);
            }

            // clamp to [1, STK_TICKLESS_TICKS_MAX] range
            return Max<Timeout>(1, sleep_ticks);
        }

    protected:
        /*! \brief Destructor.
            \note  MISRA deviation: [STK-DEV-005] Rule 10-3-2.
        */
        STK_VIRT_DTOR ~KernelTask() = default;

        /*! \class HrtInfo
            \brief Per-task Hard Real-Time (HRT) scheduling metadata.
            \note  Allocated only when TMode includes KERNEL_HRT. Zero-size in SRT mode.
        */
        struct HrtInfo
        {
            constexpr HrtInfo() : periodicity(0), deadline(0), duration(0), done(false)
            {}

            /*! \brief Clear all fields, ready for slot re-use or re-activation.
            */
            void Clear()
            {
                periodicity = 0;
                deadline    = 0;
                duration    = 0;
                done        = false;
            }

            Timeout       periodicity; //!< Activation period in ticks: the task is re-activated every this many ticks.
            Timeout       deadline;    //!< Maximum allowed active duration in ticks (relative to switch-in). Exceeding this triggers OnDeadlineMissed().
            Timeout       duration;    //!< Ticks spent in the active (non-sleeping) state in the current period. Incremented by UpdateTaskState(); reset to 0 on switch-out.
            volatile bool done;        //!< Set to true when the task signals work completion (via Yield() or on exit). Triggers HrtOnSwitchedOut() at the next context switch.
        };

        /*! \class TsInfo
            \brief Per-task time-slice (KERNEL_TIMESLICE) metadata.
            \note  Allocated only when TMode includes KERNEL_TIMESLICE. Zero-size otherwise.
        */
        struct TsInfo
        {
            constexpr TsInfo() : quantum(NO_TIME_SLICE), left(NO_TIME_SLICE)
            {}

            /*! \brief Clear all fields, ready for slot re-use.
            */
            void Clear()
            {
                quantum = NO_TIME_SLICE;
                left    = NO_TIME_SLICE;
            }

            /*! \brief Restart the current slice.
            */
            void Reload()
            {
                left = quantum;
            }

            Timeout          quantum; //!< Configured slice (ticks), NO_TIME_SLICE if time-slicing is disabled for the task.
            volatile Timeout left;    //!< Ticks left in the current slice. Written by the tick handler and, under the critical section, by task context.
        };

        /*! \class AmpInfo
            \brief Multi-core support info.
            \note  Allocated only when STK_ARCH_CPU_COUNT > 1. Zero-size otherwise.
            \see   Kernel::IsAmpMode()
        */
        struct AmpInfo
        {
            constexpr AmpInfo() : m_kernel(nullptr)
            {}

            Kernel *m_kernel; //!< Instance of the hosting kernel.
        };

        /*! \class TzSecureInfo
            \brief TrustZone secure info.
            \note  Allocated only when STK_ARCH_CPU_COUNT > 1. Zero-size otherwise.
            \see   Kernel::IsTzSecureMode()
        */
        struct TzSecureInfo
        {
            constexpr TzSecureInfo() : m_sec_stack_start(0U), m_sec_stack_end(0U)
            {}

            Word m_sec_stack_start; //!< User task's stack start
            Word m_sec_stack_end;   //!< User task's stack end
        };

        /*! \class WaitObject
            \brief Concrete implementation of IWaitObject, embedded in each KernelTask slot.
            \note  Allocated only when TMode includes KERNEL_SYNC. Zero-size otherwise.
            \note  One WaitObject per KernelTask, the back-pointer m_task is wired at
                   KernelTask construction and never changes.
        */
        struct WaitObject final : public IWaitObject
        {
            constexpr WaitObject() : m_task(nullptr), m_sync_obj(nullptr), m_time_wait(NO_WAIT),
                m_state(STATE_NONE), m_ef_options(0U), m_ef_flags(0U)
            {}

            /*! \brief Destructor.
                \note  MISRA deviation: [STK-DEV-005] Rule 10-3-2.
            */
            STK_VIRT_DTOR ~WaitObject() = default;

            /*! \class WaitRequest
                \brief Payload stored in the sync object's kernel-side list entry while a task is waiting.
                \note  KERNEL_SYNC mode only. Holds the sync object to register with the kernel's
                       m_sync_list so that the timeouts of its waiters are advanced on every tick.
            */
            struct WaitRequest
            {
                ISyncObject *sync_obj; //!< Sync object whose waiters are ticked on each kernel tick.
            };

            /*! \brief  Get the TId of the task that owns this wait object.
                \return TId of m_task.
            */
            TId GetTid() const override { return m_task->GetTid(); }

            /*! \brief  Get kernel task that owns this wait object.
                \return Pointer to the owning KernelTask (m_task).
            */
            IKernelTask *GetKernelTask() const override { return GetKernelTaskImpl(); }

            /*! \copydoc GetKernelTask()
            */
            KernelTask *GetKernelTaskImpl() const { return m_task; }

            /*! \brief  Get current state.
                \return State value.
                \see    EState
            */
            EState GetState() const override { return m_state; }

            /*! \brief  Check if busy with waiting.
                \return \c true if waiting, \c false if not.
            */
            bool IsWaiting() const { return (m_sync_obj != nullptr); }

            /*! \brief  Get wait result.
                \return Result value.
                \see    OnTaskWait, EWaitResult
            */
            __stk_forceinline EWaitResult GetWaitResult() const
            {
                STK_ASSERT(!IsWaiting());

                EWaitResult result;

                switch (GetState())
                {
                case STATE_TIMEOUT:
                    result = WAIT_RESULT_TIMEOUT;
                    break;
                case STATE_CANCELLED:
                    result = WAIT_RESULT_CANCELED;
                    break;
                case STATE_DELETED:
                    result = WAIT_RESULT_DELETED;
                    break;
                default:
                    STK_ASSERT(m_state != STATE_NONE);
                    STK_ASSERT(m_state != STATE_WAIT);
                    STK_ASSERT(m_state == STATE_SIGNALED);
                    result = WAIT_RESULT_SIGNAL;
                    break;
                }

                return result;
            }

            /*! \brief  Clear state and the event flags condition of the finished wait.
                \see    OnTaskWait
            */
            void ClearState()
            {
                STK_ASSERT(!IsWaiting());

                m_state      = STATE_NONE;
                m_ef_flags   = 0U;
                m_ef_options = 0U;
            }

            /*! \brief     Check whether the event flags condition of this wait is met.
                \param[in] avail: Flags available to this waiter.
                \return    \c true if met. Always \c true for a wait without a condition (flags mask 0).
            */
            __stk_forceinline bool IsEventFlagsSatisfied(EventFlagsType avail) const
            {
                bool result = true;

                if (m_ef_flags != 0U)
                {
                    result = (((m_ef_options & EVENT_FLAGS_OPT_WAIT_ALL) != 0U) ?
                        ((avail & m_ef_flags) == m_ef_flags) : ((avail & m_ef_flags) != 0U));
                }

                return result;
            }

            /*! \brief     Get the flags this waiter consumes once its condition is met.
                \param[in] avail: Flags available to this waiter (its condition must be met).
                \return    Consumed flags, 0 for \c EVENT_FLAGS_OPT_NO_CLEAR or a wait without a condition.
            */
            __stk_forceinline EventFlagsType GetEventFlagsConsumed(EventFlagsType avail) const
            {
                EventFlagsType consumed = 0U;

                if ((m_ef_options & EVENT_FLAGS_OPT_NO_CLEAR) == 0U)
                {
                    consumed = (((m_ef_options & EVENT_FLAGS_OPT_WAIT_ALL) != 0U) ?
                        m_ef_flags : static_cast<EventFlagsType>(avail & m_ef_flags));
                }

                return consumed;
            }

            /*! \brief     Wake the waiting task (called by ISyncObject when it signals).
                \param[in] timeout: \c true if woken because the timeout expired, \c false if signalled.
                \note      Sets m_state (STATE_TIMEOUT or STATE_SIGNALED), clears m_time_wait, removes this object from
                           m_sync_obj's wait list, nulls m_sync_obj, then calls m_task->Wake().
            */
            void Wake(bool timeout) override
            {
                Release(timeout ? STATE_TIMEOUT : STATE_SIGNALED);
            }

            /*! \brief     Wake the waiting task because its sync object is being destroyed.
                \note      Called from ~SyncObjectBase inside the critical section, where the dynamic type
                           of m_sync_obj is already SyncObjectBase, so RemoveWaitObject() resolves to the base
                           implementation and never touches derived (already destroyed) state.
                \see       IWaitObject::WakeDeleted
            */
            void WakeDeleted() override
            {
                Release(STATE_DELETED);
            }

            /*! \brief     Finish an active wait with the given result and wake the owning task.
                \param[in] state: Result state (STATE_SIGNALED, STATE_TIMEOUT or STATE_DELETED).
            */
            void Release(EState state)
            {
                STK_ASSERT(IsWaiting());

                m_state     = state;
                m_time_wait = NO_WAIT;

                m_sync_obj->RemoveWaitObject(this);
                m_sync_obj = nullptr;

                m_task->Wake();
            }

            /*! \brief  Advance the timeout countdown by a number of ticks.
                \return \c true if the wait is still active (not yet timed out),
                        \c false if the timeout just expired (caller should stop ticking this object).
                \note   Called by UpdateSyncObjects() each kernel tick.
                        WAIT_INFINITE waits never time out and always return \c true.
            */
            bool Tick(Timeout elapsed_ticks) override
            {
                if (m_time_wait != WAIT_INFINITE)
                {
                    if (m_state == STATE_WAIT)
                    {
                        m_time_wait -= elapsed_ticks;

                        if (m_time_wait <= NO_WAIT)
                        {
                            m_state = STATE_TIMEOUT;
                        }
                    }
                }

                return (m_state == STATE_WAIT);
            }

            /*! \brief     Configure and arm this wait object for a new wait operation.
                \param[in] sync_obj: The synchronization object to wait on. Must not already
                           have this wait object registered (asserted).
                \param[in] timeout: Maximum ticks to wait, or WAIT_INFINITE for no timeout.
                \param[in] ef_flags: Event flags mask of the wait (IKernelService::WaitEventFlags), 0 otherwise.
                \param[in] ef_options: Event flags options of the wait (see EEventFlagsOption), 0 otherwise.
                \note      Registers this object with sync_obj's wait list via AddWaitObject().
                           Must be paired with a matching Wake() or timeout expiry.
            */
            __stk_forceinline void SetupWait(ISyncObject *sync_obj, Timeout timeout,
                EventFlagsType ef_flags = 0U, uint32_t ef_options = 0U)
            {
                STK_ASSERT(!IsWaiting());

                m_sync_obj   = sync_obj;
                m_time_wait  = timeout;
                m_state      = STATE_WAIT;
                m_ef_flags   = ef_flags;
                m_ef_options = static_cast<uint8_t>(ef_options);

                sync_obj->AddWaitObject(this);
            }

            /*! \brief  Cancel an in-progress wait without waking the owning task.
                \note   Used when the owning task is being forcibly removed (see
                        KernelTask::ScheduleRemoval) while blocked on a synchronization object.
                        Unlike Wake(), this does not touch m_task's sleep state -
                        the task is being torn down and will never observe the wait result.
                \note   No-op if not currently waiting.
            */
            __stk_forceinline void CancelNoWake()
            {
                if (IsWaiting())
                {
                    m_state = STATE_CANCELLED;

                    m_sync_obj->RemoveWaitObject(this);
                    m_sync_obj = nullptr;
                }
            }

            /*! \brief  Cancel an in-progress wait and wake the owning task early.
                \note   Used by IKernel::CancelTaskWait() to interrupt a task blocked in
                        OnTaskWait(), e.g. for cancellable I/O or shutdown sequences.
                        Unlike CancelNoWake(), this DOES wake the task - the task is not being
                        torn down, it needs to legitimately resume execution and observe the
                        result via IsCanceled().
                \note   Sets m_state to STATE_CANCELLED, so the caller can distinguish a
                        cancelled wait (WAIT_RESULT_CANCELED) from a genuine timeout or signal.
                \note   Caller (IKernel::CancelTaskWait()) is responsible for checking IsWaiting()
                        before calling this - it asserts rather than no-op, mirroring Wake().
            */
            __stk_forceinline void Cancel()
            {
                STK_ASSERT(IsWaiting());

                m_state     = STATE_CANCELLED;
                m_time_wait = NO_WAIT;

                m_sync_obj->RemoveWaitObject(this);
                m_sync_obj = nullptr;

                m_task->Wake();
            }

            /*! \brief  Cancel an in-progress wait and wake the owning task early if was waiting.
                \return true if cancelled active waiting, false otherwise.
                \see    Cancel, IsWaiting
            */
            __stk_forceinline bool CancelIfWaiting()
            {
                const bool was_waiting = IsWaiting();
                if (was_waiting)
                {
                    Cancel();
                }

                return was_waiting;
            }

            KernelTask     *m_task;      //!< Back-pointer to the owning KernelTask. Set once at construction; never changes.
            ISyncObject    *m_sync_obj;  //!< Sync object this wait is registered with, or \c NULL when not waiting.
            Timeout         m_time_wait; //!< Ticks remaining until timeout. Decremented each tick; WAIT_INFINITE means no timeout.
            volatile EState m_state;     //!< State of the object, see WaitObject::EState.
            uint8_t         m_ef_options; //!< Event flags options of the wait (see EEventFlagsOption), 0 if not an event flags wait.
            EventFlagsType  m_ef_flags;   //!< Event flags mask of the wait, 0 if not an event flags wait (or no condition).
        };

        /*! \brief     Bind this slot to a user task: set access mode and task ID, initialize the stack,
                       and reset the weight and time-slice state.
            \param[in] platform: Platform driver used to initialize the stack frame.
            \param[in] user_task: User task to bind.
        */
        void Bind(Kernel *kernel, TPlatform *platform, ITask *user_task)
        {
            // bind to wait object
            if __stk_constexpr_cpp17 (IsSyncMode())
            {
                m_wait_obj[0].m_task = this;
            }

            // assign owner
            if __stk_constexpr_cpp17 (IsTickMaskMode() || IsAmpMode())
            {
                m_owner[0] = kernel;
            }

            // bind user task (GetTid depends on m_user)
            m_user        = user_task;
            m_stack_start = hw::PtrToWord(user_task->GetStack());
            m_stack_end   = m_stack_start + (user_task->GetStackSize() * sizeof(Word));

            // TrustZone Secure-side
        #if STK_TZ_SECURE
            if __stk_constexpr_cpp17 (IsTzSecureMode())
            {
                IStackMemory *const secure_mem = m_user->GetSecureStackMemory();
                if (secure_mem != nullptr)
                {
                    m_tz_sec[0].m_sec_stack_start = hw::PtrToWord(secure_mem->GetStack());
                    m_tz_sec[0].m_sec_stack_end   = m_tz_sec[0].m_sec_stack_start + (secure_mem->GetStackSize() * sizeof(Word));
                }
            }
        #endif

            // set access mode for this stack
            m_stack.access_mode = user_task->GetAccessMode();

            // set task id for tracking purpose
        #if STK_STACK_NEEDS_TASK_ID
            m_stack.tid = GetTid();
            STK_ASSERT(m_stack.tid != TID_NONE);
        #endif

            // init stack of the user task
            platform->InitStack(STACK_USER_TASK, &m_stack, user_task, user_task);

            // initialize current weight to NO_WEIGHT for priority inheritance mechanism
            if __stk_constexpr_cpp17 (TStrategy::PRIORITY_INHERITANCE_API)
            {
                SetCurrentWeight(NO_WEIGHT);
            }

            // sample the base weight once: scheduling decisions then need no call into the user task
            if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API)
            {
                m_base_weight[0] = user_task->GetWeight();
            }

            // time-slice quantum of the task, the first slice starts full
            if __stk_constexpr_cpp17 (IsTimesliceMode())
            {
                const Timeout quantum = user_task->GetTimeSlice();
                STK_ASSERT(quantum >= NO_TIME_SLICE);

                typename KernelTask::TsInfo &ts = m_ts[0];

                ts.quantum = quantum;
                ts.left    = quantum;
            }
        }

        /*! \brief Reset this slot to the free (unbound) state, clearing all scheduling metadata.
            \note  Called by RemoveTask(). After Unbind() the slot is available for the next AddTask().
        */
        void Unbind()
        {
            if __stk_constexpr_cpp17 (IsSyncMode())
            {
                // should be freed from waiting on task exit
                STK_ASSERT(!m_wait_obj[0].IsWaiting());
            }

            m_user        = nullptr;

            m_stack_start = 0U;
            m_stack_end   = 0U;
            m_stack       = {};

            m_state       = STATE_NONE;
            m_time_sleep  = 0;

            if __stk_constexpr_cpp17 (IsHrtMode())
            {
                m_hrt[0].Clear();
            }

            if __stk_constexpr_cpp17 (IsTimesliceMode())
            {
                m_ts[0].Clear();
            }

        #if STK_TZ_SECURE
            if __stk_constexpr_cpp17 (IsTzSecureMode())
            {
                m_tz_sec[0].m_sec_stack_start = 0U;
                m_tz_sec[0].m_sec_stack_end   = 0U;
            }
        #endif
        }

        /*! \brief     Schedule the removal of the task from the kernel on next tick.
            \param[in] kernel: Owning kernel (used to deliver the sleep entry to the strategy immediately
                       if this is not the currently scheduled task).
            \note      Must be called with hw::CriticalSection held.
            \note      Makes the task sleep infinitely and marks it pending for removal. If the task is not
                       m_task_now (e.g. removed by another task via ScheduleTaskRemoval()) and it was not
                       sleeping yet, OnTaskSleep() is delivered to the strategy right away: only the
                       currently scheduled task may have STATE_SLEEP_PENDING consumed later by a tick or
                       a forced context switch, otherwise the strategy could still return this task
                       from GetNext() although it IsSleeping(). A task that is already sleeping has already
                       been reported to the strategy and is not reported again.
        */
        void ScheduleRemoval(Kernel *const kernel)
        {
            // if blocked on a sync object, detach first - otherwise the WaitObject stays linked
            // in the sync object's wait list after Unbind() frees this slot, and a later
            // Wake()/WakeAll() would corrupt whatever task the slot gets rebound to
            if __stk_constexpr_cpp17 (IsSyncMode())
            {
                m_wait_obj[0].CancelNoWake();
            }

            // make this task sleeping to switch it out from scheduling process
            kernel->SleepTask(this, WAIT_INFINITE);

            // mark it as done HRT task
            if __stk_constexpr_cpp17 (IsHrtMode())
            {
                HrtOnWorkCompleted();
            }

            // mark it as pending for removal
            m_state |= STATE_REMOVE_PENDING;

            // the task may not be the current one (e.g. removed via ScheduleTaskRemoval() by another task):
            // deliver the sleep entry now, otherwise a forced context switch could pick this task from the
            // strategy although it IsSleeping(); skipped if the task was already sleeping (flag is not set
            // then, the strategy has already been notified)
            if ((this != kernel->m_task_now) && ((m_state & STATE_SLEEP_PENDING) != 0U))
            {
                kernel->ProcessTaskPendingSleep(this);
            }
        }

        /*! \brief     Check if task is pending removal.
        */
        bool IsPendingRemoval() const { return ((m_state & STATE_REMOVE_PENDING) != 0U); }

        /*! \brief     Check if Stack Pointer (SP) belongs to this task.
            \param[in] SP: Stack Pointer.
        */
        __stk_forceinline bool IsMemoryOfSP(Word SP) const
        {
            bool matched = false;

            if ((SP >= m_stack_start) && (SP <= m_stack_end))
            {
                matched = true;
            }

        #if STK_TZ_SECURE
            if __stk_constexpr_cpp17 (IsTzSecureMode())
            {
                // for matching Secure tasks: lookup Secure memory region when on a Secure side
                if (!matched)
                {
                    matched = (SP >= m_tz_sec[0].m_sec_stack_start) && (SP <= m_tz_sec[0].m_sec_stack_end);
                }
            }
        #endif

            return matched;
        }

        /*! \brief     Initialize task with HRT info.
            \note      Related to stk::KERNEL_HRT mode only.
            \param[in] periodicity_tc: Periodicity time at which task is scheduled (ticks).
            \param[in] deadline_tc: Deadline time within which a task must complete its work (ticks).
            \param[in] start_delay_tc: Initial start delay for the task (ticks).
        */
        void HrtInit(Timeout periodicity_tc, Timeout deadline_tc, Timeout start_delay_tc)
        {
            STK_ASSERT(periodicity_tc > 0);
            STK_ASSERT(deadline_tc > 0);
            STK_ASSERT(start_delay_tc >= 0);
            STK_ASSERT(periodicity_tc < INT32_MAX);
            STK_ASSERT(deadline_tc < INT32_MAX);

            typename KernelTask::HrtInfo &hrt = m_hrt[0];

            hrt.periodicity = periodicity_tc;
            hrt.deadline    = deadline_tc;

            if (start_delay_tc > 0)
            {
                ScheduleSleep(start_delay_tc);
            }
        }

        /*! \brief     Called when task is switched into the scheduling process.
            \note      Related to stk::KERNEL_HRT mode only.
        */
        void HrtOnSwitchedIn() {}

        /*! \brief     Called when task is switched out from the scheduling process.
            \note      Related to stk::KERNEL_HRT mode only.
        */
        void HrtOnSwitchedOut()
        {
            typename KernelTask::HrtInfo &hrt = m_hrt[0];

            const Timeout duration = hrt.duration;

            STK_ASSERT(duration >= 0);

            const Timeout sleep = hrt.periodicity - duration;
            if (sleep > 0)
            {
                ScheduleSleep(sleep);
            }

            hrt.duration = 0;
            hrt.done     = false;
        }

        /*! \brief     Hard-fail HRT task when it missed its deadline.
            \note      Related to stk::KERNEL_HRT mode only.
            \param[in] platform: Platform driver instance.
        */
        void HrtHardFailDeadline(IPlatform *platform)
        {
            const Timeout duration = m_hrt[0].duration;

            STK_ASSERT(duration >= 0);
            STK_ASSERT(HrtIsDeadlineMissed(duration));

            m_user->OnDeadlineMissed(duration);
            platform->ProcessHardFault();
        }

        /*! \brief     Called when task process called IKernelService::SwitchToNext to inform Kernel that work is completed.
            \note      Related to stk::KERNEL_HRT mode only.
        */
        void HrtOnWorkCompleted()
        {
            m_hrt[0].done = true;
            __stk_full_memfence();
        }

        /*! \brief     Check if deadline missed.
            \note      Related to stk::KERNEL_HRT mode only.
        */
        bool HrtIsDeadlineMissed(Timeout duration) const
        {
            return (duration > m_hrt[0].deadline);
        }

        /*! \brief     Update task's duration.
            \note      Related to stk::KERNEL_HRT mode only.
        */
        void HrtUpdateDuration(Kernel *const kernel, const Timeout elapsed_ticks)
        {
            // in HRT mode we trace how long task spent in active state (doing some work)
            if (IsBusy())
            {
                typename KernelTask::HrtInfo &hrt = m_hrt[0];

                hrt.duration += elapsed_ticks;

                // check if deadline is missed (HRT failure)
                if (HrtIsDeadlineMissed(hrt.duration))
                {
                    // report deadline overrun to the strategy which supports overrun recovery
                    if __stk_constexpr_cpp17 (TStrategy::DEADLINE_MISSED_API)
                    {
                        if (!kernel->m_strategy.OnTaskDeadlineMissed(this))
                        {
                            // report failure if it could not be recovered by the scheduling strategy
                            HrtHardFailDeadline(&kernel->m_platform);
                        }
                    }
                    else
                    {
                        HrtHardFailDeadline(&kernel->m_platform);
                    }
                }
            }
        }

        /*! \brief     Put the task into a sleeping state for the specified number of ticks.
            \param[in] ticks: Number of ticks to sleep. Must be > 0.
            \note      Stores \c -ticks in m_time_sleep (negative values indicate sleeping;
                       UpdateTaskState() increments toward 0 each tick until the task wakes).
            \note      If the task is not already sleeping, sets STATE_SLEEP_PENDING so that the next tick
                       delivers OnTaskSleep() to the strategy (SLEEP_EVENT_API strategies).
            \note      In KERNEL_TIMESLICE mode the time slice of the task is reloaded.
            \note      A full memory fence is emitted after the assignment so that the ISR-side
                       scheduler sees the updated value without delay.
        */
        __stk_forceinline void ScheduleSleep(Timeout ticks)
        {
            STK_ASSERT(ticks > 0);

            // set state first as kernel checks it when task IsSleeping
            if (!IsSleeping())
            {
                m_state |= STATE_SLEEP_PENDING;
            }

            m_time_sleep = -ticks;

            // task leaves the CPU voluntarily: its next run starts with a full slice
            if __stk_constexpr_cpp17 (IsTimesliceMode())
            {
                m_ts[0].Reload();
            }

            __stk_full_memfence();
        }

        /*! \brief  Mark the task as yielding (strategy handled Yield() without sleeping the task).
        */
        __stk_forceinline void ScheduleYield()
        {
            if __stk_constexpr_cpp17 (TStrategy::NOSLEEP_YIELD_API)
            {
                m_state |= STATE_YIELD_PENDING;

                // yielding restarts the slice (tx_thread_relinquish semantics)
                if __stk_constexpr_cpp17 (IsTimesliceMode())
                {
                    m_ts[0].Reload();
                }

                __stk_full_memfence();
            }
        }

        /*! \brief  Wait until the kernel consumes the pending yield.
            \note   The switch must be requested with IPlatform::ForceContextSwitch() beforehand.
        */
        __stk_forceinline void BusyWaitWhileYielding() const
        {
            while ((m_state & STATE_YIELD_PENDING) != 0U)
            {
                __stk_relax_cpu();
            }
        }

        /*! \brief  Block further execution of the task's context while in sleeping state.
            \note   The switch must be requested with IPlatform::ForceContextSwitch() beforehand.
        */
        __stk_forceinline void BusyWaitWhileSleeping() const
        {
            while (IsSleeping())
            {
                __stk_relax_cpu();
            }
        }

        /*! \brief  Get pointer to user Stack.
            \return Pointer to the Stack (SP register value and access mode flags).
        */
        Stack *GetUserStackPtr() { return &m_stack; }

        ITask            *m_user;        //!< Bound user task, or \c NULL when slot is free.
        Word              m_stack_start; //!< User task's stack start
        Word              m_stack_end;   //!< User task's stack end
        Stack             m_stack;       //!< Stack descriptor (SP register value + access mode + optional tid).
        volatile uint32_t m_state;       //!< Bitmask of EStateFlags. Written by task thread, read/cleared by kernel tick.
        volatile Timeout  m_time_sleep;  //!< Sleep countdown: negative while sleeping (absolute value = ticks remaining), zero when awake.
        HrtInfo           m_hrt        [ArraySize<TMode, KERNEL_HRT, 1U, 0U>::Value];         //!< HRT metadata. Zero-size (no memory) in non-HRT mode.
        Weight            m_rt_weight  [ArraySize<TStrategy::WEIGHT_API, 1U, 1U, 0U>::Value]; //!< Run-time weight for weighted-round-robin scheduling. Zero-size for unweighted strategies.
        Weight            m_base_weight[ArraySize<TStrategy::WEIGHT_API, 1U, 1U, 0U>::Value]; //!< Base weight: ITask::GetWeight() as sampled by Bind(), or the SetWeight() value. Zero-size for unweighted strategies.
        WaitObject        m_wait_obj   [ArraySize<TMode, KERNEL_SYNC, 1U, 0U>::Value];        //!< Embedded wait object for synchronization. Zero-size (no memory) if KERNEL_SYNC is not set.
        TsInfo            m_ts         [ArraySize<TMode, KERNEL_TIMESLICE, 1U, 0U>::Value];   //!< Time-slice metadata. Zero-size (no memory) if KERNEL_TIMESLICE is not set.
        Kernel           *m_owner      [Kernel::IsTickMaskMode() || IsAmpMode() ? 1U : 0U];   //!< Owning kernel (tick mask, see Wake). Zero-size if the mask is not used.
    #if STK_TZ_SECURE
        TzSecureInfo      m_tz_sec     [Kernel::IsTzSecureMode() ? 1U : 0U];                  //!< TrustZone secure info.
    #endif
    };

    /*! \class KernelService
        \brief Concrete implementation of IKernelService exposed to running tasks.

        Holds the global tick counter (m_ticks, advanced by IncrementTicks() from the tick ISR)
        and a pointer to the owning Kernel. Tasks access this object via
        IKernelService::GetInstance().
    */
    class KernelService final : public IKernelService
    {
        friend class Kernel;

    public:
        TId GetTid() const override
        {
            //return m_kernel->m_platform.GetTid();

            TId result;
            const hw::CallerContext caller = hw::GetCallerContext();

            if (caller.EXC != 0U)
            {
                const TId isr_tid = MakeIsrTid(caller.EXC);
                STK_ASSERT(IsIsrTid(isr_tid));
                result = isr_tid;
            }
            else
            {
                if (m_kernel->IsStarted())
                {
                    result = m_kernel->OnGetTid(caller.SP);
                }
                else
                {
                    result = TID_NONE;
                }
            }

            return result;
        }

        Ticks GetTicks() const override { return hw::ReadVolatile64(&m_ticks); }

        uint32_t GetTickResolution() const override  { return m_kernel->m_platform.GetTickResolution(); }

        void Delay(Timeout ticks) override
        {
            STK_ASSERT(!hw::IsInsideISR());
            STK_ASSERT(m_kernel->IsStarted());
            STK_ASSERT(ticks >= 0);

            if (m_kernel->IsStarted())
            {
                Ticks now = GetTicks();
                const Ticks deadline = now + ticks;
                STK_ASSERT(deadline >= now);

                for (; now < deadline; now = GetTicks())
                {
                    __stk_relax_cpu();
                }
            }
        }

        bool Sleep(Timeout ticks) override
        {
            STK_ASSERT(!hw::IsInsideISR());
            STK_ASSERT(m_kernel->IsStarted());
            STK_ASSERT(ticks >= 0);

            bool result = false;

            if __stk_constexpr_cpp17 (!IsHrtMode())
            {
                if (!m_kernel->IsLocked())
                {
                    return m_kernel->OnTaskSleep(GetCallerSP(), ticks);
                }
                else
                {
                    // contract violation: the lock holder must not give up the CPU (no-op in release), see IKernelService::LockScheduler
                    STK_ASSERT(false);
                }
            }
            else
            {
                // sleeping is not supported in HRT mode, task will sleep according to its periodicity and workload
                STK_ASSERT(false);
            }

            return result;
        }

        bool SleepUntil(Ticks timestamp) override
        {
            STK_ASSERT(!hw::IsInsideISR());
            STK_ASSERT(m_kernel->IsStarted());
            STK_ASSERT(timestamp >= 0);

            bool result = false;

            if __stk_constexpr_cpp17 (!IsHrtMode())
            {
                if (!m_kernel->IsLocked())
                {
                    result = m_kernel->OnTaskSleepUntil(GetCallerSP(), timestamp);
                }
                else
                {
                    // contract violation, see IKernelService::LockScheduler: no-op in release, reported as "did not sleep"
                    STK_ASSERT(false);
                }
            }
            else
            {
                // sleeping is not supported in HRT mode, task will sleep according to its periodicity and workload
                STK_ASSERT(false);
            }

            return result;
        }

        void SleepCancel(TId task_id) override
        {
            if __stk_constexpr_cpp17 (!IsHrtMode())
            {
                m_kernel->CancelTaskWait(GetUserTaskFromTid(task_id));
            }
        }

        void SwitchToNext() override
        {
            STK_ASSERT(!hw::IsInsideISR());

            if (!m_kernel->IsLocked())
            {
                m_kernel->OnTaskSwitch(GetCallerSP());
            }
            else
            {
                // contract violation, see IKernelService::LockScheduler: no-op in release
                STK_ASSERT(false);
            }
        }

        void ExitTask() override
        {
            STK_ASSERT(!hw::IsInsideISR());

            if __stk_constexpr_cpp17 (IsDynamicMode())
            {
                {
                    KernelTask *const self = m_kernel->GetTaskBySP(GetCallerSP());
                    STK_ASSERT(self != nullptr);

                    // avoid race
                    const hw::CriticalSection::ScopedLock cs_;

                    // same path as returning from ITask::Run() (exit trap): marks the task sleeping infinitely and
                    // pending for removal, the kernel removes it on the next tick and calls ITask::OnExit()
                    m_kernel->OnTaskExitImpl(self);

                    // switch to the next task immediately
                    m_kernel->m_platform.ForceContextSwitch(self->GetTid());
                }

                // never come back: the task is not scheduled anymore
                for (;;)
                {
                    __stk_relax_cpu();
                }
            }
            else
            {
                // kernel operating mode must be KERNEL_DYNAMIC for tasks to be able to exit
                STK_KERNEL_PANIC(KERNEL_PANIC_BAD_MODE);
            }
        }

        EWaitResult Wait(ISyncObject *sobj, CriticalSectionSession cs_ses, Timeout ticks) override
        {
            return WaitImpl(sobj, cs_ses, ticks, 0U, 0U);
        }

        EWaitResult WaitEventFlags(ISyncObject *sobj, CriticalSectionSession cs_ses, Timeout ticks, EventFlagsType flags,
            uint32_t options) override
        {
            return WaitImpl(sobj, cs_ses, ticks, flags, options);
        }

        // the only caller of OnTaskWait(), shared by Wait() and WaitEventFlags()
        EWaitResult WaitImpl(ISyncObject *sobj, CriticalSectionSession cs_ses, Timeout ticks, EventFlagsType ef_flags,
            uint32_t ef_options)
        {
            EWaitResult result = WAIT_RESULT_FAIL;

            if __stk_constexpr_cpp17 (IsSyncMode())
            {
                if (!m_kernel->IsLocked())
                {
                    result = m_kernel->OnTaskWait(GetCallerSP(), sobj, cs_ses, ticks, ef_flags, ef_options);
                }
                else
                {
                    // contract violation, see IKernelService::LockScheduler: blocking would never be woken, result stays WAIT_RESULT_FAIL in release
                    STK_ASSERT(false);
                }
            }
            else
            {
                STK_ASSERT(false);
            }

            return result;
        }

        /*! \brief     Advance the timeouts of the waiters of a sync object and wake the ones which have expired.
            \param[in] sobj: Sync object registered in the kernel's tick list.
            \param[in] elapsed_ticks: Ticks since the previous call (always 1 in non-tickless mode).
            \return    \c true if the object still has waiters and needs further ticks, \c false if its wait list is
                       empty (the kernel then unlinks it from the tick list until the next waiter is added).
            \note      The wait list is walked through the final wait object type of this kernel: Tick() and Wake() of
                       every waiter are direct (inlinable) calls. The only virtual call per object is the access to its
                       wait list, no call is made into the sync object itself (see ISyncObject::GetMutableWaitList()).
        */
        bool TickSyncObject(ISyncObject *const sobj, const Timeout elapsed_ticks)
        {
            IWaitObject::ListHeadType &wlist = GetMutableWaitList(sobj);

            // note: critical section
            //
            // Single-core: no critical section needed - this runs from the tick ISR, which cannot be re-entered
            // on the local core.
            //
            // Multi-core: critical section is required because the tick handler on each core may walk the same
            // sync object concurrently, and the walk is not re-entrant.
        #if (STK_ARCH_CPU_COUNT > 1)
            const hw::CriticalSection::ScopedLock cs_;
        #endif

            typename KernelTask::WaitObject *itr =
                detail::DListCast::ListEntryToParent<typename KernelTask::WaitObject>(wlist.GetFirst());

            while (itr != nullptr)
            {
                // read before waking: a woken wait object is unlinked from the list
                typename KernelTask::WaitObject *const next =
                    detail::DListCast::ListEntryToParent<typename KernelTask::WaitObject>(itr->GetNext());

                if (!itr->Tick(elapsed_ticks))
                {
                    itr->Wake(true);
                }

                itr = next;
            }

            return !wlist.IsEmpty();
        }

        //! Wake the task of a wait object, returns true if it shall preempt the running task.
        bool WakeTaskOfWaitObject(typename KernelTask::WaitObject *const obj)
        {
            bool preempt = false;

            KernelTask *const task = obj->GetKernelTaskImpl();

            obj->Wake(false);

            // if task is from this kernel instance, wake it now
            if __stk_constexpr_cpp17 (IsAmpMode())
            {
                // wake this task by its owning kernel
                STK_ASSERT(task->m_owner[0] != nullptr);
                Kernel *const owner = task->m_owner[0];

                // another core can not be preempted from here, its own tick switches to the task
                const bool preempt_owner = owner->WakeTaskNow(task);
                preempt = (preempt_owner && (owner == m_kernel));
            }
            else
            {
                preempt = m_kernel->WakeTaskNow(task);
            }

            return preempt;
        }

        TId Wake(ISyncObject *sobj, bool all) override
        {
            TId result = TID_NONE;

            if __stk_constexpr_cpp17 (IsSyncMode())
            {
                IWaitObject::ListHeadType &wlist = GetMutableWaitList(sobj);
                bool preempt = false;

                if (all)
                {
                    typename KernelTask::WaitObject *obj =
                        detail::DListCast::ListEntryToParent<typename KernelTask::WaitObject>(wlist.GetFirst());

                    while (obj != nullptr)
                    {
                        preempt |= WakeTaskOfWaitObject(obj);

                        obj = detail::DListCast::ListEntryToParent<typename KernelTask::WaitObject>(wlist.GetFirst());
                    }
                }
                else
                {
                    typename KernelTask::WaitObject *obj =
                        detail::DListCast::ListEntryToParent<typename KernelTask::WaitObject>(wlist.GetFirst());

                    if (obj != nullptr)
                    {
                        // the wait order matters only if there is something to choose from
                        if (obj->GetNext() != nullptr)
                        {
                            // direct (non-virtual) call: the selection is compiled for this kernel's strategy and mode
                            obj = static_cast<typename KernelTask::WaitObject *>(SelectWaiter(wlist, sobj->GetWaitOrder()));
                        }

                        // read before waking: the wait object is released by the woken task
                        result = obj->GetTid();

                        preempt = WakeTaskOfWaitObject(obj);
                    }
                }

                // decide once, after all waiters are runnable
                if (preempt)
                {
                    m_kernel->PreemptCurrent(GetCallerSP());
                }
            }
            else
            {
                STK_ASSERT(false);
            }

            return result;
        }

        void WakeSatisfied(ISyncObject *sobj, EventFlagsType flags_word) override
        {
            if __stk_constexpr_cpp17 (IsSyncMode())
            {
                // flags not yet claimed by a waiter woken earlier in this walk
                EventFlagsType avail = flags_word;
                bool preempt = false;

                IWaitObject::ListHeadType &wlist = GetMutableWaitList(sobj);

                // arrival order (FIFO): earlier waiters get the flags first
                typename KernelTask::WaitObject *obj =
                    detail::DListCast::ListEntryToParent<typename KernelTask::WaitObject>(wlist.GetFirst());

                while (obj != nullptr)
                {
                    // read before waking: a woken wait object is unlinked from the list
                    typename KernelTask::WaitObject *const next =
                        detail::DListCast::ListEntryToParent<typename KernelTask::WaitObject>(obj->GetNext());

                    if (obj->IsEventFlagsSatisfied(avail))
                    {
                        // the waiter consumes its flags when it runs: do not wake the ones behind it for the same flags
                        avail = static_cast<EventFlagsType>(avail & ~obj->GetEventFlagsConsumed(avail));

                        preempt |= WakeTaskOfWaitObject(obj);
                    }

                    obj = next;
                }

                if (preempt)
                {
                    m_kernel->PreemptCurrent(GetCallerSP());
                }
            }
            else
            {
                STK_ASSERT(false);
            }
        }

        void WakeDeleted(ISyncObject *sobj) override
        {
            if __stk_constexpr_cpp17 (IsSyncMode())
            {
                ISyncObject::DeleteAll(GetMutableWaitList(sobj));
            }
            else
            {
                STK_ASSERT(false);
            }
        }

        Timeout Suspend() override
        {
            if __stk_constexpr_cpp17 (IsTicklessMode())
            {
                return m_kernel->m_platform.Suspend();
            }
            else
            {
                STK_ASSERT(false);
                return 0;
            }
        }

        void Resume(Timeout elapsed_ticks) override
        {
            if __stk_constexpr_cpp17 (IsTicklessMode())
            {
                return m_kernel->m_platform.Resume(elapsed_ticks);
            }
            else
            {
                STK_ASSERT(false);
            }
        }

        IWaitObject *SelectWaiter(IWaitObject::ListHeadType &wlist, EWaitOrder order) override
        {
            IWaitObject *result = detail::DListCast::ListEntryToParent<IWaitObject>(wlist.GetFirst()); // WAIT_ORDER_FIFO

            // nothing to choose from with 0 or 1 waiter
            if ((result != nullptr) && (result->GetNext() != nullptr))
            {
                const EWaitOrder effective_order =
                    ((order == WAIT_ORDER_AUTO) ? GetDefaultWaitOrder() : order);

                // orders which can not differ from FIFO for this strategy/mode are dropped at compile time:
                // without WEIGHT_API all weights are equal, outside KERNEL_HRT all HRT keys are zero, so a
                // strictly better waiter never exists and the first one (FIFO) is the result
                switch (effective_order)
                {
                case WAIT_ORDER_PRIORITY:
                    if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API)
                    {
                        result = detail::SelectBestWaiter<detail::WaiterKeyWeight, IWaitObject>(wlist);
                    }
                    break;
                case WAIT_ORDER_PRIORITY_PACKED:
                    if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API)
                    {
                        result = detail::SelectBestWaiter<detail::WaiterKeyPackedPriority, IWaitObject>(wlist);
                    }
                    break;
                case WAIT_ORDER_DEADLINE:
                    if __stk_constexpr_cpp17 (IsHrtMode())
                    {
                        result = detail::SelectBestWaiter<detail::WaiterKeyDeadline, IWaitObject>(wlist);
                    }
                    break;
                case WAIT_ORDER_PERIOD:
                    if __stk_constexpr_cpp17 (IsHrtMode())
                    {
                        result = detail::SelectBestWaiter<detail::WaiterKeyPeriod, IWaitObject>(wlist);
                    }
                    break;
                case WAIT_ORDER_DEADLINE_FIXED:
                    if __stk_constexpr_cpp17 (IsHrtMode())
                    {
                        result = detail::SelectBestWaiter<detail::WaiterKeyDeadlineFixed, IWaitObject>(wlist);
                    }
                    break;
                default:
                    break; // WAIT_ORDER_FIFO: the first waiter
                }
            }

            return result;
        }

        Weight GetWeight(TId tid) const override
        {
            Weight result;

            if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API)
            {
                result = m_kernel->OnGetWeight(tid);
            }
            else
            {
                // all tasks have the same weight, skip the task lookup
                STK_UNUSED(tid);

                result = DEFAULT_WEIGHT;
            }

            return result;
        }

        bool InheritWeight(TId tid, TId donor_tid) override
        {
            bool inherited;

            if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API && TStrategy::PRIORITY_INHERITANCE_API)
            {
                KernelTask *const task = m_kernel->ResolveBoostTarget(tid);

                // effective weight of the donor: honors SetWeight() and the donor's own inherited boost
                inherited = ((task != nullptr) && m_kernel->OnInheritWeight(task, m_kernel->OnGetWeight(donor_tid)));
            }
            else
            {
                inherited = false;
            }

            return inherited;
        }

        bool InheritWeight(TId tid, const ISyncObject *sobj) override
        {
            bool inherited;

            if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API && TStrategy::PRIORITY_INHERITANCE_API)
            {
                KernelTask *const task = m_kernel->ResolveBoostTarget(tid);

                // the highest weight of the remaining waiters if it is higher than the effective weight of the
                // inheriting task (NO_WEIGHT otherwise, which is ignored)
                inherited = ((task != nullptr) &&
                    m_kernel->OnInheritWeight(task, Kernel::FindWaiterWeightHigherThan(sobj, task->GetWeight())));
            }
            else
            {
                inherited = false;
            }

            return inherited;
        }

        void RestoreWeight(TId tid, ISyncObject *sobj) override
        {
            if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API && TStrategy::PRIORITY_INHERITANCE_API)
            {
                m_kernel->OnRestoreWeight(tid, sobj);
            }
        }

        Weight SetWeight(TId tid, Weight weight) override
        {
            Weight result;

            if __stk_constexpr_cpp17 (TStrategy::WEIGHT_API && IsSetWeightAllowed())
            {
                // critical section: avoid race with OnTick

                const hw::CriticalSection::ScopedLock cs_;

                result = m_kernel->OnSetWeight(tid, weight);
            }
            else
            {
                // strategy must handle OnTaskWeightChange() events
                STK_UNUSED(tid);
                STK_UNUSED(weight);
                STK_ASSERT(false);

                result = NO_WEIGHT;
            }

            return result;
        }

        Timeout SetTimeSlice(TId tid, Timeout ticks) override
        {
            Timeout result;

            if __stk_constexpr_cpp17 (IsTimesliceMode())
            {
                // critical section: avoid race with OnTick

                const hw::CriticalSection::ScopedLock cs_;

                result = m_kernel->OnSetTimeSlice(tid, ticks);
            }
            else
            {
                STK_UNUSED(tid);
                STK_UNUSED(ticks);
                STK_ASSERT(false);

                result = NO_TIME_SLICE;
            }

            return result;
        }

        /*! \brief  Disable task switching (CMSIS-RTOS2 osKernelLock equivalent).
            \return Previous lock state, or LOCK_FAIL / LOCK_FAIL_ISR.
            \see    IKernel::SetSchedulerLock
        */
        ELockResult LockScheduler() override
        {
            return m_kernel->SetSchedulerLockImpl(hw::GetCallerContext(), true);
        }

        /*! \brief  Enable task switching (CMSIS-RTOS2 osKernelUnlock equivalent).
            \return Previous lock state, or LOCK_FAIL / LOCK_FAIL_ISR.
            \see    IKernel::SetSchedulerLock
        */
        ELockResult UnlockScheduler() override
        {
            return m_kernel->SetSchedulerLockImpl(hw::GetCallerContext(), false);
        }

        /*! \brief     Set the lock state (CMSIS-RTOS2 osKernelRestoreLock equivalent).
            \param[in] locked: \c true to lock, \c false to unlock.
            \return    New lock state, or LOCK_FAIL / LOCK_FAIL_ISR.
            \see       IKernel::SetSchedulerLock
        */
        ELockResult RestoreSchedulerLock(bool locked) override
        {
            ELockResult result = m_kernel->SetSchedulerLockImpl(hw::GetCallerContext(), locked);

            // SetSchedulerLock() reports the previous state, RestoreSchedulerLock() reports the new one
            if (result >= LOCK_WAS_UNLOCKED)
            {
                result = (locked ? LOCK_WAS_LOCKED : LOCK_WAS_UNLOCKED);
            }

            return result;
        }

    private:
        /*! \brief Construct an uninitialized service instance (m_kernel = null, m_ticks = 0).
            \note  Fully initialized by Initialize(). Private; constructed only as a member of Kernel.
        */
        constexpr KernelService() : m_kernel(nullptr), m_ticks(0)
        {}

        /*! \brief Destructor.
            \note  MISRA deviation: [STK-DEV-005] Rule 10-3-2.
        */
        STK_VIRT_DTOR ~KernelService() = default;

        /*! \brief     Bind this service to its kernel.
            \param[in] kernel: Kernel instance.
        */
        void Initialize(Kernel *kernel)
        {
            m_kernel = kernel;
        }

        /*! \brief     Increment counter by value.
            \param[in] advance: Number of ticks to add to the counter.
        */
        __stk_forceinline void IncrementTicks(Ticks advance)
        {
            // using WriteVolatile64() to guarantee correct lockless reading order by ReadVolatile64
            hw::WriteVolatile64(&m_ticks, m_ticks + advance);
        }

        /*! \brief     Get caller's Stack Pointer (SP).
            \note      Valid for a Thread process only.
            \return    Current value of the Stack Pointer (SP) of the calling process.
        */
        static __stk_forceinline Word GetCallerSP()
        {
            return hw::GetCallerContext().SP;
        }

        Kernel        *m_kernel; //!< Pointer to the Kernel.
        volatile Ticks m_ticks;  //!< Global tick counter. Written via hw::WriteVolatile64() by IncrementTick() (ISR context); read via hw::ReadVolatile64() by GetTicks() (task context) for a lock-free consistent 64-bit read on 32-bit CPUs.
    };

public:
    /*! \brief Maximum number of concurrently registered tasks. Fixed at compile time and must be > 0
               (compile-time assertion). AddTask() fails with ADD_FAIL_POOL_FULL when all slots are busy.
    */
    static constexpr size_t TASKS_MAX = TSize;

    /*! \brief Construct the kernel with all storage zero-initialized and m_kstate set to
               KSTATE_INACTIVE (indicating uninitialized state; advanced to
               KSTATE_READY by Initialize()).
        \note  In debug builds also verifies that TPlatform derives from IPlatform and TStrategy
               from ITaskSwitchStrategy.
        \note  If TMode includes KERNEL_TICKLESS, a compile-time assertion fires unless
               STK_TICKLESS_IDLE is defined to 1 in stk_config.h.
    */
    constexpr Kernel() : m_platform(), m_strategy(), m_task_now(nullptr), m_task_storage(), m_sleep_trap(),
        m_exit_trap(), m_fsm_state(FSM_STATE_NONE), m_kstate(KSTATE_INACTIVE), m_tick_mask(0U)
    {}

    /*! \brief Destructor.
        \note  MISRA deviation: [STK-DEV-005] Rule 10-3-2.
    */
    STK_VIRT_DTOR ~Kernel() = default;

    /*! \brief     Initialize kernel.
        \param[in] resolution_us: Resolution of the system tick (SysTick) timer in microseconds.
                   Defaults to PERIODICITY_DEFAULT (1000 µs = 1 ms).
        \note      Must be called before AddTask() and Start().
        \note      If running on an STM32 device with HAL driver or on QEMU, do not change the default
                   resolution (PERIODICITY_DEFAULT). STM32's HAL expects 1 millisecond resolution and
                   QEMU does not have enough resolution on Windows to operate correctly at sub-millisecond resolution.
        \note      Kernel must be in \a KSTATE_INACTIVE state.
    */
    __stk_attr_noinline void Initialize(uint32_t resolution_us = PERIODICITY_DEFAULT) override
    {
        STK_ASSERT(resolution_us != 0);
        STK_ASSERT(resolution_us <= PERIODICITY_MAX);
        STK_ASSERT(!IsInitialized());

    #ifdef _DEBUG
        // TPlatform must inherit IPlatform
        IPlatform *platform = &m_platform;
        STK_UNUSED(platform);

        // TStrategy must inherit ITaskSwitchStrategy
        ITaskSwitchStrategy *strategy = &m_strategy;
        STK_UNUSED(strategy);
    #endif

    #if !STK_TICKLESS_IDLE
        STK_STATIC_ASSERT_DESC((!HasMode(TMode, KERNEL_TICKLESS)),
            "STK_TICKLESS_IDLE must be defined to 1 for KERNEL_TICKLESS");
    #endif

        // reinitialize key state variables
        m_task_now  = nullptr;
        m_fsm_state = FSM_STATE_NONE;
        m_tick_mask = 0U;

        // exit trap is required only for KERNEL_DYNAMIC mode
        Stack *exit_trap;
        if __stk_constexpr_cpp17 (IsDynamicMode())
        {
            exit_trap = &m_exit_trap[0].stack;
        }
        else
        {
            exit_trap = nullptr;
        }

        m_service.Initialize(this);
        m_platform.Initialize(this, &m_service, resolution_us, exit_trap);

        // now ready to Start()
        m_kstate = KSTATE_READY;
    }

    /*! \brief     Register task for a soft real-time (SRT) scheduling.
        \param[in] user_task: User task to add. Must not already be registered. Must not be \c nullptr.
        \return    See EAddResult. The kernel is not changed if the result is not ADD_OK.
        \note      Allocates a free KernelTask slot and adds the task to the strategy inside a critical section.
                   After Start() (KERNEL_DYNAMIC only) the task is scheduled from the next tick.
        \note      ISR-safe, with the restrictions listed in IKernel::AddTask.
        \warning   KERNEL_DYNAMIC: a failure is only returned, never asserted, the caller must handle it.
                   Other modes: a failure asserts (KERNEL_HRT: always, use the HRT overload instead), in a
                   release build it is not reported and the task is not added.
        \warning   The task and stack collision check is always performed, also in a release build.
        \see       IKernel::AddTask
    */
    __stk_attr_noinline EAddResult AddTask(ITask *user_task) override
    {
        EAddResult result = ADD_FAIL_INVALID;

        if __stk_constexpr_cpp17 (!IsHrtMode())
        {
            if (user_task != nullptr)
            {
                // critical section: avoid race with OnTick (and with a scheduler exit/restart when called from an ISR),
                // the kernel state is checked inside of it
                const hw::CriticalSection::ScopedLock cs_;

                bool allow_addition = false;
                if (IsInitialized())
                {
                    const bool dynamic_mode = IsDynamicMode();
                    const bool started      = IsStarted();

                    allow_addition = (dynamic_mode || !started);
                }

                // after Start() only KERNEL_DYNAMIC may add tasks
                if (allow_addition)
                {
                    KernelTask *const task = TryAllocateNewTask(user_task, result);
                    if (task != nullptr)
                    {
                        AddKernelTask(task);
                    }
                }
            }
        }

        // KERNEL_DYNAMIC: the result is for the caller to handle (a task can be added at runtime and a failure
        // is a legit condition, e.g. the pool is full), otherwise this is an application design failure
        if __stk_constexpr_cpp17 (IsStaticMode() || IsHrtMode())
        {
            STK_ASSERT(result == ADD_OK);
        }

        return result;
    }

    /*! \brief     Register a task for hard real-time (HRT) scheduling.
        \param[in] user_task:  User task to add. Must not already be registered. Must not be \c nullptr.
        \param[in] periodicity_tc: Activation period in ticks. Must be > 0 and < INT32_MAX.
        \param[in] deadline_tc: Maximum allowed active duration in ticks. Must be > 0 and < INT32_MAX.
        \param[in] start_delay_tc: Initial sleep delay in ticks before the first activation. 0 means activate immediately.
        \return    See EAddResult. The kernel is not changed if the result is not ADD_OK.
                   ADD_FAIL_INVALID is returned for a null task, an uninitialized kernel, a started kernel,
                   invalid timing parameters or a call outside KERNEL_HRT mode.
        \warning   Tasks must be added before the scheduler is started (before Start()). Adding an HRT task
                   after Start() is not supported, not even from an ISR: the HRT schedule is built from the
                   complete task set and is not recomputed at runtime.
        \warning   KERNEL_DYNAMIC: a failure is only returned, never asserted, the caller must handle it.
                   KERNEL_STATIC: a failure asserts (application design failure). In a release build such
                   a failure is not reported by an assertion, check the result, the task is not added.
        \warning   Asserts if called outside KERNEL_HRT mode (use the SRT overload instead).
        \warning   The task and stack collision check is always performed, also in a release build.
    */
    __stk_attr_noinline EAddResult AddTask(ITask *user_task, Timeout periodicity_tc, Timeout deadline_tc,
        Timeout start_delay_tc) override
    {
        EAddResult result = ADD_FAIL_INVALID;

        if __stk_constexpr_cpp17 (IsHrtMode())
        {
            // validate timing parameters up front so that the kernel stays unchanged on failure
            const bool params_valid = (periodicity_tc > 0) && (periodicity_tc < INT32_MAX) &&
                                      (deadline_tc > 0)    && (deadline_tc < INT32_MAX) &&
                                      (start_delay_tc >= 0);

            if ((user_task != nullptr) && params_valid)
            {
                // critical section: the kernel state is checked inside of it
                const hw::CriticalSection::ScopedLock cs_;

                // HRT schedule is built from the complete task set: only before Start()
                if (IsInitialized() && !IsStarted())
                {
                    KernelTask *const task = TryAllocateNewTask(user_task, result);
                    if (task != nullptr)
                    {
                        task->HrtInit(periodicity_tc, deadline_tc, start_delay_tc);

                        AddKernelTask(task);
                    }
                }
            }
        }
        else
        {
            STK_ASSERT(false);
        }

        // KERNEL_DYNAMIC: the result is for the caller to handle, otherwise this is an application design failure
        if __stk_constexpr_cpp17 (IsStaticMode())
        {
            STK_ASSERT(result == ADD_OK);
        }

        return result;
    }

    /*! \brief     Remove a previously added task from the kernel when it is not started.
        \param[in] user_task: User task to remove. Must not be \c nullptr.
        \note      Only valid before Start() (i.e. while the kernel is not running).
                   To remove tasks after Start() the task should return from its Run function
                   (in KERNEL_DYNAMIC mode the slot is freed automatically on the next tick).
        \warning   KERNEL_DYNAMIC mode only. Asserts if the kernel is not KERNEL_DYNAMIC or if called after Start().
    */
    __stk_attr_noinline void RemoveTask(ITask *user_task) override
    {
        if __stk_constexpr_cpp17 (IsDynamicMode())
        {
            STK_ASSERT(user_task != nullptr);
            STK_ASSERT(!IsStarted());

            KernelTask *const task = FindTaskByUserTask(user_task);
            if (task != nullptr)
            {
                RemoveTask(task);
            }
        }
        else
        {
            // kernel operating mode must be KERNEL_DYNAMIC for tasks to be able to be removed
            STK_ASSERT(false);
        }
    }

    /*! \brief     Schedule task removal from scheduling (exit).
        \param[in] user_task: User task to remove. Must not be \c nullptr.
        \note      The slot is released on a following tick, after ITask::OnExit() has been called.
        \warning   KERNEL_DYNAMIC mode only. Asserts if the kernel is not KERNEL_DYNAMIC or if called
                   before Start() (use RemoveTask() then).
    */
    __stk_attr_noinline void ScheduleTaskRemoval(ITask *user_task) override
    {
        if __stk_constexpr_cpp17 (IsDynamicMode())
        {
            STK_ASSERT(user_task != nullptr);
            STK_ASSERT(IsStarted());

            // critical section: avoid race with OnTick

            const hw::CriticalSection::ScopedLock cs_;

            KernelTask *const task = FindTaskByUserTask(user_task);
            if (task != nullptr)
            {
                task->ScheduleRemoval(this);
            }
        }
        else
        {
            // kernel operating mode must be KERNEL_DYNAMIC for tasks to be able to be removed
            STK_ASSERT(false);
        }
    }

    using IKernel::SuspendTask; // keep the legacy SuspendTask(ITask *, bool &) overload visible

    /*! \brief      Suspend task.
        \param[in]  user_task: Pointer to the user task to suspend.
        \return     SUSPEND_DONE if the task was runnable and is suspended now; SUSPEND_DEFERRED if the
                    task is sleeping or blocked on a sync object (the suspension is applied when the
                    sleep/wait ends, the wait result is preserved); SUSPEND_ALREADY if the task is already
                    suspended or has a deferred suspension; SUSPEND_FAIL if the task is unknown or exiting.
        \note       ISR-safe. From an ISR the interrupted task is switched out by the next tick:
                    a forced context switch (SVC) is not legal in handler mode and is not requested.
        \note       hw::CriticalSection must not be active otherwise a deadlock will
                    happen if task is suspending self.
        \warning    A task which holds the kernel lock (see IKernelService::LockScheduler) must not suspend itself: asserts in debug
                    builds, in release builds does nothing and returns SUSPEND_FAIL.
    */
    ESuspendResult SuspendTask(ITask *user_task) override
    {
        STK_ASSERT(user_task != nullptr);

        ESuspendResult result = SUSPEND_FAIL;
        KernelTask *self_task = nullptr;

        const bool in_isr = hw::IsInsideISR();

        // critical section: avoid race with OnTick
        {
            const hw::CriticalSection::ScopedLock cs_;

            KernelTask *const task = FindTaskByUserTask(user_task);

            if ((task != nullptr) && !task->IsPendingRemoval())
            {
                if ((task->m_state & (KernelTask::STATE_SUSPENDED | KernelTask::STATE_SUSPEND_PENDING)) != 0U)
                {
                    // nesting not supported
                    result = SUSPEND_ALREADY;
                }
                else if (task->IsSleeping())
                {
                    // sleeping or blocked on a sync object: do not overwrite m_time_sleep (that would
                    // corrupt the original sleep state and interfere with WaitObject::Tick()), only
                    // record the request: UpdateTaskState() turns it into a real suspension when the
                    // sleep/wait ends, with the wait result preserved
                    task->m_state |= KernelTask::STATE_SUSPEND_PENDING;
                    result = SUSPEND_DEFERRED;
                }
                else
                {
                    const bool locked = IsLocked();

                    if (locked && (task == m_task_now))
                    {
                        // contract violation: the lock holder must not give up the CPU (no-op in release), see IKernelService::LockScheduler
                        STK_ASSERT(false);
                    }
                    else
                    {
                        SleepTask(task, WAIT_INFINITE);

                        // set state
                        task->m_state |= KernelTask::STATE_SUSPENDED;
                        result = SUSPEND_DONE;

                        if (task == m_task_now)
                        {
                            // trace blocked via Suspend
                        #if STK_SEGGER_SYSVIEW
                            SEGGER_SYSVIEW_OnTaskStopReady(task->GetUserStackPtr()->tid.Value, TRACE_EVENT_SUSPEND);
                        #endif

                            // suspending self (task context): keep the pointer as m_task_now may change as soon
                            // as the critical section is released; from an ISR m_task_now is the interrupted
                            // task, it is switched out by the next tick and nobody must spin here
                            if (!in_isr)
                            {
                                self_task = task;

                                // switch to the next task after leaving the critical section
                                m_platform.ForceContextSwitch(task->GetTid());
                            }
                        }
                        else if (IsStarted() && ((task->m_state & KernelTask::STATE_SLEEP_PENDING) != 0U))
                        {
                            // not the scheduled task: report the sleep to the strategy right away, otherwise a
                            // forced context switch could still pick it from GetNext() (see ScheduleRemoval)
                            ProcessTaskPendingSleep(task);
                        }
                        else
                        {
                            // noop
                        }
                    }
                }
            }
        }

        // note: we do not spin long here, kernel has already switched this task from scheduling or will switch
        // it out from scheduling on the next tick
        if (self_task != nullptr)
        {
            self_task->BusyWaitWhileSleeping();
        }

        return result;
    }

    /*! \brief     Resume task.
        \param[in] user_task: Pointer to the user task to resume.
        \return    RESUME_DONE if a suspended task was resumed; RESUME_LIFTED if a deferred suspension was
                   cancelled before it took effect; RESUME_NOT_SUSPENDED if the task was not suspended;
                   RESUME_FAIL if the task is unknown or exiting.
        \note      ISR-safe.
        \note      A task blocked in OnTaskWait() on a sync object is not woken by this call unless it is
                   suspended: use CancelTaskWait() to interrupt such a wait.
    */
    EResumeResult ResumeTask(ITask *user_task) override
    {
        STK_ASSERT(user_task != nullptr);

        EResumeResult result = RESUME_FAIL;

        // critical section: avoid race with OnTick

        const hw::CriticalSection::ScopedLock cs_;

        KernelTask *const task = FindTaskByUserTask(user_task);

        if ((task != nullptr) && !task->IsPendingRemoval())
        {
            if ((task->m_state & KernelTask::STATE_SUSPENDED) != 0U)
            {
                // clear state
                task->m_state &= ~KernelTask::STATE_SUSPENDED;

                // wake up
                if (task->IsSleeping())
                {
                    task->Wake();
                }

                result = RESUME_DONE;
            }
            else if ((task->m_state & KernelTask::STATE_SUSPEND_PENDING) != 0U)
            {
                // suspension was not applied yet: simply withdraw it
                task->m_state &= ~KernelTask::STATE_SUSPEND_PENDING;
                result = RESUME_LIFTED;
            }
            else
            {
                result = RESUME_NOT_SUSPENDED;
            }
        }

        return result;
    }

    /*! \brief     Cancel task's in-progress wait on a synchronization object.
        \param[in] user_task: Pointer to the user task whose wait should be cancelled.
    */
    void CancelTaskWait(ITask *user_task) override
    {
        STK_ASSERT(user_task != nullptr);

        // critical section: avoid race with OnTick, including task pending removal
        const hw::CriticalSection::ScopedLock cs_;

        KernelTask *const task = FindTaskByUserTask(user_task);

        // a suspended task must stay suspended: waking it would silently break SuspendTask()
        // (a deferred suspension, STATE_SUSPEND_PENDING, does not block the cancellation: the wait
        // ends with WAIT_RESULT_CANCELED and the task is parked afterwards by UpdateTaskState())
        if (task != nullptr)
        {
            // an exiting task sleeps until its removal, waking it would keep it in the kernel forever
            if (!task->IsPendingRemoval())
            {
                bool canceled_wait = false;

                if __stk_constexpr_cpp17 (IsSyncMode())
                {
                    // a task blocked in OnTaskWait() also counts as sleeping (ScheduleSleep(WAIT_INFINITE)), but
                    // its WaitObject is still linked into the sync object's wait list: waking only the task
                    // would leave a stale entry behind (later signaled or ticked as a timeout while the task is
                    // not waiting), so cancel the wait itself, this unlinks it, records WAIT_RESULT_CANCELED
                    // and wakes the task
                    canceled_wait = task->m_wait_obj[0].CancelIfWaiting();
                }

                if (!canceled_wait && task->IsSleeping() &&
                    ((task->m_state & KernelTask::STATE_SUSPENDED) == 0U))
                {
                    task->Wake();
                }
            }
        }
    }

    /*! \brief      Get a snapshot of the kernel-side state of a task.
        \param[in]  user_task: Pointer to the user task to query. Must not be \c nullptr.
        \param[out] info: Receives the snapshot. Written only if the function returns \c true.
        \return     \c true on success, \c false if \a user_task is \c nullptr or the kernel is built without
                    KERNEL_TELEMETRY (\a info is left unchanged). See IKernel::GetTaskState().
        \note       The order of the checks matters: SuspendTask() and OnTaskWait() both put the task to an
                    infinite sleep (ScheduleSleep), so IsSleeping() is also true for suspended and blocked tasks.
        \note       KERNEL_TELEMETRY mode only.
    */
    bool GetTaskState(ITask *user_task, TaskStateInfo &info) const override
    {
        bool result;

        if (IsTelemetryMode())
        {
            if (user_task != nullptr)
            {
                info.state     = TASK_STATE_REMOVED;
                info.wait_obj  = nullptr;
                info.remaining = WAIT_INFINITE;

                // critical section: consistent view against OnTick
                const hw::CriticalSection::ScopedLock cs_;

                const KernelTask *const task = FindTaskByUserTask(user_task);
                if (task != nullptr)
                {
                    bool resolved = false;

                    if ((task->m_state & KernelTask::STATE_REMOVE_PENDING) != 0U)
                    {
                        info.state = TASK_STATE_EXITING;
                        resolved   = true;
                    }
                    else if ((task->m_state & KernelTask::STATE_SUSPENDED) != 0U)
                    {
                        info.state = TASK_STATE_SUSPENDED;
                        resolved   = true;
                    }
                    else
                    {
                        if __stk_constexpr_cpp17 (IsSyncMode())
                        {
                            const typename KernelTask::WaitObject &wait_obj = task->m_wait_obj[0];

                            if (wait_obj.IsWaiting())
                            {
                                info.state     = TASK_STATE_WAITING;
                                info.wait_obj  = wait_obj.m_sync_obj;
                                info.remaining = wait_obj.m_time_wait;
                                resolved       = true;
                            }
                        }
                    }

                    if (!resolved)
                    {
                        const Timeout time_sleep = task->m_time_sleep;

                        if (KernelTask::IsSleeping(time_sleep))
                        {
                            info.state     = TASK_STATE_SLEEPING;
                            info.remaining = -time_sleep; // -(-WAIT_INFINITE) == WAIT_INFINITE for an infinite sleep
                        }
                        else
                        {
                            info.state = TASK_STATE_READY;
                        }
                    }
                }

                result = true;
            }
            else
            {
                result = false;
            }
        }
        else
        {
            result = false;
        }

        return result;
    }

    /*! \brief     Enumerate kernel tasks.
        \param[in] tasks: Reference to the ArrayView of IKernelTask pointers.
        \return    Number of tasks in the array.
    */
   size_t EnumerateKernelTasks(ArrayView<IKernelTask *> tasks) override
   {
       size_t count = 0U;
       const size_t limit = Min(tasks.GetSize(), TASKS_MAX);

       // critical section: avoid race with OnTick
       {
           const hw::CriticalSection::ScopedLock cs_;

           for (size_t i = 0U; i < limit; ++i)
           {
               KernelTask &task = m_task_storage[i];
               if (task.IsBusy())
               {
                    tasks[count++] = &task;
               }
           }
       }

       return count;
   }

    /*! \brief     Enumerate user tasks.
        \param[in] user_tasks: Reference to the ArrayView of ITask pointers.
        \return    Number of tasks in the array.
    */
    size_t EnumerateTasks(ArrayView<ITask *> user_tasks) override
    {
        size_t count = 0U;
        const size_t limit = Min(user_tasks.GetSize(), TASKS_MAX);

        // critical section: avoid race with OnTick
        {
            const hw::CriticalSection::ScopedLock cs_;

            for (size_t i = 0U; i < limit; ++i)
            {
                KernelTask &task = m_task_storage[i];
                if (task.IsBusy())
                {
                    user_tasks[count++] = task.GetUserTask();
                }
            }
        }

        return count;
    }

    /*! \brief     Lock or unlock task switching.
        \param[in] caller_ctx: Caller hw context.
        \param[in] lock: \c true to lock, \c false to unlock.
        \return    Previous lock state, or LOCK_FAIL / LOCK_FAIL_ISR.
        \see       IKernel::SetSchedulerLock for the contract of the lock holder
    */
    ELockResult SetSchedulerLockImpl(const hw::CallerContext caller_ctx, bool lock)
    {
        ELockResult result;

        if __stk_constexpr_cpp17 (!IsHrtMode())
        {
            if (caller_ctx.EXC != 0U)
            {
                result = LOCK_FAIL_ISR;
            }
            else
            {
                // critical section: avoid race with OnTick and the forced context switch path
                const hw::CriticalSection::ScopedLock cs_;

                const EKernelState kstate = m_kstate;
                if ((kstate == KSTATE_RUNNING) || (kstate == KSTATE_LOCKED))
                {
                    // contract violation: locking while a switch is pended by PreemptCurrent() would give the
                    // lock to the task which is switched in, see IKernelService::LockScheduler
                    const KernelTask *const caller = GetTaskBySP(caller_ctx.SP);
                    STK_ASSERT(!lock || (caller == nullptr) || (caller == m_task_now));
                    STK_UNUSED(caller);

                    result   = ((kstate == KSTATE_LOCKED) ? LOCK_WAS_LOCKED : LOCK_WAS_UNLOCKED);
                    m_kstate = (lock ? KSTATE_LOCKED : KSTATE_RUNNING);
                }
                else
                {
                    result = LOCK_FAIL;
                }
            }
        }
        else
        {
            result = LOCK_FAIL;
        }

        return result;
    }

    /*! \brief     Start the scheduler. This call does not return until all tasks have exited
                   (KERNEL_DYNAMIC mode) or indefinitely (KERNEL_STATIC mode).
        \note      Re-initializes trap stacks on every call so Start() can be called again
                   after a previous scheduling session ended.
        \note      If STK_SEGGER_SYSVIEW is enabled, starts tracing and registers all pre-added tasks.
        \warning   At least one task must have been added via AddTask() before calling Start().
                   Asserts if called before Initialize().
    */
    __stk_attr_noinline void Start() override
    {
        STK_ASSERT(IsInitialized());

         // stacks of the traps must be re-initilized on every subsequent Start
        InitTraps();

        // start tracing
    #if STK_SEGGER_SYSVIEW
        SEGGER_SYSVIEW_Start();
        for (size_t i = 0U; i < TASKS_MAX; ++i)
        {
            KernelTask *task = &m_task_storage[i];
            if (task->IsBusy())
            {
                SendTaskTraceInfo(task);
            }
        }
    #endif

        m_platform.Start();
    }

    /*! \brief  Check whether scheduler is currently running.
        \return \c true if Start() has been called and the first task switch has occurred
                (m_task_now != nullptr), \c false before Start() or after all tasks exit.
    */
    bool IsStarted() const
    {
        return (m_task_now != nullptr);
    }

    /*! \brief  Get platform driver instance owned by this kernel.
        \return Pointer to the internal TPlatform cast to IPlatform*.
    */
    IPlatform *GetPlatform() override { return &m_platform; }

    /*! \brief  Get task-switching strategy instance owned by this kernel.
        \return Pointer to the internal TStrategy (covariant to the ITaskSwitchStrategy* of IKernel): the concrete
                strategy type gives access to all of its (non-virtual) functions, e.g. GetNext<IKernelTask>().
    */
    TStrategy *GetSwitchStrategy() override { return &m_strategy; }

    /*! \brief  Get kernel state.
    */
    EKernelState GetState() const override { return m_kstate; }

    /*! \brief     Get the wait order which suits the kernel mode and the scheduling strategy in use.
        \return    Never WAIT_ORDER_AUTO. The order declared by the strategy itself is used (the optional
                   \c WAIT_ORDER_HINT constant of its EConfig enum, see ITaskSwitchStrategy), because only the
                   strategy knows what "urgent" means for it: e.g. WAIT_ORDER_PRIORITY for fixed priority,
                   WAIT_ORDER_DEADLINE for EDF, WAIT_ORDER_PERIOD / WAIT_ORDER_DEADLINE_FIXED for rate- /
                   deadline-monotonic, WAIT_ORDER_FIFO for round-robin strategies.
                   A strategy without the hint (e.g. user-defined) is classified by the kernel mode and the
                   strategy capabilities:
                   - WAIT_ORDER_DEADLINE in KERNEL_HRT mode (urgency is the remaining deadline),
                   - WAIT_ORDER_PRIORITY for strategies with WEIGHT_API and PRIORITY_INHERITANCE_API
                     (weights are priorities there),
                   - WAIT_ORDER_FIFO otherwise (e.g. weights are CPU shares in weighted round-robin).
        \note      Resolved at compile time from the kernel's TMode and TStrategy::EConfig.
        \note      ISR-safe.
        \see       EWaitOrder, STK_SYNC_WAIT_ORDER_DEFAULT
    */
    static constexpr EWaitOrder GetDefaultWaitOrder()
    {
        // single return statement: required for a constexpr function in C++11
        return
            // the strategy knows best what "urgent" means for it: use the order it declares (WAIT_ORDER_HINT)
            (detail::StrategyWaitOrderHint<TStrategy>::Get() != WAIT_ORDER_AUTO) ? detail::StrategyWaitOrderHint<TStrategy>::Get() :
            // the strategy declares no hint (e.g. user-defined), derive the order from the mode and capabilities:
            // urgency is the remaining deadline (weighted strategies are not supported in HRT mode)
            IsHrtMode() ? WAIT_ORDER_DEADLINE :
            // weights are priorities (inheritance needs them to be), unlike weighted round-robin
            // where a weight is a CPU share and says nothing about urgency
            ((TStrategy::WEIGHT_API != 0) && (TStrategy::PRIORITY_INHERITANCE_API != 0)) ? WAIT_ORDER_PRIORITY :
            // arrival order (fair)
            WAIT_ORDER_FIFO;
    }

    // Used by tests only, not Public API:
#ifdef _STK_UNDER_TEST
    void ScheduleSleepOnActiveTask(Timeout ticks)
    {
        SleepTask(m_task_now, ticks);
    }
    void WakeActiveTask()
    {
        m_task_now->Wake();
    }
#endif

protected:
    /*! \enum  EFsmState
        \brief Finite-state machine (FSM) state. Encodes what the kernel is currently doing
               between two consecutive tick events.
    */
    enum EFsmState : int8_t
    {
        FSM_STATE_NONE      = -1, //!< Sentinel / uninitialized value. Set by the constructor, replaced by FSM_STATE_SWITCHING on the first tick.
        FSM_STATE_SWITCHING,      //!< Normal operation: switching between runnable tasks each tick.
        FSM_STATE_SLEEPING,       //!< All tasks are sleeping, the sleep trap is executing (CPU in low-power state).
        FSM_STATE_WAKING,         //!< At least one task woke up, transitioning from sleep trap back to a user task.
        FSM_STATE_EXITING,        //!< All tasks exited (KERNEL_DYNAMIC only), executing the exit trap to return from Start().
        FSM_STATE_MAX             //!< Sentinel: number of valid states (used to size the FSM table), denotes uninitialized state
    };

    /*! \enum  EFsmEvent
        \brief Finite-state machine (FSM) event. Computed by FetchNextEvent() each tick based
               on strategy output and current kernel state.
    */
    enum EFsmEvent : int8_t
    {
        FSM_EVENT_SWITCH = 0, //!< Strategy returned a runnable task, perform a context switch.
        FSM_EVENT_SLEEP,      //!< No runnable tasks, enter sleep trap.
        FSM_EVENT_WAKE,       //!< A task became runnable while the kernel was sleeping, wake from sleep trap.
        FSM_EVENT_EXIT,       //!< No tasks remain (KERNEL_DYNAMIC), exit scheduling and return from Start().
        FSM_EVENT_MAX         //!< Sentinel: number of valid events (used to size the FSM table).
    };

    /*! \brief Sleep time (ticks) of a legacy yield, i.e. a yield that is not handled by the strategy.

        The yielding task is excluded from scheduling by the entry tick (which delivers OnTaskSleep() without
        advancing the sleep timer) and is woken by the following tick.
    */
    static constexpr Timeout YIELD_TICKS = 1;

    /*! \brief  Check whether task switching is disabled with Lock().
        \note   While locked the lock holder is the only task which can run (task context).
    */
    bool IsLocked() const { return (m_kstate == KSTATE_LOCKED); }

    /*! \brief     Check if FSM state is valid.
    */
    static __stk_forceinline bool IsValidFsmState(EFsmState state)
    {
        return ((state > FSM_STATE_NONE) && (state < FSM_STATE_MAX));
    }

    /*! \brief     Initialize stack of the traps.
    */
    __stk_attr_noinline void InitTraps()
    {
        // init stack for a Sleep trap
        {
            SleepTrapStack &sleep = m_sleep_trap[0];

            SleepTrapStackMemory wrapper(&sleep.memory);
            sleep.stack.access_mode = ACCESS_PRIVILEGED;
        #if STK_STACK_NEEDS_TASK_ID
            sleep.stack.tid = SYS_TASK_ID_SLEEP;
        #endif

            STK_UNUSED(m_platform.InitStack(STACK_SLEEP_TRAP, &sleep.stack, &wrapper, nullptr));
        }

        // init stack for an Exit trap
        if __stk_constexpr_cpp17 (IsDynamicMode())
        {
            ExitTrapStack &exit = m_exit_trap[0];

            ExitTrapStackMemory wrapper(&exit.memory);
            exit.stack.access_mode = ACCESS_PRIVILEGED;
        #if STK_STACK_NEEDS_TASK_ID
            exit.stack.tid = SYS_TASK_ID_EXIT;
        #endif

            STK_UNUSED(m_platform.InitStack(STACK_EXIT_TRAP, &exit.stack, &wrapper, nullptr));
        }
    }

    /*! \brief     Allocate new instance of KernelTask and bind the user task to it.
        \param[in]  user_task: User task for which kernel task object is allocated.
        \param[out] result: ADD_OK, ADD_FAIL_DUPLICATE or ADD_FAIL_POOL_FULL.
        \return     Bound kernel task, or \c nullptr (the kernel is not changed) if \a result is not ADD_OK.
        \note       Must be called inside a critical section when the kernel is started.
        \note       Always checks the task and stack collision against the already added tasks.
    */
    KernelTask *TryAllocateNewTask(ITask *user_task, EAddResult &result)
    {
        KernelTask *new_task = nullptr;
        bool collision = false;

        // look for a free kernel task
        for (size_t i = 0U; i < TASKS_MAX && !collision; ++i)
        {
            KernelTask *const task = &m_task_storage[i];
            if (task->IsBusy())
            {
                // avoid task collision and stack collision
                collision = (task->m_user == user_task);

                if (!collision)
                {
                    // the same stack already referenced
                    collision = (task->m_user->GetStack() == user_task->GetStack());
                }
            }
            else
            if (new_task == nullptr)
            {
                new_task = task;
            }
            else
            {
                // noop, continue to the next slot
            }
        }

        if (collision)
        {
            result   = ADD_FAIL_DUPLICATE;
            new_task = nullptr;
        }
        else
        if (new_task == nullptr)
        {
            result = ADD_FAIL_POOL_FULL;
        }
        else
        {
            result = ADD_OK;
            new_task->Bind(this, &m_platform, user_task);
        }

        return new_task;
    }

    /*! \brief     Add kernel task to the scheduling strategy.
        \param[in] task: Pointer to the kernel task.
    */
    void AddKernelTask(KernelTask *task)
    {
    #if STK_SEGGER_SYSVIEW
        // start tracing new task
        SEGGER_SYSVIEW_OnTaskCreate(task->GetUserStackPtr()->tid.Value);
        if (IsStarted())
        {
            SendTaskTraceInfo(task);
        }
    #endif

        m_strategy.AddTask(task);
    }

    /*! \brief     Find kernel task by predicate (serial search).
        \tparam    TaskPtr: Pointer type returned on match (mutable or const KernelTask *).
        \tparam    Storage: Task storage container type (e.g. TaskStorageType).
        \tparam    Predicate: Callable taking TaskPtr and returning bool.
        \param[in] task_storage: Task storage array to search.
        \param[in] pred: Match predicate evaluated per slot.
        \return    First matching task pointer, or \c nullptr if no slot matches.
    */
    template <typename TaskPtr, typename Storage, typename Predicate>
    static __stk_forceinline TaskPtr FindTaskImpl(Storage &task_storage, Predicate &&pred)
    {
        TaskPtr found_task = nullptr;

        for (size_t i = 0U; i < TASKS_MAX; ++i)
        {
            TaskPtr const task = &task_storage[i];

            if (pred(task))
            {
                found_task = task;
                break;
            }
        }

        return found_task;
    }

    /*! \brief     Find kernel task by the bound ITask instance (Non-const version).
        \param[in] user_task: User task.
        \return    Kernel task (mutable).
    */
    __stk_attr_noinline KernelTask *FindTaskByUserTask(const ITask *user_task)
    {
        return FindTaskImpl<KernelTask *>(m_task_storage,
            [user_task](const KernelTask *const task) -> bool
        {
            return (task->GetUserTask() == user_task);
        });
    }

    /*! \brief     Find kernel task by the bound ITask instance (Const version).
        \param[in] user_task: User task.
        \return    Kernel task (const).
    */
    __stk_attr_noinline const KernelTask *FindTaskByUserTask(const ITask *user_task) const
    {
        return FindTaskImpl<const KernelTask *>(m_task_storage,
            [user_task](const KernelTask *const task) -> bool
        {
            return (task->GetUserTask() == user_task);
        });
    }

    /*! \brief     Find kernel task by the bound Stack instance.
        \param[in] stack: Stack.
        \return    Kernel task.
    */
    KernelTask *FindTaskByStack(const Stack *stack)
    {
        return FindTaskImpl<KernelTask *>(m_task_storage,
            [stack](KernelTask *const task) -> bool
        {
            return (task->GetUserStackPtr() == stack);
        });
    }

    /*! \brief     Find kernel task for a Stack Pointer (SP).
        \param[in] SP: Stack pointer.
        \return    Kernel task.
    */
    __stk_forceinline KernelTask *GetTaskBySP(Word SP)
    {
        KernelTask *found_task;

        STK_ASSERT(m_task_now != nullptr);

        if (m_task_now->IsMemoryOfSP(SP))
        {
            found_task = m_task_now;
        }
        else
        {
            found_task = FindTaskBySP(SP);
        }

        return found_task;
    }

    /*! \brief     Find kernel task for a Stack Pointer (SP).
        \param[in] SP: Stack pointer.
        \note      __stk_attr_noinline to avoid binary bloat on all optimization levels.
        \note      Slow path.
        \return    Kernel task.
    */
    __stk_attr_noinline KernelTask *FindTaskBySP(Word SP)
    {
        return FindTaskImpl<KernelTask *>(m_task_storage,
            [SP](KernelTask *const task) -> bool
        {
            bool matched = false;

            if __stk_constexpr_cpp17 (IsDynamicMode())
            {
                // skip finished tasks (applicable only for KERNEL_DYNAMIC mode)
                if (task->IsBusy())
                {
                    matched = task->IsMemoryOfSP(SP);
                }
            }
            else
            {
                matched = task->IsMemoryOfSP(SP);
            }

            return matched;
        });
    }

    /*! \brief     Remove kernel task.
        \note      Removal of the kernel task means releasing it from the user task details.
        \param[in] task: Kernel task.
    */
    void RemoveTask(KernelTask *task)
    {
        STK_ASSERT(task != nullptr);

    #if STK_SEGGER_SYSVIEW
        SEGGER_SYSVIEW_OnTaskTerminate(task->GetUserStackPtr()->tid.Value);
    #endif

        // notify task about pending exit
        task->GetUserTask()->OnExit();

        m_strategy.RemoveTask(task);
        task->Unbind();
    }

    /*! \brief      Called by platform driver immediately after a scheduler start (first tick).
        \param[out] active: Set to the stack of the first task to run, or to the sleep-trap stack if
                    all tasks are initially sleeping.
        \note       Delivers initial OnTaskSleep notifications to sleep-aware strategies for any tasks
                    that were added in a sleeping state before Start() was called.
        \note       Selects the first runnable task via GetNewFsmState() and transitions the kernel
                    to KSTATE_RUNNING.
        \note       If STK_SEGGER_SYSVIEW is enabled, emits a task-start trace event for the first task.
        \warning    At least one task must have been added via AddTask(); asserts if the strategy pool is empty.
    */
    void OnStart(Stack *&active) override
    {
        STK_ASSERT(m_strategy.GetSize() != 0);

        // iterate tasks and generate OnTaskSleep for a strategy for all initially sleeping tasks
        for (size_t i = 0U; i < TASKS_MAX; ++i)
        {
            KernelTask *const task = &m_task_storage[i];

            if ((task->m_state & KernelTask::STATE_SLEEP_PENDING) != 0U)
            {
                STK_ASSERT(task->IsSleeping());

                task->m_state &= ~KernelTask::STATE_SLEEP_PENDING;

                // notify strategy that task is sleeping
                if __stk_constexpr_cpp17 (TStrategy::SLEEP_EVENT_API)
                {
                    m_strategy.OnTaskSleep(task);
                }
            }
        }

        // get initial state and first task
        {
            m_fsm_state = FSM_STATE_SWITCHING;

            KernelTask *next = nullptr;
            m_fsm_state = GetNewFsmState(next);

            // expecting only SLEEPING or SWITCHING states
            STK_ASSERT((m_fsm_state == FSM_STATE_SLEEPING) || (m_fsm_state == FSM_STATE_SWITCHING));

            if (m_fsm_state == FSM_STATE_SWITCHING)
            {
                m_task_now = next;
                active     = next->GetUserStackPtr();

                if __stk_constexpr_cpp17 (IsHrtMode())
                {
                    next->HrtOnSwitchedIn();
                }
            }
            else
            if (m_fsm_state == FSM_STATE_SLEEPING)
            {
                m_task_now = m_strategy.template GetFirst<KernelTask>();
                active     = &m_sleep_trap[0].stack;
            }
            else
            {
                // unexpected state
                STK_KERNEL_PANIC(KERNEL_PANIC_BAD_STATE);
            }
        }

        // is in running state
        m_kstate = KSTATE_RUNNING;
    }

    /*! \brief  Called by the platform driver after a scheduler stop (all tasks have exited).
        \note   KERNEL_DYNAMIC mode only: resets FSM to FSM_STATE_NONE and transitions
                kernel back to KSTATE_READY so Start() may be called again.
        \note   Has no effect in KERNEL_STATIC mode (static kernels never stop).
    */
    void OnStop() override
    {
        if __stk_constexpr_cpp17 (IsDynamicMode())
        {
            m_fsm_state = FSM_STATE_NONE;

            // is in stopped state, i.e. is ready to Start() again
            m_kstate = KSTATE_READY;
        }
    }

    /*! \brief      Process one scheduler tick. Called from the platform timer/tick ISR.
        \param[out] idle: Stack descriptor to context-switch out (\c nullptr if no switch needed).
        \param[out] active: Stack descriptor to context-switch in (\c nullptr if no switch needed).
        \param[in,out] ticks: (KERNEL_TICKLESS builds only) On entry: actual number of ticks elapsed
                    since the last call, as measured by the platform driver. On return:
                    the number of ticks the hardware timer may suppress before the next
                    required wakeup, computed as the minimum remaining sleep across all
                    active tasks, clamped to [1, STK_TICKLESS_TICKS_MAX]. The platform
                    driver programs this value into the timer to avoid unnecessary wakeups.
                    This parameter is absent in non-tickless builds.
        \return     \c true if a context switch is required (\a idle and \a active are valid);
                    \c false if the current task continues running.
        \note       In non-tickless mode the internal tick counter always advances by exactly 1 per call.
        \note       In tickless mode (KERNEL_TICKLESS) the counter advances by the \a ticks value
                    supplied by the platform driver, which may be greater than 1 after a suppressed interval.
    */
    bool OnTick(Stack *&idle, Stack *&active
    #if STK_TICKLESS_IDLE
        , Timeout &ticks
    #endif
    ) override
    {
    #if !STK_TICKLESS_IDLE
        // in non-tickless mode kernel is advancing strictly by 1 tick on every OnTick call
        static constexpr Timeout elapsed_ticks = 1;
    #else
        // elapsed ticks must be captured here: in tickless mode "ticks" is overwritten below
        const Timeout elapsed_ticks = ticks;
    #endif

        // advance internal timestamp
        m_service.IncrementTicks(elapsed_ticks);

        // consume elapsed and update to ticks to sleep
    #if STK_TICKLESS_IDLE
        ticks = (UpdateTasks(elapsed_ticks));
    #else
        // notify compiler that we ignore a return value of UpdateTasks
        STK_UNUSED(UpdateTasks(elapsed_ticks));
    #endif

        // time-slice accounting for the task that just ran (after sleep/wake updates, before the FSM picks next);
        // the slice is charged while locked too, but rotation is deferred until unlock (see UpdateTimeslice)
        if __stk_constexpr_cpp17 (IsTimesliceMode())
        {
            UpdateTimeslice(elapsed_ticks);
        }

        // scheduler locked by IKernelService::LockScheduler(): the running task keeps the CPU, ticks and sleep timers still advance
        bool switch_context;
        if (!IsLocked())
        {
            // decide on a context switch
            switch_context = UpdateFsmState(idle, active);
        }
        else
        {
            // kernel-level lock is active, no context switching can happen
            switch_context = false;
        }

        return switch_context;
    }

    /*! \brief      Called by the platform driver (from ISR) after a task requested a forced context switch.
        \param[in]  id: Task which requested it (it is busy-waiting to be switched out).
        \param[out] idle: Stack of the task which must enter Idle state.
        \param[out] active: Stack of the task which must enter Active state.
        \return     \c true if a context switch is required, \c false if the request is stale or the
                    task is not leaving the CPU.
        \note       Consumes the pending sleep (or yield) of the task, releases the scheduler lock if the
                    lock holder is exiting, then lets the FSM pick the next task.
    */
    bool OnForceContextSwitch(TId id, Stack *&idle, Stack *&active) override
    {
        bool switch_context = false;
        KernelTask *const task = m_task_now;

        STK_ASSERT(task != nullptr);

        // note: the caller of IPlatform::ForceContextSwitch() holds hw::CriticalSection, which serializes this
        // call with OnTick and with Wake() issued from another core

        if (task->GetTid() == id)
        {
            const uint32_t state = task->m_state;
            bool update_fsm = false;

            // current task is busy-waiting to be de-scheduled
            if (task->IsSleeping())
            {
                const bool sleep_pending = ((state & KernelTask::STATE_SLEEP_PENDING) != 0U);
                const bool wake_pending  = ((state & KernelTask::STATE_WAKE_PENDING)  != 0U);

                // if Wake() already raced in (signal from another core/ISR before this forced switch ran),
                // do not consume the pending flags here: leave it to the tick, UpdateTaskState() reads
                // WAKE_PENDING before clearing it and handles this race correctly
                if (sleep_pending && !wake_pending)
                {
                    // the lock holder is leaving the CPU (exit, the only way: see OnTaskExit): release the lock, it must not leak
                    if (m_kstate == KSTATE_LOCKED)
                    {
                        m_kstate = KSTATE_RUNNING;
                    }

                    ProcessTaskPendingSleep(task);
                    update_fsm = true;
                }
            }
            else
            {
                if ((state & KernelTask::STATE_PREEMPT_PENDING) != 0U)
                {
                    // a woken task preempts the current one which stays runnable, see PreemptCurrent()
                    task->m_state &= ~KernelTask::STATE_PREEMPT_PENDING;
                    update_fsm = true;
                }
                else
                {
                    if __stk_constexpr_cpp17 (TStrategy::NOSLEEP_YIELD_API)
                    {
                        // current task yielded and stays runnable: let the strategy pick the next task
                        if ((state & KernelTask::STATE_YIELD_PENDING) != 0U)
                        {
                            ProcessTaskPendingYield(task);
                            update_fsm = true;
                        }
                    }
                }
            }

            if (update_fsm)
            {
                switch_context = UpdateFsmState(idle, active);
            }
        }

        return switch_context;
    }

#ifdef _STK_UNDER_TEST
    virtual
#endif
    /*! \brief     Yield the calling task (IKernelService::SwitchToNext).
        \param[in] caller_SP: Stack pointer of the calling task.
        \note      If the strategy handles the yield (NOSLEEP_YIELD_API) the task stays runnable,
                   otherwise it sleeps for YIELD_TICKS. In KERNEL_HRT mode it signals work completion.
    */
    void OnTaskSwitch(Word caller_SP)
    {
        // let the strategy handle the yield without putting the task to sleep (e.g. to hand
        // the CPU to same-priority peers only), not applicable in HRT mode where Yield()
        // means work completion
        if __stk_constexpr_cpp17 (TStrategy::NOSLEEP_YIELD_API && !IsHrtMode())
        {
            KernelTask *const task = GetTaskBySP(caller_SP);
            STK_ASSERT(task != nullptr);

            if (task != nullptr)
            {
                bool yielded;

                // critical section: avoid race with OnTick, the decision and the state change are atomic
                {
                    const hw::CriticalSection::ScopedLock cs_;

                    yielded = (!task->IsSleeping() && m_strategy.OnTaskYield(task));

                    if (yielded)
                    {
                        YieldTask(task);

                        // switch to the next task immediately after leaving the critical section
                        m_platform.ForceContextSwitch(task->GetTid());
                    }
                    else
                    {
                        // the strategy did not take the yield: legacy yield, sleep for one tick
                        SleepCaller(task, YIELD_TICKS);
                    }
                }

                if (yielded)
                {
                    task->BusyWaitWhileYielding();
                }
                else
                {
                    task->BusyWaitWhileSleeping();
                }
            }
        }
        else
        {
            OnTaskSleep(caller_SP, YIELD_TICKS);
        }
    }

    bool OnTaskSleep(Word caller_SP, Timeout ticks)
    {
        KernelTask *const task = GetTaskBySP(caller_SP);
        STK_ASSERT(task != nullptr);

        bool result = true;

        // critical section: make change to HRT state and sleep time atomic
        {
            const hw::CriticalSection::ScopedLock cs_;

            if __stk_constexpr_cpp17 (IsHrtMode())
            {
                task->HrtOnWorkCompleted();
            }

            if (ticks > 0)
            {
                SleepCaller(task, ticks);
            }
            else
            {
                result = false;
            }
        }

        // note: we do not spin long here, kernel will switch this task out from scheduling on the next tick
        if (result)
        {
            task->BusyWaitWhileSleeping();
        }

        return result;
    }

    bool OnTaskSleepUntil(Word caller_SP, Ticks timestamp)
    {
        KernelTask *const task = GetTaskBySP(caller_SP);
        STK_ASSERT(task != nullptr);

        bool result = true;

        // critical section: make change to HRT state and sleep time atomic
        {
            const hw::CriticalSection::ScopedLock cs_;

            // calculate signed delta (handles wrap-around correctly)
            const Ticks delta = timestamp - m_service.m_ticks;

            if (delta > 0)
            {
                const Ticks infinite_ticks = WAIT_INFINITE;
                SleepCaller(task, static_cast<Timeout>(Min(delta, infinite_ticks)));
            }
            else
            {
                result = false; // deadline already hit or passed
            }
        }

        // note: we do not spin long here, kernel will switch this task out from scheduling on the next tick
        if (result)
        {
            task->BusyWaitWhileSleeping();
        }

        return result;
    }

    void OnTaskExit(const Stack *stack) override
    {
        // note: called by the driver inside the critical section

        if __stk_constexpr_cpp17 (IsDynamicMode())
        {
            KernelTask *const task = FindTaskByStack(stack);
            STK_ASSERT(task != nullptr);

            OnTaskExitImpl(task);
        }
        else
        {
            // kernel operating mode must be KERNEL_DYNAMIC for tasks to be able to exit
            STK_KERNEL_PANIC(KERNEL_PANIC_BAD_MODE);
        }
    }

    void OnTaskExitImpl(KernelTask *const task)
    {
        // contract violation: the lock holder must not exit while holding the scheduler lock, see
        // IKernelService::LockScheduler.
        // Unlike Sleep/Yield/Wait the exit can not be refused (ExitTask() does not return, returning from
        // ITask::Run() lands in the exit trap), so in release the exit proceeds and the lock is released
        // when the task leaves the CPU (see OnForceContextSwitch)
        STK_ASSERT(!(IsLocked() && (task == m_task_now)));

        // task is being stopped and will terminate
    #if STK_SEGGER_SYSVIEW
        SEGGER_SYSVIEW_OnTaskStopExec();
    #endif

        // notify kernel to execute removal (asynchronous operation)
        task->ScheduleRemoval(this);
    }

    // note: reference by one caller, can be fully inlined without an overhead
    EWaitResult OnTaskWait(Word caller_SP, ISyncObject *sync_obj, CriticalSectionSession cs_ses, Timeout timeout,
        EventFlagsType ef_flags, uint32_t ef_options)
    {
        STK_ASSERT(IsSyncMode());
        STK_ASSERT(timeout != 0);        // API contract: caller must not be in ISR
        STK_ASSERT(sync_obj != nullptr); // API contract: ISyncObject instance must be provided
        STK_ASSERT((sync_obj->GetHead() == nullptr) || (sync_obj->GetHead() == &m_sync_list[0]));

        KernelTask *const task = GetTaskBySP(caller_SP);
        STK_ASSERT(task != nullptr);

        typename KernelTask::WaitObject &wait_obj = task->m_wait_obj[0];

        // the critical section is held by the caller (cs_ses is its session token), it protects the state of
        // the sync object and avoids the race with OnTick and with the waking side
        {
            // configure waiting (event flags condition is evaluated by KernelService::WakeSatisfied)
            wait_obj.SetupWait(sync_obj, timeout, ef_flags, ef_options);

            // register ISyncObject for the timeout countdown if not yet: an infinite wait has none, the
            // object (when it has only such waiters) is then not walked on every tick
            if ((timeout != WAIT_INFINITE) && (sync_obj->GetHead() == nullptr))
            {
                m_sync_list[0].LinkBack(sync_obj);
            }

            // start sleeping infinitely, we rely on a Wake call via WaitObject
            SleepTask(task, WAIT_INFINITE);

            // the caller signaled and then waits within one critical section: a switch is pended by
            // PreemptCurrent() already, so it is not m_task_now and neither a tick nor a forced switch
            // would report its sleep to the strategy, do it now
            if ((task != m_task_now) && ((task->m_state & KernelTask::STATE_SLEEP_PENDING) != 0U))
            {
                ProcessTaskPendingSleep(task);
            }

            // trace blocked on sync object's Wait
        #if STK_SEGGER_SYSVIEW
            SEGGER_SYSVIEW_OnTaskStopReady(task->GetUserStackPtr()->tid.Value, TRACE_EVENT_WAIT);
        #endif

            // must be last: the kernel no longer treats the caller as the running task after this call
            m_platform.ForceContextSwitch(task->GetTid());
        }

        // exit the critical section entered by the caller, so that we could wait in a busy-waiting loop
        hw::CriticalSection::Exit(cs_ses);

        // note: we do not spin long here, kernel will switch this task out from scheduling on the next tick
        task->BusyWaitWhileSleeping();

        // extract & clear this wait's result, the per-task WaitObject is reused by the next wait of this task
        const EWaitResult result = wait_obj.GetWaitResult();
        wait_obj.ClearState();

        // re-enter the critical section when returning to the task's execution space: the session token
        // is unchanged (it encodes the privilege path of the caller, which is the same after the wake)
        const hw::CriticalSection::Session ses = hw::CriticalSection::Enter(cs_ses);
        STK_ASSERT(ses == cs_ses);
        STK_UNUSED(ses);

        return result;
    }

    TId OnGetTid(Word caller_SP)
    {
        KernelTask *const task = GetTaskBySP(caller_SP);
        STK_ASSERT(task != nullptr);

        return task->GetTid();
    }

    //! \note Guarded by the driver which disabled interrupts.
    void OnSuspend(bool suspended) override
    {
        STK_ASSERT(m_task_now != nullptr);

        // toggle kernel state
        if (suspended)
        {
            if ((m_kstate == KSTATE_RUNNING) || (m_kstate == KSTATE_LOCKED))
            {
                m_kstate = KSTATE_SUSPENDED;
            }
        }
        else
        {
            if (m_kstate == KSTATE_SUSPENDED)
            {
                m_kstate = KSTATE_RUNNING;
            }
        }

        // force yield for a currently active task
        if (!m_task_now->IsSleeping())
        {
            SleepTask(m_task_now, YIELD_TICKS);
        }
    }

    /*! \brief     Find kernel task by its TId.
        \param[in] tid: Task id.
        \return    Kernel task, or \c nullptr if \a tid does not belong to a task of this kernel instance.
        \note      O(1) for the running task (the donor of a priority boost, and normally the owner which
                   restores its own weight), a linear search over the task slots otherwise.
    */
    __stk_forceinline KernelTask *ResolveTask(TId tid)
    {
        KernelTask *task = m_task_now;

        if ((task == nullptr) || (task->GetTid() != tid))
        {
            task = FindTaskByUserTask(GetUserTaskFromTid(tid));
        }

        return task;
    }

    /*! \brief     Find the task whose weight is to be boosted or restored.
        \param[in] tid: Task id of the owner of a synchronization object.
        \return    Kernel task, or \c nullptr if the owner has no weight in this kernel instance: it is an ISR
                   which acquired the object without blocking, or (AMP) a task of another kernel instance.
    */
    __stk_forceinline KernelTask *ResolveBoostTarget(TId tid)
    {
        STK_ASSERT(tid != TID_NONE);

        KernelTask *const task = (IsIsrTid(tid) ? nullptr : ResolveTask(tid));
        STK_ASSERT((task != nullptr) || IsIsrTid(tid) || IsAmpMode());

        return task;
    }

    Weight OnGetWeight(TId tid)
    {
        STK_ASSERT(tid != TID_NONE);

        const KernelTask *const task = ResolveTask(tid);
        STK_ASSERT(task != nullptr);

        return task->GetWeight(); // effective: inherited weight while boosted, otherwise base
    }

    /*! \brief     Find the highest weight among the waiters of a sync object which is higher than \a comp.
        \param[in] sobj: Sync object (its wait list is walked).
        \param[in] comp: Weight to compare with.
        \return    The highest weight if it is higher than \a comp, \a NO_WEIGHT otherwise.
        \note      The wait list is walked through the final wait object type of this kernel, therefore every per-waiter
                   call (the task of the wait object, its weight) is direct.
        \note      All kernels sharing a sync object (AMP) are of the same type, see WakeTaskOfWaitObject().
    */
    static Weight FindWaiterWeightHigherThan(const ISyncObject *sobj, const Weight comp)
    {
        STK_ASSERT(TStrategy::WEIGHT_API && TStrategy::PRIORITY_INHERITANCE_API);

        Weight max_weight = NO_WEIGHT;

        const typename KernelTask::WaitObject *itr =
            detail::DListCast::ListEntryToParent<const typename KernelTask::WaitObject>(sobj->GetWaitList().GetFirst());

        while (itr != nullptr)
        {
            // effective weight (run-time override and inherited boost included), same as used by SelectWaiter
            const Weight w = itr->GetKernelTaskImpl()->GetWeight();
            if (w > max_weight)
            {
                max_weight = w;
            }

            itr = detail::DListCast::ListEntryToParent<const typename KernelTask::WaitObject>(itr->GetNext());
        }

        return ((max_weight > comp) ? max_weight : NO_WEIGHT);
    }

    bool OnInheritWeight(KernelTask *const task, Weight weight)
    {
        STK_ASSERT(TStrategy::WEIGHT_API && TStrategy::PRIORITY_INHERITANCE_API);

        bool inherited = false;

        if (weight != NO_WEIGHT)
        {
            const Weight prev_weight = task->GetWeight();

            if (prev_weight < weight)
            {
                task->SetCurrentWeight(weight);
                m_strategy.OnTaskWeightChange(task, prev_weight);
                inherited = true;
            }
        }

        return inherited;
    }

    Weight OnSetWeight(TId tid, Weight weight)
    {
        STK_ASSERT(tid != TID_NONE);
        STK_ASSERT(TStrategy::WEIGHT_API && IsSetWeightAllowed());
        STK_ASSERT(weight != NO_WEIGHT);

        KernelTask *const task = ResolveTask(tid);
        STK_ASSERT(task != nullptr);

        const Weight prev_weight = task->GetWeight();     // effective weight (base or inherited)
        const Weight prev_base   = task->GetBaseWeight();

        task->SetBaseWeight(weight);

        // an inherited weight that does not exceed the new base weight is no longer a boost
        if (TStrategy::PRIORITY_INHERITANCE_API && (task->GetCurrentWeight() != NO_WEIGHT) && (task->GetCurrentWeight() <= weight))
        {
            task->SetCurrentWeight(NO_WEIGHT);
        }

        // always notify: the strategy may depend on parts of the weight that do not change
        // the effective weight while a boost is active (e.g. preemption-threshold)
        m_strategy.OnTaskWeightChange(task, prev_weight);

        return prev_base;
    }

    Timeout OnSetTimeSlice(TId tid, Timeout ticks)
    {
        STK_ASSERT(tid != TID_NONE);
        STK_ASSERT(ticks >= NO_TIME_SLICE);

        KernelTask *const task = ResolveTask(tid);
        STK_ASSERT(task != nullptr);

        typename KernelTask::TsInfo &ts = task->m_ts[0];

        const Timeout prev = ts.quantum;

        ts.quantum = ticks;
        ts.Reload();

        return prev;
    }

    /*! \brief     Charge the running task and rotate it behind its same-priority peers when its slice expires.
        \note      KERNEL_TIMESLICE only. Called from OnTick() after UpdateTasks() and before UpdateFsmState().
        \param[in] elapsed_ticks: Ticks since the previous OnTick() (always 1 in non-tickless mode).
    */
    void UpdateTimeslice(const Timeout elapsed_ticks)
    {
        KernelTask *const task = m_task_now;

        // only a real, runnable task is charged: not the sleep trap, not a task which is leaving
        if ((task != nullptr) &&
            ((m_fsm_state == FSM_STATE_SWITCHING) || (m_fsm_state == FSM_STATE_WAKING)) &&
            task->IsBusy() && !task->IsSleeping())
        {
            typename KernelTask::TsInfo &ts = task->m_ts[0];

            if (ts.quantum != NO_TIME_SLICE)
            {
                ts.left -= elapsed_ticks;

                // if locked on kernel level, do not rotate tasks until locking task releases the lock
                if (!IsLocked())
                {
                    if (ts.left <= 0)
                    {
                        ts.Reload();

                        // strategy rotates to a same-priority peer if there is one, otherwise (or if the
                        // task is not eligible) the task keeps running with a fresh slice
                        STK_UNUSED(m_strategy.OnTaskTimeSlice(task));
                    }
                }
            }
        }
    }

    void OnRestoreWeight(TId tid, ISyncObject *sobj)
    {
        STK_ASSERT(TStrategy::WEIGHT_API && TStrategy::PRIORITY_INHERITANCE_API);

        KernelTask *const task = ResolveBoostTarget(tid);
        if (task != nullptr)
        {
            const Weight prev_weight = task->GetWeight();

            // restore to original or boost from wait objects: the floor is the BASE weight (what the task has
            // without any boost), the effective weight would still include the boost of the waiter that has just
            // left the wait list and would hide the remaining waiters whose weight does not exceed it
            task->SetCurrentWeight(sobj != nullptr ? FindWaiterWeightHigherThan(sobj, task->GetBaseWeight()) : NO_WEIGHT);

            m_strategy.OnTaskWeightChange(task, prev_weight);
        }
    }

    /*! \brief     Update tasks (sync objects, sleep).
    */
    Timeout UpdateTasks(const Timeout elapsed_ticks)
    {
        if __stk_constexpr_cpp17 (IsSyncMode())
        {
            UpdateSyncObjects(elapsed_ticks);
        }

        return UpdateTaskState(elapsed_ticks);
    }

    void ProcessTaskPendingSleep(KernelTask *const task)
    {
        task->m_state &= ~(KernelTask::STATE_SLEEP_PENDING | KernelTask::STATE_WAKE_PENDING);

        // notify strategy that task is sleeping
        if __stk_constexpr_cpp17 (TStrategy::SLEEP_EVENT_API)
        {
            m_strategy.OnTaskSleep(task);
        }
    }

    void ProcessTaskPendingYield(KernelTask *const task)
    {
        task->m_state &= ~KernelTask::STATE_YIELD_PENDING;
    }

    /*! \brief     Check whether a task belongs to this fixed-size storage array.
        \param[in] task  Task pointer to check.
        \return    true if \p task is an element of m_task_storage, false otherwise.
    */
    constexpr __stk_forceinline bool IsTaskInStorage(const KernelTask *task) const
    {
        const KernelTask *begin = &m_task_storage[0];
        const KernelTask *end   = begin + TASKS_MAX;

        return (task >= begin) && (task < end);
    }

    /*! \brief     Make a task, which was just signaled by a sync object, runnable right away.
        \param[in] task: Task which was woken by KernelTask::Wake() (m_time_sleep is -1).
        \note      Without it the woken task is returned to the strategy only by UpdateTaskState() on the next
                   tick, so a hand-off (e.g. ownership of a Mutex given to a waiter in Unlock(), a token
                   passed with Semaphore::Signal()) takes a whole tick, and everyone who needs the handed-over
                   object in the meantime blocks behind a task which can not run yet (lock convoy). Here the
                   same step is done at the moment of the signal: the sleep timer is advanced like the tick does
                   and the strategy is notified with OnTaskWake(), the task is picked by the following context
                   switch (as soon as the signaling task blocks or its time slice ends).
        \return    true if the task was made runnable and the strategy wants it to preempt the running task
                   (see ITaskSwitchStrategy::IsPreemptedBy and PreemptCurrent).
        \note      Skipped (the tick does it as before) if: called from ISR (the strategy is not protected from
                   the tick ISR), HRT mode, the task has not been switched out yet (STATE_SLEEP_PENDING: the
                   strategy still has it as runnable), or has any other pending state (removal, suspension).
        \note      Must be called with hw::CriticalSection held.
    */
    __stk_forceinline bool WakeTaskNow(KernelTask *const task)
    {
        bool preempt = false;

        if __stk_constexpr_cpp17 (!IsHrtMode())
        {
            STK_ASSERT(IsTaskInStorage(task));

            static constexpr uint32_t BLOCKING_FLAGS =
                KernelTask::STATE_REMOVE_PENDING  | KernelTask::STATE_SLEEP_PENDING |
                KernelTask::STATE_WAKE_PENDING    | KernelTask::STATE_SUSPENDED     |
                KernelTask::STATE_SUSPEND_PENDING;

            if (!hw::IsInsideISR() &&
                (task != m_task_now) &&
                (task->m_time_sleep == -1) &&
                ((task->m_state & BLOCKING_FLAGS) == 0U))
            {
                // advance the sleep timer by one tick, the same as UpdateTaskState() does for a task being woken
                task->m_time_sleep = 0;

                if __stk_constexpr_cpp17 (TStrategy::SLEEP_EVENT_API)
                {
                    m_strategy.OnTaskWake(task);
                }

                preempt = m_strategy.IsPreemptedBy(m_task_now, task);
            }
        }

        return preempt;
    }

    /*! \brief     Switch away from the running task right away, a task it has just woken preempts it.
        \param[in] caller_SP: Stack pointer of the signaling task.
        \note      The switch is only pended: it is taken when the outermost critical section is left, so
                   the sync object has completed its state update (e.g. ownership transfer of a Mutex).
        \note      Must be called with hw::CriticalSection held, not from ISR.
    */
    __stk_attr_noinline void PreemptCurrent(Word caller_SP)
    {
        if (!IsLocked())
        {
            STK_ASSERT(IsStarted());

            KernelTask *const task = m_task_now;

            const bool same_task    = (task == GetTaskBySP(caller_SP));
            const bool not_sleeping = !task->IsSleeping();

            // the caller must still be m_task_now: once a switch is pended it no longer is, and a second FSM
            // step would save the registers of the caller into the stack of the task which did not run yet
            if (same_task && not_sleeping)
            {
                task->m_state |= KernelTask::STATE_PREEMPT_PENDING;

                m_platform.ForceContextSwitch(task->GetTid());

                // a platform which serves the switch asynchronously (x86) leaves the preemption to the next tick
                task->m_state &= ~KernelTask::STATE_PREEMPT_PENDING;
            }
        }
    }

    typedef typename detail::TickMaskSelect<TASKS_MAX>::Type TickMaskType; //!< 32-bit mask up to 32 slots, 64-bit up to 64.

    __stk_forceinline void MarkTickWork(const KernelTask *const task)
    {
        if __stk_constexpr_cpp17 (IsTickMaskMode())
        {
            const size_t task_index = (task - &m_task_storage[0]) & 63U;
            m_tick_mask |= (static_cast<TickMaskType>(1) << task_index);
        }
    }

    __stk_forceinline void ClearTickWork(size_t task_index)
    {
        if __stk_constexpr_cpp17 (IsTickMaskMode())
        {
            m_tick_mask &= ~(static_cast<TickMaskType>(1) << task_index);
        }
    }

    void SleepTask(KernelTask *const task, const Timeout ticks)
    {
        task->ScheduleSleep(ticks);
        MarkTickWork(task);
    }

    /*! \brief     Put the calling task to sleep and request the switch away from it.
        \param[in] task: The calling task (the running one).
        \param[in] ticks: Sleep duration, > 0.
        \note      Must be called with hw::CriticalSection held. The caller busy-waits afterwards, see
                   KernelTask::BusyWaitWhileSleeping().
    */
    void SleepCaller(KernelTask *const task, const Timeout ticks)
    {
        SleepTask(task, ticks);

        // trace blocked on Sleep / SleepUntil
    #if STK_SEGGER_SYSVIEW
        SEGGER_SYSVIEW_OnTaskStopReady(task->GetUserStackPtr()->tid.Value, TRACE_EVENT_SLEEP);
    #endif

        // switch to the next task immediately after leaving the critical section
        m_platform.ForceContextSwitch(task->GetTid());
    }

    __stk_forceinline void YieldTask(KernelTask *const task)
    {
        task->ScheduleYield();
        MarkTickWork(task);
    }

    __stk_forceinline void AdvanceTaskSleep(KernelTask *const task, const Timeout time_sleep)
    {
        task->m_time_sleep = time_sleep;

        if __stk_constexpr_cpp17 (TStrategy::SLEEP_EVENT_API)
        {
            if (!KernelTask::IsSleeping(time_sleep))
            {
                m_strategy.OnTaskWake(task);
            }
        }
    }

    // rare transitions: removal, sleep entry, deferred suspension
    __stk_attr_noinline bool UpdatePendingTaskState(KernelTask *const task, const uint32_t state,
        const Timeout time_sleep, const Timeout elapsed_ticks)
    {
        bool result = true;
        bool advance_sleep = true;

        if __stk_constexpr_cpp17 (IsDynamicMode())
        {
            if (((state & KernelTask::STATE_REMOVE_PENDING) != 0U) &&
                ((task != m_task_now) ||
                 ((m_strategy.GetSize() == 1U) && (m_fsm_state == FSM_STATE_SLEEPING))))
            {
                RemoveTask(task);

                result = false;
                advance_sleep = false;
            }
        }

        if (advance_sleep && ((state & KernelTask::STATE_SLEEP_PENDING) != 0U))
        {
            STK_ASSERT((elapsed_ticks == 0) || (elapsed_ticks == 1));

            ProcessTaskPendingSleep(task);

            if ((state & KernelTask::STATE_WAKE_PENDING) == 0U)
            {
                // Entry tick: do not advance sleep
                advance_sleep = false;
            }
        }

        if (advance_sleep && !KernelTask::IsSleepInfinite(time_sleep))
        {
            const Timeout updated_sleep = time_sleep + elapsed_ticks;

            if (((state & KernelTask::STATE_SUSPEND_PENDING) != 0U) && (updated_sleep >= 0))
            {
                task->CommitSuspend();
            }
            else
            {
                AdvanceTaskSleep(task, updated_sleep);
            }
        }

        return result;
    }

    /*! \brief         Update a single task slot's sleep/yield state, HRT duration, and tickless wakeup budget.
        \param[in]     task: Kernel task storage entry for the slot.
        \param[in]     slot_index: Slot index within \c m_task_storage and \c m_tick_mask.
        \param[in]     elapsed_ticks: Number of ticks elapsed since the previous call.
        \param[in,out] sleep_ticks: Running minimum remaining sleep ticks in tickless mode; updated
                       via \c task->GetSleepTicks() when the task is busy.
        \note          If the task was removed during the update, the slot is skipped for tickless sleep
                       accounting (\c sleep_ticks is left unchanged).
    */
    __stk_forceinline void UpdateTaskSlot(KernelTask *const task, const size_t slot_index,
        const Timeout elapsed_ticks, Timeout &sleep_ticks)
    {
        // read volatile members once: the caller holds off every other writer for the whole tick
        const Timeout time_sleep = task->m_time_sleep;
        uint32_t state = 0U;

        if __stk_constexpr_cpp17 (TStrategy::NOSLEEP_YIELD_API)
        {
            // single load, the non NSY mode loads it inside IsSleeping branch
            state = task->m_state;

            // a pending yield is consumed by this tick (the strategy already moved its cursor)
            if ((state & KernelTask::STATE_YIELD_PENDING) != 0U)
            {
                state &= ~KernelTask::STATE_YIELD_PENDING;
                task->m_state = state;
            }
        }

        if (KernelTask::IsSleeping(time_sleep))
        {
            // when NSY mode is available the state is already read
            if __stk_constexpr_cpp17 (!TStrategy::NOSLEEP_YIELD_API)
            {
                state = task->m_state;
            }

            // fast path: plain sleep with nothing pending
            if ((state & (KernelTask::STATE_REMOVE_PENDING | KernelTask::STATE_SLEEP_PENDING |
                          KernelTask::STATE_SUSPEND_PENDING)) == 0U)
            {
                if (!KernelTask::IsSleepInfinite(time_sleep))
                {
                    AdvanceTaskSleep(task, time_sleep + elapsed_ticks);
                }
                else
                {
                    // blocked/suspended for good: only Wake() ends it and it marks the task again
                    ClearTickWork(slot_index);
                }
            }
            else if (!UpdatePendingTaskState(task, state, time_sleep, elapsed_ticks))
            {
                return; // task was removed, nothing left to account for
            }
        }
        else
        {
            if __stk_constexpr_cpp17 (IsHrtMode())
            {
                task->HrtUpdateDuration(this, elapsed_ticks);
            }

            // runnable (or woken, or yield consumed): no tick work until ScheduleSleep/ScheduleYield marks it again
            ClearTickWork(slot_index);
        }

        // get the number of ticks the driver has to keep CPU in Idle
        if __stk_constexpr_cpp17 (IsTicklessMode())
        {
            if ((sleep_ticks > 1) && task->IsBusy())
            {
                sleep_ticks = task->GetSleepTicks(sleep_ticks);
            }
        }
    }

    /*! \brief     Update task state: process removals, deliver sleep/wake notifications, advance
                   sleep timers, and track HRT durations.
        \param[in] elapsed_ticks: Number of ticks elapsed since the previous call.
                   Always 1 in non-tickless mode, may be >1 in tickless mode.
        \return    In non-tickless mode: always 1.
                   In tickless mode (KERNEL_TICKLESS): the minimum remaining sleep ticks across all
                   active tasks, clamped to [1, STK_TICKLESS_TICKS_MAX]. The platform driver uses
                   this value to program the next timer wakeup interval, suppressing timer/tick ISR for
                   that many ticks when the system would otherwise be idle.
        \note      Sleep entry protocol: ScheduleSleep() sets STATE_SLEEP_PENDING and stores
                   m_time_sleep = -ticks. The first pass over such a task (the "entry tick") only delivers
                   OnTaskSleep() to the strategy and does NOT advance m_time_sleep, otherwise a 1-tick sleep
                   would collapse to zero (OnTaskSleep and OnTaskWake back-to-back). The entry tick is
                   always a single, uncoalesced tick, because the task was running up to that point
                   (asserted in UpdatePendingTaskState()).
        \note      If Wake() raced in before the entry tick (STATE_WAKE_PENDING), OnTaskSleep() is followed by
                   the normal advance and OnTaskWake() in the same pass, so the two stay paired.
        \note      Tasks sleeping with WAIT_INFINITE (IsSleepInfinite()) are not advanced, only Wake() ends
                   such a sleep. If a deferred suspension (STATE_SUSPEND_PENDING) is pending when the
                   sleep/wait ends, the task is parked (CommitSuspend()) instead of being woken.
    */
    Timeout UpdateTaskState(const Timeout elapsed_ticks)
    {
        Timeout sleep_ticks = detail::GetInitialSleepTicks<IsTicklessMode()>();

        if __stk_constexpr_cpp17 (IsTickMaskMode())
        {
            TickMaskType pending = m_tick_mask;

            while (pending != static_cast<TickMaskType>(0U))
            {
                const uint32_t i = CountTrailingZeros(pending);
                if (i >= TASKS_MAX)
                {
                    break;
                }

                pending &= static_cast<TickMaskType>(pending - static_cast<TickMaskType>(1U));
                UpdateTaskSlot(&m_task_storage[i], i, elapsed_ticks, sleep_ticks);
            }
        }
        else
        {
            for (size_t i = 0U; i < TASKS_MAX; ++i)
            {
                UpdateTaskSlot(&m_task_storage[i], i, elapsed_ticks, sleep_ticks);
            }
        }

        return sleep_ticks;
    }

    /*! \brief     Update synchronization objects.
    */
    void UpdateSyncObjects(const Timeout elapsed_ticks)
    {
        ISyncObject::ListEntryType *itr = m_sync_list[0].GetFirst();

        while (itr != nullptr)
        {
            ISyncObject::ListEntryType *const next = itr->GetNext();

            if (!m_service.TickSyncObject(detail::DListCast::ListEntryToParent<ISyncObject>(itr), elapsed_ticks))
            {
                m_sync_list[0].Unlink(itr);
            }

            itr = next;
        }
    }

    /*! \brief      Fetch next event for the FSM.
        \param[out] next: Next kernel task to which Kernel can switch.
        \return     FSM event.
    */
    EFsmEvent FetchNextEvent(KernelTask *&next)
    {
        EFsmEvent type = FSM_EVENT_SLEEP;

        // try getting next task for scheduling
        next = m_strategy.template GetNext<KernelTask>();

        // sleep-aware strategy returns nullptr if no active tasks available
        if (next != nullptr)
        {
            // strategy must provide active-only task
            STK_ASSERT(!next->IsSleeping());

            // if was sleeping, process wake event first
            type = (m_fsm_state == FSM_STATE_SLEEPING ? FSM_EVENT_WAKE : FSM_EVENT_SWITCH);
        }
        // start sleeping
        else
        {
            if __stk_constexpr_cpp17 (IsDynamicMode())
            {
                // if nullptr is returned then either strategy has all tasks sleeping or none left,
                // if KERNEL_DYNAMIC mode and no tasks left then exit from scheduling
                if (m_strategy.GetSize() == 0U)
                {
                    next = nullptr;
                    type = FSM_EVENT_EXIT;
                }
            }
        }

        return type;
    }

    /*! \brief      Get new FSM state.
        \param[out] next: Next kernel task to which Kernel can switch.
        \return     FSM state.
    */
#ifdef _STK_UNDER_TEST
    virtual
#endif
    EFsmState GetNewFsmState(KernelTask *&next)
    {
        STK_ASSERT(IsValidFsmState(m_fsm_state));
        return m_fsm[m_fsm_state][FetchNextEvent(next)];
    }

    /*! \brief      Update FSM state.
        \param[out] idle: Stack of the task which must enter Idle state.
        \param[out] active: Stack of the task which must enter Active state (to which context will switch).
        \return     \c true if a context switch is required (\a idle and \a active are valid).
    */
    bool UpdateFsmState(Stack *&idle, Stack *&active)
    {
        KernelTask *const now = m_task_now, *next = nullptr;
        bool switch_context = false;

        const EFsmState new_state = GetNewFsmState(next);

        switch (new_state)
        {
        case FSM_STATE_SWITCHING:
            switch_context = StateSwitch(now, next, idle, active);
            m_fsm_state = new_state;
            break;
        case FSM_STATE_SLEEPING:
            switch_context = StateSleep(now, next, idle, active);
            m_fsm_state = new_state;
            break;
        case FSM_STATE_WAKING:
            switch_context = StateWake(now, next, idle, active);
            m_fsm_state = new_state;
            break;
        case FSM_STATE_EXITING:
            switch_context = StateExit(now, next, idle, active);
            m_fsm_state = new_state;
            break;
        case FSM_STATE_NONE:
            break; // valid intermittent non-persisting state: no-transition
        case FSM_STATE_MAX:
        default:   // invalid state value
            STK_KERNEL_PANIC(KERNEL_PANIC_BAD_STATE);
            break;
        }

        return switch_context;
    }

    /*! \brief      Switches contexts.
        \note       FSM state: stk::FSM_STATE_SWITCHING.
        \param[in]  now: Currently active kernel task.
        \param[in]  next: Next kernel task.
        \param[out] idle: Stack of the task which must enter Idle state.
        \param[out] active: Stack of the task which must enter Active state (to which context will switch).
    */
    bool StateSwitch(KernelTask *now, KernelTask *next, Stack *&idle, Stack *&active)
    {
        STK_ASSERT(now != nullptr);
        STK_ASSERT(next != nullptr);

        bool switch_context = false;

        // if equal: do not switch context because task did not change
        if (next != now)
        {
            idle   = now->GetUserStackPtr();
            active = next->GetUserStackPtr();

            // if stack memory is exceeded these assertions will be hit
        #if STK_STACK_GUARD
            if (now->IsBusy())
            {
                // current task could exit, thus we check it with IsBusy to avoid referencing nullptr returned by GetUserTask()
                STK_ASSERT(now->GetUserTask()->GetStack()[0] == STK_STACK_MEMORY_FILLER);
            }
            STK_ASSERT(next->GetUserTask()->GetStack()[0] == STK_STACK_MEMORY_FILLER);
        #endif

            m_task_now = next;

            if __stk_constexpr_cpp17 (IsHrtMode())
            {
                if (now->m_hrt[0].done)
                {
                    now->HrtOnSwitchedOut();
                    next->HrtOnSwitchedIn();
                }
            }

            switch_context = true;
        }

        return switch_context;
    }

    /*! \brief      Wakes up after sleeping.
        \note       FSM state: stk::FSM_STATE_WAKING.
        \param[in]  now: Currently active kernel task (ignored).
        \param[in]  next: Next kernel task.
        \param[out] idle: Stack of the task which must enter Idle state.
        \param[out] active: Stack of the task which must enter Active state (to which context will switch).
    */
    bool StateWake(KernelTask *now, KernelTask *next, Stack *&idle, Stack *&active)
    {
        STK_UNUSED(now);

        STK_ASSERT(next != nullptr);

        idle   = &m_sleep_trap[0].stack;
        active = next->GetUserStackPtr();

        // if stack memory is exceeded these assertions will be hit
        STK_ASSERT(m_sleep_trap[0].memory[0] == STK_STACK_MEMORY_FILLER);
    #if STK_STACK_GUARD
        STK_ASSERT(next->GetUserTask()->GetStack()[0] == STK_STACK_MEMORY_FILLER);
    #endif

        m_task_now = next;

        if __stk_constexpr_cpp17 (IsHrtMode())
        {
            next->HrtOnSwitchedIn();
        }

        return true; // switch context
    }

    /*! \brief      Enters into a sleeping mode.
        \note       FSM state: stk::FSM_STATE_SLEEPING.
        \param[in]  now: Currently active kernel task.
        \param[in]  next: Next kernel task (ignored).
        \param[out] idle: Stack of the task which must enter Idle state.
        \param[out] active: Stack of the task which must enter Active state (to which context will switch).
    */
    bool StateSleep(KernelTask *now, KernelTask *next, Stack *&idle, Stack *&active)
    {
        STK_UNUSED(next);

        STK_ASSERT(now != nullptr);
        STK_ASSERT(m_sleep_trap[0].stack.SP != 0);

        idle   = now->GetUserStackPtr();
        active = &m_sleep_trap[0].stack;

        m_task_now = m_strategy.template GetFirst<KernelTask>();

        if __stk_constexpr_cpp17 (IsHrtMode())
        {
            if (!now->IsPendingRemoval())
            {
                now->HrtOnSwitchedOut();
            }
        }

        return true; // switch context
    }

    /*! \brief      Exits from scheduling.
        \note       FSM state: stk::FSM_STATE_EXITING.
        \note       Exits only if stk::KERNEL_DYNAMIC mode is specified, otherwise ignored.
        \param[in]  now: Currently active kernel task (ignored).
        \param[in]  next: Next kernel task (ignored).
        \param[out] idle: Stack of the task which must enter Idle state.
        \param[out] active: Stack of the task which must enter Active state (to which context will switch).
    */
    bool StateExit(KernelTask *now, KernelTask *next, Stack *&idle, Stack *&active)
    {
        STK_UNUSED(now);
        STK_UNUSED(next);

        if __stk_constexpr_cpp17 (IsDynamicMode())
        {
            // dynamic tasks are not supported if main processes's stack memory is not provided in Start()
            STK_ASSERT(m_exit_trap[0].stack.SP != 0);

            idle   = nullptr;
            active = &m_exit_trap[0].stack;

            m_task_now = nullptr;

            m_platform.Stop();
        }
        else
        {
            STK_UNUSED(idle);
            STK_UNUSED(active);
        }

        return false;
    }

    /*! \brief     Check whether Initialize() has been called and completed successfully.
        \return    \c true if Initialize() was called, \c false otherwise.
    */
    bool IsInitialized() const { return (m_kstate != KSTATE_INACTIVE); }

#if STK_SEGGER_SYSVIEW
    /*! \brief      Emit SEGGER SystemView task registration info for a kernel task.
        \param[in]  task: Kernel task to register. Must be bound (IsBusy() == true).
        \note       Only compiled when STK_SEGGER_SYSVIEW is enabled.
    */
    void SendTaskTraceInfo(KernelTask *task)
    {
        STK_ASSERT(task->IsBusy());

        const IStackMemory *stack_mem = task->GetUserTask();
        const size_t total_words = stack_mem->GetStackSize();
        const size_t free_words = stack_mem->GetStackSpace();
        const size_t used_words = total_words - free_words;

        const SEGGER_SYSVIEW_TASKINFO info =
        {
            .TaskID     = task->GetUserStackPtr()->tid.Value,
            .sName      = task->GetUserTask()->GetTraceName(),
            .Prio       = static_cast<U32>(task->GetWeight()),
            .StackBase  = hw::PtrToWord(stack_mem->GetStack()),
            .StackSize  = static_cast<U32>(total_words * sizeof(Word)),
            .StackUsage = static_cast<U32>(used_words * sizeof(Word))
        };
        SEGGER_SYSVIEW_SendTaskInfo(&info);
    }
#endif

    // If hit here: Kernel<N> expects at least 1 task, e.g. N > 0
    STK_STATIC_ASSERT_N(TASKS_MAX, TASKS_MAX != 0U);

    // If hit here: Kernel mode must be assigned.
    STK_STATIC_ASSERT_N(KERNEL_MODE_MUST_BE_SET, (TMode != 0U));

    // If hit here: KERNEL_STATIC and KERNEL_DYNAMIC can not be mixed, either one of these is possible.
    STK_STATIC_ASSERT_N(KERNEL_MODE_MIX_NOT_ALLOWED,
        (!(HasMode(TMode, KERNEL_STATIC) && HasMode(TMode, KERNEL_DYNAMIC))));

    // If hit here: KERNEL_HRT must accompany KERNEL_STATIC or KERNEL_DYNAMIC.
    STK_STATIC_ASSERT_N(KERNEL_MODE_HRT_ALONE, (!HasMode(TMode, KERNEL_HRT) ||
        HasMode(TMode, KERNEL_STATIC) || HasMode(TMode, KERNEL_DYNAMIC)));

    // If hit here: KERNEL_TICKLESS is incompatible with KERNEL_HRT. Tickless suppresses the timer,
    // which destroys the precise periodicity HRT depends on.
    STK_STATIC_ASSERT_N(TICKLESS_HRT_CONFLICT,
        (!HasMode(TMode, KERNEL_TICKLESS) || !HasMode(TMode, KERNEL_HRT)));

    // If hit here: KERNEL_TIMESLICE is incompatible with KERNEL_HRT, HRT tasks are scheduled by
    // periodicity and Yield() signals job completion.
    STK_STATIC_ASSERT_N(TIMESLICE_HRT_CONFLICT,
        (!HasMode(TMode, KERNEL_TIMESLICE) || !HasMode(TMode, KERNEL_HRT)));

    // If hit here: KERNEL_TIMESLICE requires a strategy with a sticky GetNext() and OnTaskTimeSlice()
    // (TIMESLICE_API == 1), e.g. SwitchStrategyPT32_TS.
    STK_STATIC_ASSERT_N(TIMESLICE_STRATEGY_UNSUPPORTED,
        (!HasMode(TMode, KERNEL_TIMESLICE) || (TStrategy::TIMESLICE_API != 0)));

    // If hit here: Strategy which supports Priority Inheritance API must also support Weight API.
    STK_STATIC_ASSERT_N(KERNEL_MODE_MUST_BE_SET, (TStrategy::PRIORITY_INHERITANCE_API && TStrategy::WEIGHT_API) ||
        !TStrategy::PRIORITY_INHERITANCE_API);

    /*! \typedef TaskStorageType
        \brief   KernelTask array type used as a storage for the KernelTask instances.
    */
    typedef KernelTask TaskStorageType[TASKS_MAX];

    /*! \class SleepTrapStack
        \brief Storage bundle for the sleep trap: a Stack descriptor paired with its backing memory.

        \note  The sleep trap executes when all user tasks are simultaneously sleeping, putting the
               CPU into a low-power WFI state until the next tick wakes a task.
        \note  Exactly one sleep trap is always allocated regardless of kernel mode.
    */
    struct SleepTrapStack
    {
        typedef SleepTrapStackMemory::MemoryType Memory;

        Stack  stack;  //!< Stack descriptor (SP register value + access mode). Initialized by InitTraps() on every Start().
        Memory memory; //!< Backing stack memory array. Size: STK_SLEEP_TRAP_STACK_SIZE elements of Word.
    };

    /*! \class ExitTrapStack
        \brief Storage bundle for the exit trap: a Stack descriptor paired with its backing memory.

        \note  The exit trap executes when all user tasks have exited (KERNEL_DYNAMIC only),
               restoring the CPU context to the point immediately after IKernel::Start() was called
               so the application can continue after scheduling ends.
        \note  Allocated only in KERNEL_DYNAMIC mode (zero-size otherwise, via STK_ALLOCATE_COUNT).
    */
    struct ExitTrapStack
    {
        typedef ExitTrapStackMemory::MemoryType Memory;

        Stack  stack;  //!< Stack descriptor (SP register value + access mode). Initialized by InitTraps() on every Start().
        Memory memory; //!< Backing stack memory array. Size: STACK_SIZE_MIN elements of Word.
    };

    /*! \typedef SyncObjectList
        \brief   Intrusive list of active ISyncObject instances registered with this kernel.
                 The waiters of each sync object in this list are ticked every kernel tick for
                 timeout tracking (see KernelService::TickSyncObject). Allocated only when KERNEL_SYNC
                 is set (zero-size otherwise).
    */
    typedef ISyncObject::ListHeadType SyncObjectList;

    KernelService    m_service;         //!< Kernel service singleton exposed to running tasks via IKernelService::GetInstance().
    TPlatform        m_platform;        //!< Platform driver (SysTick, PendSV, context switch implementation).
    TStrategy        m_strategy;        //!< Task-switching strategy (determines which task runs next).
    KernelTask      *m_task_now;        //!< Currently executing task, or \c nullptr before Start() or after all tasks exit.
    TaskStorageType  m_task_storage;    //!< Static pool of TSize KernelTask slots (free slots have m_user == nullptr).
    SleepTrapStack   m_sleep_trap[1];   //!< Sleep trap (always present): executed when all tasks are sleeping.
    ExitTrapStack    m_exit_trap[ArraySize<TMode, KERNEL_DYNAMIC, 1U, 0U>::Value]; //!< Exit trap: zero-size in KERNEL_STATIC mode; one entry in KERNEL_DYNAMIC mode.
    EFsmState        m_fsm_state;       //!< Current FSM state. Drives context-switch decision on every tick.
    EKernelState m_kstate;     //!< Current kernel state.
    TickMaskType     m_tick_mask;       //!< Bit per task slot which needs tick work (see UpdateTaskState).
    SyncObjectList   m_sync_list[ArraySize<TMode, KERNEL_SYNC, 1U, 0U>::Value]; //!< List of active sync objects. Zero-size (no memory) if KERNEL_SYNC is not set.

    static constexpr EFsmState m_fsm[FSM_STATE_MAX][FSM_EVENT_MAX] = {
    //    FSM_EVENT_SWITCH     FSM_EVENT_SLEEP     FSM_EVENT_WAKE    FSM_EVENT_EXIT
        { FSM_STATE_SWITCHING, FSM_STATE_SLEEPING, FSM_STATE_NONE,   FSM_STATE_EXITING }, // FSM_STATE_SWITCHING
        { FSM_STATE_NONE,      FSM_STATE_NONE,     FSM_STATE_WAKING, FSM_STATE_EXITING }, // FSM_STATE_SLEEPING
        { FSM_STATE_SWITCHING, FSM_STATE_SLEEPING, FSM_STATE_NONE,   FSM_STATE_EXITING }, // FSM_STATE_WAKING
        { FSM_STATE_NONE,      FSM_STATE_NONE,     FSM_STATE_NONE,   FSM_STATE_NONE    }  // FSM_STATE_EXITING
    }; //!< Compile-time FSM transition table. Indexed as m_fsm[current_state][event] -> next_state.
       //!< FSM_STATE_NONE as a next-state means "no transition": the FSM stays in the current state.
       //!< Updated by UpdateFsmState() each tick via GetNewFsmState() -> FetchNextEvent().
};

template <uint8_t TMode, uint32_t TSize, class TStrategy, class TPlatform>
constexpr typename Kernel<TMode, TSize, TStrategy, TPlatform>::EFsmState
    Kernel<TMode, TSize, TStrategy, TPlatform>::m_fsm[][Kernel<TMode, TSize, TStrategy, TPlatform>::FSM_EVENT_MAX];

} // namespace stk

#endif /* STK_H_ */
