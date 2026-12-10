/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#include "stdio.h"
#include "sync.h"

volatile uint32_t SyncBench::g_Shared = 0;

namespace {

enum EState
{
    STATE_NONE = 0,
    STATE_SKIPPED,
    STATE_DONE
};

struct Result
{
    EState   state;
    uint64_t sum, min, max;
    bool     check_ok;
};

Result g_Result[SYNC_COUNT] = {};

} // namespace

const char *SyncBench::Name(int test)
{
    switch (test)
    {
    case SYNC_BASELINE:                 return "baseline";
    case SYNC_MUTEX:                    return "mutex";
    case SYNC_UNFAIRMUTEX:              return "unfairmutex";
    case SYNC_FASTMUTEX:                return "fastmutex";
    case SYNC_UNFAIRFASTMUTEX:          return "unfairfastmutex";
    case SYNC_EVENT:                    return "event";
    case SYNC_EVENTFLAGS:               return "eventflags";
    case SYNC_SEMAPHORE:                return "semaphore";
    case SYNC_MUTEX_SHARED:             return "mutex-shared";
    case SYNC_UNFAIRMUTEX_SHARED:       return "unfairmutex-shared";
    case SYNC_FASTMUTEX_SHARED:         return "fastmutex-shared";
    case SYNC_UNFAIRFASTMUTEX_SHARED:   return "unfairfastmutex-shared";
    case SYNC_EVENT_HANDOFF:            return "event-handoff";
    case SYNC_EVENTFLAGS_HANDOFF:       return "eventflags-handoff";
    case SYNC_SEMAPHORE_HANDOFF:        return "semaphore-handoff";
    default:                            return "?";
    }
}

void SyncBench::Begin(int test)
{
    (void)test;

    for (int32_t i = 0; i < _STK_BENCH_TASK_MAX; ++i)
        g_Bench[i].Initialize();

    g_Shared = 0;
}

void SyncBench::End(int test)
{
    Result &r = g_Result[test];

    r.state = STATE_DONE;
    r.sum   = 0;
    r.min   = UINT64_MAX;
    r.max   = 0;

    for (int32_t i = 0; i < _STK_BENCH_TASK_MAX; ++i)
    {
        const uint64_t v = g_Bench[i].m_round;

        r.sum += v;

        if (v > r.max)
            r.max = v;
        if (v < r.min)
            r.min = v;
    }

    // only the shared mutex tests update the shared counter, one increment per one CRC32 execution
    r.check_ok = ((test != SYNC_MUTEX_SHARED) && (test != SYNC_UNFAIRMUTEX_SHARED)) || ((uint64_t)g_Shared == r.sum);
}

void SyncBench::Skip(int test)
{
    g_Result[test].state = STATE_SKIPPED;
}

void SyncBench::ShowResults()
{
    typedef unsigned int uint;

    printf("sync | tasks %d | window %d ticks\n", _STK_BENCH_TASK_MAX, _STK_BENCH_WINDOW);

    const Result &base = g_Result[SYNC_BASELINE];

    for (int32_t t = 0; t < SYNC_COUNT; ++t)
    {
        const Result &r = g_Result[t];

        if (r.state != STATE_DONE)
        {
            printf("%-22s | %s\n", Name(t), (r.state == STATE_SKIPPED ? "n/a (no equivalent)" : "not run"));
            continue;
        }

        const uint64_t average = r.sum / _STK_BENCH_TASK_MAX;

        const uint32_t jitter_min = (uint32_t)(average - r.min);
        const uint32_t jitter_max = (uint32_t)(r.max - average);
        const uint32_t jitter     = (jitter_max > jitter_min ? jitter_max : jitter_min);

        // share of the baseline in percent, with 2 decimal places (integer math: no floating point printf required)
        uint32_t rel = 0;
        if ((base.state == STATE_DONE) && (base.sum != 0))
            rel = (uint32_t)((r.sum * 10000ULL) / base.sum);

        printf("%-22s | sum=%u avr=%u min=%u max=%u jitter=%u | %u.%02u%% of baseline%s\n", Name(t), (uint)r.sum,
            (uint)average, (uint)r.min, (uint)r.max, (uint)jitter, (uint)(rel / 100), (uint)(rel % 100),
            (r.check_ok ? "" : " | MUTEX CHECK FAILED"));
    }
}
