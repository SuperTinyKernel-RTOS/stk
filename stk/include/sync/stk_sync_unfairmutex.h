/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STK_SYNC_UNFAIRMUTEX_H_
#define STK_SYNC_UNFAIRMUTEX_H_

#include "stk_sync_cs.h"

/*! \file  stk_sync_unfairmutex.h
    \brief Implementation of synchronization primitive: stk::sync::UnfairMutex.
*/

namespace stk {
namespace sync {

/*! \class UnfairMutex
    \brief Recursive mutex with "release" unlock semantic: no direct hand-off, no lock convoy.

    Unlike sync::Mutex (which transfers ownership directly to the first waiter inside Unlock()),
    UnfairMutex::Unlock() only frees the lock and wakes one waiter to compete for it. The unlocker
    (or any other running task) may take the lock again before the woken waiter runs. A waiter which
    lost the race blocks again and the remaining timeout is honored. This is the policy of FreeRTOS
    and most OS mutexes: a task which repeatedly unlocks and locks does not block on every acquisition,
    so throughput under contention is close to that of an uncontended mutex.

    Trade-offs:
    - no order (FIFO or other) guarantee and no bound on the waiting time (a waiter can lose the race repeatedly,
      in practice limited by time slicing);
    - the lock is not handed over together with the wake, so the wait order only selects which waiter
      is woken first.

    Recursive locking is supported: if the owning thread calls \c Lock() again, the count is incremented
    and the call returns immediately without blocking. The lock is only fully released when \c Unlock()
    has been called an equal number of times.

    \code
    // Example: a producer which frequently re-takes the lock does not convoy the other tasks
    stk::sync::UnfairMutex g_Mtx;

    void Worker() {
        for (;;) {
            g_Mtx.Lock();
            // ... short critical work ...
            g_Mtx.Unlock();
        }
    }
    \endcode

    \note Only available when kernel is compiled with \a KERNEL_SYNC mode enabled.
    \see  Mutex, ISyncObject, IWaitObject, IKernelService::Wait
*/
class UnfairMutex final : public SyncObjectBase, public IMutex, public ITraceable
{
public:
    static const uint16_t RECURSION_MAX = 0xFFFEU; //!< maximum nesting depth

    /*! \brief     Constructor.
        \param[in] order: Policy used to select which blocked task is woken first in Unlock():
                   WAIT_ORDER_FIFO (arrival order) or WAIT_ORDER_PRIORITY (highest task weight first,
                   arrival order among equal weights). The woken task only competes for the lock, it
                   is not guaranteed to receive it. The weight is read when the waiter is selected, so
                   run-time weight changes of the waiting tasks are honored.
        \note      WAIT_ORDER_PRIORITY is meaningful for strategies with WEIGHT_API (and
                   PRIORITY_INHERITANCE_API for bounded priority inversion), see EWaitOrder.
    */
    explicit UnfairMutex(EWaitOrder order = STK_SYNC_WAIT_ORDER_DEFAULT)
        : SyncObjectBase(order), m_owner_tid(TID_NONE), m_recursion_count(0U), m_boosted(false)
    {}

    /*! \brief     Destructor.
        \note      Tasks still waiting at destruction time are woken with \c WAIT_RESULT_DELETED (see
                   \c TimedLockEx()) and must not access the object afterwards. A task blocked in the \c void
                   \c Lock() cannot observe it and panics (KERNEL_PANIC_ASSERT), so use \c TimedLockEx() where
                   the object may be destroyed while waited on.
        \note      Destroying a mutex that is still owned is a logical error: the owner keeps any priority
                   inherited through this mutex (the waiters cannot restore it once the object is gone),
                   until it is restored by other means (e.g. a RestoreWeight() / the owner's next weight change).
        \note      MISRA deviation: [STK-DEV-005] Rule 10-3-2.
    */
    STK_VIRT_DTOR ~UnfairMutex() = default;

    /*! \brief     Acquire lock, preserving the full wait outcome.
        \param[in] timeout_ticks: Maximum time to wait (ticks). The deadline is absolute: if a woken
                   waiter loses the race for the lock, only the remaining time is waited.
        \note      Maximum number of recursive locks must not exceed 0xFFFEU.
        \warning   ISR-safe only with \a timeout_ticks = \c NO_WAIT, ISR-unsafe otherwise.
        \return    \c WAIT_RESULT_SIGNAL if the lock was acquired (note: here "signal" means
                   "lock acquired", including the immediate and recursive paths where no
                   notification was involved), \c WAIT_RESULT_TIMEOUT if the lock was busy and the
                   timeout expired (or \a NO_WAIT was passed), \c WAIT_RESULT_CANCELED if the wait
                   was cancelled via IKernel::CancelTaskWait(), \c WAIT_RESULT_FAIL if the kernel
                   rejected the wait.
        \note      \c WAIT_RESULT_DELETED: the object was destroyed while waiting; it must not be accessed afterwards.
    */
    EWaitResult TimedLockEx(Timeout timeout_ticks);

    /*! \brief     Acquire lock.
        \param[in] timeout_ticks: Maximum time to wait (ticks).
        \note      Maximum number of recursive locks must not exceed 0xFFFEU.
        \warning   ISR-safe only with \a timeout_ticks = \c NO_WAIT, ISR-unsafe otherwise.
        \return    True if lock acquired, false otherwise (timeout, cancellation or NO_WAIT on a busy
                   mutex). Use \c TimedLockEx() to tell these apart.
    */
    bool TimedLock(Timeout timeout_ticks) { return (TimedLockEx(timeout_ticks) == WAIT_RESULT_SIGNAL); }

    /*! \brief     Acquire lock.
        \note      Not cancelable: a \c void Lock() cannot report failure and must return with the
                   lock held, so a cancellation (IKernel::CancelTaskWait()) is absorbed and the wait is
                   retried. This also keeps the mutex re-acquisition at the end of
                   ConditionVariable::Wait() reliable (it re-locks via this method).
                   Use \c TimedLockEx() if cancellation must be observed. Panics
                   (KERNEL_PANIC_ASSERT) on any other failure.
        \warning   ISR-unsafe.
    */
    void Lock() override;

    /*! \brief     Try to acquire the lock without blocking.
        \warning   ISR-safe.
        \return    True if lock acquired (including a recursive acquisition by the owner), false if
                   the lock is owned by another thread.
    */
    bool TryLock() override { return TimedLock(NO_WAIT); }

    /*! \brief     Release lock.
        \note      On the final release the lock is freed first, then one waiter (if any) is woken to
                   compete for it. The woken task does not become the owner.
        \warning   ISR-safe.
    */
    void Unlock() override;

    /*! \brief     Get owner of the mutex.
        \warning   ISR-safe.
        \return    Thread id of the owner, or TID_NONE if the mutex is free.
    */
    TId GetOwner() const { return m_owner_tid; }

    /*! \brief     Check if the mutex is currently locked.
        \note      Snapshot only, may be stale immediately for a non-owner.
        \warning   ISR-safe.
    */
    bool IsLocked() const { return (m_owner_tid != TID_NONE); }

    /*! \brief     Get current recursion depth.
        \note      Reads the counter without a critical section. The value is only
                   stable for the caller if the caller is the owner (nobody else
                   modifies the counter while the lock is held); for a non-owner it
                   is a snapshot that may be stale immediately.
        \warning   ISR-safe.
        \return    0 if the mutex is free, otherwise the number of nested Lock() calls
                   made by the owner (1..RECURSION_MAX).
    */
    uint16_t GetRecursionCount() const { return m_recursion_count; }

private:
    STK_NONCOPYABLE_CLASS(UnfairMutex);

    TId      m_owner_tid;       //!< thread id of the current owner
    uint16_t m_recursion_count; //!< recursion depth
    bool     m_boosted;         //!< the owner may have been boosted by this mutex (a waiter blocked, or the lock was taken ahead of waiters): sticky until Unlock(), which restores the weight only then, no kernel call otherwise
};

// ---------------------------------------------------------------------------
// TimedLockEx
// ---------------------------------------------------------------------------

inline EWaitResult UnfairMutex::TimedLockEx(Timeout timeout_ticks)
{
    IKernelService *const svc = IKernelService::GetInstance();
    const TId current_tid = svc->GetTid();

    // NO_WAIT on a busy mutex is reported as an immediately-expired timeout
    EWaitResult result = WAIT_RESULT_TIMEOUT;

    STK_ASSERT(current_tid != TID_NONE); // API contract: must be called inside STK task

    ScopedCriticalSection cs_;

    const TId owner_tid = m_owner_tid;

    // recursive path: already owned by the calling thread
    if ((m_recursion_count != 0U) && (owner_tid == current_tid))
    {
        STK_ASSERT(m_recursion_count < RECURSION_MAX); // API contract: caller must not exceed max recursion depth

        m_recursion_count = static_cast<uint16_t>(m_recursion_count + 1U);
        result = WAIT_RESULT_SIGNAL;
    }
    // fast path: mutex is free
    else if (m_recursion_count == 0U)
    {
        // kernel invariant: counter is zero so owner must be TID_NONE
        if (owner_tid != TID_NONE)
        {
            STK_KERNEL_PANIC(KERNEL_PANIC_ASSERT);
        }

        m_recursion_count = 1U;
        m_owner_tid       = current_tid;
        __stk_lock_memfence();

        // the lock can be free while tasks are still waiting (taken ahead of them), the new owner
        // inherits the boost of the highest-priority one (noop for strategies without it)
        if (!m_wait_list.IsEmpty())
        {
            if (svc->InheritWeight(current_tid, this))
            {
                m_boosted = true;
            }
        }

        result = WAIT_RESULT_SIGNAL;
    }
    // slow path: block until available or timeout expires
    else if (timeout_ticks != NO_WAIT)
    {
        STK_ASSERT(!hw::IsInsideISR()); // API contract: caller must not be in ISR for a blocking call

        // finite timeout: absolute deadline, the remaining time is waited if the lock is lost
        Ticks   deadline  = 0;
        Timeout remaining = timeout_ticks;
        TId     cur_owner = owner_tid;

        if (timeout_ticks != WAIT_INFINITE)
        {
            deadline = svc->GetTicks() + timeout_ticks;
        }

        for (;;)
        {
            // boost priority of the owner to avoid priority inversion (strategies with PRIORITY_INHERITANCE_API,
            // e.g. sched::SwitchStrategyFixedPriority), noop for strategies without it
            // (the effective weight of the caller is donated: honors SetWeight() and the caller's own inherited boost)
            if (svc->InheritWeight(cur_owner, current_tid))
            {
                m_boosted = true;
            }

            // mutex owned by another thread (slow path/blocking)
            result = svc->Wait(this, cs_.GetSession(), remaining);

            if (result == WAIT_RESULT_DELETED)
            {
                // the mutex was destroyed while waiting: 'this' is gone, no member may be read or written
                // (the owner's inherited weight can not be restored through the object any more)
                break;
            }

            if (result != WAIT_RESULT_SIGNAL)
            {
                // kernel invariant: a wait that did not end in a signal must not leave this thread as the
                // owner (the lock is taken only after a signal), otherwise the caller would be told it
                // failed while owning a lock nobody will release
                STK_ASSERT(m_owner_tid != current_tid);

                // if owner did not change, undo priority boost to avoid stuck elevated priority: lookup for a
                // higher weight within existing wait objects, noop for strategies without PRIORITY_INHERITANCE_API
                if (m_boosted && (cur_owner == m_owner_tid))
                {
                    svc->RestoreWeight(cur_owner, this);

                    // AMP: the restore above does nothing if the owner is hosted by another kernel instance,
                    // keep m_boosted set so that the owner restores its own weight in Unlock()
                #if (STK_ARCH_CPU_COUNT == 1)
                    if (m_wait_list.IsEmpty())
                    {
                        m_boosted = false; // nobody left to donate a boost
                    }
                 #endif
                }

                break;
            }

            // the signal only says that the lock was released, compete for it
            if (m_recursion_count == 0U)
            {
                if (m_owner_tid != TID_NONE)
                {
                    STK_KERNEL_PANIC(KERNEL_PANIC_ASSERT);
                }

                m_recursion_count = 1U;
                m_owner_tid       = current_tid;
                __stk_lock_memfence();

                // inherit the boost of the highest-priority task still waiting (noop without the lookup)
                if (!m_wait_list.IsEmpty())
                {
                    if (svc->InheritWeight(current_tid, this))
                    {
                        m_boosted = true;
                    }
                }

                break;
            }

            // lost the race to a running task: wait again for what is left of the timeout
            cur_owner = m_owner_tid;

            if (timeout_ticks != WAIT_INFINITE)
            {
                const Ticks left = deadline - svc->GetTicks();
                if (left <= 0)
                {
                    svc->RestoreWeight(cur_owner, this);

                    result = WAIT_RESULT_TIMEOUT;
                    break;
                }

                remaining = static_cast<Timeout>(left);
            }
        }
    }
    // try-lock variant: owned by someone else, but no-wait requested
    else
    {
        // result is WAIT_RESULT_TIMEOUT already, noop
    }

    return result;
}

// ---------------------------------------------------------------------------
// Lock
// ---------------------------------------------------------------------------

inline void UnfairMutex::Lock()
{
    EWaitResult result;

    do
    {
        result = TimedLockEx(WAIT_INFINITE);
    }
    while (result == WAIT_RESULT_CANCELED);

    if (result != WAIT_RESULT_SIGNAL)
    {
        STK_KERNEL_PANIC(KERNEL_PANIC_ASSERT);
    }
}

// ---------------------------------------------------------------------------
// Unlock
// ---------------------------------------------------------------------------

inline void UnfairMutex::Unlock()
{
    const ScopedCriticalSection cs_;

    STK_ASSERT((m_owner_tid == IKernelService::GetInstance()->GetTid()) &&
               (m_owner_tid != TID_NONE)); // API contract: caller must own the lock
    STK_ASSERT(m_recursion_count != 0U);   // API contract: must have matching Lock()

    m_recursion_count = static_cast<uint16_t>(m_recursion_count - 1U);

    if (m_recursion_count == 0U)
    {
        IKernelService *const svc = IKernelService::GetInstance();

        // restore priority of the owner if it could have been boosted by this mutex (no kernel call otherwise),
        // noop for strategies without PRIORITY_INHERITANCE_API
        if (m_boosted)
        {
            m_boosted = false;
            svc->RestoreWeight(m_owner_tid);
        }

        // free the lock first, then wake one waiter (if any) to compete for it. The woken task is not
        // the owner: a running task (e.g. this one) may take the lock before it runs
        m_owner_tid = TID_NONE;
        __stk_lock_memfence();

        if (!m_wait_list.IsEmpty())
        {
            STK_UNUSED(svc->Wake(this, false));
        }
    }
}

} // namespace sync
} // namespace stk

#endif /* STK_SYNC_UNFAIRMUTEX_H_ */
