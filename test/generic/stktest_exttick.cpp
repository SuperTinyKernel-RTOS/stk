/*
 * Tickless operation driven by an external clock: IPlatform::ProcessTick(elapsed_ticks).
 */
#include "stktest.h"

#if STK_TICKLESS_IDLE

using namespace stk;
using namespace stk::test;

namespace {

enum EScenario { EXACT, EARLY, LATE, SIGNAL, TIMEOUT };

struct ExtClock
{
    PlatformTestMock *platform;
    sync::Semaphore  *sem;
    EScenario         scenario;
    int               calls;
    Timeout           armed;
    Timeout           next[8];

    void Tick(Timeout elapsed)
    {
        armed = platform->ProcessTick(elapsed);
        next[calls++] = armed;
    }

    void Process()
    {
        CHECK_TRUE(calls < 8);

        if (calls == 0)
            Tick(1); // timer armed for 1 tick by Start()
        else if ((scenario == EARLY) && (calls == 1))
            Tick(30);
        else if ((scenario == LATE) && (calls == 1))
            Tick(armed + 50);
        else if ((scenario == SIGNAL) && (calls == 1))
        {
            sem->Signal(); // another ISR, 0 whole ticks passed
            Tick(0);
        }
        else
            Tick(armed);
    }
}
g_Clock;

static void ExtClockRelax() { g_Clock.Process(); }

static void Run(EScenario scenario, int expected_calls, const Timeout *expected, Ticks expected_time)
{
    Kernel<KERNEL_STATIC | KERNEL_SYNC | KERNEL_TICKLESS, 1, sched::SwitchStrategyRR, PlatformTestMock> kernel;
    TaskMock<ACCESS_USER> task;
    sync::Semaphore sem;
    PlatformTestMock *platform = static_cast<PlatformTestMock *>(kernel.GetPlatform());

    kernel.Initialize();
    kernel.AddTask(&task);
    kernel.Start();

    platform->m_serve_switch = true; // as the real drivers do

    g_Clock = ExtClock();
    g_Clock.platform = platform;
    g_Clock.sem      = &sem;
    g_Clock.scenario = scenario;
    g_RelaxCpuHandler = ExtClockRelax;

    if (scenario == SIGNAL)
        CHECK_TRUE(sem.Wait(500));
    else if (scenario == TIMEOUT)
        CHECK_FALSE(sem.Wait(100));
    else
        Sleep(100);

    CHECK_EQUAL(expected_calls, g_Clock.calls);
    for (int i = 0; i < expected_calls; ++i)
        CHECK_EQUAL(expected[i], g_Clock.next[i]);
    CHECK_EQUAL(expected_time, IKernelService::GetInstance()->GetTicks());
}

} // namespace

TEST_GROUP(ExternalTick)
{
    void teardown() { g_RelaxCpuHandler = NULL; }
};

TEST(ExternalTick, Exact)   { const Timeout n[] = { 99, 1 };      Run(EXACT,   2, n, 100); }
TEST(ExternalTick, Early)   { const Timeout n[] = { 99, 69, 1 };  Run(EARLY,   3, n, 100); }
TEST(ExternalTick, Late)    { const Timeout n[] = { 99, 1 };      Run(LATE,    2, n, 150); }
TEST(ExternalTick, Signal)  { const Timeout n[] = { 499, 1, 1 };  Run(SIGNAL,  3, n, 2); }
TEST(ExternalTick, Timeout) { const Timeout n[] = { 99, 1 };      Run(TIMEOUT, 2, n, 100); }

#endif // STK_TICKLESS_IDLE
