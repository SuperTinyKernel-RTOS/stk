/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef SYNC_BENCH_H_
#define SYNC_BENCH_H_

/*! \file  sync.h
    \brief Common part of the "sync" benchmark: STK vs FreeRTOS vs ThreadX synchronization primitives.

    The metric is the same as in the "perf" benchmark: number of CRC32 executions completed by all tasks within
    a time window (_STK_BENCH_WINDOW ticks). The more CRC32 executions, the less time the kernel spent in the
    synchronization primitive and in the associated context switching, i.e. the higher the performance.

    Every test runs in its own time window (one after another) by the same set of _STK_BENCH_TASK_MAX worker tasks,
    coordinated by one controller task. Each test has its own set of kernel objects.

    Fast path tests (every worker owns a private object, nothing ever blocks): this is the cost of the API itself,
    each loop iteration is "CRC32 -> operation pair":

    - SYNC_BASELINE:    CRC32 only, no synchronization. Reference for the results of all other tests.
    - SYNC_MUTEX:       Lock + Unlock (fair mutex).
    - SYNC_UNFAIRMUTEX: Lock + Unlock (unfair mutex).
    - SYNC_FASTMUTEX:   Lock + Unlock (fair mutex, non-recursive).
    - SYNC_UNFAIRFASTMUTEX: Lock + Unlock (unfair mutex, non-recursive).
    - SYNC_EVENT:       Set + Wait (auto-reset event, Wait does not block because the event is signaled).
    - SYNC_EVENTFLAGS:  Set(bit) + Wait(bit) (Wait clears the bit on exit and does not block).
    - SYNC_SEMAPHORE:   Signal + Wait (Wait does not block because the token is available).

    Contention test:

    - SYNC_MUTEX_SHARED: all workers share one fair mutex (Unlock() hands the ownership directly to the first
                         waiter): "CRC32 -> Lock -> short critical section -> Unlock". The critical section increments
                         a shared counter, which is verified at the end (mutual exclusion check). Contention happens
                         whenever a worker is preempted while it holds the lock. Fair mutexes may form a lock convoy.
    - SYNC_UNFAIRMUTEX_SHARED: same as SYNC_MUTEX_SHARED but with an unfair mutex (Unlock() only frees the lock and
                         wakes a waiter to compete for it, the unlocker may take it again, no lock convoy).
                         A kernel which has only one kind of the shared mutex marks the other test as skipped.
    - SYNC_FASTMUTEX_SHARED, SYNC_UNFAIRFASTMUTEX_SHARED: same as above, with non-recursive mutexes.

    Every kernel must mark the tests it has no counterpart for with SyncBench::Skip() (a whitelist in IsSupported()
    of its main.cpp), otherwise a test which was not run is reported as a zero result.

    Hand-off tests (token ring, blocking): worker N waits on its own object, runs CRC32 and signals the object of
    worker N+1. Exactly one task is runnable at any moment, so every CRC32 execution costs one wake-up and one
    context switch: this measures the latency of the wake-up path and not the cost of the API. When the window is
    over, the token holder passes the token on without doing any work, so that all workers get woken up once more,
    see that the window is closed and leave the test.

    - SYNC_EVENT_HANDOFF:      auto-reset events.
    - SYNC_EVENTFLAGS_HANDOFF: one event flags object, worker N waits for bit N.
    - SYNC_SEMAPHORE_HANDOFF:  one semaphore per worker.

    Mapping of the primitives:

    | Test               | STK                         | FreeRTOS                          | ThreadX                 |
    |--------------------|-----------------------------|-----------------------------------|-------------------------|
    | mutex                  | sync::Mutex (recursive, fair)    | none (no hand-off), NOT tested | tx_mutex (recursive, fair) |
    | fastmutex              | sync::FastMutex (non-rec., fair) | none, NOT tested               | none (always recursive), NOT tested |
    | unfairmutex            | sync::UnfairMutex (recursive)    | recursive mutex                | none, NOT tested        |
    | unfairfastmutex        | sync::UnfairFastMutex (non-rec.) | mutex (non-recursive)          | none, NOT tested        |
    | mutex-shared           | sync::Mutex (fair)               | none (no hand-off), NOT tested | tx_mutex (hands off)    |
    | fastmutex-shared       | sync::FastMutex (fair)           | none, NOT tested               | none, NOT tested        |
    | unfairmutex-shared     | sync::UnfairMutex                | recursive mutex (competes)     | none, NOT tested        |
    | unfairfastmutex-shared | sync::UnfairFastMutex            | mutex (competes)               | none, NOT tested        |
    | event              | sync::Event (auto-reset)    | none, NOT tested                  | none, NOT tested        |
    | eventflags         | sync::EventFlags            | event group                       | tx_event_flags          |
    | semaphore          | sync::Semaphore             | counting semaphore                | tx_semaphore            |
*/

#include "perf.h"

enum ESyncTest
{
    SYNC_BASELINE = 0,
    SYNC_MUTEX,
    SYNC_UNFAIRMUTEX,
    SYNC_FASTMUTEX,
    SYNC_UNFAIRFASTMUTEX,
    SYNC_EVENT,
    SYNC_EVENTFLAGS,
    SYNC_SEMAPHORE,
    SYNC_MUTEX_SHARED,
    SYNC_UNFAIRMUTEX_SHARED,
    SYNC_FASTMUTEX_SHARED,
    SYNC_UNFAIRFASTMUTEX_SHARED,
    SYNC_EVENT_HANDOFF,
    SYNC_EVENTFLAGS_HANDOFF,
    SYNC_SEMAPHORE_HANDOFF,
    SYNC_COUNT
};

static inline bool IsSharedMutexTest(int32_t test)
{
    return (test == SYNC_MUTEX_SHARED) ||
           (test == SYNC_FASTMUTEX_SHARED) ||
           (test == SYNC_UNFAIRMUTEX_SHARED) ||
           (test == SYNC_UNFAIRFASTMUTEX_SHARED);
}

struct SyncBench
{
    //! Mutex-protected counter (mutual exclusion check of SYNC_MUTEX_SHARED).
    static volatile uint32_t g_Shared;

    //! Name of the test.
    static const char *Name(int test);

    //! Prepare the test: reset CRC32 counters.
    static void Begin(int test);

    //! Finish the test: snapshot results.
    static void End(int test);

    //! Mark test as not supported by the kernel under test.
    static void Skip(int test);

    //! Print results of all tests.
    static void ShowResults();
};

#endif /* SYNC_BENCH_H_ */
