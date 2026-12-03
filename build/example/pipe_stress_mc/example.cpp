/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

/*! \file  pipe_stress_mc/example.cpp
    \brief Dual-core stress test of sync::PipeT: core 1 produces as fast as it can, core 0 consumes.

    The test targets the cross-core paths of the kernel, where a task of one kernel is woken, or its wait
    times out, by a task / tick of the kernel running on the other core:

      - Wake() of a blocked task issued from another core, racing with the forced context switch of the
        task which is entering its wait (Kernel::OnForceContextSwitch),
      - Wake() racing with the tick of the owning core (UpdateTaskState, ISyncObject::Tick) incl. the
        timeout of the very same wait (signal vs timeout race, wait object unlinked twice),
      - blocking in both directions (reader on an empty pipe, writer on a full pipe).

    Two independent pipes are used (the traffic of one must not hide a problem of the other):

      - pipe A, capacity 1: producer A writes with WAIT_INFINITE, consumer A reads with WAIT_INFINITE. Strict
        ping-pong with a wake-up on every message in both directions: maximum rate of cross-core wake-ups.
      - pipe B, capacity 2: producer B writes with a random short timeout (including NO_WAIT) and sleeps for
        a random 0-2 ticks between messages, consumer B reads with a random 1-3 ticks timeout. Timeouts
        expire right when the other core signals: signal vs timeout race.

    Every message carries a sequence number and its bitwise complement: a lost, duplicated, reordered or
    corrupted message is detected by the consumer. A monitor task on core 0 checks that the traffic
    makes progress (a lost wake-up leaves a task blocked forever).

    Result (LED, the progress counters are in g_StressStats for a debugger):
      - blinks at 1 Hz:   running, no error so far,
      - solid on:         STRESS_DURATION_S elapsed without an error (PASS), traffic keeps running,
      - blinks at 5 Hz:   FAILED, g_StressStats.failure tells why (STK_ASSERT(false) is also hit in a
                          debug build, therefore a debugger halts at the failure point).

    Configuration (define before the build, e.g. in stk_config.h or as compiler options):
      - STRESS_DURATION_S:      run time (seconds) after which PASS is indicated, 0 = run forever (default),
      - STRESS_STALL_SECONDS:   seconds without progress which are reported as a stall (default 3),
      - STRESS_PRODUCER_ACCESS: access mode of the producer tasks (default stk::ACCESS_USER).

    Build: both the Arm Cortex-M33 (activate: picotool reboot -c arm) and the RISC-V (picotool reboot -c riscv)
    cores of RP2350 run this example, see the pipe_stress_mc-rp2350w* Eclipse projects or CMake
    (-DEXAMPLE_PIPE_STRESS_MC=ON).

    \example pipe_stress_mc/example.cpp
*/

#include <stk.h>
#include "example.h"

#include <sync/stk_sync_pipe.h>

using namespace bsp;

#ifndef STRESS_DURATION_S
    #define STRESS_DURATION_S (0)
#endif

#ifndef STRESS_STALL_SECONDS
    #define STRESS_STALL_SECONDS (3)
#endif

#ifndef STRESS_PRODUCER_ACCESS
    #define STRESS_PRODUCER_ACCESS stk::ACCESS_USER
#endif

// R2350 SDK API (LED driver) is stack-memory heavy, the other tasks only use the pipes
enum
{
    STRESS_STACK_SIZE  = 512,
    MONITOR_STACK_SIZE = 1024
};

// Message of the pipes: the sequence number and its complement (detects corruption)
struct Msg
{
    uint32_t seq;
    uint32_t inv;
};

static inline Msg MakeMsg(uint32_t seq)
{
    Msg m;
    m.seq = seq;
    m.inv = ~seq;
    return m;
}

static inline bool IsMsgValid(const Msg &m, uint32_t expected_seq)
{
    return ((m.seq == expected_seq) && (m.inv == ~expected_seq));
}

// Xorshift32 PRNG, every task has its own instance (no shared state between the cores)
static inline uint32_t NextRandom(uint32_t &state)
{
    state ^= (state << 13);
    state ^= (state >> 17);
    state ^= (state << 5);
    return state;
}

enum EStressFailure : uint32_t
{
    STRESS_OK = 0,
    STRESS_FAIL_DATA_A,  //!< Pipe A delivered a lost/duplicated/reordered/corrupted message.
    STRESS_FAIL_DATA_B,  //!< Pipe B delivered a lost/duplicated/reordered/corrupted message.
    STRESS_FAIL_STALL_A, //!< Pipe A traffic stopped (a lost wake-up).
    STRESS_FAIL_STALL_B  //!< Pipe B traffic stopped (a lost wake-up).
};

// Progress counters. Single writer per field (no shared read-modify-write between the cores), visible for a
// debugger. Index 0 - pipe A, 1 - pipe B.
struct StressStats
{
    volatile uint32_t sent[2];          //!< Messages written (producers, core 1).
    volatile uint32_t received[2];      //!< Messages read and verified (consumers, core 0).
    volatile uint32_t errors[2];        //!< Invalid messages seen (consumers, core 0).
    volatile uint32_t err_expected[2];  //!< Sequence number expected by the consumer at the first error.
    volatile uint32_t err_received[2];  //!< Sequence number received at the first error.
    volatile uint32_t read_timeouts;    //!< Pipe B: reads which timed out (consumer B).
    volatile uint32_t write_timeouts;   //!< Pipe B: writes which timed out (producer B).
    volatile uint32_t seconds;          //!< Run time (monitor).
    volatile uint32_t failure;          //!< EStressFailure, STRESS_OK while no error.
    volatile uint32_t passed;           //!< 1 if STRESS_DURATION_S elapsed without an error.
};

static StressStats g_StressStats;

// Pipes: the producers (core 1) and the consumers (core 0) are in different kernels.
static stk::sync::PipeT<Msg, 1> g_PipeA;
static stk::sync::PipeT<Msg, 2> g_PipeB;

// Producer A (core 1): as fast as possible, blocks on a full pipe
template <stk::EAccessMode _AccessMode>
class ProducerA : public stk::Task<STRESS_STACK_SIZE, _AccessMode>
{
    void Run() override
    {
        uint32_t seq = 0;

        while (true)
        {
            const Msg msg = MakeMsg(seq);

            if (g_PipeA.Write(msg, stk::WAIT_INFINITE))
            {
                ++seq;
                g_StressStats.sent[0] = seq;
            }
        }
    }
};

// Producer B (core 1): random pacing and random write timeouts
template <stk::EAccessMode _AccessMode>
class ProducerB : public stk::Task<STRESS_STACK_SIZE, _AccessMode>
{
    void Run() override
    {
        uint32_t seq  = 0;
        uint32_t rnd  = 0x1B873593U;
        uint32_t wto  = 0;

        while (true)
        {
            const Msg msg = MakeMsg(seq);

            // 0 (NO_WAIT), 1, 2, 3 ticks
            const stk::Timeout timeout = static_cast<stk::Timeout>(NextRandom(rnd) & 3U);

            const stk::EWaitResult result = g_PipeB.WriteEx(msg, timeout);

            if (result == stk::WAIT_RESULT_SIGNAL)
            {
                ++seq;
                g_StressStats.sent[1] = seq;
            }
            else
            if (result == stk::WAIT_RESULT_TIMEOUT)
            {
                // not written, the same message is sent again
                g_StressStats.write_timeouts = ++wto;
            }

            // 0, 1, 2 ticks pause: the other core signals (or the timeout of a wait expires) at a different
            // phase of the tick every time
            const stk::Timeout pause = static_cast<stk::Timeout>(NextRandom(rnd) % 3U);
            if (pause != 0)
            {
                stk::Sleep(pause);
            }
        }
    }
};

// Consumer A (core 0): blocks forever on an empty pipe
template <stk::EAccessMode _AccessMode>
class ConsumerA : public stk::Task<STRESS_STACK_SIZE, _AccessMode>
{
    void Run() override
    {
        uint32_t expected = 0;
        uint32_t errors   = 0;

        while (true)
        {
            Msg msg;

            if (g_PipeA.Read(msg, stk::WAIT_INFINITE))
            {
                if (IsMsgValid(msg, expected))
                {
                    ++expected;
                }
                else
                {
                    if (errors == 0)
                    {
                        g_StressStats.err_expected[0] = expected;
                        g_StressStats.err_received[0] = msg.seq;
                    }
                    g_StressStats.errors[0] = ++errors;

                    // resynchronize to count the following errors only
                    expected = msg.seq + 1;
                }

                g_StressStats.received[0] = g_StressStats.received[0] + 1;
            }
        }
    }
};

// Consumer B (core 0): random short read timeout, the timeout expires when the other core signals
template <stk::EAccessMode _AccessMode>
class ConsumerB : public stk::Task<STRESS_STACK_SIZE, _AccessMode>
{
    void Run() override
    {
        uint32_t expected = 0;
        uint32_t errors   = 0;
        uint32_t timeouts = 0;
        uint32_t rnd      = 0x9E3779B9U;

        while (true)
        {
            Msg msg;

            // 1, 2, 3 ticks
            const stk::Timeout timeout = static_cast<stk::Timeout>(1U + (NextRandom(rnd) % 3U));

            const stk::EWaitResult result = g_PipeB.ReadEx(msg, timeout);

            if (result == stk::WAIT_RESULT_SIGNAL)
            {
                if (IsMsgValid(msg, expected))
                {
                    ++expected;
                }
                else
                {
                    if (errors == 0)
                    {
                        g_StressStats.err_expected[1] = expected;
                        g_StressStats.err_received[1] = msg.seq;
                    }
                    g_StressStats.errors[1] = ++errors;

                    // resynchronize to count the following errors only
                    expected = msg.seq + 1;
                }

                g_StressStats.received[1] = g_StressStats.received[1] + 1;
            }
            else
            if (result == stk::WAIT_RESULT_TIMEOUT)
            {
                g_StressStats.read_timeouts = ++timeouts;
            }
        }
    }
};

// Monitor (core 0): heartbeat, progress and error check, indicates the result on the LED
template <stk::EAccessMode _AccessMode>
class MonitorTask : public stk::Task<MONITOR_STACK_SIZE, _AccessMode>
{
    static void Fail(EStressFailure reason)
    {
        g_StressStats.failure = reason;

        // halts a debug build at the failure point, the counters of g_StressStats are intact
        STK_ASSERT(false);

        // 5 Hz: FAILED
        while (true)
        {
            Led::Set(Led::GREEN, true);
            stk::SleepMs(100);
            Led::Set(Led::GREEN, false);
            stk::SleepMs(100);
        }
    }

    void Run() override
    {
        uint32_t last_sent[2]     = { 0, 0 };
        uint32_t last_received[2] = { 0, 0 };
        uint32_t stalled[2]       = { 0, 0 };
        bool     led              = false;

        while (true)
        {
            stk::SleepMs(1000);

            g_StressStats.seconds = g_StressStats.seconds + 1;

            for (uint32_t i = 0; i < 2; ++i)
            {
                const uint32_t sent     = g_StressStats.sent[i];
                const uint32_t received = g_StressStats.received[i];

                if (g_StressStats.errors[i] != 0)
                {
                    Fail((i == 0) ? STRESS_FAIL_DATA_A : STRESS_FAIL_DATA_B);
                }

                // both sides must have advanced during the last second
                if ((sent == last_sent[i]) || (received == last_received[i]))
                {
                    if (++stalled[i] >= STRESS_STALL_SECONDS)
                    {
                        Fail((i == 0) ? STRESS_FAIL_STALL_A : STRESS_FAIL_STALL_B);
                    }
                }
                else
                {
                    stalled[i] = 0;
                }

                last_sent[i]     = sent;
                last_received[i] = received;
            }

        #if (STRESS_DURATION_S > 0)
            if (g_StressStats.seconds >= STRESS_DURATION_S)
            {
                g_StressStats.passed = 1;

                // solid on: PASS, the traffic keeps running
                Led::Set(Led::GREEN, true);

                while (true)
                {
                    stk::SleepMs(1000);
                }
            }
        #endif

            // 1 Hz: running
            led = !led;
            Led::Set(Led::GREEN, led);
        }
    }
};

void StartCore0()
{
    using namespace stk;

    // consumers and the monitor (the monitor accesses the hardware (LED), therefore is privileged)
    static Kernel<KERNEL_STATIC | KERNEL_SYNC | (STK_TICKLESS_IDLE ? KERNEL_TICKLESS : 0), 3,
            sched::SwitchStrategyRoundRobin, PlatformDefault> kernel;

    static ConsumerA<ACCESS_PRIVILEGED> consumer_a;
    static ConsumerB<ACCESS_PRIVILEGED> consumer_b;
    static MonitorTask<ACCESS_PRIVILEGED> monitor;

    kernel.Initialize();

    kernel.AddTask(&consumer_a);
    kernel.AddTask(&consumer_b);
    kernel.AddTask(&monitor);

    // execution of the core is blocked on this line
    kernel.Start();

    // shall not reach here after Start() was called
    STK_ASSERT(false);
}

void StartCore1()
{
    using namespace stk;

    // producers, they do not need the hardware: unprivileged by default (see STRESS_PRODUCER_ACCESS)
    static Kernel<KERNEL_STATIC | KERNEL_SYNC | (STK_TICKLESS_IDLE ? KERNEL_TICKLESS : 0), 2,
            sched::SwitchStrategyRoundRobin, PlatformDefault> kernel;

    static ProducerA<STRESS_PRODUCER_ACCESS> producer_a;
    static ProducerB<STRESS_PRODUCER_ACCESS> producer_b;

    kernel.Initialize();

    kernel.AddTask(&producer_a);
    kernel.AddTask(&producer_b);

    // execution of the core is blocked on this line
    kernel.Start();

    // shall not reach here after Start() was called
    STK_ASSERT(false);
}

void RunExample()
{
    Led::InitAll(false);

    // start on the main core (0) in the last step as it will be the last blocking call of RunExample
    Cpu::Start(1, StartCore1);
    Cpu::Start(0, StartCore0);

    // shall not reach here after Start() was called
    STK_ASSERT(false);
}
