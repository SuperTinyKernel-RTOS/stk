/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#include "stktest.h"

namespace stk {
namespace test {

// ============================================================================ //
// ====================== SwitchStrategyPreemptionThreshold =================== //
// ============================================================================ //

//! Shorthand: weight of a task is MakeWeight(priority, threshold), higher number = higher priority.
typedef sched::SwitchStrategyPT32 PTS;

TEST_GROUP(SwitchStrategyPreemptionThreshold)
{
    void setup() {}
    void teardown()
    {
        g_TestContext.ExpectAssert(false);
        g_TestContext.RethrowAssertException(true);
    }
};

// ---------------------------------------------------------------------------- //
// Weight encoding helpers
// ---------------------------------------------------------------------------- //

TEST(SwitchStrategyPreemptionThreshold, MakeWeight)
{
    CHECK_EQUAL(0,                     PTS::MakeWeight(0, 0));
    CHECK_EQUAL((3 << 16) | 5,         PTS::MakeWeight(3, 5));
    CHECK_EQUAL((31 << 16) | 31,       PTS::MakeWeight(31, 31));

    // priority occupies the high bits: weights are ordered by priority first, threshold second
    CHECK_TRUE(PTS::MakeWeight(2, 2)  > PTS::MakeWeight(1, 31));
    CHECK_TRUE(PTS::MakeWeight(2, 5)  > PTS::MakeWeight(2, 3));
}

TEST(SwitchStrategyPreemptionThreshold, FromThreadX)
{
    // ThreadX: 0 = highest priority. STK: higher number = higher priority.
    CHECK_EQUAL(PTS::MakeWeight(31, 31), PTS::FromThreadX(0, 0));
    CHECK_EQUAL(PTS::MakeWeight(0, 0),   PTS::FromThreadX(31, 31));
    CHECK_EQUAL(PTS::MakeWeight(21, 26), PTS::FromThreadX(10, 5)); // threshold 5 is "more important" than priority 10
    CHECK_EQUAL(PTS::MakeWeight(16, 16), PTS::FromThreadX(15, 15));
}

// ---------------------------------------------------------------------------- //
// Empty / invalid input
// ---------------------------------------------------------------------------- //

TEST(SwitchStrategyPreemptionThreshold, GetFirstEmpty)
{
    sched::SwitchStrategyPT32 pts;

    try
    {
        g_TestContext.ExpectAssert(true);
        pts.GetFirst<IKernelTask>();
        CHECK_TEXT(false, "expecting assertion when empty");
    }
    catch (TestAssertPassed &pass)
    {
        CHECK(true);
        g_TestContext.ExpectAssert(false);
    }
}

TEST(SwitchStrategyPreemptionThreshold, GetNextEmpty)
{
    Kernel<KERNEL_DYNAMIC, 1, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&task1);
    kernel.RemoveTask(&task1);
    CHECK_EQUAL(0, strategy->GetSize());

    // expect to return NULL which puts core into a sleep mode
    CHECK_EQUAL(0, strategy->GetNext<IKernelTask>());
}

TEST(SwitchStrategyPreemptionThreshold, GetNextEmptyAfterHeldTaskRemoved)
{
    Kernel<KERNEL_DYNAMIC, 1, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 3), ACCESS_USER> task1; // holds its threshold when selected
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);

    CHECK_EQUAL(&task1, strategy->GetNext<IKernelTask>()->GetUserTask()); // now held

    kernel.RemoveTask(&task1);
    CHECK_EQUAL(0, strategy->GetSize());
    CHECK_EQUAL(0, strategy->GetNext<IKernelTask>());
}

TEST(SwitchStrategyPreemptionThreshold, AddTaskThresholdBelowPriorityAsserts)
{
    Kernel<KERNEL_DYNAMIC, 1, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(3, 1), ACCESS_USER> task1; // threshold < priority is invalid

    kernel.Initialize();

    try
    {
        g_TestContext.ExpectAssert(true);
        kernel.AddTask(&task1);
        CHECK_TEXT(false, "expecting assertion for threshold < priority");
    }
    catch (TestAssertPassed &pass)
    {
        CHECK(true);
        g_TestContext.ExpectAssert(false);
    }
}

TEST(SwitchStrategyPreemptionThreshold, AddTaskPriorityOutOfRangeAsserts)
{
    Kernel<KERNEL_DYNAMIC, 1, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(32, 32), ACCESS_USER> task1; // MAX_PRIORITIES is 32: valid range is [0, 31]

    kernel.Initialize();

    try
    {
        g_TestContext.ExpectAssert(true);
        kernel.AddTask(&task1);
        CHECK_TEXT(false, "expecting assertion for priority out of range");
    }
    catch (TestAssertPassed &pass)
    {
        CHECK(true);
        g_TestContext.ExpectAssert(false);
    }
}

// ---------------------------------------------------------------------------- //
// Behaviour with threshold == priority (plain fixed-priority + round-robin)
// ---------------------------------------------------------------------------- //

TEST(SwitchStrategyPreemptionThreshold, GetFirstHighestPriority)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> low;
    TaskMockW<PTS::MakeWeight(3, 3), ACCESS_USER> high;
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> mid;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&low);
    kernel.AddTask(&high);
    kernel.AddTask(&mid);

    CHECK_EQUAL_TEXT(&high, strategy->GetFirst<IKernelTask>()->GetUserTask(), "expecting highest priority task first");
}

TEST(SwitchStrategyPreemptionThreshold, EndlessNext)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2, task3; // same level, no protected band
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);

    IKernelTask *first = strategy->GetFirst<IKernelTask>();
    CHECK_EQUAL_TEXT(&task1, first->GetUserTask(), "expecting first task1");

    IKernelTask *next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task1, next->GetUserTask(), "expecting next task1");

    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task2, next->GetUserTask(), "expecting next task2");

    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task3, next->GetUserTask(), "expecting next task3");

    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task1, next->GetUserTask(), "expecting next task1 again (endless looping)");

    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task2, next->GetUserTask(), "expecting next task2 again (endless looping)");

    kernel.RemoveTask(&task2);

    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task3, next->GetUserTask(), "expecting next task3 again (endless looping)");

    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task1, next->GetUserTask(), "expecting next task1 again (endless looping)");
}

TEST(SwitchStrategyPreemptionThreshold, Algorithm)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2, task3;

    kernel.Initialize();

    kernel.AddTask(&task1);

    auto *strategy = kernel.GetSwitchStrategy();

    IKernelTask *next = strategy->GetFirst<IKernelTask>();

    // --- Stage 1: 1 task only ---------------------------------------------

    for (int32_t i = 0; i < 5; i++)
    {
        next = strategy->GetNext<IKernelTask>();
        CHECK_EQUAL_TEXT(&task1, next->GetUserTask(), "Single task must always be selected");
    }

    // --- Stage 2: add second task -----------------------------------------

    kernel.AddTask(&task2);

    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task1, next->GetUserTask(), "Next task should be task1");
    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task2, next->GetUserTask(), "Next task should be task2");
    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task1, next->GetUserTask(), "Next task should wrap to task1");

    // --- Stage 3: add third task ------------------------------------------

    kernel.AddTask(&task3);

    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task2, next->GetUserTask(), "Next task should be task2");
    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task3, next->GetUserTask(), "Next task should be task3");
    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task1, next->GetUserTask(), "Next task should wrap to task1");

    // --- Stage 4: remove a task -------------------------------------------

    kernel.RemoveTask(&task2);

    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task3, next->GetUserTask(), "Next task should be task3 after removal");
    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task1, next->GetUserTask(), "Next task should be task1 after removal");
    next = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task3, next->GetUserTask(), "Next task should wrap to task3");
}

TEST(SwitchStrategyPreemptionThreshold, HigherPriorityAlwaysWins)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> low;
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> high;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&low);
    kernel.AddTask(&high);

    for (int32_t i = 0; i < 5; i++)
    {
        CHECK_EQUAL_TEXT(&high, strategy->GetNext<IKernelTask>()->GetUserTask(), "low priority task must not run while high is ready");
    }

    kernel.RemoveTask(&high);

    CHECK_EQUAL_TEXT(&low, strategy->GetNext<IKernelTask>()->GetUserTask(), "expecting low priority task once high is gone");
}

// ---------------------------------------------------------------------------- //
// Preemption-threshold behaviour
// ---------------------------------------------------------------------------- //

// A running task with threshold T can be preempted only by tasks with priority > T.
// Tasks in the band (priority, T] must wait.
TEST(SwitchStrategyPreemptionThreshold, ThresholdBlocksPreemptionInBand)
{
    Kernel<KERNEL_DYNAMIC, 4, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 3), ACCESS_USER> a;  // priority 1, threshold 3
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> b;  // inside band
    TaskMockW<PTS::MakeWeight(3, 3), ACCESS_USER> d;  // exactly at threshold: still blocked
    TaskMockW<PTS::MakeWeight(4, 4), ACCESS_USER> c;  // above threshold: preempts
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&a);
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "expecting a (now holds its threshold)");

    kernel.AddTask(&b);
    for (int32_t i = 0; i < 3; i++)
    {
        CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "b (priority 2 <= threshold 3) must not preempt a");
    }

    kernel.AddTask(&d);
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "d (priority 3 == threshold 3) must not preempt a");

    kernel.AddTask(&c);
    CHECK_EQUAL_TEXT(&c, strategy->GetNext<IKernelTask>()->GetUserTask(), "c (priority 4 > threshold 3) must preempt a");
    CHECK_EQUAL_TEXT(&c, strategy->GetNext<IKernelTask>()->GetUserTask(), "c keeps running");
}

// Preempted held task is resumed before ready tasks inside its protected band.
TEST(SwitchStrategyPreemptionThreshold, HeldTaskResumesAfterPreemptor)
{
    Kernel<KERNEL_DYNAMIC, 4, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 3), ACCESS_USER> a;
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> b;
    TaskMockW<PTS::MakeWeight(3, 3), ACCESS_USER> d;
    TaskMockW<PTS::MakeWeight(4, 4), ACCESS_USER> c;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&a);
    CHECK_EQUAL(&a, strategy->GetNext<IKernelTask>()->GetUserTask());

    kernel.AddTask(&b);
    kernel.AddTask(&d);
    kernel.AddTask(&c);
    CHECK_EQUAL_TEXT(&c, strategy->GetNext<IKernelTask>()->GetUserTask(), "c preempts a");

    kernel.RemoveTask(&c);
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "a resumes before b and d (inside its band)");
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "a keeps running");

    kernel.RemoveTask(&d);
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "a still held, b waits");

    // removing the holder releases the hold: next in priority order runs
    kernel.RemoveTask(&a);
    CHECK_EQUAL_TEXT(&b, strategy->GetNext<IKernelTask>()->GetUserTask(), "b runs once a is gone");
}

// A held task is never time-sliced: same-priority peers wait until it leaves.
TEST(SwitchStrategyPreemptionThreshold, HeldTaskNotTimeSliced)
{
    Kernel<KERNEL_DYNAMIC, 2, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 3), ACCESS_USER> a;  // holds its threshold
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> peer;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&a);
    kernel.AddTask(&peer);

    for (int32_t i = 0; i < 5; i++)
    {
        CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "held task must not be time-sliced");
    }

    kernel.RemoveTask(&a);

    CHECK_EQUAL_TEXT(&peer, strategy->GetNext<IKernelTask>()->GetUserTask(), "peer runs after the holder is removed");
    CHECK_EQUAL_TEXT(&peer, strategy->GetNext<IKernelTask>()->GetUserTask(), "peer alone at its level");
}

// A task with threshold == priority never holds: same-priority peers are round-robin.
TEST(SwitchStrategyPreemptionThreshold, NoHoldWhenThresholdEqualsPriority)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> a, b;
    TaskMockW<PTS::MakeWeight(3, 3), ACCESS_USER> high;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&a);
    kernel.AddTask(&b);

    CHECK_EQUAL(&a, strategy->GetNext<IKernelTask>()->GetUserTask());
    CHECK_EQUAL(&b, strategy->GetNext<IKernelTask>()->GetUserTask());
    CHECK_EQUAL(&a, strategy->GetNext<IKernelTask>()->GetUserTask());

    // higher priority task preempts immediately
    kernel.AddTask(&high);
    CHECK_EQUAL(&high, strategy->GetNext<IKernelTask>()->GetUserTask());
}

// Nested holds: the highest-level holder defines the protected band.
TEST(SwitchStrategyPreemptionThreshold, NestedHolds)
{
    Kernel<KERNEL_DYNAMIC, 4, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 3), ACCESS_USER> a;  // holds band [1..3]
    TaskMockW<PTS::MakeWeight(4, 5), ACCESS_USER> c;  // preempts a, holds band [4..5]
    TaskMockW<PTS::MakeWeight(5, 5), ACCESS_USER> x;  // inside c's band
    TaskMockW<PTS::MakeWeight(6, 6), ACCESS_USER> y;  // above c's threshold
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&a);
    CHECK_EQUAL(&a, strategy->GetNext<IKernelTask>()->GetUserTask());

    kernel.AddTask(&c);
    CHECK_EQUAL_TEXT(&c, strategy->GetNext<IKernelTask>()->GetUserTask(), "c preempts a");

    kernel.AddTask(&x);
    CHECK_EQUAL_TEXT(&c, strategy->GetNext<IKernelTask>()->GetUserTask(), "x (5 <= threshold 5) must not preempt c");

    kernel.AddTask(&y);
    CHECK_EQUAL_TEXT(&y, strategy->GetNext<IKernelTask>()->GetUserTask(), "y (6 > threshold 5) must preempt c");

    kernel.RemoveTask(&y);
    CHECK_EQUAL_TEXT(&c, strategy->GetNext<IKernelTask>()->GetUserTask(), "c resumes");

    kernel.RemoveTask(&x);
    CHECK_EQUAL_TEXT(&c, strategy->GetNext<IKernelTask>()->GetUserTask(), "c still holds");

    kernel.RemoveTask(&c);
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "a resumes as the outer holder");
}

// ---------------------------------------------------------------------------- //
// OnTaskYield
// ---------------------------------------------------------------------------- //

TEST(SwitchStrategyPreemptionThreshold, YieldHandsToSuccessor)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2, task3;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);

    IKernelTask *k1 = strategy->GetNext<IKernelTask>(); // task1
    IKernelTask *k2 = strategy->GetNext<IKernelTask>(); // task2
    IKernelTask *k3 = strategy->GetNext<IKernelTask>(); // task3
    CHECK_EQUAL(&task1, k1->GetUserTask());
    CHECK_EQUAL(&task2, k2->GetUserTask());
    CHECK_EQUAL(&task3, k3->GetUserTask());

    // cursor is on task3, task3 yields -> task1 (wrap-around)
    CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(k3));
    CHECK_EQUAL_TEXT(&task1, strategy->GetNext<IKernelTask>()->GetUserTask(), "expecting task1 after task3 yielded");

    // task1 yields -> task2
    CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(k1));
    CHECK_EQUAL_TEXT(&task2, strategy->GetNext<IKernelTask>()->GetUserTask(), "expecting task2 after task1 yielded");

    // task2 yields -> task3
    CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(k2));
    CHECK_EQUAL_TEXT(&task3, strategy->GetNext<IKernelTask>()->GetUserTask(), "expecting task3 after task2 yielded");

    // yielding task stays runnable
    CHECK_EQUAL(3, strategy->GetSize());
}

TEST(SwitchStrategyPreemptionThreshold, YieldMovesCursorOntoYieldingTask)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2, task3;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);

    IKernelTask *k1 = strategy->GetNext<IKernelTask>(); // task1
    IKernelTask *k2 = strategy->GetNext<IKernelTask>(); // task2 (cursor on task2)
    CHECK_EQUAL(&task1, k1->GetUserTask());
    CHECK_EQUAL(&task2, k2->GetUserTask());

    // task1 yields while cursor is on task2: cursor jumps back to task1 -> task2 is selected again
    CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(k1));
    CHECK_EQUAL_TEXT(&task2, strategy->GetNext<IKernelTask>()->GetUserTask(), "expecting task2 (successor of task1)");
    CHECK_EQUAL_TEXT(&task3, strategy->GetNext<IKernelTask>()->GetUserTask(), "expecting task3");
    CHECK_EQUAL_TEXT(&task1, strategy->GetNext<IKernelTask>()->GetUserTask(), "expecting task1");
}

TEST(SwitchStrategyPreemptionThreshold, YieldSingleTask)
{
    Kernel<KERNEL_DYNAMIC, 1, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);

    IKernelTask *k1 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&task1, k1->GetUserTask());

    for (int32_t i = 0; i < 3; i++)
    {
        CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(k1));
        CHECK_EQUAL_TEXT(&task1, strategy->GetNext<IKernelTask>()->GetUserTask(), "alone at level: expecting task1 again");
    }

    CHECK_EQUAL(1, strategy->GetSize());
}

TEST(SwitchStrategyPreemptionThreshold, YieldNeverSelectsLowerPriority)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> low;
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> high1, high2;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&low);
    kernel.AddTask(&high1);
    kernel.AddTask(&high2);

    IKernelTask *kh1 = strategy->GetNext<IKernelTask>();
    IKernelTask *kh2 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&high1, kh1->GetUserTask());
    CHECK_EQUAL(&high2, kh2->GetUserTask());

    // high-priority tasks ping-pong via yield, low-priority task never runs
    for (int32_t i = 0; i < 4; i++)
    {
        CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(kh2));
        CHECK_EQUAL_TEXT(&high1, strategy->GetNext<IKernelTask>()->GetUserTask(), "expecting high1");

        CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(kh1));
        CHECK_EQUAL_TEXT(&high2, strategy->GetNext<IKernelTask>()->GetUserTask(), "expecting high2");
    }

    kernel.RemoveTask(&high1);
    kernel.RemoveTask(&high2);
    CHECK_EQUAL(&low, strategy->GetNext<IKernelTask>()->GetUserTask());
}

// Yield releases the yielder's hold so same-priority peers are not blocked by it.
TEST(SwitchStrategyPreemptionThreshold, YieldReleasesHoldForPeer)
{
    Kernel<KERNEL_DYNAMIC, 2, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 3), ACCESS_USER> a;    // holds its threshold when selected
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> peer;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&a);
    kernel.AddTask(&peer);

    IKernelTask *ka = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&a, ka->GetUserTask());
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "a is held: it is selected again");

    CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(ka));
    CHECK_EQUAL_TEXT(&peer, strategy->GetNext<IKernelTask>()->GetUserTask(), "peer runs after a yielded");

    // rotation continues and a is held again when it is re-selected
    CHECK_EQUAL_TEXT(&a,    strategy->GetNext<IKernelTask>()->GetUserTask(), "a is selected by round-robin");
    CHECK_EQUAL_TEXT(&a,    strategy->GetNext<IKernelTask>()->GetUserTask(), "a holds its threshold again");
}

// Yield releases the hold: a ready task inside the former protected band may run.
TEST(SwitchStrategyPreemptionThreshold, YieldReleasesHoldForTaskInBand)
{
    Kernel<KERNEL_DYNAMIC, 2, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 3), ACCESS_USER> a;
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> b;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&a);

    IKernelTask *ka = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&a, ka->GetUserTask());

    kernel.AddTask(&b);
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "b is blocked by a's threshold");

    CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(ka));
    CHECK_EQUAL_TEXT(&b, strategy->GetNext<IKernelTask>()->GetUserTask(), "b runs once a yielded");
    CHECK_EQUAL_TEXT(&b, strategy->GetNext<IKernelTask>()->GetUserTask(), "a (lower priority) does not run while b is ready");

    kernel.RemoveTask(&b);
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "a runs when b is gone");
}

// Sleeping task is not in its runnable list: yield is not handled (kernel falls back to a sleep-yield).
// Note: Sleep() only marks the task as sleep-pending, the strategy gets OnTaskSleep() on the entry tick,
// so the check is done on the 2nd relax-CPU call.
static struct PTYieldSleepingContext
{
    PTYieldSleepingContext()
    {
        Clear();
    }

    void Clear()
    {
        counter  = 0;
        called   = false;
        result   = true;
        size     = 0;
        platform = NULL;
        strategy = NULL;
    }

    uint32_t             counter;
    bool                 called;
    bool                 result;
    size_t               size;
    PlatformTestMock    *platform;
    sched::SwitchStrategyPT32 *strategy;

    void Process()
    {
        if (counter == 1)
        {
            // the only task is sleeping: ready bitmap is empty and GetFirst() returns it from the sleep list
            IKernelTask *sleeping = strategy->GetFirst<IKernelTask>();

            size   = strategy->GetSize();
            result = strategy->OnTaskYield<IKernelTask>(sleeping);
            called = true;
        }

        platform->ProcessTick();

        ++counter;
    }
}
g_PTYieldSleepingContext;

static void PTYieldSleepingRelaxCpu()
{
    g_PTYieldSleepingContext.Process();
}

TEST(SwitchStrategyPreemptionThreshold, YieldSleepingTaskNotHandled)
{
    Kernel<KERNEL_STATIC, 1, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1;
    PlatformTestMock *platform = static_cast<PlatformTestMock *>(kernel.GetPlatform());

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.Start();

    g_RelaxCpuHandler = PTYieldSleepingRelaxCpu;
    g_PTYieldSleepingContext.Clear();
    g_PTYieldSleepingContext.platform = platform;
    g_PTYieldSleepingContext.strategy = kernel.GetSwitchStrategy();

    Sleep(2);

    g_RelaxCpuHandler = NULL;

    CHECK_TEXT(g_PTYieldSleepingContext.called, "expecting relax-cpu handler to be called while task sleeps");
    CHECK_EQUAL(1, g_PTYieldSleepingContext.size);
    CHECK_FALSE_TEXT(g_PTYieldSleepingContext.result, "sleeping task is not in runnable list: yield not handled");
}

// ---------------------------------------------------------------------------- //
// OnTaskWeightChange (priority inheritance / restore)
// ---------------------------------------------------------------------------- //

// Inherited priority moves the task to the new level, restoring moves it back.
TEST(SwitchStrategyPreemptionThreshold, WeightChangeMovesTaskBetweenLevels)
{
    Kernel<KERNEL_DYNAMIC, 2, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> lo;
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> mid;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&lo);
    IKernelTask *klo = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&lo, klo->GetUserTask());

    kernel.AddTask(&mid);
    CHECK_EQUAL_TEXT(&mid, strategy->GetNext<IKernelTask>()->GetUserTask(), "mid has higher priority");

    // boost lo above mid (priority inheritance)
    Weight old_weight = klo->GetWeight();
    klo->SetCurrentWeight(PTS::MakeWeight(3, 3));
    strategy->OnTaskWeightChange<IKernelTask>(klo, old_weight);

    CHECK_EQUAL(2, strategy->GetSize());
    CHECK_EQUAL_TEXT(&lo, strategy->GetNext<IKernelTask>()->GetUserTask(), "boosted lo must run before mid");
    CHECK_EQUAL_TEXT(&lo, strategy->GetNext<IKernelTask>()->GetUserTask(), "boosted lo is alone at its level");

    // restore
    old_weight = klo->GetWeight();
    klo->SetCurrentWeight(NO_WEIGHT);
    strategy->OnTaskWeightChange<IKernelTask>(klo, old_weight);

    CHECK_EQUAL(2, strategy->GetSize());
    CHECK_EQUAL_TEXT(&mid, strategy->GetNext<IKernelTask>()->GetUserTask(), "mid runs again after lo's boost is gone");
}

// Inherited weight contributes only its priority: effective threshold is
// max(configured threshold, current priority), the waiter's threshold is ignored.
TEST(SwitchStrategyPreemptionThreshold, WeightChangeKeepsConfiguredThresholdAndMigratesHold)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 4), ACCESS_USER> a;  // configured band [1..4]
    TaskMockW<PTS::MakeWeight(4, 4), ACCESS_USER> c;
    TaskMockW<PTS::MakeWeight(5, 5), ACCESS_USER> d;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&a);
    IKernelTask *ka = strategy->GetNext<IKernelTask>(); // a becomes held on level 1
    CHECK_EQUAL(&a, ka->GetUserTask());

    // boost a to priority 3 with a waiter threshold that must be ignored (31)
    Weight old_weight = ka->GetWeight();
    ka->SetCurrentWeight(PTS::MakeWeight(3, 31));
    strategy->OnTaskWeightChange<IKernelTask>(ka, old_weight);

    // the hold migrated to level 3, effective threshold = max(4, 3) = 4
    kernel.AddTask(&c);
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "c (4 <= threshold 4) must not preempt boosted a");

    kernel.AddTask(&d);
    CHECK_EQUAL_TEXT(&d, strategy->GetNext<IKernelTask>()->GetUserTask(), "d (5 > threshold 4) must preempt boosted a");

    kernel.RemoveTask(&d);
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "boosted a resumes");

    // restore: hold migrates back to level 1 (configured threshold 4 still protects against c)
    old_weight = ka->GetWeight();
    ka->SetCurrentWeight(NO_WEIGHT);
    strategy->OnTaskWeightChange<IKernelTask>(ka, old_weight);

    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "restored a keeps its configured threshold");

    kernel.RemoveTask(&a);
    CHECK_EQUAL_TEXT(&c, strategy->GetNext<IKernelTask>()->GetUserTask(), "c runs once a is gone");
}

// Hold follows a task to the new priority level: peers at the new level do not time-slice it.
TEST(SwitchStrategyPreemptionThreshold, WeightChangeHoldMigratedToNewLevel)
{
    Kernel<KERNEL_DYNAMIC, 2, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 3), ACCESS_USER> a;
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> peer;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&a);
    IKernelTask *ka = strategy->GetNext<IKernelTask>(); // held on level 1
    CHECK_EQUAL(&a, ka->GetUserTask());

    // boost a to priority 2 (threshold stays 3)
    const Weight old_weight = ka->GetWeight();
    ka->SetCurrentWeight(PTS::MakeWeight(2, 2));
    strategy->OnTaskWeightChange<IKernelTask>(ka, old_weight);

    kernel.AddTask(&peer);

    // if the hold was migrated, a is not time-sliced with its new level peer
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "a runs");
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "a is still held at the new level (no time-slicing)");

    kernel.RemoveTask(&a);
    CHECK_EQUAL_TEXT(&peer, strategy->GetNext<IKernelTask>()->GetUserTask(), "peer runs after a is gone");
}

// A boost without a protected band does not create a hold.
TEST(SwitchStrategyPreemptionThreshold, WeightChangeWithoutBandDoesNotHold)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> a;
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> peer;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&a);
    IKernelTask *ka = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&a, ka->GetUserTask());

    const Weight old_weight = ka->GetWeight();
    ka->SetCurrentWeight(PTS::MakeWeight(2, 2));
    strategy->OnTaskWeightChange<IKernelTask>(ka, old_weight);

    kernel.AddTask(&peer);

    // a and peer are plain round-robin peers at level 2 (cursor was moved to the tail on AddTask)
    IKernelTask *n1 = strategy->GetNext<IKernelTask>();
    IKernelTask *n2 = strategy->GetNext<IKernelTask>();
    CHECK_TRUE_TEXT(n1->GetUserTask() != n2->GetUserTask(), "equal-priority tasks without a band must alternate");
}

// ---------------------------------------------------------------------------- //
// Integration with the kernel (tick-driven)
// ---------------------------------------------------------------------------- //

static struct PTPrioritySleepContext
{
    PTPrioritySleepContext()
    {
        Clear();
    }

    void Clear()
    {
        counter  = 0;
        platform = NULL;
        task1    = NULL;
        task2    = NULL;
    }

    uint32_t          counter;
    PlatformTestMock *platform;
    ITask            *task1, *task2;

    void Process()
    {
        Stack *&active = platform->m_stack_active;

        platform->ProcessTick();

        // ISR calls OnSysTick (task1 = active, task2 = idle (sleeping))
        if ((counter == 0) || (counter == 1))
        {
            CHECK_EQUAL_TEXT(active->SP, (Word)task1->GetStack(), "sleep: expecting low-priority task1");
        }
        else
        // ISR calls OnSysTick (task1 = idle (lower priority), task2 = active (higher priority))
        if (counter == 2)
        {
            CHECK_EQUAL_TEXT(active->SP, (Word)task2->GetStack(), "sleep: expecting high-priority task2");
        }

        ++counter;
    }
}
g_PTPrioritySleepContext;

static void PTPrioritySleepRelaxCpu()
{
    g_PTPrioritySleepContext.Process();
}

TEST(SwitchStrategyPreemptionThreshold, Priority)
{
    Kernel<KERNEL_STATIC, 2, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1; // low priority
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> task2; // high priority
    PlatformTestMock *platform = static_cast<PlatformTestMock *>(kernel.GetPlatform());
    Stack *&active = platform->m_stack_active;

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.Start();

    CHECK_EQUAL_TEXT(active->SP, (Word)task2.GetStack(), "expecting high-priority task2 on start");

    platform->ProcessTick();
    CHECK_EQUAL_TEXT(active->SP, (Word)task2.GetStack(), "expecting task2");

    g_RelaxCpuHandler = PTPrioritySleepRelaxCpu;
    g_PTPrioritySleepContext.Clear();
    g_PTPrioritySleepContext.platform = platform;
    g_PTPrioritySleepContext.task1    = &task1;
    g_PTPrioritySleepContext.task2    = &task2;

    // task2 calls Sleep to become idle
    Sleep(2);

    // task2 is active again
    CHECK_EQUAL_TEXT(active->SP, (Word)task2.GetStack(), "expecting high-priority task2 again after it slept");

    // ISR calls OnSysTick, higher priority task2 is scheduled
    platform->ProcessTick();
    CHECK_EQUAL_TEXT(active->SP, (Word)task2.GetStack(), "expecting high-priority task2 again");

    g_RelaxCpuHandler = NULL;
}

// Same as above but the low-priority task has a threshold covering the high-priority task:
// once it is scheduled (while the high-priority task sleeps) it holds the CPU even after
// the high-priority task wakes up.
static struct PTThresholdSleepContext
{
    PTThresholdSleepContext()
    {
        Clear();
    }

    void Clear()
    {
        counter  = 0;
        platform = NULL;
        task1    = NULL;
        task2    = NULL;
    }

    uint32_t          counter;
    PlatformTestMock *platform;
    ITask            *task1, *task2;

    void Process()
    {
        Stack *&active = platform->m_stack_active;

        platform->ProcessTick();

        // task1 (low priority, threshold 3) runs while task2 sleeps and keeps running after task2 woke up
        // (counter == 2 is the tick on which task2 becomes runnable again)
        CHECK_EQUAL_TEXT(active->SP, (Word)task1->GetStack(), "threshold: expecting task1 holding its threshold");

        ++counter;
    }
}
g_PTThresholdSleepContext;

static void PTThresholdSleepRelaxCpu()
{
    g_PTThresholdSleepContext.Process();
}

TEST(SwitchStrategyPreemptionThreshold, ThresholdHoldsAfterHigherPriorityTaskWakes)
{
    Kernel<KERNEL_STATIC, 2, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 3), ACCESS_USER> task1; // low priority, threshold covers task2
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> task2; // priority inside task1's band
    PlatformTestMock *platform = static_cast<PlatformTestMock *>(kernel.GetPlatform());
    Stack *&active = platform->m_stack_active;

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.Start();

    CHECK_EQUAL_TEXT(active->SP, (Word)task2.GetStack(), "expecting task2 (highest ready priority) on start");

    g_RelaxCpuHandler = PTThresholdSleepRelaxCpu;
    g_PTThresholdSleepContext.Clear();
    g_PTThresholdSleepContext.platform = platform;
    g_PTThresholdSleepContext.task1    = &task1;
    g_PTThresholdSleepContext.task2    = &task2;

    // task2 calls Sleep: task1 is scheduled and holds its threshold
    Sleep(2);

    // task2 woke up, but its priority (2) is not above task1's threshold (3)
    CHECK_EQUAL_TEXT(active->SP, (Word)task1.GetStack(), "expecting task1 to keep the CPU after task2 woke up");

    platform->ProcessTick();
    CHECK_EQUAL_TEXT(active->SP, (Word)task1.GetStack(), "expecting task1 (not time-sliced, task2 is in its band)");

    g_RelaxCpuHandler = NULL;
}

// Run-time threshold change of the running task (tx_thread_preemption_change semantics).
TEST(SwitchStrategyPreemptionThreshold, ChangeThresholdOfRunningTask)
{
    Kernel<KERNEL_STATIC, 2, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2; // round-robin peers
    PlatformTestMock *platform = static_cast<PlatformTestMock *>(kernel.GetPlatform());
    Stack *&active = platform->m_stack_active;

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.Start();

    // make sure the strategy has selected the running task through GetNext()
    platform->ProcessTick();

    ITask *running = (active->SP == (Word)task1.GetStack()) ? static_cast<ITask *>(&task1) : static_cast<ITask *>(&task2);
    ITask *other   = (running == &task1)                    ? static_cast<ITask *>(&task2) : static_cast<ITask *>(&task1);

    IKernelService *service = IKernelService::GetInstance();

    // raise the threshold: the running task protects itself from its same-level peer
    CHECK_EQUAL_TEXT(1, sched::SwitchStrategyPT32::ChangeThreshold(*service, service->GetTid(), 1, 2), "expecting previous threshold 1");

    for (int32_t i = 0; i < 3; i++)
    {
        platform->ProcessTick();
        CHECK_EQUAL_TEXT(active->SP, (Word)running->GetStack(), "raised threshold: running task must not be time-sliced");
    }

    // threshold equal to the priority releases the protection
    CHECK_EQUAL_TEXT(2, sched::SwitchStrategyPT32::ChangeThreshold(*service, service->GetTid(), 1, 1), "expecting previous threshold 2");

    platform->ProcessTick();
    CHECK_EQUAL_TEXT(active->SP, (Word)other->GetStack(), "released: peer must be scheduled");
}

// RemoveTask() of a task that sits in the sleep list (m_sleep.Unlink() branch).
// Note: Sleep() only marks the task as sleep-pending, the strategy gets OnTaskSleep() on the entry tick,
// so the check is done on the 2nd relax-CPU call, when the task is already in the strategy's sleep list.
// The task is put back into the sleep list afterwards so the kernel can wake it up as usual.
static struct PTRemoveSleepingContext
{
    PTRemoveSleepingContext()
    {
        Clear();
    }

    void Clear()
    {
        counter       = 0;
        called        = false;
        task          = NULL;
        size_before   = 0;
        size_removed  = 0;
        size_readded  = 0;
        size_final    = 0;
        next_removed  = (IKernelTask *)1; // sentinel, must be overwritten with NULL
        platform      = NULL;
        strategy      = NULL;
    }

    uint32_t             counter;
    bool                 called;
    ITask               *task;
    size_t               size_before;
    size_t               size_removed;
    size_t               size_readded;
    size_t               size_final;
    IKernelTask         *next_removed;
    PlatformTestMock    *platform;
    sched::SwitchStrategyPT32 *strategy;

    void Process()
    {
        if (counter == 1)
        {
            // the only task is sleeping: GetFirst() returns it from the sleep list
            IKernelTask *sleeping = strategy->GetFirst<IKernelTask>();
            CHECK_EQUAL(task, sleeping->GetUserTask());

            size_before = strategy->GetSize();

            // task is in m_sleep: RemoveTask() must unlink it from there
            strategy->RemoveTask<IKernelTask>(sleeping);
            size_removed = strategy->GetSize();
            next_removed = strategy->GetNext<IKernelTask>(); // nothing runnable and nothing sleeping

            // restore the original state: runnable first, then back to the sleep list
            strategy->AddTask<IKernelTask>(sleeping);
            size_readded = strategy->GetSize();
            strategy->OnTaskSleep<IKernelTask>(sleeping);
            size_final = strategy->GetSize();

            called = true;
        }

        platform->ProcessTick();

        ++counter;
    }
}
g_PTRemoveSleepingContext;

static void PTRemoveSleepingRelaxCpu()
{
    g_PTRemoveSleepingContext.Process();
}

TEST(SwitchStrategyPreemptionThreshold, RemoveSleepingTask)
{
    Kernel<KERNEL_STATIC, 1, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1;
    PlatformTestMock *platform = static_cast<PlatformTestMock *>(kernel.GetPlatform());

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.Start();

    g_RelaxCpuHandler = PTRemoveSleepingRelaxCpu;
    g_PTRemoveSleepingContext.Clear();
    g_PTRemoveSleepingContext.platform = platform;
    g_PTRemoveSleepingContext.strategy = kernel.GetSwitchStrategy();
    g_PTRemoveSleepingContext.task     = &task1;

    Sleep(3);

    g_RelaxCpuHandler = NULL;

    CHECK_TEXT(g_PTRemoveSleepingContext.called, "expecting relax-cpu handler to be called while task sleeps");
    CHECK_EQUAL(1, g_PTRemoveSleepingContext.size_before);
    CHECK_EQUAL_TEXT(0, g_PTRemoveSleepingContext.size_removed, "sleeping task must be removed from the strategy");
    CHECK_TEXT(g_PTRemoveSleepingContext.next_removed == NULL, "nothing to schedule after the sleeping task was removed");
    CHECK_EQUAL(1, g_PTRemoveSleepingContext.size_readded);
    CHECK_EQUAL(1, g_PTRemoveSleepingContext.size_final);
}

// ---------------------------------------------------------------------------- //
// More than 32 priorities
// ---------------------------------------------------------------------------- //

// Priority and threshold of the holder sit in different bitmap words (2 and 40), TOP is the topmost level
// of the strategy: band blocks b and d, only the task above the threshold preempts, the hold survives the
// preemption and is released when the holder leaves.
template <class StrategyT, uint16_t TOP>
static void CheckHighLevels()
{
    Kernel<KERNEL_DYNAMIC, 4, StrategyT, PlatformTestMock> kernel;
    TaskMockW<StrategyT::MakeWeight(2, 40), ACCESS_USER>    a; // band (2..40]
    TaskMockW<StrategyT::MakeWeight(35, 35), ACCESS_USER>   b; // inside band
    TaskMockW<StrategyT::MakeWeight(40, 40), ACCESS_USER>   d; // exactly at threshold: still blocked
    TaskMockW<StrategyT::MakeWeight(TOP, TOP), ACCESS_USER> c; // above threshold: preempts
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&a);
    CHECK_EQUAL_TEXT(&a, strategy->template GetNext<IKernelTask>()->GetUserTask(), "expecting a (now holds its threshold)");

    kernel.AddTask(&b);
    kernel.AddTask(&d);
    CHECK_EQUAL_TEXT(&a, strategy->template GetNext<IKernelTask>()->GetUserTask(), "b and d (priority <= threshold 40) must not preempt a");

    kernel.AddTask(&c);
    CHECK_EQUAL_TEXT(&c, strategy->template GetNext<IKernelTask>()->GetUserTask(), "c (above threshold) must preempt a");

    kernel.RemoveTask(&c);
    CHECK_EQUAL_TEXT(&a, strategy->template GetNext<IKernelTask>()->GetUserTask(), "a resumes before b and d");

    kernel.RemoveTask(&a);
    CHECK_EQUAL_TEXT(&d, strategy->template GetNext<IKernelTask>()->GetUserTask(), "hold released: d (40) runs before b (35)");

    kernel.RemoveTask(&d);
    CHECK_EQUAL_TEXT(&b, strategy->template GetNext<IKernelTask>()->GetUserTask(), "b runs last");
}

TEST(SwitchStrategyPreemptionThreshold, HighLevels64)
{
    CheckHighLevels<sched::SwitchStrategyPT64, 63>();
}

TEST(SwitchStrategyPreemptionThreshold, HighLevelsMultiWordBitmap)
{
    CheckHighLevels<sched::SwitchStrategyPreemptionThreshold<100>, 99>(); // PriorityBitmap<128>
}

TEST(SwitchStrategyPreemptionThreshold, FromThreadXHighLevels)
{
    typedef sched::SwitchStrategyPT64 PT64;

    CHECK_EQUAL(PT64::MakeWeight(63, 63), PT64::FromThreadX(0, 0));
    CHECK_EQUAL(PT64::MakeWeight(0, 0),   PT64::FromThreadX(63, 63));
    CHECK_EQUAL(PT64::MakeWeight(53, 58), PT64::FromThreadX(10, 5));
}

// ---------------------------------------------------------------------------- //
// More than 256 priorities (priority and threshold are 16-bit: (priority << 16) | threshold)
// ---------------------------------------------------------------------------- //

typedef sched::SwitchStrategyPreemptionThreshold<1024> PT1024;

TEST(SwitchStrategyPreemptionThreshold, HighLevels1024)
{
    CheckHighLevels<PT1024, 1023>(); // PriorityBitmap<1024>, topmost level is above 8 bits
}

// Priority and threshold above 255, in different bitmap words: band (300..700], b and d are inside it,
// only the task above the threshold preempts.
template <class StrategyT, uint16_t TOP>
static void CheckWideLevels()
{
    Kernel<KERNEL_DYNAMIC, 4, StrategyT, PlatformTestMock> kernel;
    TaskMockW<StrategyT::MakeWeight(300, 700), ACCESS_USER> a; // band (300..700]
    TaskMockW<StrategyT::MakeWeight(500, 500), ACCESS_USER> b; // inside band
    TaskMockW<StrategyT::MakeWeight(700, 700), ACCESS_USER> d; // exactly at threshold: still blocked
    TaskMockW<StrategyT::MakeWeight(TOP, TOP), ACCESS_USER> c; // above threshold: preempts
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&a);
    CHECK_EQUAL_TEXT(&a, strategy->template GetNext<IKernelTask>()->GetUserTask(), "expecting a (now holds its threshold)");

    kernel.AddTask(&b);
    kernel.AddTask(&d);
    CHECK_EQUAL_TEXT(&a, strategy->template GetNext<IKernelTask>()->GetUserTask(), "b and d (priority <= threshold 700) must not preempt a");

    kernel.AddTask(&c);
    CHECK_EQUAL_TEXT(&c, strategy->template GetNext<IKernelTask>()->GetUserTask(), "c (above threshold) must preempt a");

    kernel.RemoveTask(&c);
    CHECK_EQUAL_TEXT(&a, strategy->template GetNext<IKernelTask>()->GetUserTask(), "a resumes before b and d");

    kernel.RemoveTask(&a);
    CHECK_EQUAL_TEXT(&d, strategy->template GetNext<IKernelTask>()->GetUserTask(), "hold released: d (700) runs before b (500)");

    kernel.RemoveTask(&d);
    CHECK_EQUAL_TEXT(&b, strategy->template GetNext<IKernelTask>()->GetUserTask(), "b runs last");
}

TEST(SwitchStrategyPreemptionThreshold, WideLevels1024)
{
    CheckWideLevels<PT1024, 1023>();
}

TEST(SwitchStrategyPreemptionThreshold, WideLevelsMultiWordBitmap)
{
    CheckWideLevels<sched::SwitchStrategyPreemptionThreshold<800>, 799>(); // PriorityBitmap<800>
}

// Priority and threshold must not bleed into each other once either of them is above 8 bits.
TEST(SwitchStrategyPreemptionThreshold, MakeWeightWide)
{
    CHECK_EQUAL(256 << 16,                 PT1024::MakeWeight(256, 0));
    CHECK_EQUAL(256,                       PT1024::MakeWeight(0, 256));
    CHECK_EQUAL((300 << 16) | 700,         PT1024::MakeWeight(300, 700));
    CHECK_EQUAL((1023 << 16) | 1023,       PT1024::MakeWeight(1023, 1023));

    // ordering by priority first, threshold second
    CHECK_TRUE(PT1024::MakeWeight(256, 256)   > PT1024::MakeWeight(255, 1023));
    CHECK_TRUE(PT1024::MakeWeight(700, 900)   > PT1024::MakeWeight(700, 800));

    // weights stay non-negative (Weight is int32_t) for any priority the strategy accepts
    CHECK_TRUE(PT1024::MakeWeight(1023, 1023)   > 0);
    CHECK_TRUE(PT1024::MakeWeight(32767, 32767) > 0);
}

TEST(SwitchStrategyPreemptionThreshold, FromThreadXWide)
{
    CHECK_EQUAL(PT1024::MakeWeight(1023, 1023), PT1024::FromThreadX(0, 0));
    CHECK_EQUAL(PT1024::MakeWeight(0, 0),       PT1024::FromThreadX(1023, 1023));
    CHECK_EQUAL(PT1024::MakeWeight(1013, 1018), PT1024::FromThreadX(10, 5));
    CHECK_EQUAL(PT1024::MakeWeight(723, 823),   PT1024::FromThreadX(300, 200));
}

// Priority inheritance at levels above 8 bits: the task is moved to the new level and back.
TEST(SwitchStrategyPreemptionThreshold, WeightChangeWideLevels)
{
    Kernel<KERNEL_DYNAMIC, 2, PT1024, PlatformTestMock> kernel;
    TaskMockW<PT1024::MakeWeight(1, 1), ACCESS_USER>     lo;
    TaskMockW<PT1024::MakeWeight(300, 300), ACCESS_USER> mid;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&lo);
    IKernelTask *klo = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&lo, klo->GetUserTask());

    kernel.AddTask(&mid);
    CHECK_EQUAL_TEXT(&mid, strategy->GetNext<IKernelTask>()->GetUserTask(), "mid has higher priority");

    // boost lo above mid (priority inheritance)
    Weight old_weight = klo->GetWeight();
    klo->SetCurrentWeight(PT1024::MakeWeight(900, 900));
    strategy->OnTaskWeightChange<IKernelTask>(klo, old_weight);

    CHECK_EQUAL(2, strategy->GetSize());
    CHECK_EQUAL_TEXT(&lo, strategy->GetNext<IKernelTask>()->GetUserTask(), "boosted lo must run before mid");
    CHECK_EQUAL_TEXT(&lo, strategy->GetNext<IKernelTask>()->GetUserTask(), "boosted lo is alone at its level");

    // restore
    old_weight = klo->GetWeight();
    klo->SetCurrentWeight(NO_WEIGHT);
    strategy->OnTaskWeightChange<IKernelTask>(klo, old_weight);

    CHECK_EQUAL(2, strategy->GetSize());
    CHECK_EQUAL_TEXT(&mid, strategy->GetNext<IKernelTask>()->GetUserTask(), "mid runs again after lo's boost is gone");
}

// Effective threshold = max(configured threshold, current priority) with values above 8 bits, the
// waiter's threshold is ignored, the hold migrates with the task.
TEST(SwitchStrategyPreemptionThreshold, WeightChangeKeepsConfiguredThresholdWide)
{
    Kernel<KERNEL_DYNAMIC, 3, PT1024, PlatformTestMock> kernel;
    TaskMockW<PT1024::MakeWeight(1, 700), ACCESS_USER>   a; // configured band [1..700]
    TaskMockW<PT1024::MakeWeight(700, 700), ACCESS_USER> c;
    TaskMockW<PT1024::MakeWeight(701, 701), ACCESS_USER> d;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();

    kernel.AddTask(&a);
    IKernelTask *ka = strategy->GetNext<IKernelTask>(); // a becomes held on level 1
    CHECK_EQUAL(&a, ka->GetUserTask());

    // boost a to priority 500 with a waiter threshold that must be ignored (1023)
    Weight old_weight = ka->GetWeight();
    ka->SetCurrentWeight(PT1024::MakeWeight(500, 1023));
    strategy->OnTaskWeightChange<IKernelTask>(ka, old_weight);

    // the hold migrated to level 500, effective threshold = max(700, 500) = 700
    kernel.AddTask(&c);
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "c (700 <= threshold 700) must not preempt boosted a");

    kernel.AddTask(&d);
    CHECK_EQUAL_TEXT(&d, strategy->GetNext<IKernelTask>()->GetUserTask(), "d (701 > threshold 700) must preempt boosted a");

    kernel.RemoveTask(&d);
    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "boosted a resumes");

    // restore: hold migrates back to level 1 (configured threshold 700 still protects against c)
    old_weight = ka->GetWeight();
    ka->SetCurrentWeight(NO_WEIGHT);
    strategy->OnTaskWeightChange<IKernelTask>(ka, old_weight);

    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "restored a keeps its configured threshold");

    kernel.RemoveTask(&a);
    CHECK_EQUAL_TEXT(&c, strategy->GetNext<IKernelTask>()->GetUserTask(), "c runs once a is gone");
}

// Run-time threshold change with priority/threshold above 8 bits: the previous threshold is decoded in full.
TEST(SwitchStrategyPreemptionThreshold, ChangeThresholdWide)
{
    Kernel<KERNEL_STATIC, 2, PT1024, PlatformTestMock> kernel;
    TaskMockW<PT1024::MakeWeight(700, 700), ACCESS_USER> task1, task2; // round-robin peers
    PlatformTestMock *platform = static_cast<PlatformTestMock *>(kernel.GetPlatform());
    Stack *&active = platform->m_stack_active;

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.Start();

    // make sure the strategy has selected the running task through GetNext()
    platform->ProcessTick();

    ITask *running = (active->SP == (Word)task1.GetStack()) ? static_cast<ITask *>(&task1) : static_cast<ITask *>(&task2);
    ITask *other   = (running == &task1)                    ? static_cast<ITask *>(&task2) : static_cast<ITask *>(&task1);

    IKernelService *service = IKernelService::GetInstance();

    // raise the threshold: the running task protects itself from its same-level peer
    CHECK_EQUAL_TEXT(700, PT1024::ChangeThreshold(*service, service->GetTid(), 700, 1000), "expecting previous threshold 700");

    for (int32_t i = 0; i < 3; i++)
    {
        platform->ProcessTick();
        CHECK_EQUAL_TEXT(active->SP, (Word)running->GetStack(), "raised threshold: running task must not be time-sliced");
    }

    // threshold equal to the priority releases the protection
    CHECK_EQUAL_TEXT(1000, PT1024::ChangeThreshold(*service, service->GetTid(), 700, 700), "expecting previous threshold 1000");

    platform->ProcessTick();
    CHECK_EQUAL_TEXT(active->SP, (Word)other->GetStack(), "released: peer must be scheduled");
}

// AddTask() must reject a priority or a threshold outside [0, MAX_PRIORITIES) as encoded in the weight.
template <class StrategyT, Weight WEIGHT>
static void CheckAddTaskAsserts()
{
    Kernel<KERNEL_DYNAMIC, 1, StrategyT, PlatformTestMock> kernel;
    TaskMockW<WEIGHT, ACCESS_USER> task1;

    kernel.Initialize();

    try
    {
        g_TestContext.ExpectAssert(true);
        kernel.AddTask(&task1);
        CHECK_TEXT(false, "expecting assertion for weight out of range");
    }
    catch (TestAssertPassed &pass)
    {
        CHECK(true);
        g_TestContext.ExpectAssert(false);
    }
}

TEST(SwitchStrategyPreemptionThreshold, AddTaskWideOutOfRangeAsserts)
{
    CheckAddTaskAsserts<PT1024, PT1024::MakeWeight(1024, 1024)>();            // first priority above the maximum
    CheckAddTaskAsserts<PT1024, PT1024::MakeWeight(1023, 1024)>();            // threshold above the maximum
    CheckAddTaskAsserts<PT1024, PT1024::MakeWeight(700, 600)>();              // threshold below the priority
    CheckAddTaskAsserts<sched::SwitchStrategyPT32, PTS::MakeWeight(261, 261)>(); // priority above 8 bits must not alias onto level 5
    CheckAddTaskAsserts<sched::SwitchStrategyPT32, PTS::MakeWeight(5, 261)>();   // threshold above 8 bits must not alias onto level 5
}

// ============================================================================ //
// ============== SwitchStrategyPreemptionThreshold: TIMESLICE mode =========== //
// ============================================================================ //

//! Time-slicing variant: sticky GetNext(), the level is rotated by OnTaskTimeSlice()/OnTaskYield() only.
typedef sched::SwitchStrategyPT32_TS PTS_TS;

//! Task mock with a priority/threshold weight and a time-slice quantum (ITask::GetTimeSlice).
template <Weight TWeight, Timeout TQuantum>
class TaskMockWTS : public TaskMockW<TWeight, ACCESS_USER>
{
public:
    Timeout GetTimeSlice() const override { return TQuantum; }
};

// GetNext() is sticky: the selected task keeps being returned until a rotation is requested.
TEST(SwitchStrategyPreemptionThreshold, TimesliceGetNextSticky)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2, task3;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);

    for (int32_t i = 0; i < 5; i++)
    {
        CHECK_EQUAL_TEXT(&task1, strategy->GetNext<IKernelTask>()->GetUserTask(), "sticky: task1 keeps the CPU without a rotation request");
    }
}

// Adding a task must not take the CPU from the running one (unlike the non-sticky variant).
TEST(SwitchStrategyPreemptionThreshold, TimesliceAddTaskDoesNotMoveCursor)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2, task3;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);

    IKernelTask *k1 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&task1, k1->GetUserTask());

    kernel.AddTask(&task2);
    kernel.AddTask(&task3);

    CHECK_EQUAL_TEXT(&task1, strategy->GetNext<IKernelTask>()->GetUserTask(), "new tasks must queue behind the running task");

    // rotation visits the new tasks in the order they were added
    CHECK_TRUE(strategy->OnTaskTimeSlice<IKernelTask>(k1));
    CHECK_EQUAL(&task2, strategy->GetNext<IKernelTask>()->GetUserTask());
}

TEST(SwitchStrategyPreemptionThreshold, TimesliceRotatesOnTimeSlice)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2, task3;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);

    IKernelTask *k1 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&task1, k1->GetUserTask());

    // slice of task1 expired -> task2, sticky afterwards
    CHECK_TRUE(strategy->OnTaskTimeSlice<IKernelTask>(k1));
    IKernelTask *k2 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task2, k2->GetUserTask(), "expecting task2 after task1's slice");
    CHECK_EQUAL_TEXT(&task2, strategy->GetNext<IKernelTask>()->GetUserTask(), "task2 keeps the CPU");

    // -> task3
    CHECK_TRUE(strategy->OnTaskTimeSlice<IKernelTask>(k2));
    IKernelTask *k3 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&task3, k3->GetUserTask(), "expecting task3 after task2's slice");

    // -> task1 (wrap-around)
    CHECK_TRUE(strategy->OnTaskTimeSlice<IKernelTask>(k3));
    CHECK_EQUAL_TEXT(&task1, strategy->GetNext<IKernelTask>()->GetUserTask(), "expecting wrap-around to task1");

    // time-slicing does not change the task set
    CHECK_EQUAL(3, strategy->GetSize());
}

// Rotation stays inside the highest ready level.
TEST(SwitchStrategyPreemptionThreshold, TimesliceNeverSelectsLowerPriority)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> low;
    TaskMockW<PTS::MakeWeight(2, 2), ACCESS_USER> high1, high2;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&low);
    kernel.AddTask(&high1);
    kernel.AddTask(&high2);

    IKernelTask *k = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&high1, k->GetUserTask());

    for (int32_t i = 0; i < 4; i++)
    {
        CHECK_TRUE(strategy->OnTaskTimeSlice<IKernelTask>(k));
        k = strategy->GetNext<IKernelTask>();
        CHECK_EQUAL_TEXT(&high2, k->GetUserTask(), "expecting high2");

        CHECK_TRUE(strategy->OnTaskTimeSlice<IKernelTask>(k));
        k = strategy->GetNext<IKernelTask>();
        CHECK_EQUAL_TEXT(&high1, k->GetUserTask(), "expecting high1, low must not run");
    }
}

// A single task at its level simply continues when its slice expires.
TEST(SwitchStrategyPreemptionThreshold, TimesliceSingleTask)
{
    Kernel<KERNEL_DYNAMIC, 1, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);

    IKernelTask *k1 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&task1, k1->GetUserTask());

    for (int32_t i = 0; i < 3; i++)
    {
        CHECK_FALSE_TEXT(strategy->OnTaskTimeSlice<IKernelTask>(k1), "no same-priority peer: nothing to rotate to");
        CHECK_EQUAL_TEXT(&task1, strategy->GetNext<IKernelTask>()->GetUserTask(), "alone at level: expecting task1 again");
    }

    CHECK_EQUAL(1, strategy->GetSize());
}

// A lone task's expired slice must not leave a rotation request behind: a peer added later must not
// take the CPU before the running task's next slice expires.
TEST(SwitchStrategyPreemptionThreshold, TimesliceLoneTaskNoStaleRotation)
{
    Kernel<KERNEL_DYNAMIC, 2, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> a, b;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&a);

    IKernelTask *ka = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&a, ka->GetUserTask());

    // slice expired while alone, GetNext() is not called afterwards (e.g. a higher level was served)
    CHECK_FALSE(strategy->OnTaskTimeSlice<IKernelTask>(ka));

    kernel.AddTask(&b);

    CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "a keeps the CPU: no stale rotation request");

    // the next real expiry rotates to b
    CHECK_TRUE(strategy->OnTaskTimeSlice<IKernelTask>(ka));
    CHECK_EQUAL(&b, strategy->GetNext<IKernelTask>()->GetUserTask());
}

// A held task is never time-sliced, peers wait until it leaves the runnable set.
TEST(SwitchStrategyPreemptionThreshold, TimesliceHeldTaskNotRotated)
{
    Kernel<KERNEL_DYNAMIC, 2, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 3), ACCESS_USER> a;  // holds its threshold when selected
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> peer;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&a);
    kernel.AddTask(&peer);

    IKernelTask *ka = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&a, ka->GetUserTask());

    for (int32_t i = 0; i < 3; i++)
    {
        CHECK_FALSE_TEXT(strategy->OnTaskTimeSlice<IKernelTask>(ka), "held task must not be time-sliced");
        CHECK_EQUAL_TEXT(&a, strategy->GetNext<IKernelTask>()->GetUserTask(), "a keeps the CPU");
    }

    kernel.RemoveTask(&a);
    CHECK_EQUAL_TEXT(&peer, strategy->GetNext<IKernelTask>()->GetUserTask(), "peer runs after the holder is removed");
}

// Unlike OnTaskYield(), a time slice does not release the hold: after rotation by yield the
// hold is gone, the task is held again only when re-selected.
TEST(SwitchStrategyPreemptionThreshold, TimesliceYieldReleasesHold)
{
    Kernel<KERNEL_DYNAMIC, 2, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 3), ACCESS_USER> a;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> peer;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&a);
    kernel.AddTask(&peer);

    IKernelTask *ka = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&a, ka->GetUserTask());
    CHECK_FALSE(strategy->OnTaskTimeSlice<IKernelTask>(ka)); // held: no rotation

    // yield releases the hold and rotates to the peer
    CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(ka));
    IKernelTask *kpeer = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL_TEXT(&peer, kpeer->GetUserTask(), "peer runs after a yielded");
    CHECK_EQUAL_TEXT(&peer, strategy->GetNext<IKernelTask>()->GetUserTask(), "sticky: peer keeps the CPU");

    // peer's slice expired -> a, which is held again when re-selected
    CHECK_TRUE(strategy->OnTaskTimeSlice<IKernelTask>(kpeer));
    CHECK_EQUAL(&a, strategy->GetNext<IKernelTask>()->GetUserTask());
    CHECK_FALSE_TEXT(strategy->OnTaskTimeSlice<IKernelTask>(ka), "a holds its threshold again");
    CHECK_EQUAL(&a, strategy->GetNext<IKernelTask>()->GetUserTask());
}

TEST(SwitchStrategyPreemptionThreshold, TimesliceYieldRotates)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2, task3;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);

    IKernelTask *k1 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&task1, k1->GetUserTask());

    // yield hands the CPU to the successor, sticky afterwards
    CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(k1));
    IKernelTask *k2 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&task2, k2->GetUserTask());
    CHECK_EQUAL_TEXT(&task2, strategy->GetNext<IKernelTask>()->GetUserTask(), "sticky after yield");

    CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(k2));
    CHECK_EQUAL(&task3, strategy->GetNext<IKernelTask>()->GetUserTask());

    CHECK_EQUAL(3, strategy->GetSize());
}

// Removing the running task (cursor is on it): its successor runs next.
TEST(SwitchStrategyPreemptionThreshold, TimesliceRemoveRunningTask)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2, task3;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);

    CHECK_EQUAL(&task1, strategy->GetNext<IKernelTask>()->GetUserTask());

    kernel.RemoveTask(&task1);

    CHECK_EQUAL_TEXT(&task2, strategy->GetNext<IKernelTask>()->GetUserTask(), "successor of the removed task runs next");
    CHECK_EQUAL_TEXT(&task2, strategy->GetNext<IKernelTask>()->GetUserTask(), "sticky");
    CHECK_EQUAL(2, strategy->GetSize());
}

// Removing another task leaves the cursor (and the running task) untouched.
TEST(SwitchStrategyPreemptionThreshold, TimesliceRemoveOtherTask)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2, task3;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);

    IKernelTask *k1 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&task1, k1->GetUserTask());

    kernel.RemoveTask(&task2);

    CHECK_EQUAL_TEXT(&task1, strategy->GetNext<IKernelTask>()->GetUserTask(), "running task keeps the CPU");

    CHECK_TRUE(strategy->OnTaskTimeSlice<IKernelTask>(k1));
    CHECK_EQUAL_TEXT(&task3, strategy->GetNext<IKernelTask>()->GetUserTask(), "task2 is gone: rotation goes to task3");
}

// A pending rotation request must not survive the level becoming empty.
TEST(SwitchStrategyPreemptionThreshold, TimesliceRotationRequestClearedWhenLevelEmpties)
{
    Kernel<KERNEL_DYNAMIC, 3, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2, task3;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);

    IKernelTask *k1 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&task1, k1->GetUserTask());

    CHECK_TRUE(strategy->OnTaskYield<IKernelTask>(k1)); // rotation requested, not consumed yet

    kernel.RemoveTask(&task1);
    CHECK_EQUAL(0, strategy->GetNext<IKernelTask>());

    // new tasks at the same level: the first one added must run first (no stale rotation request)
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);

    CHECK_EQUAL_TEXT(&task2, strategy->GetNext<IKernelTask>()->GetUserTask(), "stale rotation request must have been dropped");
    CHECK_EQUAL_TEXT(&task2, strategy->GetNext<IKernelTask>()->GetUserTask(), "sticky");
}

// Strategy without TIMESLICE: OnTaskTimeSlice() is not supported and the 1-tick round-robin is unchanged.
TEST(SwitchStrategyPreemptionThreshold, TimesliceUnsupportedWithoutTimesliceStrategy)
{
    Kernel<KERNEL_DYNAMIC, 2, sched::SwitchStrategyPT32, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1, task2;
    auto *strategy = kernel.GetSwitchStrategy();

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);

    IKernelTask *k1 = strategy->GetNext<IKernelTask>();
    CHECK_EQUAL(&task1, k1->GetUserTask());

    CHECK_FALSE(strategy->OnTaskTimeSlice<IKernelTask>(k1));

    CHECK_EQUAL(&task2, strategy->GetNext<IKernelTask>()->GetUserTask());
    CHECK_EQUAL(&task1, strategy->GetNext<IKernelTask>()->GetUserTask());
}

// A sleeping task is not in its runnable list: rotation is not performed for it.
static struct PTTimesliceSleepingContext
{
    PTTimesliceSleepingContext()
    {
        Clear();
    }

    void Clear()
    {
        counter  = 0;
        called   = false;
        result   = true;
        platform = NULL;
        strategy = NULL;
    }

    uint32_t             counter;
    bool                 called;
    bool                 result;
    PlatformTestMock    *platform;
    sched::SwitchStrategyPT32_TS *strategy;

    void Process()
    {
        if (counter == 1)
        {
            // the only task is sleeping (entry tick done): it is in the strategy's sleep list
            result = strategy->OnTaskTimeSlice<IKernelTask>(strategy->GetFirst<IKernelTask>());
            called = true;
        }

        platform->ProcessTick();

        ++counter;
    }
}
g_PTTimesliceSleepingContext;

static void PTTimesliceSleepingRelaxCpu()
{
    g_PTTimesliceSleepingContext.Process();
}

TEST(SwitchStrategyPreemptionThreshold, TimesliceSleepingTaskNotRotated)
{
    Kernel<KERNEL_STATIC | KERNEL_TIMESLICE, 1, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockW<PTS::MakeWeight(1, 1), ACCESS_USER> task1;
    PlatformTestMock *platform = static_cast<PlatformTestMock *>(kernel.GetPlatform());

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.Start();

    g_RelaxCpuHandler = PTTimesliceSleepingRelaxCpu;
    g_PTTimesliceSleepingContext.Clear();
    g_PTTimesliceSleepingContext.platform = platform;
    g_PTTimesliceSleepingContext.strategy = kernel.GetSwitchStrategy();

    Sleep(2);

    g_RelaxCpuHandler = NULL;

    CHECK_TEXT(g_PTTimesliceSleepingContext.called, "expecting relax-cpu handler to be called while task sleeps");
    CHECK_FALSE_TEXT(g_PTTimesliceSleepingContext.result, "sleeping task is not in runnable list: not rotated");
}

// ---------------------------------------------------------------------------- //
// KERNEL_TIMESLICE integration (tick-driven, per-task quanta)
// ---------------------------------------------------------------------------- //

TEST(SwitchStrategyPreemptionThreshold, TimesliceKernelRotatesByQuantum)
{
    Kernel<KERNEL_STATIC | KERNEL_TIMESLICE, 2, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockWTS<PTS::MakeWeight(1, 1), 2> task1; // quantum 2 ticks
    TaskMockWTS<PTS::MakeWeight(1, 1), 3> task2; // quantum 3 ticks
    PlatformTestMock *platform = static_cast<PlatformTestMock *>(kernel.GetPlatform());
    Stack *&active = platform->m_stack_active;

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.Start();

    CHECK_EQUAL((Word)task1.GetStack(), active->SP);

    // task1: 2 ticks
    platform->ProcessTick();
    CHECK_EQUAL_TEXT((Word)task1.GetStack(), active->SP, "task1: 1 tick left");
    platform->ProcessTick();
    CHECK_EQUAL_TEXT((Word)task2.GetStack(), active->SP, "task1's slice expired");

    // task2: 3 ticks
    platform->ProcessTick();
    platform->ProcessTick();
    CHECK_EQUAL_TEXT((Word)task2.GetStack(), active->SP, "task2: 1 tick left");
    platform->ProcessTick();
    CHECK_EQUAL_TEXT((Word)task1.GetStack(), active->SP, "task2's slice expired");

    // task1 starts with a fresh slice
    platform->ProcessTick();
    CHECK_EQUAL((Word)task1.GetStack(), active->SP);
    platform->ProcessTick();
    CHECK_EQUAL((Word)task2.GetStack(), active->SP);
}

TEST(SwitchStrategyPreemptionThreshold, TimesliceKernelHeldTaskNeverRotated)
{
    Kernel<KERNEL_STATIC | KERNEL_TIMESLICE, 2, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockWTS<PTS::MakeWeight(1, 3), 2> a;    // holds its threshold, quantum is ignored while held
    TaskMockWTS<PTS::MakeWeight(1, 1), 2> peer;
    PlatformTestMock *platform = static_cast<PlatformTestMock *>(kernel.GetPlatform());
    Stack *&active = platform->m_stack_active;

    kernel.Initialize();
    kernel.AddTask(&a);
    kernel.AddTask(&peer);
    kernel.Start();

    CHECK_EQUAL((Word)a.GetStack(), active->SP);

    for (int32_t i = 0; i < 6; i++)
    {
        platform->ProcessTick();
        CHECK_EQUAL_TEXT((Word)a.GetStack(), active->SP, "held task must not be time-sliced");
    }
}

TEST(SwitchStrategyPreemptionThreshold, TimesliceKernelNoQuantumNoRotation)
{
    Kernel<KERNEL_STATIC | KERNEL_TIMESLICE, 2, sched::SwitchStrategyPT32_TS, PlatformTestMock> kernel;
    TaskMockWTS<PTS::MakeWeight(1, 1), NO_TIME_SLICE> task1, task2;
    PlatformTestMock *platform = static_cast<PlatformTestMock *>(kernel.GetPlatform());
    Stack *&active = platform->m_stack_active;

    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.Start();

    CHECK_EQUAL((Word)task1.GetStack(), active->SP);

    for (int32_t i = 0; i < 6; i++)
    {
        platform->ProcessTick();
        CHECK_EQUAL_TEXT((Word)task1.GetStack(), active->SP, "no quantum: task runs until it blocks, yields or is preempted");
    }
}

} // namespace test
} // namespace stk
