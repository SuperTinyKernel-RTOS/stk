# STK Synchronization Module (`stk::sync`)

**STK Synchronization Module** provides a set of high-performance synchronization primitives designed specifically for embedded systems. These classes facilitate task communication, resource protection, and signaling. Waiting operations are supported directly by the kernel.

## Features

- **Zero Dynamic Allocation**: Objects are allocated statically or on stack. The C API uses opaque memory containers (`stk_xxx_mem_t`) to guarantee alignment and size without heap usage.
- **Direct Resource Handover**: Resources are immediately assigned to the next waiter (selected by the [wait order](#wait-order)) upon release. If the newly readied task is the highest-priority, an immediate context switch occurs. The exceptions are `sync::UnorderedMutex` and `sync::UnorderedFastMutex`, which only free the lock and wake a waiter to compete for it (no lock convoy, no FIFO guarantee).
- **Low-Power Optimization**: Blocking `Wait` operations remove tasks from the ready list, allowing the CPU to enter low-power sleep (e.g., `WFI`).
- **Configurable Wait Order**: Which blocked task is served next is an `EWaitOrder` policy, see [Wait Order](#wait-order). The default (`WAIT_ORDER_AUTO`) follows the kernel's scheduling strategy: arrival order (FIFO, fair) for round-robin strategies, highest priority first for priority-based ones, earliest deadline first in `KERNEL_HRT`. Ties are always broken by arrival order.
- **Non-blocking Polling**: Supports `TryWait` and `TryLock` for checking status without yielding the CPU, ideal for zero-latency performance loops.
- **Nesting Support**: `sync::Mutex`, `sync::UnorderedMutex` and `sync::SpinLock` support recursive acquisition from the same thread (`sync::FastMutex` and `sync::UnorderedFastMutex` are deliberately non-recursive).
- **C compatible**: While implemented in C++, a comprehensive C API is provided to allow these primitives to be used in pure C projects.

---

## Primitives

### 1. Scoped Critical Section (`sync::ScopedCriticalSection`)
An RAII-style low-level synchronization primitive that disables interrupts on the caller's CPU core and guards against concurrent access from other CPU cores in multi-core systems.
- **ISR-safe**: The only primitive (alongside `hw::CriticalSection`) safe for guarding code accessible by an ISR or another CPU core.
- **RAII**: Enters the critical section on construction and exits automatically when the object goes out of scope.
- **Always available**: Does not depend on `KERNEL_SYNC` configuration.
- **Use with care**: Has a global effect on the system — long sections will increase interrupt latency.

### 2. Mutex (`sync::Mutex`)
A recursive mutual exclusion primitive used to protect shared resources.
- **Features**: Supports `Lock`, `TryLock`, `Unlock`, `TimedLock`, and `TimedLockEx` (returns the full `EWaitResult`). Also `GetOwner()`, `IsLocked()` and `GetRecursionCount()`; max recursion depth is `0xFFFE`.
- **Wait Order**: `Mutex(EWaitOrder order = STK_SYNC_WAIT_ORDER_DEFAULT)` selects which waiter receives ownership on `Unlock()`, see [Wait Order](#wait-order).
- **Priority Inheritance**: Temporarily boosts the priority of the lock owner when a higher-priority task blocks on `Lock()`/`TimedLock()`, mitigating priority inversion; the boost is restored automatically on `Unlock()` (no-op on switch strategies that don't support priority inheritance).
- **Deletion-aware**: `TimedLockEx()` returns `WAIT_RESULT_DELETED` if the mutex is destroyed while the task waits, see [Deleting a primitive that has waiters](#deleting-a-primitive-that-has-waiters).
- **Direct Handover**: `Unlock()` transfers the ownership to the next waiter before it runs (fair, bounded wait), but a task which unlocks and locks again blocks every time: a lock convoy under contention. For short critical sections shared by tasks which re-lock in a loop use [`sync::UnorderedMutex`](#4-unordered-mutex-syncunorderedmutex).
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

### 3. Fast Mutex (`sync::FastMutex`)
A lightweight non-recursive (binary) mutex with ownership tracking.
- **Features**: Supports `Lock`, `TryLock`, `Unlock`, `TimedLock`, and `TimedLockEx` (returns the full `EWaitResult`). Also `GetOwner()` and `IsLocked()`.
- **Smaller and faster**: Keeps no recursion counter — the only state is the owner thread id — which shortens the lock/unlock paths and reduces the object size compared to `sync::Mutex`.
- **Non-Recursive**: A thread that already owns the mutex must not lock it again. This is an unrecoverable contract violation: `Lock()`, `TryLock()`, `TimedLock()` and `TimedLockEx()` raise `KERNEL_PANIC_SYNC_DEADLOCK` in every build (debug and release) when the caller already owns the mutex.
- **Direct Handover**: On `Unlock()` ownership is transferred directly to the next waiter per the [wait order](#wait-order).
- **Wait Order**: `FastMutex(EWaitOrder order = STK_SYNC_WAIT_ORDER_DEFAULT)`, see [Wait Order](#wait-order).
- **Priority Inheritance**: Supported in the same way as `sync::Mutex` (no-op on switch strategies that don't support priority inheritance).
- **Deletion-aware**: `TimedLockEx()` returns `WAIT_RESULT_DELETED` if the mutex is destroyed while the task waits.
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

### 4. Unordered Mutex (`sync::UnorderedMutex`)
A recursive mutex with "release" unlock semantic: the counterpart of `sync::Mutex` without direct hand-off.
- **Release on Unlock**: `Unlock()` frees the lock and wakes one waiter to compete for it. The unlocker (or any other running task) may take the lock again before the woken waiter runs; a waiter which lost the race blocks again and the remaining timeout is honored (absolute deadline). This is the policy of FreeRTOS and most OS mutexes: no lock convoy, throughput under contention is close to that of an uncontended mutex.
- **Trade-offs**: No FIFO guarantee and no bound on the waiting time (a waiter can lose the race repeatedly, in practice limited by time slicing). Use it for short critical sections shared by tasks which re-lock in a loop; prefer `sync::Mutex` where fairness and a bounded wait matter.
- **Features**: Same API as `sync::Mutex`: `Lock`, `TryLock`, `Unlock`, `TimedLock`, `TimedLockEx`, `GetOwner()`, `IsLocked()` and `GetRecursionCount()`; max recursion depth is `0xFFFE`.
- **Wait Order**: `UnorderedMutex(EWaitOrder order = STK_SYNC_WAIT_ORDER_DEFAULT)`. The order only selects which waiter is woken first, it is not guaranteed to receive the lock, see [Wait Order](#wait-order).
- **Priority Inheritance**: Supported in the same way as `sync::Mutex`. A task which takes the lock ahead of the waiters inherits the boost of the highest-priority one (no-op on switch strategies that don't support priority inheritance).
- **Deletion-aware**: `TimedLockEx()` returns `WAIT_RESULT_DELETED` if the mutex is destroyed while the task waits.
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

### 5. Unordered Fast Mutex (`sync::UnorderedFastMutex`)
A lightweight non-recursive (binary) mutex with "release" unlock semantic: `sync::FastMutex` without direct hand-off.
- **Release on Unlock**: Same unlock semantic as `sync::UnorderedMutex`: `Unlock()` frees the lock and wakes one waiter to compete for it, see above for the trade-offs.
- **Features**: Same API as `sync::FastMutex`: `Lock`, `TryLock`, `Unlock`, `TimedLock`, `TimedLockEx`, `GetOwner()` and `IsLocked()`. Keeps no recursion counter, the only state is the owner thread id.
- **Non-Recursive**: A thread that already owns the mutex must not lock it again: `Lock()`, `TryLock()`, `TimedLock()` and `TimedLockEx()` raise `KERNEL_PANIC_SYNC_DEADLOCK` in every build (debug and release).
- **Wait Order**: `UnorderedFastMutex(EWaitOrder order = STK_SYNC_WAIT_ORDER_DEFAULT)`, see [Wait Order](#wait-order).
- **Priority Inheritance**: Supported in the same way as `sync::UnorderedMutex`.
- **Deletion-aware**: `TimedLockEx()` returns `WAIT_RESULT_DELETED` if the mutex is destroyed while the task waits.
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

### 6. Spinlock (`sync::SpinLock`)
A high-performance recursive spinlock for very short critical sections.
- **Features**: Supports `Lock`, `TryLock`, and `Unlock`.
- **Low Latency**: Bypasses the kernel wait-list logic for the "fast path" acquisition; suitable for sections where a context switch would be more expensive than spinning.
- **Recursive**: Allows the owning thread to acquire the lock multiple times without deadlocking. Max recursion depth is `0xFFFE`.

### 7. Condition Variable (`sync::ConditionVariable`)
Used in conjunction with a Mutex to wait for specific application states.
- **Features**: `Wait`, `NotifyOne`, and `NotifyAll`.
- **Wait Order**: `ConditionVariable(EWaitOrder order = ...)` selects the task woken by `NotifyOne()`, see [Wait Order](#wait-order). `NotifyAll()` wakes everybody.
- **Cancellable Waits**: `WaitEx()` returns the full `EWaitResult` (`WAIT_RESULT_SIGNAL`, `WAIT_RESULT_TIMEOUT`, `WAIT_RESULT_CANCELED`, `WAIT_RESULT_DELETED`), letting callers distinguish a timeout from a wait cancelled via `IKernel::CancelTaskWait()` or from the destruction of the condition variable. After `WAIT_RESULT_DELETED` the passed mutex is **not** re-locked.
- **Critical-Section Variants**: `NotifyOne_CS()`/`NotifyAll_CS()` skip the internal critical-section entry/exit for callers that already hold one (e.g. other primitives built on top of `ConditionVariable`); ISR-safe under the same rules as `NotifyOne()`/`NotifyAll()`.
- **Real-time**: Releases mutex and suspends task atomically, ensuring no "lost wake-up" signals.
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

### 8. Event (`sync::Event`)
A binary signaling primitive supporting Auto-reset and Manual-reset modes.
- **Manual Reset**: Remains signaled until explicitly reset.
- **Auto Reset**: Resets automatically after waking a single waiting task, selected by the [wait order](#wait-order) (`Event(manual_reset, initial_state, order)`).
- **Pulse**: Wakes waiting tasks and immediately resets the event (similar to Win32 API).
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

### 9. Semaphore (`sync::Semaphore` / `sync::SemaphoreT<T>`)
A counting signaling primitive used for resource tracking or producer-consumer patterns.
- **Selectable Counter Type**: `sync::SemaphoreT<T>` is a template over an unsigned counter type `T` (`uint8_t`, `uint16_t`, `uint32_t`, `uint64_t`); signed types are rejected at compile time. `sync::Semaphore` is a `typedef` for `SemaphoreT<uint16_t>` (max count `0xFFFF`), so existing code keeps working unchanged. `SemaphoreT<T>::COUNT_MAX` is the maximum value of `T`, and `CounterValueType` exposes the counter type. Note that `uint8_t` does not necessarily reduce the object size because of alignment padding, verify with `sizeof()` on your target.
- **Wide Counters**: A counter wider than a pointer (e.g. `uint64_t` on a 32-bit MCU) is supported: all updates are done under a critical section, and `GetCount()` takes it too, so the value can never be read torn. Counters up to the native word size are read with a single aligned load.
- **Direct Handover**: When semaphore is signaled, kernel immediately transfers the resource to the next waiting task per the [wait order](#wait-order).
- **Wait Order**: `SemaphoreT(initial_count, max_count, order)` selects which waiter receives the token in `Signal()`, see [Wait Order](#wait-order).
- **Bounded Signal**: `TrySignal()` posts without exceeding `max_count`, returning `false` instead of asserting — safe for multiple concurrent signalers where a redundant post should be tolerated rather than treated as a caller error.
- **Per-call Ceiling**: `TrySignal(ceiling)` additionally limits the counter by a caller-supplied ceiling (the effective limit is the smaller of `ceiling` and the `max_count` given at construction). The check and the increment (or hand-off to a waiter) are atomic — equivalent of ThreadX `tx_semaphore_ceiling_put()`.
- **Cancellable Waits**: `WaitEx()` returns the full `EWaitResult` (`WAIT_RESULT_SIGNAL`, `WAIT_RESULT_TIMEOUT`, `WAIT_RESULT_CANCELED`, `WAIT_RESULT_DELETED`, `WAIT_RESULT_FAIL`), letting callers distinguish a timeout from a wait cancelled via `IKernel::CancelTaskWait()`; a non-signal result never consumes a token.
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

### 10. Pipe (`sync::Pipe` / `sync::PipeT<T, Capacity>`)
A thread-safe FIFO communication channel for inter-task data passing, internally synchronized via a critical section and condition variables. Comes in two variants:
- **`sync::Pipe`**: Runtime-sized, operates over a caller-supplied external byte buffer. Parameterized at construction time by element size; all transfers use `memcpy`, so element types do not need to be C++ assignable — ideal for heterogeneous or C-ABI structs.
- **`sync::PipeT<T, Capacity>`**: Compile-time-sized, type-safe, owns its storage internally. Parameterized on a concrete type `T` with a fully typed `T&`-based API; uses direct typed assignment for scalar types and a per-element fallback for non-scalar types.
- **Bulk Operations**: Optimized `ReadBulk`/`WriteBulk` for both variants.
- **Triggered Bulk Read** (`sync::Pipe` only): `ReadBulkTriggered()` blocks until at least a threshold (`trigger`) number of elements are available, then drains up to `max_count` in a single pass — useful for batch processing without a busy-poll loop.
- **Wait Order**: Optional `EWaitOrder` constructor argument (`Pipe`, `PipeT`) applies to waiting readers (pipe empty) and waiting writers (pipe full), see [Wait Order](#wait-order).
- **Blocking semantics**: `Write()` blocks if the pipe is full; `Read()` blocks if the pipe is empty, until the timeout expires.
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

### 11. Message Queue (`sync::MessageQueue` / `sync::MessageQueueT<N, MSG>`)
A fixed-capacity, fixed-message-size FIFO queue for inter-task communication over opaque byte messages.
- **Buffer flexibility**: `MessageQueue` operates over an externally supplied buffer; `MessageQueueT<N, MSG>` owns its storage internally with compile-time capacity and message size.
- **C-ABI friendly**: Message payload is always transferred via `memcpy`, so the message type does not need to be a C++ assignable type.
- **FIFO and priority insertion**: `Put()`/`TryPut()` enqueue at the back of the queue (FIFO order); `PutFront()`/`TryPutFront()` enqueue at the front, making the message the next one `Get()` will return — useful for urgent/priority messages.
- **Non-destructive peek**: `Peek()`/`TryPeek()` copy out the message `Get()` would return next without removing it; `PeekFront()`/`TryPeekFront()` behave identically (the read slot is also where `PutFront()` inserts, so a pending front-inserted message is seen first) and exist for symmetry with `PutFront()`. The `*Ex()` variants (`PutEx()`, `GetEx()`, `PeekEx()`, ...) return the full `EWaitResult`.
- **Wait Order**: Optional `EWaitOrder` constructor argument (`MessageQueue`, `MessageQueueT`) applies to waiting consumers (queue empty) and waiting producers (queue full), see [Wait Order](#wait-order). It does not affect message order in the queue.
- **Blocking semantics**: `Put()`/`PutFront()` block if the queue is full; `Get()`/`Peek()`/`PeekFront()` block if the queue is empty, until the timeout expires.
- **Reset support**: `Reset()` discards all messages and wakes blocked producers.
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

### 12. Event Flags (`sync::EventFlags` / `sync::EventFlagsT<T>`)
A multi-flag synchronization primitive for coordinating multiple independent events within a single object.
- **Selectable Flags Type**: `sync::EventFlagsT<T>` is a template over an unsigned flags word type `T` (`uint8_t`, `uint16_t`, `uint32_t`, `uint64_t`); signed types are rejected at compile time. `sync::EventFlags` is a `typedef` for `EventFlagsT<uint32_t>` (31 usable flags), so existing code keeps working unchanged. `EventFlagsT<T>::FlagsValueType` exposes the flags type, `FLAGS_MAX` is the maximum value of `T` and `FLAGS_MASK` the mask of all usable bits. Note that `uint8_t` does not necessarily reduce the object size because of alignment padding, verify with `sizeof()` on your target.
- **Reserved Error Bit**: The most significant bit of `T` (`ERROR_MASK`: bit 7, 15, 31 or 63) is reserved as the error indicator of the legacy `Wait()`/`Set()`/`Clear()` API and must never be set by the caller, leaving `8 * sizeof(T) - 1` usable flags (7, 15, 31 or 63). The `ERROR_*` sentinels are of type `T`. `options` (`OPT_*`) is always `uint32_t` regardless of `T`.
- **Wide Flags**: A flags word wider than a pointer (e.g. `uint64_t` on a 32-bit MCU) is supported: all updates are done under a critical section, and `Get()` takes it too, so the value can never be read torn. Flags words up to the native word size are read with a single aligned load.
- **OR semantics** (`OPT_WAIT_ANY`): Unblocks when any one of the requested flag bits is set (default).
- **AND semantics** (`OPT_WAIT_ALL`): Unblocks only when all requested flag bits are simultaneously set.
- **Non-destructive read**: `Get()` returns a snapshot of the flags word without consuming any bit.
- **Mask-style clear**: `And(mask)` atomically performs `flags &= mask` (the inverse of `Clear()`, equivalent of ThreadX `tx_event_flags_set(TX_AND)`) and returns the value before masking; it never wakes waiters since it can only remove flags.
- **Rendezvous**: `Sync(ctx, set_flags, wait_flags, timeout, actual_flags)` sets flags and waits for a group of flags atomically (equivalent of FreeRTOS `xEventGroupSync()`). The task which completes the condition clears the group once and releases **all** participants blocked on the same caller-supplied `EventFlags::SyncContext`, so it works as a multi-task barrier; independent groups on one object use separate contexts and `EventFlagsT` itself carries no extra state.
- **Selective clear**: By default matched bits are atomically cleared on a successful `Wait()`; pass `OPT_NO_CLEAR` to suppress this, allowing multiple concurrent waiters to each satisfy on the same `Set()`.
- **Cancellable Waits**: `Wait()` returns `ERROR_CANCELED` (distinct from `ERROR_TIMEOUT`) if the wait was interrupted via `IKernel::CancelTaskWait()` before the requested flag condition was met.
- **Deletion**: if the object is destroyed while a task waits, `Wait()` returns `ERROR_DELETED` (`ERROR_MASK | 0x20`) and `WaitEx()` returns `WAIT_RESULT_DELETED` with `actual_flags` set to `0`; the object must not be accessed afterwards.
- **Status/flags separation**: `WaitEx(flags, options, timeout, actual_flags)` and `TryWaitEx(flags, options, actual_flags)` return a full `EWaitResult` (`WAIT_RESULT_SIGNAL`, `WAIT_RESULT_TIMEOUT`, `WAIT_RESULT_CANCELED`, `WAIT_RESULT_DELETED`, `WAIT_RESULT_FAIL`) and report the entire flags word (taken before auto-clear) via `actual_flags`, so no bit is overloaded as an error indicator (equivalent of ThreadX `tx_event_flags_get()`). Invalid arguments and a blocking wait from an ISR are reported as `WAIT_RESULT_FAIL`.
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

### 13. Reader-Writer Mutex (`sync::RWMutex`)
A synchronization primitive that allows multiple concurrent readers or one exclusive writer.
- **Writer Preference Policy**: Prevents writer starvation by blocking new readers when writers are waiting.
- **Shared Access**: Multiple tasks can acquire `ReadLock()` simultaneously for read-only operations.
- **Exclusive Access**: `Lock()` provides exclusive write access; blocks all other readers and writers.
- **Wait Order**: `RWMutex(EWaitOrder writer_order = ...)` applies to waiting writers only; waiting readers are released together, and writer preference is unchanged. See [Wait Order](#wait-order).
- **Timeout Support**: `TimedReadLock()` and `TimedLock()` with configurable timeouts; the `TimedReadLockEx()` / `TimedLockEx()` variants return the full `EWaitResult`, including `WAIT_RESULT_DELETED` when the lock is destroyed while the task waits (the writer queue is left untouched in that case).
- **RAII Guards**: `ScopedTimedReadMutex` and `ScopedTimedLock` acquire on construction and release automatically on scope exit.
- **Non-Recursive**: Unlike `sync::Mutex`, `sync::UnorderedMutex` and `sync::SpinLock` (but like `sync::FastMutex` and `sync::UnorderedFastMutex`), a task must not call `ReadLock()` or `Lock()` again before releasing it — doing so will deadlock.
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

### 14. Barrier (`sync::Barrier`)
A cyclic rendezvous point that blocks a fixed-size group of tasks until all of them have arrived.
- **Cyclic**: Automatically resets after releasing the group, ready for the next round without re-creation.
- **Generation Tracking**: An internal generation counter distinguishes successive rounds and guards against spurious wakeups.
- **Last-Arriver Signal**: `Wait()` returns `true` for the single task that triggers release of the group, `false` for all others — useful for once-per-round bookkeeping.
- **Cancellable Waits**: `WaitEx()` returns the full `EResult` (`BARRIER_RELEASED`, `BARRIER_LAST_ARRIVAL`, `BARRIER_CANCELED`, `BARRIER_DELETED`, `BARRIER_FAILED`), distinguishing a wait cancelled via `IKernel::CancelTaskWait()` from a normal release, and a wait rejected by the kernel (e.g. the scheduler is locked) as `BARRIER_FAILED`; a cancelled or failed arrival is rolled back so it can't trip the barrier short-handed. `BARRIER_DELETED` means the barrier was destroyed while waiting: nothing is rolled back and the barrier must not be accessed.
- **Wait Order**: Not applicable, all waiting tasks are released together.
- **Introspection**: `GetThreshold()` returns the configured party count.
- **Built on ConditionVariable**: Composed from `sync::ConditionVariable` guarded by a critical section (no internal `sync::Mutex`, so a waiter released by deletion never has to re-lock a destroyed object).
- **Low-Power Aware**: Waiting tasks are suspended by the kernel.

---

## Wait Order

When a primitive wakes a single blocked task (mutex hand-over, or the wake-up in `UnorderedMutex`/`UnorderedFastMutex`, `Signal()`, auto-reset `Set()`, `NotifyOne()`, a producer/consumer on a full/empty pipe or queue), the task is picked by an `EWaitOrder` policy. The wait list is always kept in arrival order (O(1) insertion) and the policy is applied at wake time, so run-time weight changes and priority inheritance of a blocked task are honored.

| `EWaitOrder`                 | Serves first                                                                | Notes                                                   |
|------------------------------|-----------------------------------------------------------------------------|---------------------------------------------------------|
| `WAIT_ORDER_FIFO`            | Longest-waiting task                                                        | Fair, O(1)                                              |
| `WAIT_ORDER_PRIORITY`        | Highest effective task weight (inherited weight included)                   | Needs `WEIGHT_API`, otherwise degenerates to FIFO       |
| `WAIT_ORDER_PRIORITY_PACKED` | Highest priority = high 16 bits of the weight (threshold ignored)           | Preemption-Threshold strategies                         |
| `WAIT_ORDER_DEADLINE`        | Least remaining HRT deadline (EDF)                                          | `KERNEL_HRT` only                                       |
| `WAIT_ORDER_PERIOD`          | Shortest period (Rate-Monotonic)                                            | `KERNEL_HRT` only                                       |
| `WAIT_ORDER_DEADLINE_FIXED`  | Shortest configured deadline (Deadline-Monotonic)                           | `KERNEL_HRT` only                                       |
| `WAIT_ORDER_AUTO` (default)  | Resolved by the kernel at wake time, see Strategy defaults below            | Lazy, safe for statically constructed objects           |

Ties are broken by arrival order. Selection costs O(n) in the number of waiters, except FIFO (O(1)).

- **Per object**: pass an `EWaitOrder` as the last constructor argument, or call `SetWaitOrder()` later (safe at any time). `GetWaitOrder()` returns the configured value (possibly `WAIT_ORDER_AUTO`) and `GetNextWaiter()` the id of the task that would be served next (`TID_NONE` if none), replacing the former `GetFirstWaiterTid()`.
- **Globally**: define `STK_SYNC_WAIT_ORDER_DEFAULT` in `stk_config.h`, e.g. as `stk::WAIT_ORDER_FIFO` to keep arrival order everywhere.
- **Not configurable**: `EventFlagsT` and `Barrier` wake all waiters at once, so the order does not apply. Deletion of a primitive also releases all waiters together, see [Deleting a primitive that has waiters](#deleting-a-primitive-that-has-waiters).
- **Strategy defaults**: each built-in strategy declares what "urgent" means through the optional `WAIT_ORDER_HINT` constant (RR/SWRR: FIFO, FP: priority, PT: packed priority, EDF: deadline, RM: period, DM: fixed deadline). See [`include/strategy/README.md`](../strategy/README.md).

```cpp
stk::sync::Mutex     g_Bus;                                  // WAIT_ORDER_AUTO: follows the scheduling strategy
stk::sync::Mutex     g_Log(stk::WAIT_ORDER_FIFO);            // always fair
stk::sync::Semaphore g_Pool(4, stk::sync::Semaphore::COUNT_MAX, stk::WAIT_ORDER_PRIORITY);
```

> With a priority-based strategy the default is now priority order instead of FIFO. Define `STK_SYNC_WAIT_ORDER_DEFAULT` as `stk::WAIT_ORDER_FIFO` to restore the old behaviour.

---

## Deleting a primitive that has waiters

Destroying a primitive while tasks are blocked on it is supported. Every primitive owns its wait list through `SyncObjectBase`, whose destructor releases **all** waiters with `WAIT_RESULT_DELETED` (the equivalent of `TX_DELETED` in ThreadX) instead of asserting. The release runs inside a critical section and also covers the internal `ConditionVariable` members of composite primitives (`RWMutex`, `Pipe`, `MessageQueue`, `EventFlags`, `Barrier`, `BlockMemoryPool`, `BytePool`).

**Rule for the waiter:** after it observes `WAIT_RESULT_DELETED` it must not touch the destroyed object: no unlock, no retry, no query. The built-in primitives follow this rule internally.

| Primitive                                                    | What the waiter sees                                                                           |
|--------------------------------------------------------------|------------------------------------------------------------------------------------------------|
| `Mutex`, `FastMutex`, `UnorderedMutex`, `UnorderedFastMutex` | `TimedLockEx()` returns `WAIT_RESULT_DELETED`                                                  |
| `RWMutex`                                                    | `TimedLockEx()`, `TimedReadLockEx()` return `WAIT_RESULT_DELETED`                              |
| `Event`, `SemaphoreT`, `ConditionVariable`                   | `WaitEx()` returns `WAIT_RESULT_DELETED` (`Wait()` returns `false`)                            |
| `Pipe`, `MessageQueue`                                       | The `*Ex()` variants return `WAIT_RESULT_DELETED`; `bool` variants return `false`              |
| `EventFlagsT`                                                | `Wait()` returns `ERROR_DELETED`; `WaitEx()` returns `WAIT_RESULT_DELETED`, `actual_flags = 0` |
| `Barrier`                                                    | `WaitEx()` returns `BARRIER_DELETED`                                                           |
| `memory::BlockMemoryPool`, `memory::BytePool`                | `TimedAllocEx()` returns `WAIT_RESULT_DELETED` (`*block = nullptr`); other variants return `nullptr` |

- **Void lock calls panic.** `Mutex::Lock()`, `FastMutex::Lock()`, `UnorderedMutex::Lock()`, `UnorderedFastMutex::Lock()`, `RWMutex::ReadLock()` / `Lock()` cannot report a result, so `WAIT_RESULT_DELETED` there ends in `KERNEL_PANIC_ASSERT`, like any other failed wait. Use `TimedLockEx()` (or the `Scoped*` RAII guards, which expose the result) where the lock may be destroyed under a waiter.
- **Destroying an owned mutex.** Waiters are released, but the owner keeps any priority inherited from them; unlock before destroying if that matters.
- **Destructor assertions.** Idle-state assertions in destructors accept waiters, because a task can only wait on a held lock or an exhausted pool.
- **Order.** Waiters are made ready in wait-list (arrival) order, not by the [wait order](#wait-order), all inside one critical section.
- **Kernel mode.** Requires `KERNEL_SYNC`, as any blocking wait does.
- **TrustZone.** On ARM Cortex-M Non-Secure builds the wait objects live in Secure memory, so `~SyncObjectBase` calls `IKernelService::WakeDeleted()` through a new NSC gateway instead of walking the list.

```cpp
stk::sync::Mutex *m = new stk::sync::Mutex();

// task A
if (m->TimedLockEx(stk::WAIT_INFINITE) == stk::WAIT_RESULT_DELETED)
    return;                       // 'm' is gone: do not unlock or touch it

// task B
delete m;                         // task A wakes with WAIT_RESULT_DELETED
```

---

## ISR Safety

STK primitives follow strict rules for **Interrupt Service Routine (ISR)** contexts to ensure system stability.

The following operations are ISR-safe:
* **sync::Event**: `Set()`, `Pulse()`, `Reset()`, `TryWait()`
* **sync::EventFlags** / **sync::EventFlagsT\<T\>**: `Set()`, `Clear()`, `And()`, `Get()`, `TryWait()`, `Wait(NO_WAIT)`, `TryWaitEx()`, `WaitEx(NO_WAIT)`, `Sync(NO_WAIT)`
* **sync::Semaphore** / **sync::SemaphoreT\<T\>**: `TrySignal()`, `TrySignal(ceiling)`, `Signal()`, `TryWait()`, `Wait(NO_WAIT)`, `WaitEx(NO_WAIT)`, `GetCount()`
* **sync::ConditionVariable**: `NotifyOne()`, `NotifyOne_CS()`, `NotifyAll()`, `NotifyAll_CS()`, `Wait(NO_WAIT)` (the `_CS` variants require the caller to already hold a critical section)
* **sync::Pipe**: `Write(NO_WAIT)`, `WriteBulk(NO_WAIT)`, `TryWrite()`, `TryWriteBulk()`, `Read(NO_WAIT)`, `ReadBulk(NO_WAIT)`, `TryRead()`, `TryReadBulk()`, `ReadBulkTriggered(NO_WAIT)`, `TryReadBulkTriggered()`, `Reset()`
* **sync::MessageQueue**: `Put(NO_WAIT)`, `TryPut()`, `PutFront(NO_WAIT)`, `TryPutFront()`, `Get(NO_WAIT)`, `TryGet()`, `Peek(NO_WAIT)`, `TryPeek()`, `PeekFront(NO_WAIT)`, `TryPeekFront()`, `Reset()`

---

## Examples

* C++: [sync](https://github.com/dmitrykos/stk/tree/main/build/example/sync/example.cpp)
* C: [sync_c](https://github.com/dmitrykos/stk/tree/main/build/example/sync_c/example.c)

### Eclipse projects:
* STM32F407G-DISC1, C++: [sync-stm32f407g-disc1](https://github.com/dmitrykos/stk/tree/main/build/example/project/eclipse/stm/sync-stm32f407g-disc1)
* Raspberry RP2350 ARM Cortex-M (dual or single core cases), C++: [sync-rp2350w](https://github.com/dmitrykos/stk/tree/main/build/example/project/eclipse/rpi/sync-rp2350w)
* Raspberry RP2350 ARM Cortex-M (dual or single core cases), C: [sync_c-rp2350w](https://github.com/dmitrykos/stk/tree/main/build/example/project/eclipse/rpi/sync_c-rp2350w)
* Raspberry RP2350 RISC-V (dual or single core cases), C++: [sync-rp2350w-riscv](https://github.com/dmitrykos/stk/tree/main/build/example/project/eclipse/rpi/sync-rp2350w)

### C++ Usage Demo

```cpp
#include <sync/stk_sync.h>

stk::sync::Mutex      g_Mutex;
stk::sync::Event      g_DataReady(false); // auto-reset
stk::sync::EventFlags g_SensorFlags;
stk::sync::EventFlags::SyncContext g_SensorSync; // rendezvous group state, shared by its participants

static const uint32_t FLAG_GPS = (1U << 0);
static const uint32_t FLAG_IMU = (1U << 1);

void TaskA() {
    g_Mutex.Lock();
    // ... access shared resource ...
    g_Mutex.Unlock();
    
    // signal TaskB
    g_DataReady.Set();
}

void TaskB() {
    // wait up to 1000ms for signaling
    if (g_DataReady.Wait(1000)) {
        // ... process data ...
    }
}

void ISR_GPS() {
    g_SensorFlags.Set(FLAG_GPS); // ISR-safe
}

void ISR_IMU() {
    g_SensorFlags.Set(FLAG_IMU); // ISR-safe
}

void TaskFusion() {
    // block until BOTH GPS and IMU flags are set simultaneously
    uint32_t raised = g_SensorFlags.Wait(FLAG_GPS | FLAG_IMU,
                                         stk::sync::EventFlags::OPT_WAIT_ALL, 5000);
    if (!stk::sync::EventFlags::IsError(raised)) {
        // ... process fused sensor data ...
    }
}

void TaskFusionEx() {
    // same wait, but the status and the flags word are reported separately
    uint32_t actual;
    stk::EWaitResult wr = g_SensorFlags.WaitEx(FLAG_GPS | FLAG_IMU,
                                               stk::sync::EventFlags::OPT_WAIT_ALL, 5000, actual);
    if (wr == stk::WAIT_RESULT_SIGNAL) {
        // 'actual' is the whole flags word taken before the matched bits were cleared
    }
    else if (wr == stk::WAIT_RESULT_TIMEOUT) {
        // ... sensors did not report in time ...
    }
}

void TaskSensorA() {
    // rendezvous: announce arrival (FLAG_GPS) and wait until the other task arrived too (FLAG_IMU)
    uint32_t actual;
    g_SensorFlags.Sync(g_SensorSync, FLAG_GPS, FLAG_GPS | FLAG_IMU, stk::WAIT_INFINITE, actual);
}

void ResetImuOnly() {
    g_SensorFlags.And(~FLAG_IMU); // keep everything except FLAG_IMU (flags &= mask)
}

// 64-bit flags group: up to 63 independent events (bit 63 is reserved)
stk::sync::EventFlagsT<uint64_t> g_Channels;

static const uint64_t CH_40 = (static_cast<uint64_t>(1U) << 40);

void TaskChannels() {
    uint64_t raised = g_Channels.Wait(CH_40, stk::sync::EventFlagsT<uint64_t>::OPT_WAIT_ANY, 1000);
    if (!stk::sync::EventFlagsT<uint64_t>::IsError(raised)) {
        // ... channel 40 fired ...
    }
}
```

### Equivalent C Usage Demo

```c
#include <stk_c.h>

static stk_mutex_mem_t g_MtxMem;
static stk_event_mem_t g_EvtMem;
static stk_mutex_t *g_Mutex;
static stk_event_t *g_DataReady;

void Init() {
    g_Mutex = stk_mutex_create(&g_MtxMem, sizeof(g_MtxMem));
    g_DataReady = stk_event_create(&g_EvtMem, sizeof(g_EvtMem), false); // auto-reset
}

void TaskA(void *arg) {
    stk_mutex_lock(g_Mutex);    
    // ... access shared resource ...    
    stk_mutex_unlock(g_Mutex);
    
    // signal TaskB
    stk_event_set(g_DataReady);
}

void TaskB(void *arg) {
    while (true) {
        // wait up to 1000ms for signaling
        if (stk_event_wait(g_DataReady, 1000)) {
            // ... process data ...
        }
    }
}
```