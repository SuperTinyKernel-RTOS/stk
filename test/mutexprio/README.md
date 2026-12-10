# Mutex Priority Inheritance Test Suite

Test suite for priority inheritance of `stk::sync::Mutex` and `stk::sync::UnfairMutex`.  
Source: `test/mutexprio/test_mutexprio.cpp`  
Related suites: [`test/mutex`](../mutex/README.md) (functional tests of `sync::Mutex`) and [`test/unfairmutex`](../unfairmutex/README.md) (the same source built for `sync::UnfairMutex`).

---

## API Summary

```cpp
#include <sync/stk_sync.h>
```

Both mutexes donate the priority of a blocked task to the task which owns the lock, so that a high-priority
waiter is not held up indefinitely by a low-priority owner (priority inversion). The donation is active with
scheduling strategies which provide `PRIORITY_INHERITANCE_API` (here `sched::SwitchStrategyFP32`) and is a
no-op for the others.

The two mutexes differ in what `Unlock()` does with the waiters, and therefore in how the boost is carried over:

| | `sync::Mutex` | `sync::UnfairMutex` |
|---|---|---|
| Unlock policy | **Hand-off**: ownership goes directly to the first waiter, which owns the lock (depth 1) before it resumes | **Release**: the lock is only freed and one waiter is woken to compete for it, the unlocker may take it again |
| Boost of the owner | Dropped by `Unlock()`; the new owner inherits the boost of the highest-priority task still waiting | Dropped by `Unlock()`; a task which takes the lock ahead of the waiters inherits the boost of the highest-priority task still waiting, a waiter which lost the race blocks again and boosts the new owner |

The effective weight of a task (`IKernelService::GetWeight(tid)`) is its own priority including the boost
donated by the tasks blocked on a mutex it owns. The suite observes the boost through this value.

When a waiter leaves the wait list without the lock (timeout of `TimedLockEx()`, or `IKernel::CancelTaskWait()`),
the owner keeps the boost of the highest-priority task still waiting (`IKernelService::RestoreWeight(tid, sobj)`),
and drops to its own priority only if nobody is left.

The generic `stk::IMutex` interface only has `Lock()`, `TryLock()` and `Unlock()`, so the test locks through an
`IMutex *` (`g_Mutex`) and queries `GetOwner()` / `GetRecursionCount()` through helpers which call the concrete
mutex selected by `g_Release`. The scenarios in which a waiter leaves use `MutexTimedLockEx()`, a helper of the
same kind for `TimedLockEx()`: `Lock()` can not be used there, it absorbs a cancellation and waits again.

---

## Test Configuration

| Constant / object | Value | Purpose |
|-------------------|-------|---------|
| Kernel | `Kernel<KERNEL_DYNAMIC \| KERNEL_SYNC, 3, sched::SwitchStrategyFP32, PlatformDefault>` | 3 task slots, fixed-priority scheduling with priority inheritance |
| `_STK_MUTEXPRIO_STACK_SIZE` | `384` words | Per-task stack size |
| `W_LOW` | `1` | Weight of task 0: the owner of the mutex |
| `W_HIGH` | `10` | Weight of task 1: the highest-priority waiter |
| `W_MID` | `8` | Weight of task 2: the lower-priority waiter |
| `LEAVE_TIMEOUT` | `15` ticks | Timeout of task 1's `TimedLockEx()` in `SC_LEAVE_TIMEOUT` |
| `g_MutexHandoff` | `sync::Mutex(WAIT_ORDER_PRIORITY)` | Hand-off mutex, the highest-priority waiter is served first |
| `g_MutexRelease` | `sync::UnfairMutex(WAIT_ORDER_PRIORITY)` | Release mutex, the highest-priority waiter is woken first |

All tasks are created with `ACCESS_PRIVILEGED` through the `PrioTask` template, which reports its weight from
`GetWeight()`. A fresh set of tasks is added to the (reused) kernel for every case, and `Reset()` clears the
observations below and selects the mutex under test (`g_Mutex`, `g_Release`).

Observations (all `volatile`, `-1` = not set), printed by `Verify()` as
`boosted=… restored=… retaken=… retake_w=… w1_own=… w2_own=…`:

| Variable | Purpose |
|----------|---------|
| `g_Boosted` | Weight of the owner while a waiter is blocked on the mutex |
| `g_Restored` | Weight of the owner after its final `Unlock()` |
| `g_Retaken` | `1` if the unlocker took the lock again before the woken waiter ran, `0` if not |
| `g_RetakeW` | Weight of the owner right after it took the lock again |
| `g_Waiter1Own` | `1` if task 1 owned the mutex at depth 1 after its `Lock()` returned (default `0`) |
| `g_Waiter2Own` | `1` if task 2 owned the mutex at depth 1 after its `Lock()` returned (default `0`) |

Additional observations of `SC_LOW_FIRST`, printed as `boost_early=… acq1=… acq2=… w1_w=… w2_w=…`:

| Variable | Purpose |
|----------|---------|
| `g_OwnerTid` | Id of task 0, so that a waiter can read the owner's weight (raw `TId::ValueType`, not part of the output) |
| `g_BoostEarly` | Weight of the owner read by task 1 just before it blocks, when only task 2 is waiting |
| `g_AcqSeq` | Acquisition counter, incremented by each waiter when its `Lock()` returns (not part of the output) |
| `g_Acq1` / `g_Acq2` | Order in which task 1 / task 2 acquired the mutex (`1` = first) |
| `g_Waiter1W` / `g_Waiter2W` | Weight of task 1 / task 2 while it owns the mutex |

Additional observations of `SC_LEAVE_TIMEOUT` and `SC_LEAVE_CANCEL`, printed as
`leave_result=… leave_w=… after_leave=… w2_w=…`:

| Variable | Purpose |
|----------|---------|
| `g_Waiter1Task` | Task 1, the target of `CancelTaskWait()` in `SC_LEAVE_CANCEL` (set by `RunCase()`, not part of the output) |
| `g_LeaveResult` | `EWaitResult` returned by task 1's `TimedLockEx()` |
| `g_LeaveW` | Weight of the owner read by task 1 right after its wait ended |
| `g_AfterLeave` | Weight of the owner read by the owner itself after task 1 left, while task 2 still waits |

Task roles (`PrioTask`, selected by task id):

- **Task 0 (owner, `W_LOW`):** records its id in `g_OwnerTid`, locks the mutex, sleeps 50 ms while the waiters
  block, then runs the scenario. In `SC_LEAVE_*` the 50 ms are split to take readings in between (`RunOwnerLeave()`).
- **Task 1 (`W_HIGH`):** sleeps 10 ms, blocks in `Lock()`, records whether it owns the mutex at depth 1, unlocks.
  In `SC_LOW_FIRST` it blocks at 20 ms instead. In `SC_LEAVE_*` it runs `RunWaiterLeave()`: blocks at 20 ms in
  `TimedLockEx()` and leaves without the lock.
- **Task 2 (`W_MID`):** same as task 1 but blocks at 20 ms (at 10 ms in `SC_LOW_FIRST` and `SC_LEAVE_*`, i.e. it
  queues first). Added by `SC_RELEASE_FAST`, `SC_LOW_FIRST` and `SC_LEAVE_*`.

Common pass condition of every case (checked first by `Verify()`): the owner's weight after its final `Unlock()` is
back to `W_LOW` (the boost is dropped), and after all tasks finished the mutex is free
(`GetOwner() == TID_NONE`, `GetRecursionCount() == 0`).

---

## Scenarios

| Scenario | Waiters | What the owner does after 50 ms |
|----------|---------|---------------------------------|
| `SC_BOOST` | task 1 | Reads its weight (`g_Boosted`), `Unlock()`, reads its weight again (`g_Restored`) |
| `SC_RELEASE_RETAKE` | task 1 | `Unlock()` (wakes task 1), then `TryLock()` right away. If it takes the lock again it sleeps 30 ms so that task 1 runs, finds the lock taken, blocks again and boosts it; the owner reads `g_Boosted`, `Unlock()`s, reads `g_Restored` |
| `SC_RELEASE_FAST` | tasks 1 and 2 | As `SC_RELEASE_RETAKE`, but task 2 is still in the wait list when the lock is taken again, so the new owner is boosted by it at once (`g_RetakeW`) |
| `SC_LOW_FIRST` | task 2, then task 1 | As `SC_BOOST`, but the lower-priority waiter queues first: `Unlock()` must serve task 1 although task 2 is at the head of the wait list |
| `SC_LEAVE_TIMEOUT` | task 2, then task 1 | Reads `g_Boosted` at 25 ms; task 1's `TimedLockEx()` times out at ~35 ms; reads `g_AfterLeave` at 50 ms, `Unlock()` (task 2 acquires the lock), reads `g_Restored` |
| `SC_LEAVE_CANCEL` | task 2, then task 1 | As `SC_LEAVE_TIMEOUT`, but task 1 waits without a timeout and the owner calls `CancelTaskWait()` on it at 30 ms |

With the release policy the woken waiter may run before the owner can call `TryLock()`; this is a legal outcome
(`g_Retaken == 0`) and the re-take checks are then skipped, only the waiter's ownership is checked.

The wait list is kept in arrival order and the waiter to serve is selected at wake time. In `SC_RELEASE_FAST` the
highest-priority waiter queues first and is therefore also the head of the list, which hides an implementation
that uses the head instead of the highest-priority waiter. `SC_LOW_FIRST` and `SC_LEAVE_*` reverse the order so
that such an implementation fails.

---

## Tests

### Test 1 — `Handoff_Boost`
**Mutex:** `sync::Mutex` (hand-off) &nbsp;|&nbsp; **Scenario:** `SC_BOOST` &nbsp;|&nbsp; **Tasks:** 0–1

Task 0 owns the mutex. Task 1 blocks on it at 10 ms and donates its priority to task 0. At 50 ms task 0 reads its
effective weight, then calls `Unlock()`, which hands the mutex over to task 1 and must drop the boost.

**Pass condition:** `boosted == W_HIGH`, `restored == W_LOW`, task 1 owned the mutex at depth 1 after its `Lock()`,
and the mutex is free at the end

---

### Test 2 — `Release_Boost`
**Mutex:** `sync::UnfairMutex` (release) &nbsp;|&nbsp; **Scenario:** `SC_BOOST` &nbsp;|&nbsp; **Tasks:** 0–1

The same scenario as test 1 for the release policy: the blocked waiter boosts the owner, and `Unlock()` frees the
lock, drops the boost and wakes task 1, which then acquires the lock.

**Pass condition:** as test 1

---

### Test 3 — `Release_Retake`
**Mutex:** `sync::UnfairMutex` (release) &nbsp;|&nbsp; **Scenario:** `SC_RELEASE_RETAKE` &nbsp;|&nbsp; **Tasks:** 0–1

Task 0 calls `Unlock()` (which wakes task 1) and immediately `TryLock()`s again, i.e. takes the lock ahead of the
woken waiter. Task 0 then sleeps 30 ms: task 1 runs, finds the lock taken and blocks again, which must boost
task 0 once more. Task 0 reads its weight, unlocks (task 1 acquires the lock) and reads its weight again.

**Pass condition:** `restored == W_LOW`, task 1 owned the mutex at depth 1, the mutex is free at the end, and one of:
- `retaken == 0` (task 1 ran first and took the lock, nothing more to check), or
- `retaken == 1` and `boosted == W_HIGH` (task 1 re-waited and boosted the new owner)

---

### Test 4 — `Release_RetakeFast`
**Mutex:** `sync::UnfairMutex` (release) &nbsp;|&nbsp; **Scenario:** `SC_RELEASE_FAST` &nbsp;|&nbsp; **Tasks:** 0–2

As test 3, but task 2 (`W_MID`) is also blocked on the mutex. When task 0 takes the lock again, task 2 is still in
the wait list, so the new owner must inherit its boost immediately, without waiting for task 1 to run and block.

**Pass condition:** the pass condition of test 3, plus task 2 owned the mutex at depth 1 after its `Lock()`
(`w2_own == 1`), and, if the lock was taken again, `retake_w == W_MID` (the boost of the highest-priority task
still waiting, task 2, was inherited at once)

---

### Test 5 — `Handoff_LowFirst`
**Mutex:** `sync::Mutex` (hand-off) &nbsp;|&nbsp; **Scenario:** `SC_LOW_FIRST` &nbsp;|&nbsp; **Tasks:** 0–2

Task 2 (`W_MID`) blocks on the mutex at 10 ms, task 1 (`W_HIGH`) at 20 ms, so the lower-priority waiter is at the
head of the wait list. Just before it blocks, task 1 reads the owner's weight, which must already carry task 2's
boost. At 50 ms task 0 reads its weight, which must have been raised to task 1's priority, then calls `Unlock()`.
The mutex must go to task 1 first; while task 1 owns it, task 2 is still waiting, so task 1 must keep `W_HIGH`
(not be lowered to task 2's weight). Task 2 acquires the mutex last, with nobody waiting, at its own `W_MID`.

**Pass condition:** the common condition, plus `boost_early == W_MID`, `boosted == W_HIGH`, both waiters owned the
mutex at depth 1, `acq1 == 1` and `acq2 == 2` (served by priority, not by arrival), `w1_w == W_HIGH` and
`w2_w == W_MID`

---

### Test 6 — `Release_LowFirst`
**Mutex:** `sync::UnfairMutex` (release) &nbsp;|&nbsp; **Scenario:** `SC_LOW_FIRST` &nbsp;|&nbsp; **Tasks:** 0–2

The same scenario as test 5 for the release policy: `Unlock()` must wake task 1 (the highest-priority waiter), not
task 2 (the first one to arrive).

**Pass condition:** as test 5

---

### Test 7 — `Handoff_LeaveTimeout`
**Mutex:** `sync::Mutex` (hand-off) &nbsp;|&nbsp; **Scenario:** `SC_LEAVE_TIMEOUT` &nbsp;|&nbsp; **Tasks:** 0–2

Task 2 (`W_MID`) blocks in `Lock()` at 10 ms, task 1 (`W_HIGH`) in `TimedLockEx(LEAVE_TIMEOUT)` at 20 ms. At 25 ms
task 0 reads its weight (`W_HIGH`). Task 1's wait times out at ~35 ms while task 2 is still waiting: task 0 must
drop to task 2's weight, not to its own and not stay at task 1's. Task 1 reads task 0's weight right after its
wait ended, task 0 reads it again at 50 ms, then calls `Unlock()`, and task 2 acquires the mutex.

This covers `RestoreWeight(tid, sobj)`: a restore without the sync object, or with the effective weight (which
still includes the leaving waiter's boost) as the floor instead of the base weight, drops the owner to `W_LOW`;
no restore at all leaves it at `W_HIGH`.

**Pass condition:** the common condition, plus `boosted == W_HIGH`, `leave_result == WAIT_RESULT_TIMEOUT`,
`leave_w == W_MID`, `after_leave == W_MID`, task 1 never owned the mutex, task 2 owned it at depth 1 with
`w2_w == W_MID`

---

### Test 8 — `Release_LeaveTimeout`
**Mutex:** `sync::UnfairMutex` (release) &nbsp;|&nbsp; **Scenario:** `SC_LEAVE_TIMEOUT` &nbsp;|&nbsp; **Tasks:** 0–2

The same scenario as test 7 for the release policy.

**Pass condition:** as test 7

---

### Test 9 — `Handoff_LeaveCancel`
**Mutex:** `sync::Mutex` (hand-off) &nbsp;|&nbsp; **Scenario:** `SC_LEAVE_CANCEL` &nbsp;|&nbsp; **Tasks:** 0–2

As test 7, but task 1 waits in `TimedLockEx(WAIT_INFINITE)` and leaves because task 0 calls
`g_Kernel.CancelTaskWait()` on it at 30 ms.

**Pass condition:** as test 7, with `leave_result == WAIT_RESULT_CANCELED`

---

### Test 10 — `Release_LeaveCancel`
**Mutex:** `sync::UnfairMutex` (release) &nbsp;|&nbsp; **Scenario:** `SC_LEAVE_CANCEL` &nbsp;|&nbsp; **Tasks:** 0–2

The same scenario as test 9 for the release policy.

**Pass condition:** as test 9

---

## Summary Table

| # | Test | Mutex | Scenario | Tasks | Pass condition | What it verifies |
|---|------|-------|----------|-------|----------------|------------------|
| 1 | `Handoff_Boost` | `Mutex` | `SC_BOOST` | 0–1 | `boosted == 10`, `restored == 1`, task 1 owner at depth 1, mutex free | A blocked waiter boosts the owner; the hand-off `Unlock()` drops the boost |
| 2 | `Release_Boost` | `UnfairMutex` | `SC_BOOST` | 0–1 | as test 1 | The same for the release policy |
| 3 | `Release_Retake` | `UnfairMutex` | `SC_RELEASE_RETAKE` | 0–1 | `restored == 1`, task 1 owner at depth 1, mutex free; if re-taken, `boosted == 10` | A waiter which lost the race to the unlocker blocks again and boosts the new owner |
| 4 | `Release_RetakeFast` | `UnfairMutex` | `SC_RELEASE_FAST` | 0–2 | as test 3, task 2 owner at depth 1; if re-taken, `retake_w == 8` | A task which takes the lock ahead of the waiters inherits the boost of the highest-priority task still waiting at once |
| 5 | `Handoff_LowFirst` | `Mutex` | `SC_LOW_FIRST` | 0–2 | `boost_early == 8`, `boosted == 10`, `acq1 == 1`, `acq2 == 2`, `w1_w == 10`, `w2_w == 8`, both owners at depth 1, `restored == 1`, mutex free | The boost follows the highest-priority waiter, not the head of the wait list, and it is served first although it arrived later |
| 6 | `Release_LowFirst` | `UnfairMutex` | `SC_LOW_FIRST` | 0–2 | as test 5 | The same for the release policy |
| 7 | `Handoff_LeaveTimeout` | `Mutex` | `SC_LEAVE_TIMEOUT` | 0–2 | `boosted == 10`, `leave_result == TIMEOUT`, `leave_w == 8`, `after_leave == 8`, task 2 owner at depth 1, `restored == 1`, mutex free | When the highest-priority waiter times out, the owner drops to the remaining waiter's weight, not to its own |
| 8 | `Release_LeaveTimeout` | `UnfairMutex` | `SC_LEAVE_TIMEOUT` | 0–2 | as test 7 | The same for the release policy |
| 9 | `Handoff_LeaveCancel` | `Mutex` | `SC_LEAVE_CANCEL` | 0–2 | as test 7, `leave_result == CANCELED` | The same when the wait is cancelled by `CancelTaskWait()` |
| 10 | `Release_LeaveCancel` | `UnfairMutex` | `SC_LEAVE_CANCEL` | 0–2 | as test 9 | The same for the release policy |
