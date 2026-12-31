/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STK_STRATEGY_FPRIORITY_H_
#define STK_STRATEGY_FPRIORITY_H_

/*! \file  stk_strategy_fpriority.h
    \brief Fixed-priority preemptive task-switching strategy with round-robin within each
           priority level (stk::sched::SwitchStrategyFixedPriority / stk::sched::SwitchStrategyFP32, and the no-sleep-yield
           variant stk::sched::SwitchStrategyFP32_NSY, and the 64-level stk::sched::SwitchStrategyFP64 / stk::sched::SwitchStrategyFP64_NSY).
*/

#include "stk_common.h"
#include "stk_priority_bitmap.h"

namespace stk {
namespace sched {

/*! \class SwitchStrategyFixedPriority
    \brief Fixed-priority preemptive scheduling strategy with round-robin arbitration
           within each priority level.

    \tparam MAX_PRIORITIES  Number of distinct priority levels. Must be in the range
                            [1, PriorityBitmapTraits<ReadyBitmap>::CAPACITY] (enforced by a compile-time
                            assertion) and not exceed 32768 (priority is stored as \c uint16_t, the same ceiling as
                            SwitchStrategyPreemptionThreshold; the default PriorityBitmap<> tops out at 1024). Bit \c i of
                            \c m_ready_bitmap represents priority level \c i.
                            The concrete aliases SwitchStrategyFP32 and SwitchStrategyFP64 use
                            MAX_PRIORITIES = 32 and 64 respectively.
    \tparam NoSleepYield    If true, Yield() keeps the task in the runnable set and hands the CPU
                            to the next task at the \e same priority level (see OnTaskYield). If false
                            (default), the kernel performs the legacy yield: the task sleeps for
                            YIELD_TICKS, which also lets lower-priority tasks run during that tick.
    \tparam ReadyBitmap     Type of the ready-priorities bitmap (\c m_ready_bitmap). Defaults to \c uint32_t
                            for MAX_PRIORITIES <= 32, to \c uint64_t for <= 64 and to PriorityBitmap<> (multi-word, 96..1024 bits)
                            above that. Can be any unsigned integer type, PriorityBitmap<BITS>, or a user-defined
                            class for which a PriorityBitmapTraits specialization is provided.

    \par Priority assignment
    Each task's priority is its weight (\c IKernelTask::GetWeight()), narrowed to \c uint16_t, and must
    be in the range [0, MAX_PRIORITIES - 1] (checked on the raw weight). Configure a task's priority by
    overriding \c ITask::GetWeight() to return the desired level. While a task inherits a higher weight
    (priority inheritance) its priority is the inherited one, the strategy is notified by OnTaskWeightChange().

    \par Scheduling rules
    - The highest runnable priority level is always selected. A task at priority \c N will
      never run while any task at priority > \c N is runnable.
    - Tasks at the same priority level are scheduled in round-robin order (one tick slice
      each), using a per-level cursor (\c m_prev[prio]).
    - Higher numeric value = higher priority. 0 is the lowest, MAX_PRIORITIES - 1 is highest.

    \par No-sleep yield
    When \c NoSleepYield is true, OnTaskYield() moves the yielding task's per-level cursor onto the
    task itself, so the following GetNext() returns its successor at the same priority level. If the
    task is alone at its level, it is selected again (no context switch): a yield never hands the
    CPU to a lower priority level, unlike the legacy sleep-based yield.

    \par Current-priority cursor cache
    \c m_ready_bitmap is a bitmask (of type \c ReadyBitmap) where bit \c i is set whenever priority
    level \c i has at least one runnable task. \c m_current_prev caches the round-robin cursor for
    the currently highest runnable priority, allowing GetNext() to avoid indexing \c m_prev[].
    \c m_current_priority identifies that level. The cache is switched when a higher-priority level
    becomes non-empty or the current highest level becomes empty. A null \c m_current_prev means no
    runnable tasks. Bitmap operations remain delegated to PriorityBitmapTraits.

    \note  Uses the Weight API (WEIGHT_API = 1): \c GetWeight() is interpreted as the task's
           priority level. The strategy itself never calls SetCurrentWeight() / GetCurrentWeight()
           (the kernel uses them to keep the inherited weight).
    \note  Requires the kernel Sleep API (SLEEP_EVENT_API = 1): OnTaskSleep() and OnTaskWake()
           maintain the per-priority runnable lists and keep \c m_ready_bitmap accurate.
    \see   SwitchStrategyFP32, SwitchStrategyFP32_NSY, ITaskSwitchStrategy, ITask::GetWeight
*/
template <uint16_t MAX_PRIORITIES, bool NoSleepYield = false,
          class ReadyBitmap = typename ReadyBitmapSelect<MAX_PRIORITIES>::Type>
class SwitchStrategyFixedPriority final : public ITaskSwitchStrategy
{
public:
    /*! \enum  EConfig
        \brief Compile-time capability flags reported to the kernel.
    */
    enum EConfig
    {
        RUNTIME_WEIGHT_API       = 1, //!< SetWeight() is supported.
        WEIGHT_API               = 1, //!< This strategy interprets GetWeight() as the task's fixed priority level (0 .. MAX_PRIORITIES - 1). Dynamic weight functions are not used.
        SLEEP_EVENT_API          = 1, //!< This strategy requires OnTaskSleep() / OnTaskWake() events to maintain per-priority runnable lists and keep \c m_ready_bitmap accurate.
        DEADLINE_MISSED_API      = 0, //!< This strategy does not use OnTaskDeadlineMissed() events.
        PRIORITY_INHERITANCE_API = 1, //!< This strategy handles OnTaskWeightChange() events to support priority inheritance.
        NOSLEEP_YIELD_API        = NoSleepYield, //!< (1) enables OnTaskYield(): yielding task stays runnable and hands the CPU to same-priority peers.
        TIMESLICE_API            = 0, //!< This strategy does not support KERNEL_TIMESLICE mode.
        WAIT_ORDER_HINT          = WAIT_ORDER_PRIORITY //!< Weight is the priority: the highest priority (effective weight, inherited one included) is served first (see EWaitOrder).
    };

    /*! \enum  EPriority
        \brief Symbolic priority level constants for common use cases.
        \note  Concrete values depend on MAX_PRIORITIES. For SwitchStrategyFP32 (MAX_PRIORITIES = 32):
               PRIORITY_HIGHEST = 31, PRIORITY_HIGH = 23, PRIORITY_ABOVE_NORMAL = 17,
               PRIORITY_NORMAL = 16, PRIORITY_BELOW_NORMAL = 15, PRIORITY_LOWER = 8,
               PRIORITY_ABOVE_LOWEST = 1, PRIORITY_LOWEST = 0.
               For SwitchStrategyFP64 (MAX_PRIORITIES = 64): PRIORITY_HIGHEST = 63, PRIORITY_HIGH = 47,
               PRIORITY_ABOVE_NORMAL = 33, PRIORITY_NORMAL = 32, PRIORITY_BELOW_NORMAL = 31,
               PRIORITY_LOWER = 16, PRIORITY_ABOVE_LOWEST = 1, PRIORITY_LOWEST = 0.
    */
    enum EPriority
    {
        PRIORITY_HIGHEST      = (MAX_PRIORITIES - 1),     //!< Highest available priority level.
        PRIORITY_HIGH         = ((MAX_PRIORITIES / 2) + (MAX_PRIORITIES - 1)) / 2, //!< High priority; mid-point between NORMAL and HIGHEST.
        PRIORITY_ABOVE_NORMAL = (MAX_PRIORITIES / 2) + 1, //!< Slightly elevated priority; one step above NORMAL.
        PRIORITY_NORMAL       = (MAX_PRIORITIES / 2),     //!< Mid-range priority level (MAX_PRIORITIES / 2).
        PRIORITY_BELOW_NORMAL = (MAX_PRIORITIES / 2) - 1, //!< Slightly reduced priority; one step below NORMAL.
        PRIORITY_LOWER        = (MAX_PRIORITIES / 4),     //!< Lower priority; mid-point between LOWEST and NORMAL.
        PRIORITY_ABOVE_LOWEST = (0 + 1),                  //!< Slightly elevated low priority; one step above LOWEST.
        PRIORITY_LOWEST       = 0                         //!< Lowest priority level; tasks only run when idle.
    };

    /*! \brief Construct an empty strategy with all priority levels empty, a clear bitmap, and null cursors.
        \note  A compile-time assertion enforces 1 <= MAX_PRIORITIES <= BitmapTraits::CAPACITY, i.e. the number
               of bits the \c ReadyBitmap type can hold. Instantiating with more priorities is a compile error.
        \note  \c m_ready_bitmap is value-initialized, so a user-defined \c ReadyBitmap must be default-constructible
               into the empty state.
    */
    explicit SwitchStrategyFixedPriority()
        : m_tasks(), m_sleep(), m_ready_bitmap(), m_current_priority(static_cast<Priority>(MAX_PRIORITIES)),
          m_current_prev(nullptr), m_prev()
    {
        STK_STATIC_ASSERT_DESC_N(MinPrio, MAX_PRIORITIES >= 1U, "MAX_PRIORITIES must be at least 1");
        STK_STATIC_ASSERT_DESC_N(MaxPrio, MAX_PRIORITIES <= static_cast<uint32_t>(BitmapTraits::CAPACITY), "MAX_PRIORITIES exceeds ReadyBitmap width");
        STK_STATIC_ASSERT_DESC_N(MaxIdx, MAX_PRIORITIES <= 32768U, "MAX_PRIORITIES exceeds 32768 (priority is uint16_t)");
    }

    /*! \brief Destructor.
        \note  MISRA deviation: [STK-DEV-005] Rule 10-3-2.
    */
    STK_VIRT_DTOR ~SwitchStrategyFixedPriority() = default;

    /*! \brief     Add task to the runnable set at its fixed priority level.
        \param[in] task: Task to add. Must not be \c NULL and must not already be in any list.
        \note      Priority is extracted from \c GetWeight(). The weight must be in
                   [0, MAX_PRIORITIES) (asserted before it is narrowed to the \c Priority type);
                   passing a task whose GetWeight() is out of range is a programming error.
        \note      Delegates to AddActive() which appends the task to \c m_tasks[prio], sets
                   \c m_ready_bitmap bit \c prio if this is the first task at that level, and
                   initializes the per-level cursor. It also updates the cached current-priority cursor
                   if this level becomes the highest runnable level.
        \note      Tail-cursor invariant (same as RR): if the effective cursor for this level was
                   pointing at the tail before insertion, it is advanced to the new tail so GetNext()
                   will include the new task in the very next rotation at this priority level.
        \tparam    TTask: Task type, derived from IKernelTask (the kernel passes its final task type: per-task calls become direct).
    */
    template <class TTask>
    void AddTask(TTask *task)
    {
        STK_ASSERT(task != nullptr);
        STK_ASSERT(task->GetHead() == nullptr);
        STK_ASSERT(IsWeightValid(task->GetWeight()));

        const Priority prio = GetTaskPriority(task);
        IKernelTask *cursor = ((prio == m_current_priority) ? m_current_prev : m_prev[prio]);
        const bool is_tail = (cursor == m_tasks[prio].GetLast());

        AddActive(task);

        // if pointer was pointing to the tail, become a tail
        if (is_tail)
        {
            m_prev[prio] = task;
            if (prio == m_current_priority)
            {
                m_current_prev = task;
            }
        }
    }

    /*! \brief     Remove task from whichever list it currently occupies.
        \param[in] task: Task to remove. Must not be \c NULL and must belong to either
                   \c m_tasks[priority] or \c m_sleep (asserted).
        \note      Dispatch checks \c m_sleep first (reversed from the RR/SWRR pattern).
                   If sleeping, simply unlinks from \c m_sleep. If runnable, delegates to
                   RemoveActive() which also updates the cursor and clears the bitmap bit
                   if the priority level becomes empty.
        \tparam    TTask: Task type, derived from IKernelTask (the kernel passes its final task type: per-task calls become direct).
    */
    template <class TTask>
    void RemoveTask(TTask *task)
    {
        STK_ASSERT(task != nullptr);
        STK_ASSERT(GetSize() != 0U);
        STK_ASSERT((task->GetHead() == &m_tasks[GetTaskPriority(task)]) || (task->GetHead() == &m_sleep));

        if (task->GetHead() == &m_sleep)
        {
            m_sleep.Unlink(task);
        }
        else
        {
            RemoveActive(task, GetTaskPriority(task));
        }
    }

    /*! \brief     Select and return the next task to run.
        \return    The next task in the highest runnable priority level's round-robin rotation,
                   or \c nullptr if no runnable tasks exist (\c m_current_prev is null, kernel sleeps).
        \note      The current-level cursor is cached in \c m_current_prev, so this hot path does
                   not index \c m_prev[] or scan the ready bitmap. The per-level cursor is saved to
                   \c m_prev[] only when switching away from that priority level.
        \note      Tasks at a lower priority are never returned while any higher-priority task
                   is runnable. The cached current priority is changed on runnable-set transitions.
        \tparam    TTask: Task type, derived from IKernelTask (the kernel passes its final task type: per-task calls become direct).
    */
    template <class TTask>
    TTask *GetNext()
    {
        IKernelTask *next = m_current_prev;

        if (next != nullptr)
        {
            next = (*next->GetNext());
            m_current_prev = next;
        }

        return static_cast<TTask *>(next);
    }

    /*! \brief     Get the first task in the managed set (used by the kernel for initial scheduling).
        \return    The first task in the highest runnable priority level if any task is runnable
                   (bitmap non-empty); otherwise the first task in \c m_sleep.
                   Asserts if the combined set is empty (GetSize() == 0).
        \note      Uses the cached current cursor to determine whether any runnable task exists,
                   consistent with GetNext(). The sleep fallback allows the kernel to identify any
                   task even when all are currently sleeping.
        \tparam    TTask: Task type, derived from IKernelTask (the kernel passes its final task type: per-task calls become direct).
    */
    template <class TTask>
    TTask *GetFirst()
    {
        STK_ASSERT(GetSize() != 0U);

        IKernelTask *first_task = nullptr;

        if (m_current_prev == nullptr)
        {
            first_task = (*m_sleep.GetFirst());
        }
        else
        {
            first_task = (*m_tasks[m_current_priority].GetFirst());
        }

        return static_cast<TTask *>(first_task);
    }

    /*! \brief  Get the total number of tasks managed by this strategy.
        \return Sum of tasks across all priority levels in \c m_tasks plus tasks in \c m_sleep.
        \note   O(MAX_PRIORITIES): iterates all priority levels to accumulate the count.
                Unlike the RR and SWRR strategies this is not O(1).
    */
    size_t GetSize() const override
    {
        size_t total = m_sleep.GetSize();
        for (uint16_t i = 0U; i < MAX_PRIORITIES; ++i)
        {
            total += m_tasks[i].GetSize();
        }

        return total;
    }

    /*! \brief     Notification that a task has entered the sleeping state.
        \param[in] task: The task that is now sleeping. Must be in \c m_tasks[priority] (asserted).
        \note      Delegates to RemoveActive() which unlinks the task from its priority level list,
                   updates the per-level/current cursor, and clears bit \c prio in \c m_ready_bitmap if
                   this was the last runnable task at that level. Then appends the task to \c m_sleep.
        \tparam    TTask: Task type, derived from IKernelTask (the kernel passes its final task type: per-task calls become direct).
    */
    template <class TTask>
    void OnTaskSleep(TTask *task)
    {
        STK_ASSERT(task != nullptr);
        STK_ASSERT(task->IsSleeping());
        STK_ASSERT(task->GetHead() == &m_tasks[GetTaskPriority(task)]);

        RemoveActive(task, GetTaskPriority(task));
        m_sleep.LinkBack(task);
    }

    /*! \brief     Notification that a task has become runnable again.
        \param[in] task: The task that woke up. Must be in \c m_sleep (asserted).
        \note      Unlinks the task from \c m_sleep and delegates to AddActive() which appends
                   it to \c m_tasks[priority], sets the bitmap bit if the level was empty, and updates
                   the cached current cursor if it becomes the highest runnable level.
        \note      Unlike SwitchStrategySmoothWeightedRoundRobin, no priority boost is applied.
                   The waking task re-enters its natural priority level and waits its turn in
                   the round-robin rotation at that level. Its preemption guarantee is provided
                   solely by its fixed priority relative to other runnable levels.
        \tparam    TTask: Task type, derived from IKernelTask (the kernel passes its final task type: per-task calls become direct).
    */
    template <class TTask>
    void OnTaskWake(TTask *task)
    {
        STK_ASSERT(task != nullptr);
        STK_ASSERT(!task->IsSleeping());
        STK_ASSERT(task->GetHead() == &m_sleep);

        m_sleep.Unlink(task);
        AddActive(task);
    }

    /*! \brief     Move a runnable task to a new priority level after its weight changed.
        \param[in] task: Task whose weight was just updated.
        \param[in] old_weight: Priority level the task occupied before the change.
        \note      Removes from the old-priority list (using old_weight to locate it),
                   then re-inserts via AddActive() which reads the new GetWeight().
                   m_ready_bitmap is updated by both RemoveActive and AddActive.
        \note      No-op if old and new priority are identical.
        \note      Called from within a hw::CriticalSection.
        \tparam    TTask: Task type, derived from IKernelTask (the kernel passes its final task type: per-task calls become direct).
    */
    template <class TTask>
    void OnTaskWeightChange(TTask *task, Weight old_weight)
    {
        const Priority old_prio = GetTaskPriorityFromWeight(old_weight);

        STK_ASSERT(IsWeightValid(task->GetWeight()));
        STK_ASSERT(IsWeightValid(old_weight));

        if (task->GetHead() != &m_sleep)
        {
            STK_ASSERT(task->GetHead() == &m_tasks[old_prio]);

            // remove from the old priority list
            RemoveActive(task, old_prio);

            // re-add to the current priority list
            AddActive(task);
        }
    }

    /*! \brief     A woken task of a strictly higher priority preempts the running one.
        \see       ITaskSwitchStrategy::IsPreemptedBy
        \tparam    TTask: Task type, derived from IKernelTask (the kernel passes its final task type: per-task calls become direct).
    */
    template <class TTask>
    bool IsPreemptedBy(TTask *running, TTask *woken)
    {
        return (GetTaskPriority(woken) > GetTaskPriority(running));
    }

    /*! \brief     Notification that the running task called Yield() (non-HRT kernel modes only).
        \param[in] task: Pointer to the yielding task, currently in the runnable set.
        \return    \c true if the strategy handled the yield itself: the task stays runnable (it is
                   NOT put to sleep) and the following GetNext() returns its successor at the same
                   priority level, or the task itself if it is alone at its level (a yield never
                   selects a lower priority level); \c false if the kernel shall perform the legacy
                   yield, i.e. sleep the task for YIELD_TICKS.
        \note      If a higher priority level became ready in the meantime it is selected as usual;
                   the yielding task then only loses its place in its own level's rotation.
        \note      Called from within a hw::CriticalSection.
        \tparam    TTask: Task type, derived from IKernelTask (the kernel passes its final task type: per-task calls become direct).
    */
    template <class TTask>
    bool OnTaskYield(TTask *task)
    {
        if __stk_constexpr_cpp17 (NoSleepYield)
        {
            STK_ASSERT(task != nullptr);

            bool handled = false;
            const Priority prio = GetTaskPriority(task);

            if (task->GetHead() == &m_tasks[prio])
            {
                if (prio == m_current_priority)
                {
                    m_current_prev = task;
                }
                else
                {
                    m_prev[prio] = task;
                }

                handled = true; // GetNext() returns task's successor at this level (or task itself if alone)
            }

            return handled;
        }
        else
        {
            STK_UNUSED(task);
            return false;
        }
    }

protected:
    //! Priority type, wide enough for the 1024 levels of the largest PriorityBitmap and for custom wider bitmaps.
    typedef uint16_t Priority;

    //! Bitmap operations (set/clear/empty/highest-set) for the \c ReadyBitmap type.
    typedef PriorityBitmapTraits<ReadyBitmap> BitmapTraits;

    /*! \brief     Append a task to its priority level's runnable list and update the bitmap.
        \param[in] task: Task to make runnable.
        \note      Appends to the back of \c m_tasks[prio].
        \note      Bitmap and per-level cursor are updated when the level was previously empty
                   (GetSize() == 1 after LinkBack). If this is the first runnable level or it has
                   higher priority than the current level, the current-level cursor cache is switched
                   to this level. When switching away, the old current cursor is saved in m_prev[].
    */
    template <class TTask>
    void AddActive(TTask *task)
    {
        const Priority prio = GetTaskPriority(task);

        m_tasks[prio].LinkBack(task);

        if (m_tasks[prio].GetSize() == 1U)
        {
            BitmapTraits::Set(m_ready_bitmap, prio);

            if ((m_current_prev == nullptr) || (prio > m_current_priority))
            {
                if (m_current_prev != nullptr)
                {
                    // preserve the cursor of the previously selected priority level.
                    m_prev[m_current_priority] = m_current_prev;
                }

                m_current_priority = prio;
                m_current_prev = task;
            }
            else
            {
                m_prev[prio] = task;
            }
        }
    }

    /*! \brief     Remove a task from its priority level's runnable list and update the bitmap/cursor.
        \param[in] task: Runnable task to remove.
        \param[in] prio: Priority of the task with which it was registered with AddActive.
        \note      Cursor update algorithm (same as SwitchStrategyRoundRobin::RemoveActive, applied
                   per priority level):
                   - Capture \c next = task->GetNext() \e before unlinking.
                   - For the current level, the live cursor is \c m_current_prev; for other levels,
                     it is \c m_prev[prio]. If that cursor points at the removed task, step it back
                     to the predecessor of the successor so the next GetNext() returns the successor.
                   - If \c next == \c task (last task at this level), clear its cursor and bitmap bit.
                     If this was the current level, select the next highest ready level from the
                     remaining bitmap and restore its saved cursor, or clear the current cache.
    */
    void RemoveActive(IKernelTask *task, const Priority prio)
    {
        IKernelTask *const next         = (*task->GetNext());
        const bool is_current_level     = (prio == m_current_priority);
        IKernelTask **const cursor_slot = (is_current_level ? &m_current_prev : &m_prev[prio]);
        IKernelTask *const cursor       = (*cursor_slot);

        m_tasks[prio].Unlink(task);

        if (next == task)
        {
            m_prev[prio] = nullptr;
            BitmapTraits::Clear(m_ready_bitmap, prio);

            if (is_current_level)
            {
                if (BitmapTraits::IsEmpty(m_ready_bitmap))
                {
                    m_current_prev     = nullptr;
                    m_current_priority = static_cast<Priority>(MAX_PRIORITIES);
                }
                else
                {
                    // save no cursor for the removed level; restore the next-highest level's cursor
                    m_current_priority = GetHighestReadyPriority(m_ready_bitmap);
                    m_current_prev     = m_prev[m_current_priority];
                }
            }
        }
        else if (cursor == task)
        {
            // step back so that the next GetNext() returns the removed task's successor
            (*cursor_slot) = (*next->GetPrev());
        }
    }

    /*! \brief     Check that a weight is a valid priority level, [0, MAX_PRIORITIES).
        \param[in] weight: Weight of the task read from \c GetWeight().
        \note      Checked on the raw weight: narrowing to Priority first would alias negative or
                   too large weights onto valid levels.
    */
    static __stk_forceinline bool IsWeightValid(int32_t weight)
    {
        return ((weight >= 0) && (weight < static_cast<int32_t>(MAX_PRIORITIES)));
    }

    /*! \brief     Get priority from the weight.
        \param[in] weight: Weight of the task read from \c GetWeight().
        \return    Priority level.
    */
    static __stk_forceinline Priority GetTaskPriorityFromWeight(int32_t weight)
    {
        return static_cast<Priority>(weight);
    }

    /*! \brief     Get priority from the task.
        \param[in] task: Pointer to the task. Priority is read from \c GetWeight().
        \return    Priority level.
    */
    template <class TTask>
    static __stk_forceinline Priority GetTaskPriority(TTask *task)
    {
        return GetTaskPriorityFromWeight(task->GetWeight());
    }

    /*! \brief     Find the index of the highest set bit in \a bitmap.
        \param[in] bitmap: Bitmask of ready priority levels. Must not be empty (behaviour is
                   undefined; callers must check before calling).
        \return    Index of the most-significant set bit (0-based), which is the highest
                   runnable priority level.
        \note      Delegates to PriorityBitmapTraits<ReadyBitmap>::HighestSet(). For the native
                   integer bitmaps this is built on CountLeadingZeros() (a 64-bit bitmap is scanned as
                   two 32-bit halves, high half first).
    */
    static __stk_forceinline Priority GetHighestReadyPriority(const ReadyBitmap &bitmap)
    {
        return static_cast<Priority>(BitmapTraits::HighestSet(bitmap));
    }

private:
    STK_NONCOPYABLE_CLASS(SwitchStrategyFixedPriority);

    IKernelTask::ListHeadType m_tasks[MAX_PRIORITIES]; //!< Per-priority runnable task lists. m_tasks[i] holds all runnable tasks at priority level i.
    IKernelTask::ListHeadType m_sleep;                 //!< Sleeping (blocked) tasks. Priority is retained in GetWeight() and restored on OnTaskWake().
    ReadyBitmap               m_ready_bitmap;          //!< Bitmask of non-empty priority levels: bit i is set when m_tasks[i] has at least one runnable task.
    Priority                  m_current_priority;      //!< Currently highest runnable priority, or MAX_PRIORITIES when no tasks are runnable.
    IKernelTask              *m_current_prev;          //!< Live round-robin cursor for m_current_priority; nullptr when no tasks are runnable.
    IKernelTask              *m_prev[MAX_PRIORITIES];  //!< Saved per-priority cursor. The current level's live cursor is held in m_current_prev and saved here when switching away.
};

/*! \typedef SwitchStrategyFP32
    \brief   Shorthand alias for SwitchStrategyFixedPriority<32>: 32 priority levels (0..31),
             using a single 32-bit \c m_ready_bitmap (\c uint32_t) for O(1) highest-priority lookup.
    \see     SwitchStrategyFixedPriority
*/
typedef SwitchStrategyFixedPriority<32> SwitchStrategyFP32;

/*! \typedef SwitchStrategyFP32_NSY
    \brief   Shorthand alias for SwitchStrategyFixedPriority<32, true>: same as SwitchStrategyFP32 but
             Yield() keeps the task runnable and hands the CPU to same-priority peers only (NOSLEEP_YIELD_API = 1).
    \see     SwitchStrategyFixedPriority
*/
typedef SwitchStrategyFixedPriority<32, true> SwitchStrategyFP32_NSY;

/*! \typedef SwitchStrategyFP64
    \brief   Shorthand alias for SwitchStrategyFixedPriority<64>: 64 priority levels (0..63),
             using a 64-bit \c m_ready_bitmap (\c uint64_t) for highest-priority lookup.
    \note    On 32-bit targets (e.g. Cortex-M) the 64-bit bitmap costs two registers and a two-step scan;
             prefer SwitchStrategyFP32 unless more than 32 levels are really needed.
    \see     SwitchStrategyFixedPriority
*/
typedef SwitchStrategyFixedPriority<64> SwitchStrategyFP64;

/*! \typedef SwitchStrategyFP64_NSY
    \brief   Shorthand alias for SwitchStrategyFixedPriority<64, true>: same as SwitchStrategyFP64 but
             Yield() keeps the task runnable and hands the CPU to same-priority peers only (NOSLEEP_YIELD_API = 1).
    \see     SwitchStrategyFixedPriority
*/
typedef SwitchStrategyFixedPriority<64, true> SwitchStrategyFP64_NSY;

} // namespace sched

// ----------------------------------------------------------------------------
// Backward compatibility: the strategies live in stk::sched, the names below keep existing
// code that refers to them as stk::<Name> compiling. Migrate to stk::sched::<Name>.
// ----------------------------------------------------------------------------

//! \deprecated Use stk::sched::SwitchStrategyFixedPriority.
template <uint16_t MAX_PRIORITIES, bool NoSleepYield = false, class ReadyBitmap = typename sched::ReadyBitmapSelect<MAX_PRIORITIES>::Type>
using SwitchStrategyFixedPriority __stk_attr_deprecated_type("Use stk::sched::SwitchStrategyFixedPriority") = sched::SwitchStrategyFixedPriority<MAX_PRIORITIES, NoSleepYield, ReadyBitmap>;

//! \deprecated Use stk::sched::SwitchStrategyFP32.
typedef sched::SwitchStrategyFP32 SwitchStrategyFP32 __stk_attr_deprecated_type("Use stk::sched::SwitchStrategyFP32");
//! \deprecated Use stk::sched::SwitchStrategyFP32_NSY.
typedef sched::SwitchStrategyFP32_NSY SwitchStrategyFP32_NSY __stk_attr_deprecated_type("Use stk::sched::SwitchStrategyFP32_NSY");
//! \deprecated Use stk::sched::SwitchStrategyFP64.
typedef sched::SwitchStrategyFP64 SwitchStrategyFP64 __stk_attr_deprecated_type("Use stk::sched::SwitchStrategyFP64");
//! \deprecated Use stk::sched::SwitchStrategyFP64_NSY.
typedef sched::SwitchStrategyFP64_NSY SwitchStrategyFP64_NSY __stk_attr_deprecated_type("Use stk::sched::SwitchStrategyFP64_NSY");

} // namespace stk

#endif /* STK_STRATEGY_FPRIORITY_H_ */
