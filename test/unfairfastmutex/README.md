# UnfairFastMutex Test Suite

Test suite for `stk::sync::UnfairFastMutex` (non-recursive mutex with "release" unlock semantic: no direct hand-off, no lock convoy).  
Source: `test/fastmutex/test_fastmutex.cpp` built with `-D_STK_TEST_UNFAIR` by `test/unfairfastmutex/CMakeLists.txt`

```cpp
#include <sync/stk_sync_unfairfastmutex.h>
```

Requires kernel mode: `KERNEL_DYNAMIC | KERNEL_SYNC`. The API is that of `stk::sync::FastMutex`
(`Lock`, `TryLock`, `TimedLock`, `TimedLockEx`, `Unlock`, `GetOwner`, `IsLocked`).

---

## How the suite is built

There is no separate test source for `UnfairFastMutex`. The CMake script of this folder compiles the
source of the ordered counterpart, `test/fastmutex/test_fastmutex.cpp`, with `-D_STK_TEST_UNFAIR`
(the definition is local to this folder, so `test-fastmutex` is not affected). With the macro defined the source:

- includes `<sync/stk_sync_unfairfastmutex.h>` and aliases `TestMutex` to `stk::sync::UnfairFastMutex` (otherwise to `stk::sync::FastMutex`);
- keeps every other test unchanged, so both classes are verified by the same scenarios: mutual exclusion, try/timed lock, wake-up order, owner state, cancellation, deletion with a waiter, stress;
- replaces the `OwnershipHandoff` test (the first waiter owns the lock right after `Unlock()`) with
  `ReleasePolicy` and `ReleasePolicyTimed`, which verify the opposite;
- checks a hand-over through `HandoffTo()`: for `FastMutex` the new owner is visible immediately after `Unlock()`,
  for `UnfairFastMutex` the checking task first sleeps for 2 ticks so that the woken waiter can run and take the free lock.

Enable it with `-DTEST_UNFAIRFASTMUTEX=ON` (see `test/CMakeLists.txt`).

## Semantic under test

`UnfairFastMutex::Unlock()` frees the lock and wakes one waiter. The woken waiter only **competes** for the lock: it takes it if it is
still free when it runs, otherwise it blocks again and waits for what is left of its timeout (the deadline is absolute).
There is no FIFO guarantee and no bound on the waiting time, the wait order only selects which waiter is woken first.

| Test | What it verifies |
|------|------------------|
| `ReleasePolicy` | After `Unlock()` the mutex is free (no hand-off), the unlocker takes it again with `TryLock()` ahead of the woken waiter, the waiter blocks again and gets the lock after the final `Unlock()` |
| `ReleasePolicyTimed` | Same with a 60 tick `TimedLockEx()`: the second wait continues with the remaining time and ends with `WAIT_RESULT_TIMEOUT` at the original deadline (not later) |

All other tests are those of `FastMutex`, see [`test/fastmutex/README.md`](../fastmutex/README.md) for their description
(lock/unlock, try/timed lock, FIFO order of wake-ups, owner state, cancellation via `IKernel::CancelTaskWait()` and
`stk::SleepCancel()`, deletion with a waiter, stress).

`UnfairFastMutex` is not recursive: locking a mutex already owned by the caller panics with `KERNEL_PANIC_SYNC_DEADLOCK`, whose handler never returns, so this contract violation is not exercised.