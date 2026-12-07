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

The generic `stk::IMutex` interface only has `Lock()`, `TryLock()` and `Unlock()`, so the test locks through an
`IMutex *` (`g_Mutex`) and queries `GetOwner()` / `GetRecursionCount()` through helpers which call the concrete
mutex selected by `g_Release`.

---

## Test Configuration

| Constant / object | Value | Purpose |
|-------------------|-------|---------|
| Kernel | `Kernel<KERNEL_DYNAMIC \| KERNEL_SYNC, 3, sched::SwitchStrategyFP32, PlatformDefault>` | 3 task slots, fixed-priority scheduling with priority inheritance |
| `_STK_MUTEXPRIO_STACK_SIZE` | `384` words | Per-task stack size |
| `W_LOW` | `1` | Weight of task 0: the owner of the mutex |
| `W_HIGH` | `10` | Weight of task 1: the first (highest-priority) waiter |
| `W_MID` | `8` | Weight of task 2: the second waiter |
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

Task roles (`PrioTask`, selected by task id):

- **Task 0 (owner, `W_LOW`):** locks the mutex, sleeps 50 ms while the waiters block, then runs the scenario.
- **Task 1 (`W_HIGH`):** sleeps 10 ms, blocks in `Lock()`, records whether it owns the mutex at depth 1, unlocks.
- **Task 2 (`W_MID`):** same as task 1 but blocks at 20 ms. Added only by `SC_RELEASE_FAST`.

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

With the release policy the woken waiter may run before the owner can call `TryLock()`; this is a legal outcome
(`g_Retaken == 0`) and the re-take checks are then skipped, only the waiter's ownership is checked.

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

## Summary Table

| # | Test | Mutex | Scenario | Tasks | Pass condition | What it verifies |
|---|------|-------|----------|-------|----------------|------------------|
| 1 | `Handoff_Boost` | `Mutex` | `SC_BOOST` | 0–1 | `boosted == 10`, `restored == 1`, task 1 owner at depth 1, mutex free | A blocked waiter boosts the owner; the hand-off `Unlock()` drops the boost |
| 2 | `Release_Boost` | `UnfairMutex` | `SC_BOOST` | 0–1 | as test 1 | The same for the release policy |
| 3 | `Release_Retake` | `UnfairMutex` | `SC_RELEASE_RETAKE` | 0–1 | `restored == 1`, task 1 owner at depth 1, mutex free; if re-taken, `boosted == 10` | A waiter which lost the race to the unlocker blocks again and boosts the new owner |
| 4 | `Release_RetakeFast` | `UnfairMutex` | `SC_RELEASE_FAST` | 0–2 | as test 3, task 2 owner at depth 1; if re-taken, `retake_w == 8` | A task which takes the lock ahead of the waiters inherits the boost of the highest-priority task still waiting at once |
