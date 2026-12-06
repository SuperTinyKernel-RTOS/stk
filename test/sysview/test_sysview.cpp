/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#include <stk_config.h>
#include <stk.h>
#include <string.h>

#include "stktest_context.h"

using namespace stk;
using namespace stk::test;

STK_TEST_DECL_ASSERT;

#if !STK_SEGGER_SYSVIEW
    #error "Build with ENABLE_SEGGER_SYSVIEW=ON"
#endif

#include "SEGGER_RTT.h"

#if defined(STK_TEST_QEMU_NO_RCC) && defined(STM32F4)
// QEMU does not model the PLL of the RCC: keep the reset clock (HSI) instead of waiting for it
extern "C" void SystemClock_Config(void) {}
#endif

/*! \file  stktest_sysview.cpp
    \brief SEGGER SystemView test: decodes the trace which the platform driver records.
    \details Runs three tasks which wake up on the tick, reads the SystemView RTT up buffer (the kernel starts
             the recording in Start(), no host is needed) and decodes the packets. The test passes if
             the stream has the events which the driver must record: the tick interrupt (id 15), the SVC (id 11),
             the switch interrupt (id 14) or an application interrupt (id >= 16), a matching exit for every enter,
             task execution start events of all tasks and idle events.
*/

namespace {

enum { TASKS = 3 };

#ifndef STK_TEST_SYSVIEW_STACK
    #define STK_TEST_SYSVIEW_STACK 512 // words, the stack of a task
#endif

static volatile uint32_t g_Cycles = 0;

// decoded events of the stream
struct Stats
{
    uint32_t isr_enter_tick;
    uint32_t isr_enter_svc;
    uint32_t isr_enter_switch;
    uint32_t isr_enter_other;
    uint32_t isr_exit;
    uint32_t task_start;
    uint32_t task_stop_ready;
    uint32_t idle;
    uint32_t tasks_seen;
    uint32_t task_ids[TASKS + 2];
    uint32_t packets;
    uint32_t backwards; // timestamp deltas which are negative (time went backwards)
    bool     desync;
};

static uint8_t g_Buf[SEGGER_SYSVIEW_RTT_BUFFER_SIZE];

// SystemView variable length integer: 7 bits per byte, little endian, the top bit is a continuation flag
static bool ReadVarint(const uint8_t *&p, const uint8_t *end, uint32_t &value)
{
    value = 0;
    for (uint32_t shift = 0; (p < end) && (shift < 35); shift += 7)
    {
        const uint8_t b = *p++;
        value |= (static_cast<uint32_t>(b & 0x7F) << shift);
        if ((b & 0x80) == 0)
        {
            return true;
        }
    }
    return false;
}

// event ids of SEGGER_SYSVIEW.c
enum
{
    EVT_ISR_ENTER = 2, EVT_ISR_EXIT = 3, EVT_TASK_START_EXEC = 4, EVT_TASK_STOP_READY = 7, EVT_TASK_INFO = 9,
    EVT_SYSDESC = 14, EVT_IDLE = 17, EVT_MODULEDESC = 22, EVT_PACKED_MIN = 24
};

/*! \brief Decode packets, see SEGGER_SYSVIEW.c: [event id][payload][timestamp delta], an event id >= 24 is followed by
           the length of the payload. Only the packets which the kernel and the driver emit are known.
*/
static void Decode(const uint8_t *p, const uint8_t *end, Stats &st)
{
    // number of varint arguments of the fixed length packets, -1: not used by the kernel
    static const int8_t args_of[EVT_PACKED_MIN] =
    {
        /*  0 */ -1, /*  1 */ 0, /*  2 */ 1, /*  3 */ 0, /*  4 */ 1, /*  5 */ 0, /*  6 */ 1, /*  7 */ 2,
        /*  8 */ 1,  /*  9 */ -2, /* 10 */ 0, /* 11 */ 0, /* 12 */ 1, /* 13 */ 2, /* 14 */ -3, /* 15 */ 1,
        /* 16 */ 1,  /* 17 */ 0, /* 18 */ 0, /* 19 */ 1, /* 20 */ 0, /* 21 */ 4, /* 22 */ -4, /* 23 */ -1
    };

    // skip the synchronization pattern
    while ((p < end) && (*p == 0))
    {
        ++p;
    }

    while (p < end)
    {
        const uint32_t id = *p++;
        uint32_t v = 0;

        if (id >= EVT_PACKED_MIN)
        {
            uint32_t len = 0;
            if (!ReadVarint(p, end, len) || ((p + len) > end))
            {
                return;
            }
            p += len;
            if (!ReadVarint(p, end, v))
            {
                return;
            }
            st.backwards += (v >= 0x80000000U) ? 1U : 0U;
            ++st.packets;
            continue;
        }

        const int8_t kind = args_of[id];
        uint32_t args[4] = {};

        if (kind == -1)
        {
            st.desync = true;
            return;
        }
        else
        if (kind >= 0)
        {
            for (int i = 0; i < kind; ++i)
            {
                if (!ReadVarint(p, end, args[i]))
                {
                    return;
                }
            }
        }
        else
        {
            // task info (id, priority, name) and module description (id, name): strings have a 1 byte length
            // and system description is a string
            const int n = (kind == -2 ? 2 : (kind == -4 ? 1 : 0));
            for (int i = 0; i < n; ++i)
            {
                if (!ReadVarint(p, end, args[i]))
                {
                    return;
                }
            }
            if (p >= end)
            {
                return;
            }
            const uint32_t len = *p++;
            if ((p + len) > end)
            {
                return;
            }
            p += len;
        }

        if (!ReadVarint(p, end, v)) // timestamp delta
        {
            return;
        }
        st.backwards += (v >= 0x80000000U) ? 1U : 0U;
        ++st.packets;

        switch (id)
        {
        case EVT_ISR_ENTER:
            if (args[0] == 15U)      ++st.isr_enter_tick;
            else if (args[0] == 11U) ++st.isr_enter_svc;
            else if (args[0] == 14U) ++st.isr_enter_switch;
            else                     ++st.isr_enter_other;
            break;
        case EVT_ISR_EXIT:
            ++st.isr_exit;
            break;
        case EVT_TASK_START_EXEC: {
            ++st.task_start;
            bool known = false;
            for (uint32_t i = 0; i < st.tasks_seen; ++i)
            {
                known = known || (st.task_ids[i] == args[0]);
            }
            if (!known && (st.tasks_seen < (sizeof(st.task_ids) / sizeof(st.task_ids[0]))))
            {
                st.task_ids[st.tasks_seen++] = args[0];
            }
            break; }
        case EVT_TASK_STOP_READY:
            ++st.task_stop_ready;
            break;
        case EVT_IDLE:
            ++st.idle;
            break;
        default:
            break;
        }
    }
}

template <EAccessMode _AccessMode>
class TestTask : public Task<STK_TEST_SYSVIEW_STACK, _AccessMode>
{
    uint8_t m_id;

public:
    explicit TestTask(uint8_t id) : m_id(id) {}

private:
    void Run()
    {
        for (;;)
        {
            stk::Sleep(5);

            if (m_id == (TASKS - 1))
            {
                if (++g_Cycles >= 20)
                {
                    Check();
                }
            }
        }
    }

    static void Check()
    {
        const unsigned n = SEGGER_RTT_ReadUpBuffer(1, g_Buf, sizeof(g_Buf));

        Stats st = {};
        Decode(g_Buf, g_Buf + n, st);

        printf("bytes=%u packets=%lu tick=%lu svc=%lu switch=%lu other=%lu exit=%lu start=%lu stop_ready=%lu idle=%lu "
            "tasks=%lu backwards=%lu\n", n, (unsigned long)st.packets, (unsigned long)st.isr_enter_tick,
            (unsigned long)st.isr_enter_svc, (unsigned long)st.isr_enter_switch, (unsigned long)st.isr_enter_other,
            (unsigned long)st.isr_exit, (unsigned long)st.task_start, (unsigned long)st.task_stop_ready,
            (unsigned long)st.idle, (unsigned long)st.tasks_seen, (unsigned long)st.backwards);

        const uint32_t enters = st.isr_enter_tick + st.isr_enter_svc + st.isr_enter_switch + st.isr_enter_other;

        // expectations: 5 ticks per cycle, SVC_START_SCHEDULING, every ISR is left (the last
        // one may still be open), all tasks were started and stopped, all tasks sleep between the cycles
        const bool ticks_ok  = (st.isr_enter_tick >= 20U);
        const bool svc_ok    = (st.isr_enter_svc >= 1U);
        const bool exits_ok  = (st.isr_exit <= enters) && ((enters - st.isr_exit) <= 1U);
        const bool tasks_ok  = (st.tasks_seen >= static_cast<uint32_t>(TASKS)) &&
                               (st.task_stop_ready >= static_cast<uint32_t>(TASKS));
        const bool idle_ok   = (st.idle >= 1U);

        STK_TEST_CHECK_EQUAL(false, st.desync);
        STK_TEST_CHECK_EQUAL(0U, st.backwards);                      // timestamps are monotonic
        STK_TEST_CHECK_EQUAL(true, ticks_ok);
        STK_TEST_CHECK_EQUAL(true, svc_ok);
        STK_TEST_CHECK_EQUAL(true, exits_ok);
        STK_TEST_CHECK_EQUAL(true, tasks_ok);
        STK_TEST_CHECK_EQUAL(true, idle_ok);

        TestContext::ForceExitTestSuite(TestContext::SUCCESS_EXIT_CODE);
    }
};

static Kernel<KERNEL_STATIC, TASKS, sched::SwitchStrategyRoundRobin, PlatformDefault> g_Kernel;
static TestTask<ACCESS_PRIVILEGED> g_Task1(0), g_Task2(1), g_Task3(2);

} // namespace

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    TestContext::ShowTestSuitePrologue();

    g_Kernel.Initialize();

    g_Kernel.AddTask(&g_Task1);
    g_Kernel.AddTask(&g_Task2);
    g_Kernel.AddTask(&g_Task3);

    g_Kernel.Start();

    return TestContext::DEFAULT_FAILURE_EXIT_CODE;
}
