/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STK_SYNC_CV_H_
#define STK_SYNC_CV_H_

#include "stk_sync_cs.h"

/*! \file  stk_sync_cv.h
    \brief Implementation of synchronization primitive: stk::sync::ConditionVariable.
*/

namespace stk {
namespace sync {

/*! \class ConditionVariable
    \brief Condition Variable primitive for signaling between tasks based on specific predicates.

    Condition Variables are synchronization primitives that enable tasks to wait until a
    particular condition (predicate) is met. They must be used in conjunction with an
    \a IMutex-compatible lock (or a held ScopedCriticalSection) to protect the shared state.

    \note  This implementation follows the Monitor pattern: the \c Wait() operation
           atomically releases the associated lock and suspends the task. Upon
           waking (via signal or timeout), the lock is automatically re-acquired
           before the function returns.
    \note  The kernel blocks a task inside a critical section only (see IKernelService::Wait()). The \a IMutex
           flavour of Wait() enters one itself, releases the \a IMutex inside it (so that the release and the
           registration of the wait are atomic: no lost wake-up for a notifier which does not take the lock),
           and re-acquires the \a IMutex after leaving it. The ScopedCriticalSection flavour is for the
           primitives which already keep their state under a critical section.

    \code
    // Usage example: Producer-Consumer pattern using a fixed-size pipe
    stk::sync::Mutex                        g_Mtx;
    stk::sync::ConditionVariable            g_Cond;
    stk::sync::PipeT<int, 16>               g_Pipe;

    void Task_Consumer() {
        g_Mtx.Lock();
        while (g_Pipe.IsEmpty()) {
            // releases g_Mtx and sleeps; re-acquires g_Mtx upon waking
            if (!g_Cond.Wait(g_Mtx, 1000)) {
                break; // timeout handling
            }
        }
        int data;
        if (g_Pipe.Read(data)) {
            // ... process data ...
        }
        g_Mtx.Unlock();
    }

    void Task_Producer() {
        g_Mtx.Lock();
        g_Pipe.Write(42);
        // wake one waiting task
        g_Cond.NotifyOne();
        g_Mtx.Unlock();
    }
    \endcode

    \see  Mutex, ISyncObject, IWaitObject, IKernelService::Wait
    \note Only available when kernel is compiled with \a KERNEL_SYNC mode enabled.
*/
class ConditionVariable final : public SyncObjectBase, public ITraceable
{
public:
    /*! \brief     Constructor.
        \param[in] order: Policy used by NotifyOne() to select which waiting task is woken:
                   WAIT_ORDER_FIFO (arrival order, fair) or WAIT_ORDER_PRIORITY (highest task weight first,
                   arrival order among equal weights). The weight is read at the moment of the notification,
                   so run-time weight changes of the waiting tasks are honored. NotifyAll() wakes every
                   waiter and is not affected.
        \note      WAIT_ORDER_PRIORITY is meaningful for strategies with WEIGHT_API, see EWaitOrder.
    */
    explicit ConditionVariable(EWaitOrder order = STK_SYNC_WAIT_ORDER_DEFAULT) : SyncObjectBase(order)
    {}

    /*! \brief     Destructor.
        \note      Tasks still waiting at destruction time are woken with \c WAIT_RESULT_DELETED and must not
                   access the object afterwards (see \c WaitEx()).
        \note      MISRA deviation: [STK-DEV-005] Rule 10-3-2.
    */
    STK_VIRT_DTOR  ~ConditionVariable() = default;

    /*! \brief     Wait for a signal.
        \details   Atomically releases \a mutex and blocks the calling task. The \a mutex is
                   re-acquired before the function returns, regardless of whether the wake
                   was caused by a signal, a timeout, or a cancellation. With \a NO_WAIT the task does
                   not block and \a mutex stays held; if the kernel rejects the wait (\c WAIT_RESULT_FAIL,
                   e.g. the scheduler is locked) \a mutex is released and re-acquired.
        \param[in] mutex: An \a IMutex-compatible lock that must be held by the calling task
                   before Wait() is called. The kernel releases it atomically during suspension
                   and re-acquires it on wake.
        \param[in] timeout_ticks: Maximum time to wait (ticks). Use \a WAIT_INFINITE to block
                   indefinitely, \a NO_WAIT to return immediately without blocking.
        \return    \c true if signaled, \c false if the wait did not end in a signal (timeout,
                   cancellation via IKernel::CancelTaskWait(), or \a NO_WAIT was passed).
        \note      Collapses the distinction between timeout and cancellation. Use \c WaitEx()
                   if the caller needs to tell them apart.
        \warning   ISR-safe only with timeout_ticks=NO_WAIT, ISR-unsafe otherwise.
    */
    bool Wait(IMutex &mutex, Timeout timeout_ticks = WAIT_INFINITE);

    /*! \brief     Wait for a signal while holding a critical section.
        \details   Same as Wait(IMutex &, Timeout), with the state protected by the critical section \a cs_ entered
                   by the caller instead of an \a IMutex: the kernel exits \a cs_ for the time the task is suspended
                   and re-enters it before the function returns. With \a NO_WAIT (or if the kernel rejects the wait)
                   the task does not block and \a cs_ stays held.
        \param[in] cs_: Critical section held by the calling task (one nesting level only, see IKernelService::Wait()).
        \param[in] timeout_ticks: Same as Wait(IMutex &, Timeout).
        \return    \c true if signaled, \c false otherwise, see Wait(IMutex &, Timeout).
        \warning   ISR-safe only with timeout_ticks=NO_WAIT, ISR-unsafe otherwise.
    */
    bool Wait(ScopedCriticalSection &cs_, Timeout timeout_ticks = WAIT_INFINITE);

    /*! \brief     Wait for a signal, preserving the full wait outcome.
        \details   Identical to \c Wait(), except the caller gets the raw \c EWaitResult
                   instead of a collapsed bool, so a cancellation (via
                   \c IKernel::CancelTaskWait()) can be distinguished from a timeout.
        \param[in] mutex: Same as \c Wait().
        \param[in] timeout_ticks: Same as \c Wait(). \a NO_WAIT always yields
                   \c WAIT_RESULT_TIMEOUT without blocking (consistent with a poll that
                   found the condition not yet met).
        \return    \c WAIT_RESULT_SIGNAL, \c WAIT_RESULT_TIMEOUT, \c WAIT_RESULT_CANCELED, or
                   \c WAIT_RESULT_FAIL if the kernel rejected the wait (e.g. the scheduler is locked).
        \warning   ISR-safe only with timeout_ticks=NO_WAIT, ISR-unsafe otherwise.
        \note      \c WAIT_RESULT_DELETED: the object was destroyed while waiting; it must not be accessed afterwards.
    */
    EWaitResult WaitEx(IMutex &mutex, Timeout timeout_ticks = WAIT_INFINITE);

    /*! \brief     Wait for a signal while holding a critical section, preserving the full wait outcome.
        \details   Same as Wait(ScopedCriticalSection &, Timeout), returns the raw \c EWaitResult, see
                   WaitEx(IMutex &, Timeout).
        \param[in] cs_: Critical section held by the calling task.
        \param[in] timeout_ticks: Same as Wait(ScopedCriticalSection &, Timeout).
        \return    Same as WaitEx(IMutex &, Timeout).
        \warning   ISR-safe only with timeout_ticks=NO_WAIT, ISR-unsafe otherwise.
    */
    EWaitResult WaitEx(ScopedCriticalSection &cs_, Timeout timeout_ticks = WAIT_INFINITE);

    /*! \brief     Wake one waiting task: the first one in arrival order (WAIT_ORDER_FIFO) or the one with
                   the highest task weight (WAIT_ORDER_PRIORITY), see EWaitOrder.
        \note      ISR-safe.
    */
    void NotifyOne();

    /*! \brief     Wake one waiting task, see NotifyOne().
        \warning   Caller must lock Critical Section or use ScopedCriticalSection prior calling this function.
        \note      ISR-safe.
    */
    void NotifyOne_CS();

    /*! \brief     Wake all waiting tasks.
        \note      ISR-safe.
    */
    void NotifyAll();

    /*! \brief     Wake all waiting tasks.
        \warning   Caller must lock Critical Section or use ScopedCriticalSection prior calling this function.
        \note      ISR-safe.
    */
    void NotifyAll_CS();

private:
    STK_NONCOPYABLE_CLASS(ConditionVariable);
};

// ---------------------------------------------------------------------------
// Wait
// ---------------------------------------------------------------------------

inline bool ConditionVariable::Wait(IMutex &mutex, Timeout timeout_ticks)
{
    return (WaitEx(mutex, timeout_ticks) == WAIT_RESULT_SIGNAL);
}

inline bool ConditionVariable::Wait(ScopedCriticalSection &cs_, Timeout timeout_ticks)
{
    return (WaitEx(cs_, timeout_ticks) == WAIT_RESULT_SIGNAL);
}

// ---------------------------------------------------------------------------
// WaitEx
// ---------------------------------------------------------------------------

inline EWaitResult ConditionVariable::WaitEx(IMutex &mutex, Timeout timeout_ticks)
{
    // API contract: mutex must be locked by the calling task before Wait() is called.

    // NO_WAIT never touches the kernel wait path: treat it the same as an
    // immediately-expired timeout (consistent with the pre-existing bool Wait() semantics).
    EWaitResult result = WAIT_RESULT_TIMEOUT;

    if (timeout_ticks != NO_WAIT)
    {
        STK_ASSERT(!hw::IsInsideISR()); // API contract: caller must not be in ISR if timeout_ticks!=NO_WAIT

        {
            // the kernel suspends the task from within a critical section: release of the mutex and
            // registration of the wait are atomic, a notifier can not slip in between them
            ScopedCriticalSection cs_;

            mutex.Unlock();

            result = IKernelService::GetInstance()->Wait(this, cs_.GetSession(), timeout_ticks);
        }

        // re-acquire outside of the critical section: Lock() may block (re-enters the kernel wait path)
        mutex.Lock();
    }

    return result;
}

// ---------------------------------------------------------------------------
// WaitEx (critical section)
// ---------------------------------------------------------------------------

inline EWaitResult ConditionVariable::WaitEx(ScopedCriticalSection &cs_, Timeout timeout_ticks)
{
    // API contract: cs_ is held by the calling task (its session token is handed to the kernel).

    EWaitResult result = WAIT_RESULT_TIMEOUT;

    if (timeout_ticks != NO_WAIT)
    {
        STK_ASSERT(!hw::IsInsideISR()); // API contract: caller must not be in ISR if timeout_ticks!=NO_WAIT

        result = IKernelService::GetInstance()->Wait(this, cs_.GetSession(), timeout_ticks);
    }

    return result;
}

// ---------------------------------------------------------------------------
// NotifyOne
// ---------------------------------------------------------------------------

inline void ConditionVariable::NotifyOne()
{
    const ScopedCriticalSection cs_;
    NotifyOne_CS();
}

// ---------------------------------------------------------------------------
// NotifyOne_CS
// ---------------------------------------------------------------------------

inline void ConditionVariable::NotifyOne_CS()
{
    WakeOne(); // wakes the next task selected by the wait order (first in FIFO order), if any
}

// ---------------------------------------------------------------------------
// NotifyAll
// ---------------------------------------------------------------------------

inline void ConditionVariable::NotifyAll()
{
    const ScopedCriticalSection cs_;
    NotifyAll_CS(); // wakes all tasks in the wait list simultaneously
}

// ---------------------------------------------------------------------------
// NotifyAll_CS
// ---------------------------------------------------------------------------

inline void ConditionVariable::NotifyAll_CS()
{
    WakeAll(); // wakes all tasks in the wait list simultaneously
}

} // namespace sync
} // namespace stk

#endif /* STK_SYNC_CV_H_ */
