# Preemption Test Suite

Test suite for the preemption of the signaling task by a task it has woken. It covers the path
`sync object -> IKernelService::Wake() -> Kernel::PreemptCurrent() -> IPlatform::ForceContextSwitch()`: the woken
task takes the CPU as soon as the outermost critical section of the signaling task is left, **not on the next tick**.  
Source: `test/preempt/test_preempt.cpp`

---

## API Summary

```cpp
#include <stk.h>
#include <sync/stk_sync.h>
```

```cpp
template <class TTask> bool ITaskSwitchStrategy::IsPreemptedBy(TTask *running, TTask *woken); // strategy decision
void IPlatform::ForceContextSwitch(TId id);                                        // driver: pend the switch
```

A wake-up preempts the running task if the strategy says so:

| Strategy | The woken task preempts the running one if |
|----------|--------------------------------------------|
| `SwitchStrategyFixedPriority` (`FP32`) | its priority is strictly higher |
| `SwitchStrategyPreemptionThreshold` (`PT32`) | its priority is above the **threshold** of the running task |
| other strategies | never (default), the switch happens on the next tick |

**Key invariants:**

- `PreemptCurrent()` is called with `hw::CriticalSection` held. The switch is only **pended**: it is taken when the
  outermost critical section is left, so a sync object completes its state update first (e.g. ownership transfer of
  a `Mutex`).
- Nothing is switched while the scheduler is locked, and a lower priority waiter never preempts.
- Several wake-ups inside one critical section pend a single switch (the FSM must not run twice).
- A task which signals and then blocks inside the same critical section is switched out correctly, although a
  switch to the woken task is already pending.
- The locals of the signaling task survive every switch (checked with a canary value).
- The driver serves the request from task context (Cortex-M: directly for a privileged caller, through `SVC_FORCE_SWITCH`
  for an unprivileged one), so every scenario runs with both `ACCESS_PRIVILEGED` and `ACCESS_USER` tasks.

---

## Test Configuration

| Constant | Value | Purpose |
|----------|-------|---------|
| `ROUNDS` | `8` | Repetitions of a scenario (exercises the context save / restore) |
| `_STK_PREEMPT_STACK_SIZE` | `384` (others) / `128` (M0) / `512` (AArch64) | Per-task stack size in `size_t` words |

The suite is built with two kernels:

```
Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, 3, sched::SwitchStrategyFP32, PlatformDefault>   // scenarios, tests 1-12
Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, 2, sched::SwitchStrategyPT32, PlatformDefault>   // preemption-threshold, tests 13-14
```

`KERNEL_SYNC` is required by the sync objects. Tasks terminate by returning from `Run()`, which is how `Start()` returns
after each case.

**Roles in `PreemptTask`:** task 0 is the **signaling task** (low priority, owner of the object), task 1 is the
**waiter** (higher priority), task 2 is the second waiter used by `DoubleWake` only. Priorities come from
`GetWeight()`; the signaler sleeps 10 ms so that it resumes right after a tick and the waiters block before it signals.
With no tick between the signal and the check, the check can only succeed if the waiter really preempted.

**Test state:**

| Variable | Purpose |
|----------|---------|
| `g_Ran` | Bit 0: waiter A resumed, bit 1: waiter B resumed |
| `g_Inside` | `g_Ran` sampled while the switch must be held off (must stay `0`) |
| `g_After` | `g_Ran` sampled right after the switch must have happened (starts at the expected value, `&=` keeps it only if it holds every round) |
| `g_Stack` | Cleared if the canary of the signaling task was damaged or a wait did not time out |
| `g_PtSeen` | Preemption-threshold cases: `g_Ran` seen by the owner right after the signal |

`RunCase<Access>(scenario, mode)` adds the tasks, runs the kernel and prints one line per case.

---

## Platform Notes

On **Cortex-M0** (`__ARM_ARCH_6M__`) the device has 8 KB of RAM: the stack is `128` words and the task objects of a
case live on the stack of `RunCase`.

---

## Tests

Tests 1-12 run twice, with `ACCESS_PRIVILEGED` and with `ACCESS_USER` tasks (24 cases).

### Tests 1-7 — `Mutex`, `FastMutex`, `UnfairMutex`, `Semaphore`, `Event`, `EventFlags`, `CondVar`
**Tasks:** 0–1 &nbsp;|&nbsp; **Class:** `PreemptTask`

The waiter blocks on the object, the signaler wakes it (`Unlock()`, `Signal()`, `Set()`, `Set(1)` or `NotifyOne()`)
and checks `g_Ran` immediately.

**Pass condition:** `g_After == 1` in every round (the waiter ran before the signaler continued), `g_Stack == 1`

---

### Test 8 — `OuterCriticalSection`
**Tasks:** 0–1

The signal is issued inside an outer `hw::CriticalSection`.

**Pass condition:** the waiter has **not** run inside the section (`g_Inside == 0`) and has run right after it
(`g_After == 1`)

---

### Test 9 — `SchedulerLock`
**Tasks:** 0–1

The signal is issued under `ScopedSchedulerLock`.

**Pass condition:** the waiter has not run while the scheduler is locked (`g_Inside == 0`) and has run after the unlock
(`g_After == 1`)

---

### Test 10 — `DoubleWake`
**Tasks:** 0–2

Two waiters (A below B, both above the signaler) are woken one after the other inside one critical section.

**Pass condition:** neither ran inside the section, both ran after it (`g_After == 3`), `g_Stack == 1`

---

### Test 11 — `LowerWaiter`
**Tasks:** 0–1

The waiter has a **lower** priority than the signaler.

**Pass condition:** the waiter does not preempt (`g_Inside == 0`) and runs once the signaler sleeps (`g_After == 1`)

---

### Test 12 — `SignalThenWait`
**Tasks:** 0–1

The signaler wakes the waiter and then calls `ConditionVariable::Wait()` (5 ms timeout, nobody notifies) inside the
same `sync::ScopedCriticalSection`, while the switch is still pending.

**Pass condition:** the wait times out (it is not reported as signaled), the waiter has run (`g_After == 1`), `g_Stack == 1`

---

### Tests 13-14 — `PT32_BelowThreshold`, `PT32_AboveThreshold`
**Tasks:** 0–1 &nbsp;|&nbsp; **Kernel:** `SwitchStrategyPT32`

The signaler has priority 1 and threshold 9. The waiter has priority 8 (below the threshold) or 10 (above it).

| Case | Waiter priority | Expected `g_PtSeen` |
|------|-----------------|---------------------|
| `PT32_BelowThreshold` | `8` | `0` (no preemption) |
| `PT32_AboveThreshold` | `10` | `1` (preempts) |

**Pass condition:** `g_PtSeen` equals the expected value

---

## Summary Table

| # | Test | Tasks | Pass condition | What it verifies |
|---|------|-------|----------------|------------------|
| 1-7 | `Mutex` ... `CondVar` | 0–1 | waiter ran before the signaler continued | Every sync object preempts right away |
| 8 | `OuterCriticalSection` | 0–1 | held off inside, ran right after | Switch deferred to the outermost section exit |
| 9 | `SchedulerLock` | 0–1 | no switch while locked | Scheduler lock holds off the preemption |
| 10 | `DoubleWake` | 0–2 | both ran, canary intact | One pended switch for several wake-ups |
| 11 | `LowerWaiter` | 0–1 | no preemption | Lower priority does not preempt |
| 12 | `SignalThenWait` | 0–1 | wait times out, waiter ran | Block while a switch is pending |
| 13 | `PT32_BelowThreshold` | 0–1 | `g_PtSeen == 0` | Threshold protects the running task |
| 14 | `PT32_AboveThreshold` | 0–1 | `g_PtSeen == 1` | Priority above the threshold preempts |

Tests 1-12 are reported once per access mode, 26 lines in total.
