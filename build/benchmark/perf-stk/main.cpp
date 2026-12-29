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
#include "perf.h"

using namespace stk;

#define STK_BENCH_USE_PT32 (0)
#define STK_BENCH_USE_FP32 (1)

#if STK_BENCH_USE_PT32
    typedef sched::SwitchStrategyPT32_TS StrategyType;
#elif STK_BENCH_USE_FP32
    typedef sched::SwitchStrategyFP32_NSY StrategyType;
#else
    typedef sched::SwitchStrategyRR_NSY StrategyType;
#endif

#define SLEEP_GRANULARITY (_STK_BENCH_WINDOW + 2)

const uint8_t KernelMode =
    KERNEL_DYNAMIC |
    KERNEL_SYNC
#if STK_TICKLESS_IDLE
    | KERNEL_TICKLESS
#endif
#if STK_BENCH_USE_PT32
    | KERNEL_TIMESLICE
#endif
;

class BenchTask final : public Task<_STK_BENCH_STACK_SIZE, ACCESS_PRIVILEGED>
{
    Timeout GetWeight() const override
    {
        constexpr stk::Weight weight = 31;

    #if STK_BENCH_USE_PT32
        return stk::sched::SwitchStrategyPT32_TS::MakeWeight(weight, 1);
    #else
        return static_cast<stk::Weight>(weight);
    #endif
    }

#if STK_BENCH_USE_PT32
    stk::Timeout GetTimeSlice() const override
    {
        return static_cast<stk::Timeout>(stk::GetTicksFromMs(1));
    }
#endif

public:
    BenchTask() : m_id(~0), m_exited(false) {}

    void Initialize(uint8_t id) { m_id = id; }
    bool IsExited() const { return m_exited; }

private:
    void Run() override;

    uint8_t       m_id;
    volatile bool m_exited;
};

class ResultTask final : public Task<_STK_BENCH_STACK_SIZE, ACCESS_PRIVILEGED>
{
    Timeout GetWeight() const override
    {
        constexpr stk::Weight weight = 30;

    #if STK_BENCH_USE_PT32
        return stk::sched::SwitchStrategyPT32_TS::MakeWeight(weight, 1);
    #else
        return static_cast<stk::Weight>(weight);
    #endif
    }

#if STK_BENCH_USE_PT32
    stk::Timeout GetTimeSlice() const override
    {
        return static_cast<stk::Timeout>(stk::GetTicksFromMs(1));
    }
#endif

private:
    void Run() override;
};

static Kernel<KernelMode, _STK_BENCH_TASK_MAX + 1, StrategyType, PlatformDefault> g_Kernel;
static BenchTask g_Tasks[_STK_BENCH_TASK_MAX];
static ResultTask g_TaskResult;

static volatile uint32_t g_Ticks  = 0;
static volatile bool     g_Enable = false;

extern "C" void SysTick_Handler()
{
    if (g_Enable)
        ++g_Ticks;

    if (g_Kernel.GetState() == stk::IKernel::KSTATE_RUNNING)
#if STK_TICKLESS_IDLE
        g_Kernel.GetPlatform()->ProcessTick(1);
#else
        g_Kernel.GetPlatform()->ProcessTick();
#endif
}

void BenchTask::Run()
{
    const uint32_t index = m_id;

    // do processing
    g_Enable = true;
    while (g_Ticks < _STK_BENCH_WINDOW)
    {
        g_Bench[index].Process();
    }

    m_exited = true;
}

void ResultTask::Run()
{
    while (g_Ticks < _STK_BENCH_WINDOW + 2)
    {
        stk::Sleep(SLEEP_GRANULARITY);
    }

wait:
    for (int32_t i = 0; i < _STK_BENCH_TASK_MAX; ++i)
    {
        if (!g_Tasks[i].IsExited())
            goto wait;
    }

    Crc32Bench::ShowResults();
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    g_Kernel.Initialize();

    for (int32_t i = 0; i < _STK_BENCH_TASK_MAX; ++i)
    {
        g_Bench[i].Initialize();
        g_Tasks[i].Initialize(i);
        g_Kernel.AddTask(&g_Tasks[i]);
    }

    g_Kernel.AddTask(&g_TaskResult);

    g_Kernel.Start();
    for (;;);
    return 0;
}

