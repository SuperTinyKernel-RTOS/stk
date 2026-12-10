# UnorderedMutex Test Suite

Test suite for `stk::sync::UnorderedMutex` (recursive mutex with "release" unlock semantic: no direct hand-off, no lock convoy).  
Source: `test/mutex/test_mutex.cpp` built with `-D_STK_TEST_UNORDERED` by `test/unorderedmutex/CMakeLists.txt`

```cpp
#include <sync/stk_sync_unorderedmutex.h>
```

Requires kernel mode: `KERNEL_DYNAMIC | KERNEL_SYNC`. The API is that of `stk::sync::Mutex`
(`Lock`, `TryLock`, `TimedLock`, `TimedLockEx`, `Unlock`, `GetOwner`, `IsLocked`, `GetRecursionCount`).

---

## How the suite is built

There is no separate test source for `UnorderedMutex`. The CMake script of this folder compiles the
source of the ordered counterpart, `test/mutex/test_mutex.cpp`, with `-D_STK_TEST_UNORDERED`
(the definition is local to this folder, so `test-mutex` is not affected). With the macro defined the source:

- includes `<sync/stk_sync_unorderedmutex.h>` and aliases `TestMutex` to `stk::sync::UnorderedMutex` (otherwise to `stk::sync::Mutex`);
- keeps every other test unchanged, so both classes are verified by the same scenarios: mutual exclusion, recursion (including `RECURSION_MAX`), try/timed lock, wake-up order, owner state, cancellation, deletion with a waiter, stress;
- replaces the `OwnershipHandoff` test (the first waiter owns the lock right after `Unlock()`) with
  `ReleasePolicy` and `ReleasePolicyTimed`, which verify the opposite;
- checks a hand-over through `HandoffTo()`: for `Mutex` the new owner is visible immediately after `Unlock()`,
  for `UnorderedMutex` the checking task first sleeps for 2 ticks so that the woken waiter can run and take the free lock.

Enable it with `-DTEST_UNORDEREDMUTEX=ON` (see `test/CMakeLists.txt`).

## Semantic under test

`UnorderedMutex::Unlock()` frees the lock on the final release (the recursion count reaches zero) and wakes one waiter, a nested `Unlock()` does not release it. The woken waiter only **competes** for the lock: it takes it if it is
still free when it runs, otherwise it blocks again and waits for what is left of its timeout (the deadline is absolute).
There is no FIFO guarantee and no bound on the waiting time, the wait order only selects which waiter is woken first.

| Test | What it verifies |
|------|------------------|
| `ReleasePolicy` | After `Unlock()` the mutex is free (no hand-off), the unlocker takes it again with `TryLock()` ahead of the woken waiter, the waiter blocks again and gets the lock after the final `Unlock()` |
| `ReleasePolicyTimed` | Same with a 60 tick `TimedLockEx()`: the second wait continues with the remaining time and ends with `WAIT_RESULT_TIMEOUT` at the original deadline (not later) |

All other tests are those of `Mutex`, see [`test/mutex/README.md`](../mutex/README.md) for their description
(lock/unlock, recursive locking and maximum depth, try/timed lock, FIFO order of wake-ups, owner state, cancellation via `IKernel::CancelTaskWait()` and
`stk::SleepCancel()`, deletion with a waiter, stress).

Priority inheritance is covered by `test/mutexprio`.