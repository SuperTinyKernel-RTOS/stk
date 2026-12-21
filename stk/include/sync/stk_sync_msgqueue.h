/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STK_SYNC_MSGQUEUE_H_
#define STK_SYNC_MSGQUEUE_H_

#include <cstddef> // for std::max_align_t

#include "stk_sync_cv.h"

/*! \file  stk_sync_msgqueue.h
    \brief Implementation of synchronization primitives:
           stk::sync::MessageQueue         - runtime-sized queue over an external buffer.
           stk::sync::MessageQueueT<N,MSG> - compile-time-sized queue with internal storage.
*/

namespace stk {
namespace sync {

/*! \class MessageQueue
    \brief Fixed-capacity, fixed-message-size FIFO queue for inter-task communication.

    MessageQueue provides a synchronized ring-buffer that transports opaque,
    fixed-size byte messages between tasks. It follows the following blocking semantics:
     - \c Put() blocks if the queue is full until space becomes available or the
       timeout expires.
     - \c Get() blocks if the queue is empty until a message is produced or the
       timeout expires.

    Like stk::sync::Pipe (and unlike the type-safe stk::sync::PipeT), MessageQueue is
    parameterised on a \e byte count (\c MSG) rather than on an element \e type. This makes it
    suitable for passing heterogeneous or C-ABI structs without requiring the
    message type to be copyable via the C++ assignment operator. The message
    payload is always copied with \c memcpy. In addition to the plain FIFO operations
    it supports front insertion (\c PutFront()) and non-destructive reads (\c Peek()).

    \code
    // Caller owns and provides the buffer (e.g. from a static pool):
    struct SensorMsg { uint32_t timestamp_ms; int16_t value; };
    static uint8_t s_buf[8 * sizeof(SensorMsg)];
    stk::sync::MessageQueue g_SensorQ(s_buf, 8, sizeof(SensorMsg));
    \endcode

    \note The caller is responsible for ensuring that \a buf remains valid for
          the entire lifetime of the queue object.
    \note Maximum number of messages (\a capacity) must not exceed CAPACITY_MAX.
    \note Message size (\a msg_size) must be at least 1.
    \note The boolean calls (\c Put(), \c PutFront(), \c Get(), \c Peek(), \c PeekFront()) collapse a
          timeout and a cancellation (IKernel::CancelTaskWait()) into the same failure result. Use the
          \c *Ex() variants (\c PutEx(), \c PutFrontEx(), \c GetEx(), \c PeekEx(), \c PeekFrontEx()) if
          the caller needs to tell them apart.

    \see  MessageQueueT, Pipe, PipeT, ConditionVariable, Semaphore
    \note Only available when kernel is compiled with \a KERNEL_SYNC mode enabled.
*/
class MessageQueue : public ITraceable
{
public:
    /*! \brief     Max capacity supported (number of messages).
    */
    static const size_t CAPACITY_MAX = 0xFFFEU;

    /*! \brief     Constructor.
        \param[in] buf       Pointer to the externally-allocated storage.
                             Must be at least \a capacity * \a msg_size bytes.
        \param[in] capacity  Maximum number of messages [1, CAPACITY_MAX].
        \param[in] msg_size  Size of each message in bytes (>= 1).
        \param[in] order     Policy used to select which blocked task is woken next, both for waiting
                             consumers (queue empty) and waiting producers (queue full): WAIT_ORDER_FIFO
                             (arrival order, fair) or WAIT_ORDER_PRIORITY (highest task weight first,
                             arrival order among equal weights). The weight is read when the task is
                             picked, so run-time weight changes of the waiting tasks are honored.
                             Meaningful for strategies with WEIGHT_API, see EWaitOrder.
    */
    explicit MessageQueue(uint8_t *buf, size_t capacity, size_t msg_size,
                          EWaitOrder order = STK_SYNC_WAIT_ORDER_DEFAULT);

    /*! \brief     Destructor.
        \note      Tasks still waiting at destruction time are woken (by the destructors of the internal
                   ConditionVariables) with \c WAIT_RESULT_DELETED and must not access the object afterwards.
        \note      MISRA deviation: [STK-DEV-005] Rule 10-3-2.
    */
    STK_VIRT_DTOR ~MessageQueue() = default;

    /*! \brief     Put a message into the back of the queue (FIFO order), preserving the full wait outcome.
        \details   Identical to \c Put(), except the caller gets the raw \c EWaitResult, so a
                   cancellation (via IKernel::CancelTaskWait()) can be distinguished from a timeout.
        \param[in] msg_ptr: Pointer to the message payload (must be at least \a msg_size bytes).
        \param[in] timeout_ticks: Maximum time to wait for a free slot (ticks).
                   Use \c WAIT_INFINITE to block indefinitely, \c NO_WAIT for a
                   non-blocking attempt.
        \warning   ISR-safe only with \a timeout_ticks = \c NO_WAIT, ISR-unsafe otherwise.
        \return    \c WAIT_RESULT_SIGNAL if the message was enqueued, \c WAIT_RESULT_TIMEOUT if no slot
                   became available before the timeout expired (or \a NO_WAIT was passed on a full
                   queue), \c WAIT_RESULT_CANCELED if the wait was cancelled via
                   IKernel::CancelTaskWait(), \c WAIT_RESULT_FAIL if the kernel rejected the wait.
                   Nothing is enqueued on a non-signal result.
        \note      \c WAIT_RESULT_DELETED: the object was destroyed while waiting; it must not be accessed afterwards.
    */
    EWaitResult PutEx(const void *msg_ptr, Timeout timeout_ticks = WAIT_INFINITE);

    /*! \brief     Put a message into the back of the queue (FIFO order).
        \details   Copies \a msg_size bytes from \a msg_ptr into the next available
                   slot in the ring buffer. If the queue is full the calling task
                   is suspended until space becomes available or the timeout
                   expires.
        \param[in] msg_ptr: Pointer to the message payload (must be at least \a msg_size bytes).
        \param[in] timeout_ticks: Maximum time to wait for a free slot (ticks).
                   Use \c WAIT_INFINITE to block indefinitely, \c NO_WAIT for a
                   non-blocking attempt.
        \warning   ISR-safe only with \a timeout_ticks = \c NO_WAIT, ISR-unsafe otherwise.
        \return    \c true if the message was successfully enqueued, \c false otherwise (timeout,
                   cancellation or NO_WAIT on a full queue). Use \c PutEx() to tell these apart.
    */
    bool Put(const void *msg_ptr, Timeout timeout_ticks = WAIT_INFINITE)
    {
        return (PutEx(msg_ptr, timeout_ticks) == WAIT_RESULT_SIGNAL);
    }

    /*! \brief     Attempt to put a message into the back of the queue without blocking.
        \details   Enqueues the message only if a free slot is immediately
                   available. Returns \c false instantly if the queue is full.
        \param[in] msg_ptr: Pointer to the message payload.
        \warning   ISR-safe.
        \return    \c true if the message was enqueued, \c false if the queue
                   was full.
    */
    bool TryPut(const void *msg_ptr) { return Put(msg_ptr, NO_WAIT); }

    /*! \brief     Put a message into the front of the queue (LIFO / priority-insert order),
                   preserving the full wait outcome.
        \details   Identical to \c PutFront(), except the caller gets the raw \c EWaitResult, so a
                   cancellation (via IKernel::CancelTaskWait()) can be distinguished from a timeout.
        \param[in] msg_ptr: Pointer to the message payload (must be at least \a msg_size bytes).
        \param[in] timeout_ticks: Maximum time to wait for a free slot (ticks).
                   Use \c WAIT_INFINITE to block indefinitely, \c NO_WAIT for a
                   non-blocking attempt.
        \warning   ISR-safe only with \a timeout_ticks = \c NO_WAIT, ISR-unsafe otherwise.
        \return    Same values as \c PutEx(). Nothing is enqueued on a non-signal result.
        \note      \c WAIT_RESULT_DELETED: the object was destroyed while waiting; it must not be accessed afterwards.
    */
    EWaitResult PutFrontEx(const void *msg_ptr, Timeout timeout_ticks = WAIT_INFINITE);

    /*! \brief     Put a message into the front of the queue (LIFO / priority-insert order).
        \details   Copies \a msg_size bytes from \a msg_ptr into the slot immediately
                   before the current read pointer, making it the next message that
                   \c Get() will return. If the queue is full the calling task is
                   suspended until space becomes available or the timeout expires.
        \param[in] msg_ptr: Pointer to the message payload (must be at least \a msg_size bytes).
        \param[in] timeout_ticks: Maximum time to wait for a free slot (ticks).
                   Use \c WAIT_INFINITE to block indefinitely, \c NO_WAIT for a
                   non-blocking attempt.
        \warning   ISR-safe only with \a timeout_ticks = \c NO_WAIT, ISR-unsafe otherwise.
        \return    \c true if the message was successfully enqueued at the front, \c false otherwise
                   (timeout, cancellation or NO_WAIT on a full queue). Use \c PutFrontEx() to tell
                   these apart.
        \see       Put, TryPutFront
    */
    bool PutFront(const void *msg_ptr, Timeout timeout_ticks = WAIT_INFINITE)
    {
        return (PutFrontEx(msg_ptr, timeout_ticks) == WAIT_RESULT_SIGNAL);
    }

    /*! \brief     Attempt to put a message into the front of the queue without blocking.
        \details   Enqueues the message at the front only if a free slot is immediately
                   available. Returns \c false instantly if the queue is full.
        \param[in] msg_ptr: Pointer to the message payload.
        \warning   ISR-safe.
        \return    \c true if the message was enqueued at the front, \c false if the
                   queue was full.
        \see       TryPut, PutFront
    */
    bool TryPutFront(const void *msg_ptr) { return PutFront(msg_ptr, NO_WAIT); }

    /*! \brief     Get a message from the queue, preserving the full wait outcome.
        \details   Identical to \c Get(), except the caller gets the raw \c EWaitResult, so a
                   cancellation (via IKernel::CancelTaskWait()) can be distinguished from a timeout.
        \param[out] msg_ptr: Destination buffer for the retrieved message
                    (must be at least \a msg_size bytes).
        \param[in]  timeout_ticks: Maximum time to wait for a message (ticks).
                    Use \c WAIT_INFINITE to block indefinitely, \c NO_WAIT for a
                    non-blocking attempt.
        \warning    ISR-safe only with \a timeout_ticks = \c NO_WAIT, ISR-unsafe otherwise.
        \return     \c WAIT_RESULT_SIGNAL if a message was retrieved, \c WAIT_RESULT_TIMEOUT if no message
                    became available before the timeout expired (or \a NO_WAIT was passed on an empty
                    queue), \c WAIT_RESULT_CANCELED if the wait was cancelled via
                    IKernel::CancelTaskWait(), \c WAIT_RESULT_FAIL if the kernel rejected the wait.
                    Nothing is dequeued or copied on a non-signal result.
        \note      \c WAIT_RESULT_DELETED: the object was destroyed while waiting; it must not be accessed afterwards.
    */
    EWaitResult GetEx(void *msg_ptr, Timeout timeout_ticks = WAIT_INFINITE);

    /*! \brief     Get a message from the queue.
        \details   Copies \a msg_size bytes from the oldest slot in the ring buffer
                   into the buffer pointed to by \a msg_ptr. If the queue is
                   empty the calling task is suspended until a message is
                   produced or the timeout expires.
        \param[out] msg_ptr: Destination buffer for the retrieved message
                    (must be at least \a msg_size bytes).
        \param[in]  timeout_ticks: Maximum time to wait for a message (ticks).
                    Use \c WAIT_INFINITE to block indefinitely, \c NO_WAIT for a
                    non-blocking attempt.
        \warning    ISR-safe only with \a timeout_ticks = \c NO_WAIT, ISR-unsafe otherwise.
        \return     \c true if a message was successfully retrieved, \c false otherwise (timeout,
                    cancellation or NO_WAIT on an empty queue). Use \c GetEx() to tell these apart.
    */
    bool Get(void *msg_ptr, Timeout timeout_ticks = WAIT_INFINITE)
    {
        return (GetEx(msg_ptr, timeout_ticks) == WAIT_RESULT_SIGNAL);
    }

    /*! \brief     Attempt to get a message from the queue without blocking.
        \details   Dequeues a message only if one is immediately available.
                   Returns \c false instantly if the queue is empty.
        \param[out] msg_ptr: Destination buffer for the retrieved message.
        \warning   ISR-safe.
        \return    \c true if a message was retrieved, \c false if the queue
                   was empty.
    */
    bool TryGet(void *msg_ptr) { return Get(msg_ptr, NO_WAIT); }

    /*! \brief     Peek at the next message to be delivered without removing it, preserving the
                   full wait outcome.
        \details   Identical to \c Peek(), except the caller gets the raw \c EWaitResult, so a
                   cancellation (via IKernel::CancelTaskWait()) can be distinguished from a timeout.
        \param[out] msg_ptr: Destination buffer for the peeked message
                    (must be at least \a msg_size bytes).
        \param[in]  timeout_ticks: Maximum time to wait for a message (ticks).
                    Use \c WAIT_INFINITE to block indefinitely, \c NO_WAIT for a
                    non-blocking attempt.
        \warning    ISR-safe only with \a timeout_ticks = \c NO_WAIT, ISR-unsafe otherwise.
        \return     Same values as \c GetEx(). Nothing is copied on a non-signal result.
        \note      \c WAIT_RESULT_DELETED: the object was destroyed while waiting; it must not be accessed afterwards.
    */
    EWaitResult PeekEx(void *msg_ptr, Timeout timeout_ticks = WAIT_INFINITE);

    /*! \brief     Peek at the next message to be delivered (the one \c Get() returns next) without removing it.
        \details   Copies \a msg_size bytes from the oldest slot in the ring buffer
                   into the buffer pointed to by \a msg_ptr, leaving the message in
                   place so that a subsequent \c Get() will return the same message.
                   If the queue is empty the calling task is suspended until a message
                   is produced or the timeout expires.
        \param[out] msg_ptr: Destination buffer for the peeked message
                    (must be at least \a msg_size bytes).
        \param[in]  timeout_ticks: Maximum time to wait for a message (ticks).
                    Use \c WAIT_INFINITE to block indefinitely, \c NO_WAIT for a
                    non-blocking attempt.
        \warning    ISR-safe only with \a timeout_ticks = \c NO_WAIT, ISR-unsafe otherwise.
        \return     \c true if a message was successfully peeked, \c false otherwise (timeout,
                    cancellation or NO_WAIT on an empty queue). Use \c PeekEx() to tell these apart.
        \note       A successful peek hands the wake-up on to the next waiting task (if any), so a
                    \c Get() waiter queued behind a \c Peek() waiter is not left blocked while a
                    message is available.
        \see        Get, TryPeek, PeekFront
    */
    bool Peek(void *msg_ptr, Timeout timeout_ticks = WAIT_INFINITE)
    {
        return (PeekEx(msg_ptr, timeout_ticks) == WAIT_RESULT_SIGNAL);
    }

    /*! \brief     Attempt to peek at the next message without blocking.
        \details   Copies the oldest message into \a msg_ptr only if one is
                   immediately available. The message is not removed from the queue.
                   Returns \c false instantly if the queue is empty.
        \param[out] msg_ptr: Destination buffer for the peeked message.
        \warning   ISR-safe.
        \return    \c true if a message was peeked, \c false if the queue was empty.
        \see       Peek, TryGet
    */
    bool TryPeek(void *msg_ptr) { return Peek(msg_ptr, NO_WAIT); }

    /*! \brief     Peek at the front of the queue without removing it, preserving the full wait outcome.
        \details   Identical to \c PeekFront(), except the caller gets the raw \c EWaitResult, so a
                   cancellation (via IKernel::CancelTaskWait()) can be distinguished from a timeout.
        \param[out] msg_ptr: Destination buffer for the peeked message
                    (must be at least \a msg_size bytes).
        \param[in]  timeout_ticks: Maximum time to wait for a message (ticks).
                    Use \c WAIT_INFINITE to block indefinitely, \c NO_WAIT for a
                    non-blocking attempt.
        \warning    ISR-safe only with \a timeout_ticks = \c NO_WAIT, ISR-unsafe otherwise.
        \return     Same values as \c GetEx(). Nothing is copied on a non-signal result.
        \note      \c WAIT_RESULT_DELETED: the object was destroyed while waiting; it must not be accessed afterwards.
    */
    EWaitResult PeekFrontEx(void *msg_ptr, Timeout timeout_ticks = WAIT_INFINITE);

    /*! \brief     Peek at the front of the queue (the message \c Get() returns next) without removing it.
        \details   Copies \a msg_size bytes from the read slot (the one \c Get() would return next)
                   into the buffer pointed to by \a msg_ptr, leaving the message in place. Because
                   \c PutFront() inserts at the read slot, this is the most recently
                   \c PutFront()-inserted message if one is still pending, otherwise the oldest
                   \c Put() message. The behavior is identical to \c Peek(); this method exists for
                   symmetry with \c PutFront(). If the queue is empty the calling task is suspended
                   until a message is produced or the timeout expires.
        \param[out] msg_ptr: Destination buffer for the peeked message
                    (must be at least \a msg_size bytes).
        \param[in]  timeout_ticks: Maximum time to wait for a message (ticks).
                    Use \c WAIT_INFINITE to block indefinitely, \c NO_WAIT for a
                    non-blocking attempt.
        \warning    ISR-safe only with \a timeout_ticks= \c NO_WAIT, ISR-unsafe otherwise.
        \return     \c true if a message was successfully peeked, \c false otherwise (timeout,
                    cancellation or NO_WAIT on an empty queue). Use \c PeekFrontEx() to tell these
                    apart.
        \see        PutFront, TryPeekFront, Peek
    */
    bool PeekFront(void *msg_ptr, Timeout timeout_ticks = WAIT_INFINITE)
    {
        return (PeekFrontEx(msg_ptr, timeout_ticks) == WAIT_RESULT_SIGNAL);
    }

    /*! \brief     Attempt to peek at the front message without blocking.
        \details   Copies the message that \c Get() would return next into \a msg_ptr
                   only if one is immediately available. The message is not removed
                   from the queue. Returns \c false instantly if the queue is empty.
        \param[out] msg_ptr: Destination buffer for the peeked message.
        \warning   ISR-safe.
        \return    \c true if a message was peeked, \c false if the queue was empty.
        \see       PeekFront, TryPutFront
    */
    bool TryPeekFront(void *msg_ptr) { return PeekFront(msg_ptr, NO_WAIT); }

    /*! \brief     Discard all messages and reset the queue to the empty state.
        \details   Resets the head, tail and count to zero. Any tasks blocked in
                   \c Put() are woken so they can re-evaluate and enqueue their
                   messages into the now-empty queue.
        \warning   Messages that were in the queue are silently discarded.
                   Ensure no consumers depend on them before calling Reset().
        \warning   ISR-safe.
    */
    void Reset();

    /*! \brief     Get the maximum number of messages the queue can hold.
        \return    Construction-time capacity.
        \note      ISR-safe.
    */
    size_t GetCapacity() const { return m_capacity; }

    /*! \brief     Get the size of each message in bytes.
        \return    Construction-time message size.
        \note      ISR-safe.
    */
    size_t GetMsgSize() const { return m_msg_size; }

    /*! \brief     Get the current number of messages in the queue.
        \return    Point-in-time snapshot of the message count. May be stale
                   by the time the caller acts on it in a multi-task environment.
        \note      ISR-safe on targets where a \c size_t-aligned read is atomic.
    */
    size_t GetCount() const { return m_count; }

    /*! \brief     Get the number of free slots currently available.
        \return    Point-in-time snapshot of the free-slot count.
        \note      ISR-safe.
    */
    size_t GetSpace() const { return (m_capacity - m_count); }

    /*! \brief     Get pointer to the message buffer.
        \return    Pointer to the beginning of the message buffer.
        \note      ISR-safe.
    */
    uint8_t *GetBuffer() { return m_buffer; }

    /*! \brief     Check whether the queue is currently empty.
        \return    \c true if the queue contains no messages.
        \note      ISR-safe.
    */
    bool IsEmpty() const { return (m_count == 0U); }

    /*! \brief     Check whether the queue is currently full.
        \return    \c true if the queue contains \a capacity messages.
        \note      ISR-safe.
    */
    bool IsFull() const { return (m_count == m_capacity); }

    /*! \brief     Verify that the backing storage is valid and the queue is ready for use.
        \details   \c false only if the buffer pointer is \c nullptr (the constructor asserts against it).
        \return    \c true if the queue is ready for use.
        \note      ISR-safe.
    */
    bool IsStorageValid() const { return (m_buffer != nullptr); }

    /*! \brief     Get the policy used to select the next waiting task to serve.
        \return    Wait order as configured (may be WAIT_ORDER_AUTO, resolved when a waiter is selected).
        \note      Consumers (queue empty) and producers (queue full) always share the same order.
        \see       EWaitOrder, SetWaitOrder
    */
    EWaitOrder GetWaitOrder() const
    {
        return m_cv_not_empty.GetWaitOrder();
    }

    /*! \brief     Change the policy used to select the next waiting task to serve.
        \param[in] order: Wait order, applied to both waiting consumers and waiting producers.
        \note      Safe at any time: the wait lists are never pre-sorted, the policy is applied at wake time.
        \note      Does not affect the order of the messages in the queue.
        \see       EWaitOrder, GetWaitOrder
    */
    void SetWaitOrder(EWaitOrder order);

    /*! \brief     Get list of tasks blocked on this queue.
        \details   Consumers wait only while the queue is empty and producers only while it is full, so tasks
                   of one kind are blocked at a time: the list of consumers (blocked in Get()/Peek()) is returned
                   if there are any, otherwise the list of producers (blocked in Put()/PutFront()).
        \note      Read-only access for diagnostics / telemetry.
        \note      The result is a snapshot: call inside the critical section (see \a hw::CriticalSection,
                   \a sync::ScopedCriticalSection) if the list may change concurrently.
        \see       GetNextWaiter
    */
    const IWaitObject::ListHeadType &GetWaitList() const
    {
        const IWaitObject::ListHeadType &consumers = m_cv_not_empty.GetWaitList();

        return (consumers.IsEmpty() ? m_cv_not_full.GetWaitList() : consumers);
    }

    /*! \brief     Get id of the blocked task which is served next according to the wait order (see EWaitOrder).
        \return    TId of the next waiter in the list returned by GetWaitList(), or \a TID_NONE if no tasks are
                   currently waiting.
        \note      Read-only introspection for diagnostics / telemetry.
        \note      Enters a critical section (nestable, see \a hw::CriticalSection), so the wait list is walked safely
                   while it is modified concurrently (tick handler, ISR, other cores). The result is still a snapshot:
                   hold a critical section around this call and the others (e.g. GetWaitList) to read them consistently.
        \see       GetWaitList, GetWaitOrder
    */
    TId GetNextWaiter() const;

private:
    STK_NONCOPYABLE_CLASS(MessageQueue);

    // Get pointer to the raw storage for slot index \a idx.
    uint8_t *Slot(size_t idx) const { return m_buffer + (idx * m_msg_size); }

    // Advance a ring-buffer index forward by one with wrap-around.
    size_t Next(size_t idx) const { return (idx + 1U) % m_capacity; }

    // Retreat a ring-buffer index backward by one with wrap-around.
    // Uses a branch instead of modular arithmetic to avoid unsigned underflow.
    size_t Prev(size_t idx) const { return (idx == 0U) ? (m_capacity - 1U) : (idx - 1U); }

    // Wait until the queue has a free slot or the wait fails. Caller MUST hold the critical
    // section \a cs. Returns WAIT_RESULT_SIGNAL if a free slot is available, otherwise the
    // failed wait outcome (timeout, cancellation, kernel failure).
    EWaitResult WaitNotFull(ScopedCriticalSection &cs, Timeout timeout_ticks);

    // Wait until the queue has a message or the wait fails. Caller MUST hold the critical
    // section \a cs. Returns WAIT_RESULT_SIGNAL if a message is available, otherwise the
    // failed wait outcome (timeout, cancellation, kernel failure).
    EWaitResult WaitNotEmpty(ScopedCriticalSection &cs, Timeout timeout_ticks);

    uint8_t          *m_buffer;       //!< flat byte ring-buffer: capacity slots of msg_size bytes each
    const size_t      m_capacity;     //!< maximum number of messages stored in the queue
    const size_t      m_msg_size;     //!< size of each message in bytes
    size_t            m_count;        //!< current number of messages stored in the queue
    size_t            m_head;         //!< write index (next slot to be written by Put())
    size_t            m_tail;         //!< read  index (next slot to be read by Get())
    ConditionVariable m_cv_not_empty; //!< signaled by Put() when the queue transitions from empty
    ConditionVariable m_cv_not_full;  //!< signaled by Get()/Reset() when the queue is no longer full
};

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------

inline MessageQueue::MessageQueue(uint8_t *buf, size_t capacity, size_t msg_size, EWaitOrder order)
: m_buffer(buf),
  m_capacity(capacity),
  m_msg_size(msg_size),
  m_count(0U),
  m_head(0U),
  m_tail(0U),
  m_cv_not_empty(order),
  m_cv_not_full(order)
{
    STK_ASSERT(buf      != nullptr);
    STK_ASSERT(capacity >= 1U);
    STK_ASSERT(capacity <= CAPACITY_MAX);
    STK_ASSERT(msg_size >= 1U);
}

// ---------------------------------------------------------------------------
// WaitNotFull  (private helper, caller must hold the critical section)
// ---------------------------------------------------------------------------

inline EWaitResult MessageQueue::WaitNotFull(ScopedCriticalSection &cs, Timeout timeout_ticks)
{
    EWaitResult result = WAIT_RESULT_SIGNAL;

    const bool timed_wait = (timeout_ticks != WAIT_INFINITE) && (timeout_ticks != NO_WAIT);

    // capture an absolute deadline once (64-bit Ticks, so it stays valid across the 32-bit tick
    // wraparound), before entering the wait loop; a different
    // producer can steal the just-freed slot between NotifyOne_CS() and this task
    // re-acquiring the critical section (Mesa-style wakeup, not a direct handoff),
    // so re-passing the original timeout_ticks on each retry would silently restart it
    const Ticks deadline = (timed_wait ?
        (GetTicks() + timeout_ticks) : static_cast<Ticks>(0));

    while (m_count == m_capacity)
    {
        Timeout remaining = timeout_ticks;
        if (timed_wait)
        {
            // left <= timeout_ticks < WAIT_INFINITE, so the narrowing cast is lossless
            const Ticks left = (deadline - GetTicks());
            remaining = ((left > 0) ? static_cast<Timeout>(left) : NO_WAIT);
        }

        result = m_cv_not_full.WaitEx(cs, remaining);
        if (result != WAIT_RESULT_SIGNAL)
        {
            // timeout, cancellation or kernel failure
            break;
        }
    }

    return result;
}

// ---------------------------------------------------------------------------
// WaitNotEmpty  (private helper, caller must hold the critical section)
// ---------------------------------------------------------------------------

inline EWaitResult MessageQueue::WaitNotEmpty(ScopedCriticalSection &cs, Timeout timeout_ticks)
{
    EWaitResult result = WAIT_RESULT_SIGNAL;

    const bool timed_wait = (timeout_ticks != WAIT_INFINITE) && (timeout_ticks != NO_WAIT);

    // capture an absolute deadline once, before entering the wait loop; a different
    // consumer can steal the just-produced message (or drain the queue via Get()/TryGet())
    // between NotifyOne_CS() and this task re-acquiring the critical section (Mesa-style
    // wakeup, not a direct handoff), so re-passing the original timeout_ticks on each
    // retry would silently restart it
    const Ticks deadline = (timed_wait ?
        (GetTicks() + timeout_ticks) : static_cast<Ticks>(0));

    while (m_count == 0U)
    {
        Timeout remaining = timeout_ticks;
        if (timed_wait)
        {
            // left <= timeout_ticks < WAIT_INFINITE, so the narrowing cast is lossless
            const Ticks left = (deadline - GetTicks());
            remaining = ((left > 0) ? static_cast<Timeout>(left) : NO_WAIT);
        }

        result = m_cv_not_empty.WaitEx(cs, remaining);
        if (result != WAIT_RESULT_SIGNAL)
        {
            // timeout, cancellation or kernel failure
            break;
        }
    }

    return result;
}

// ---------------------------------------------------------------------------
// PutEx
// ---------------------------------------------------------------------------

inline EWaitResult MessageQueue::PutEx(const void *msg_ptr, Timeout timeout_ticks)
{
    STK_ASSERT(msg_ptr != nullptr);             // API contract: msg_ptr must not be null
    STK_ASSERT(m_count <= (CAPACITY_MAX - 1U)); // API contract: must not exceed capacity

    ScopedCriticalSection cs_;

    const EWaitResult result = WaitNotFull(cs_, timeout_ticks);

    if (result == WAIT_RESULT_SIGNAL)
    {
        MemCpy(Slot(m_head), msg_ptr, m_msg_size);
        m_head = Next(m_head);
        m_count++;

        m_cv_not_empty.NotifyOne_CS();
    }

    return result;
}

// ---------------------------------------------------------------------------
// PutFrontEx
// ---------------------------------------------------------------------------

inline EWaitResult MessageQueue::PutFrontEx(const void *msg_ptr, Timeout timeout_ticks)
{
    STK_ASSERT(msg_ptr != nullptr);             // API contract: msg_ptr must not be null
    STK_ASSERT(m_count <= (CAPACITY_MAX - 1U)); // API contract: must not exceed capacity

    ScopedCriticalSection cs_;

    const EWaitResult result = WaitNotFull(cs_, timeout_ticks);

    if (result == WAIT_RESULT_SIGNAL)
    {
        // retreat the tail pointer to claim the slot that Get() would read next,
        // then write the message there; this makes the new message the head of
        // the logical sequence without touching m_head at all
        m_tail = Prev(m_tail);
        MemCpy(Slot(m_tail), msg_ptr, m_msg_size);
        m_count++;

        m_cv_not_empty.NotifyOne_CS();
    }

    return result;
}

// ---------------------------------------------------------------------------
// GetEx
// ---------------------------------------------------------------------------

inline EWaitResult MessageQueue::GetEx(void *msg_ptr, Timeout timeout_ticks)
{
    STK_ASSERT(msg_ptr != nullptr); // API contract: msg_ptr must not be null

    ScopedCriticalSection cs_;

    const EWaitResult result = WaitNotEmpty(cs_, timeout_ticks);

    if (result == WAIT_RESULT_SIGNAL)
    {
        MemCpy(msg_ptr, Slot(m_tail), m_msg_size);
        m_tail = Next(m_tail);
        m_count--;

        m_cv_not_full.NotifyOne_CS();
    }

    return result;
}

// ---------------------------------------------------------------------------
// PeekEx
// ---------------------------------------------------------------------------

inline EWaitResult MessageQueue::PeekEx(void *msg_ptr, Timeout timeout_ticks)
{
    STK_ASSERT(msg_ptr != nullptr); // API contract: msg_ptr must not be null

    ScopedCriticalSection cs_;

    const EWaitResult result = WaitNotEmpty(cs_, timeout_ticks);

    if (result == WAIT_RESULT_SIGNAL)
    {
        // copy from the tail slot without advancing the index or decrementing
        // the count, so the message remains available for the next Get()
        MemCpy(msg_ptr, Slot(m_tail), m_msg_size);

        // the message was not consumed: pass the wake-up on to the next waiter (if any),
        // otherwise a Get() waiter queued behind this Peek() would stay blocked although
        // a message is available (Put() notifies only one waiter)
        m_cv_not_empty.NotifyOne_CS();
    }

    return result;
}

// ---------------------------------------------------------------------------
// PeekFrontEx
// ---------------------------------------------------------------------------

inline EWaitResult MessageQueue::PeekFrontEx(void *msg_ptr, Timeout timeout_ticks)
{
    STK_ASSERT(msg_ptr != nullptr); // API contract: msg_ptr must not be null

    ScopedCriticalSection cs_;

    const EWaitResult result = WaitNotEmpty(cs_, timeout_ticks);

    if (result == WAIT_RESULT_SIGNAL)
    {
        // the front-inserted message is at m_tail (PutFront retreats m_tail then
        // writes, so the newly placed message is always at the current m_tail);
        // for a pure-Put queue this is equally correct: m_tail is the oldest slot
        MemCpy(msg_ptr, Slot(m_tail), m_msg_size);

        // the message was not consumed: pass the wake-up on to the next waiter (if any),
        // see PeekEx()
        m_cv_not_empty.NotifyOne_CS();
    }

    return result;
}

// ---------------------------------------------------------------------------
// Reset
// ---------------------------------------------------------------------------

inline void MessageQueue::Reset()
{
    const hw::CriticalSection::ScopedLock cs_;

    m_count = 0U;
    m_head  = 0U;
    m_tail  = 0U;

    // wake all blocked producers: the queue is now entirely empty
    m_cv_not_full.NotifyAll_CS();
}

// ---------------------------------------------------------------------------
// SetWaitOrder
// ---------------------------------------------------------------------------

inline void MessageQueue::SetWaitOrder(EWaitOrder order)
{
    const hw::CriticalSection::ScopedLock cs_;

    m_cv_not_empty.SetWaitOrder(order);
    m_cv_not_full.SetWaitOrder(order);
}

// ---------------------------------------------------------------------------
// GetNextWaiter
// ---------------------------------------------------------------------------

inline TId MessageQueue::GetNextWaiter() const
{
    const hw::CriticalSection::ScopedLock cs_; // both lists are read at one moment

    const TId consumer = m_cv_not_empty.GetNextWaiter();

    return ((consumer != TID_NONE) ? consumer : m_cv_not_full.GetNextWaiter());
}

// ---------------------------------------------------------------------------

/*! \class MessageQueueT
    \brief Fixed-capacity, fixed-message-size FIFO queue with \b internal storage.
    \tparam N   Capacity of the queue (maximum number of messages).
    \tparam MSG Message size in bytes.

    Thin template wrapper over stk::sync::MessageQueue that owns its own
    ring-buffer. Use this when the capacity and message size are known at
    compile time and no external buffer needs to be supplied.

    \code
    // Example: Sending sensor readings from an ISR to a processing task
    struct SensorMsg {
        uint32_t timestamp_ms;
        int16_t  value;
    };

    stk::sync::MessageQueueT<8, sizeof(SensorMsg)> g_SensorQ;

    void ISR_Sensor() {
        SensorMsg msg = { GetTicks(), ReadSensor() };
        // non-blocking put from ISR (timeout = NO_WAIT)
        g_SensorQ.TryPut(&msg);
    }

    void Task_Processing() {
        SensorMsg msg;
        // block until a message arrives, with a 500 tick timeout
        if (g_SensorQ.Get(&msg, 500)) {
            Process(msg);
        }
    }
    \endcode

    \see  MessageQueue, Pipe, PipeT, ConditionVariable, Semaphore
    \note Only available when kernel is compiled with \a KERNEL_SYNC mode enabled.
*/
template <size_t N, size_t MSG>
class MessageQueueT : public MessageQueue
{
public:
    STK_STATIC_ASSERT_DESC(N   >= 1U,           "MessageQueueT: capacity N must be at least 1");
    STK_STATIC_ASSERT_DESC(N   <= CAPACITY_MAX, "MessageQueueT: capacity N must not exceed CAPACITY_MAX");
    STK_STATIC_ASSERT_DESC(MSG >= 1U,           "MessageQueueT: message size MSG must be at least 1");

    /*! \brief     Constructor.
        \param[in] order: Policy used to select which blocked consumer/producer is woken next,
                   see MessageQueue::MessageQueue() and EWaitOrder.
    */
    explicit MessageQueueT(EWaitOrder order = STK_SYNC_WAIT_ORDER_DEFAULT) : MessageQueue(m_storage, N, MSG, order)
    {}

    /*! \brief     Destructor.
        \note      Tasks still waiting at destruction time are woken (by the destructors of the internal
                   ConditionVariables) with \c WAIT_RESULT_DELETED and must not access the object afterwards.
        \note      MISRA deviation: [STK-DEV-005] Rule 10-3-2.
    */
    STK_VIRT_DTOR ~MessageQueueT() = default;

private:
    STK_NONCOPYABLE_CLASS(MessageQueueT);

    alignas(alignof(std::max_align_t)) uint8_t m_storage[N * MSG]; //!< flat byte ring-buffer: N slots of MSG bytes each
};

} // namespace sync
} // namespace stk

#endif /* STK_SYNC_MSGQUEUE_H_ */
