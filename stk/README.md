# STK Source Tree — Code Organization Manual

**Path:** `stk/`

This document is the code organization reference for [SuperTinyKernel™ RTOS](https://github.com/SuperTinyKernel-RTOS) — a lightweight, high-performance, deterministic C++ RTOS for embedded systems.

It covers the layout and purpose of every header and source file under `stk/`, the dependency order between them, and how to locate the right file for a given task.

---

## Table of Contents

- [Directory Overview](#directory-overview)
- [Top-Level Include Headers](#top-level-include-headers)
  - [stk_defs.h — Compiler & Configuration Foundations](#stk_defsh--compiler--configuration-foundations)
  - [stk_version.h — Version Information](#stk_versionh--version-information)
  - [stk_linked_list.h — Intrusive List](#stk_linked_listh--intrusive-list)
  - [stk_common.h — Core Interfaces & Types](#stk_commonh--core-interfaces--types)
  - [stk_arch.h — Hardware Abstraction Layer](#stk_archh--hardware-abstraction-layer)
  - [stk_helper.h — User-Facing Task Helpers](#stk_helperh--user-facing-task-helpers)
  - [stk.h — Top-Level Single Include](#stkh--top-level-single-include)
  - [Adding and removing tasks at runtime (`KERNEL_DYNAMIC`)](#adding-and-removing-tasks-at-runtime-kernel_dynamic)
  - [Time-slicing (`KERNEL_TIMESLICE`)](#time-slicing-kernel_timeslice)
  - [Wake-up preemption](#wake-up-preemption)
  - [Scheduler lock](#scheduler-lock)
  - [Critical section vs. scheduler lock](#critical-section-vs-scheduler-lock)
- [include/arch — Architecture Back-Ends](#includearch--architecture-back-ends)
  - [stk_arch_common.h — Shared Platform Context](#stk_arch_commonh--shared-platform-context)
  - [ARM Cortex-M Port](#arm-cortex-m-port)
    - [MPU Configuration API](#mpu-configuration-api)
  - [RISC-V Port](#risc-v-port)
    - [PMP Configuration API](#pmp-configuration-api)
  - [x86 Win32 Port (Simulation)](#x86-win32-port-simulation)
- [include/strategy — Scheduling Strategies](#includestrategy--scheduling-strategies)
- [include/sync — Synchronization Primitives](#includesync--synchronization-primitives)
  - [Wait order](#wait-order)
  - [Deleting a primitive that has waiters](#deleting-a-primitive-that-has-waiters)
- [include/memory — Memory Allocation](#includememory--memory-allocation)
- [include/time — Time Utilities](#includetime--time-utilities)
- [src/arch — Architecture Implementations](#srcarch--architecture-implementations)
- [Dependencies](#dependencies)
- [Quick Start](#quick-start)
- [Tickless with your own timer (`STK_EXTERNAL_TICK`)](#tickless-with-your-own-timer-stk_external_tick)
- [Configuration Reference (stk_config.h)](#configuration-reference-stk_configh)

---

## Directory Overview

```
stk/
├── CMakeLists.txt
├── include/
│   ├── stk.h                     ← Top-level user include (start here)
│   ├── stk_arch.h                ← HAL: arch selection, hw:: namespace
│   ├── stk_common.h              ← Core interfaces, types, kernel modes
│   ├── stk_defs.h                ← Compiler macros, config defaults
│   ├── stk_helper.h              ← Task<>, TaskW<>, free-function helpers
│   ├── stk_linked_list.h         ← Intrusive doubly-linked list (internal)
│   ├── stk_version.h             ← Version macros, stk::GetVersion()
│   ├── arch/
│   │   ├── stk_arch_common.h     ← PlatformContext base class
│   │   ├── arm/cortex-m/         ← ARM Cortex-M port header
│   │   ├── risc-v/               ← RISC-V port header
│   │   └── x86/win32/            ← Windows simulation port header
│   ├── memory/
│   │   ├── stk_memory.h                   ← Umbrella: includes all memory headers
│   │   ├── stk_memory_blockpool.h         ← Fixed-size block pool allocator
│   │   ├── stk_memory_bytepool.h          ← Variable-size byte pool allocator
│   │   ├── stk_memory_allocator.h         ← MemoryAllocator hooks (Allocate/Free/GetStats), PoolPtr
│   │   ├── stk_memory_allocator_default.h ← Optional ready-made allocator backed by a BytePool
│   │   └── stk_memory_allocator_malloc.h  ← Optional allocator backed by malloc/free
│   ├── strategy/
│   │   ├── stk_strategy_rrobin.h     ← Round-Robin
│   │   ├── stk_strategy_swrrobin.h   ← Smooth Weighted Round-Robin
│   │   ├── stk_priority_bitmap.h     ← Priority bitmaps (up to 1024 levels) for FP / PT
│   │   ├── stk_strategy_fpriority.h  ← Fixed Priority (up to 1024 levels)
│   │   ├── stk_strategy_pthreshold.h ← Preemption-Threshold (+ time-slicing variant, up to 1024 levels)
│   │   ├── stk_strategy_edf.h        ← Earliest Deadline First
│   │   └── stk_strategy_monotonic.h  ← Rate/Deadline Monotonic
│   ├── sync/
│   │   ├── stk_sync.h                  ← Umbrella: includes all sync headers
│   │   ├── stk_sync_cs.h               ← ScopedCriticalSection
│   │   ├── stk_sync_cv.h               ← ConditionVariable
│   │   ├── stk_sync_mutex.h            ← Mutex (recursive)
│   │   ├── stk_sync_fastmutex.h        ← FastMutex (non-recursive)
│   │   ├── stk_sync_unfairmutex.h      ← UnfairMutex (recursive, release on unlock)
│   │   ├── stk_sync_unfairfastmutex.h  ← UnfairFastMutex (non-recursive, release on unlock)
│   │   ├── stk_sync_spinlock.h         ← SpinLock (recursive)
│   │   ├── stk_sync_rwmutex.h          ← RWMutex (reader-writer)
│   │   ├── stk_sync_semaphore.h        ← SemaphoreT<T> / Semaphore (counting)
│   │   ├── stk_sync_event.h            ← Event (binary, auto/manual reset)
│   │   ├── stk_sync_eventflags.h       ← EventFlagsT<T> / EventFlags (multi-flag, 8/16/32/64-bit)
│   │   ├── stk_sync_pipe.h             ← Pipe (runtime-sized FIFO) / PipeT<T, N> (typed FIFO)
│   │   ├── stk_sync_msgqueue.h         ← MessageQueue / MessageQueueT<N,MSG>
│   │   └── stk_sync_barrier.h          ← Barrier (cyclic rendezvous)
│   └── time/
│       ├── stk_time.h            ← Umbrella: includes all time headers
│       ├── stk_time_util.h       ← PeriodicTrigger + Stopwatch
│       └── stk_time_timer.h      ← TimerHost + Timer (task mode and polled mode)
└── src/
    ├── memory/                   ← Optional allocator implementations (.cpp)
    └── arch/
        ├── arm/cortex-m/         ← ARM Cortex-M implementation (.cpp)
        ├── risc-v/               ← RISC-V implementation (.cpp)
        └── x86/win32/            ← Windows simulation implementation (.cpp)
```

The `include/` tree is the public API. The `src/arch/` tree contains the architecture-specific `.cpp` files that implement the platform back-ends — one file compiled per target, guarded by `#ifdef _STK_ARCH_*`. `src/memory/` holds the optional allocator implementations (`stk_memory_allocator_default.cpp`, `stk_memory_allocator_malloc.cpp`); the bundled `CMakeLists.txt` does not compile them.

---

## Top-Level Include Headers

The seven headers directly inside `include/` form the kernel's foundation layer. They are included in dependency order by `stk.h` (`stk_version.h` is pulled in by `stk_defs.h`).

### stk_defs.h — Compiler & Configuration Foundations

**Included by:** everything (transitively via `stk_common.h`)

This is the lowest-level header. It includes `stk_config.h` first, making all user-supplied configuration visible before any STK definition is processed, then `stk_version.h` (see [below](#stk_versionh--version-information)). It then defines:

- **Compiler portability macros** — `__stk_forceinline`, `__stk_aligned(x)`, `__stk_attr_naked`, `__stk_attr_noreturn`, `__stk_attr_unused`, `__stk_attr_used`, `__stk_attr_noinline`, `__stk_attr_deprecated`, `__stk_weak`, `__stk_constexpr_cpp17` for GCC, Clang/LLVM, IAR, and MSVC.
- **Assertion macros** — `STK_ASSERT(cond)` (debug), `STK_STATIC_ASSERT(cond)`, `STK_STATIC_ASSERT_DESC(cond, msg)`.
- **Feature-flag defaults** — `STK_TICKLESS_IDLE` (0), `STK_TICKLESS_USE_ARM_DWT` (1), `STK_TICKLESS_TICKS_MAX` (1000), `STK_ARCH_CPU_COUNT` (1), `STK_CORE_FREQ_UNIFIED` (1), `STK_SEGGER_SYSVIEW` (no default definition, treated as 0 when undefined), `STK_SYNC_DEBUG_NAMES` (0, or 1 when `STK_SEGGER_SYSVIEW` is enabled), `STK_STRICT_COMPLIANCY` (0), `STK_STACK_GUARD` (1), `STK_TLS` (0), `STK_TLS_PREFER_REGISTER` (arch-dependent: 1 on RISC-V, 0 elsewhere), `STK_MPU` (0), `STK_MPU_STACK_GUARD` (0), `STK_MPU_TASK_REGIONS` (2; one of 2, 4, 6, 8, 12 or 16), `STK_MPU_TASK_REGIONS_NS` (defaults to `STK_MPU_TASK_REGIONS`, TrustZone Non-Secure side), `STK_STACK_NEEDS_TASK_ID` (set to 1 automatically with `STK_SEGGER_SYSVIEW` or `STK_MPU_STACK_GUARD`), `STK_TZ_SECURE` / `STK_TZ_NON_SECURE` (derived TrustZone build flags).
- **Stack constants** — `STK_STACK_SIZE_MIN` (arch-dependent, in `Word` elements: 64 on Cortex-M, 96 with FPU; 128 on Cortex-R/A, 256 with FPU/NEON; 64 on RISC-V RV32E, 256 on RV32I/RV64I, plus the FP register file words when `__riscv_flen` is set), `STK_SLEEP_TRAP_STACK_SIZE`, `STK_STACK_MEMORY_ALIGN`, `STK_STACK_MEMORY_FILLER`.
- **Critical section limit** — `STK_CS_NESTINGS_MAX` (16).
- **Lock-word memory fence** — `__stk_lock_memfence()`: fence for data published to other tasks through a lock word (mutex owner, etc.). A compiler barrier only on a single-core build (`STK_ARCH_CPU_COUNT == 1`), a full hardware fence (`__stk_full_memfence()`) on a multi-core build. Used by `sync::Mutex`, `FastMutex`, `UnfairMutex` and `UnfairFastMutex`.
- **Utility macros** — `STK_NONCOPYABLE_CLASS(TYPE)`, `STK_UNUSED(X)`, `STK_ALLOCATE_COUNT(MODE,FLAG,ONTRUE,ONFALSE)`, `STK_LIKELY(x)`/`STK_UNLIKELY(x)`, `STK_STATIC_ARRAY_SIZE(ARRAY)`, `STK_VIRT_DTOR` (virtual destructor keyword, compiled out when `STK_STRICT_COMPLIANCY=0`), endian index macros `STK_ENDIAN_IDX_HI`/`STK_ENDIAN_IDX_LO`.
- **`stk::Min`/`Max`/`Align`/`AlignPow2`** — constexpr compile-time helpers, plus `stk::CountLeadingZeros()`.

All user configuration belongs in `stk_config.h`, which is picked up automatically by `stk_defs.h`.

---

### `stk_version.h` — Version Information

**Included by:** `stk_defs.h` (available everywhere via `stk.h`)

Single source of truth for the STK version (Semantic Versioning 2.0.0 numbering). `STK_VERSION_MAJOR`, `STK_VERSION_MINOR` and `STK_VERSION_PATCH` (each 0..255) are edited only in this header and are not overridable: defining them elsewhere, e.g. with `-D`, is a compile error. The `STK_VERSION_*` macros work from both C and C++, while `stk::VersionInfo` and `stk::GetVersion()` are C++ only (C code uses `stk_get_version()` from `stk_c.h`).

| Symbol                          | Description                                                                                                              |
|---------------------------------|--------------------------------------------------------------------------------------------------------------------------|
| `STK_VERSION_MAJOR/MINOR/PATCH` | Numeric version parts                                                                                                    |
| `STK_VERSION_PRERELEASE`        | Pre-release tag, e.g. `"-rc1"`; empty for a release. Overridable by the build system                                     |
| `STK_VERSION_STRING`            | Version string literal (numbers are not zero-padded, e.g. `1.8.0`) followed by `STK_VERSION_PRERELEASE` |
| `STK_VERSION_CODE`              | Packed `0x00MMmmpp`, CMSIS-Core style (major in the upper halfword), usable in `#if`. The packing format is stable       |
| `STK_VERSION_ENCODE(M, m, p)`   | Packs a version the same way as `STK_VERSION_CODE`                                                                       |
| `STK_VERSION_AT_LEAST(M, m, p)` | `true` if the STK version is equal to or newer than the given one, usable in `#if`                                       |
| `STK_VERSION_CMSIS_RTOS2`       | CMSIS-RTOS2 `osVersion_t` style: `major*10,000,000 + minor*10,000 + patch` (reported by the CMSIS-RTOS2 wrapper)         |
| `STK_VERSION_REVISION`          | Build metadata: git commit count, `0` if unknown                                                                         |
| `STK_VERSION_GIT_HASH`          | Build metadata: short git hash, with a `-dirty` suffix if tracked files are modified, `"unknown"` if unavailable         |
| `stk::GetVersion()`             | `constexpr` function returning `stk::VersionInfo` (`major`, `minor`, `patch`, `string`, `code`, `revision`, `git_hash`)  |

**Build metadata.** `STK_VERSION_REVISION` and `STK_VERSION_GIT_HASH` do not take part in version ordering. CMake generates them into `stk_revision.h` at build time (`ENABLE_REVISION=ON`, the default; see `build/cmake/GenerateRevision.cmake` and `gen_revision.py`) and defines `STK_REVISION_HEADER` so that `stk_version.h` includes it. Without git, Python or history (source archive, shallow clone, other build systems, `-DENABLE_REVISION=OFF`) they fall back to `0` and `"unknown"`. CI jobs should check out the full history (`fetch-depth: 0` in `actions/checkout`), otherwise the commit count is wrong.

```cpp
#include <stk.h>

#if !STK_VERSION_AT_LEAST(1, 8, 0)
    #error "STK 1.8.0 or newer is required"
#endif

const stk::VersionInfo v = stk::GetVersion(); // v.string, v.code, v.revision, v.git_hash
```

---

### `stk_linked_list.h` — Intrusive List

**Used by:** kernel internals only — scheduler lists, sync object wait queues, strategy task lists.

Provides a generic intrusive doubly-linked circular list in `stk::util`. Objects join a list by inheriting the node type rather than being pointed to by a separately allocated node, eliminating all dynamic allocation from the scheduler's hot paths. Not part of the public API.

---

### `stk_common.h` — Core Interfaces & Types

**Included by:** `stk_helper.h` → `stk.h` (it includes `stk_defs.h` and `stk_linked_list.h`)

Defines every kernel interface, type alias, and enumeration. Key contents:

**Type aliases:**

| Type      | Underlying               | Purpose                                              |
|-----------|--------------------------|------------------------------------------------------|
| `Word`    | `uintptr_t`              | Native CPU word; used for stack, registers, pointers |
| `TId`     | `struct { Word Value; }` | Task/thread identifier (strong type, see note below) |
| `Timeout` | `int32_t`                | Tick-based timeout (`WAIT_INFINITE`, `NO_WAIT`)      |
| `Ticks`   | `int64_t`                | Elapsed tick counter                                 |
| `Time`    | `int64_t`                | Wall-clock-style time value (milliseconds)           |
| `Cycles`  | `uint64_t`               | High-resolution cycle counter                        |
| `Weight`  | `int32_t`                | Scheduling weight/priority value                     |

**`TId` note:** `TId` is a strongly typed, trivially copyable, standard-layout wrapper of a single `Word` (`TId::Value`, raw type `TId::ValueType`), so it is passed and returned in a register exactly like a plain integer but cannot be mixed up with other integers (weights, timeouts, ticks). Construct it explicitly with `TId(raw)`, compare with `==` / `!=`, use `MakeIsrTid()` / `IsIsrTid()` for ISR ids. To share an id between contexts keep a `volatile TId::ValueType` and wrap it on read. Use `TId::ValueType` where a plain integer is required: the C API (`stk_tid_t`) and the Arm TrustZone gateway (`NSC_*`) functions, which must not take or return class types.

**Key constants:** `TID_ISR_N` (upper 20-bit ISR sentinel), `TID_NONE` (0), `WAIT_INFINITE` (`INT32_MAX`), `NO_WAIT` (0), `NO_WEIGHT` (-1), `DEFAULT_WEIGHT` (1), `NO_TIME_SLICE` (0, see [Time-slicing](#time-slicing-kernel_timeslice)).

**Enumerations:**

| Enum             | Values                                                                                                                                                                                                                                                                 |
|------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `EAccessMode`    | `ACCESS_USER`, `ACCESS_PRIVILEGED`, `ACCESS_SECURE` (ARM TrustZone Secure binary)                                                                                                                                                                                      |
| `EKernelMode`    | `KERNEL_STATIC`, `KERNEL_DYNAMIC`, `KERNEL_HRT`, `KERNEL_SYNC`, `KERNEL_TICKLESS`, `KERNEL_TIMESLICE`, `KERNEL_TELEMETRY`                                                                                                                                                                  |
| `EKernelPanicId` | 15 panic codes (`KERNEL_PANIC_NONE` plus 14 fault reasons: spin-lock deadlock, stack corruption, assert, HRT hard fault, CPU exception, CS-nesting overflow, unknown SVC, bad state, bad mode, bad stack type, non-secure access, bad memory region, sync-primitive deadlock, out of memory)                   |
| `EStackType`     | `STACK_USER_TASK`, `STACK_SLEEP_TRAP`, `STACK_EXIT_TRAP`                                                                                                                                                                                                               |
| `ELockResult`    | `LOCK_FAIL_ISR` (-2), `LOCK_FAIL` (-1), `LOCK_WAS_UNLOCKED` (0), `LOCK_WAS_LOCKED` (1) — result of the scheduler lock calls, see [Scheduler lock](#scheduler-lock)                                                                                                                 |
| `EAddResult`     | `ADD_OK`, `ADD_FAIL_POOL_FULL`, `ADD_FAIL_DUPLICATE`, `ADD_FAIL_INVALID` — result of `IKernel::AddTask()` (both the soft real-time and the hard real-time overloads), see [Adding and removing tasks at runtime](#adding-and-removing-tasks-at-runtime-kernel_dynamic) |
| `EConsts`        | `PERIODICITY_MAX` (99 000 µs), `PERIODICITY_DEFAULT` (1 000 µs), `STACK_SIZE_MIN`                                                                                                                                                                                      |
| `EWaitResult`    | Result of `IKernelService::Wait()` and of the timed/`Ex` primitive calls: `WAIT_RESULT_FAIL` (-1, the kernel rejected the wait), `WAIT_RESULT_SIGNAL` (0, woken by the object), `WAIT_RESULT_TIMEOUT` (1), `WAIT_RESULT_CANCELED` (2, `IKernel::CancelTaskWait()`), `WAIT_RESULT_DELETED` (3, the synchronization object was destroyed while the task was blocked on it; the object must not be touched afterwards). See [Deleting a primitive that has waiters](#deleting-a-primitive-that-has-waiters) |
| `EWaitOrder`     | Policy a synchronization object uses to pick which blocked task is served next: `WAIT_ORDER_FIFO` (arrival order), `WAIT_ORDER_PRIORITY` (highest `GetWeight()`), `WAIT_ORDER_DEADLINE` (least `GetHrtRelativeDeadline()`, EDF), `WAIT_ORDER_PRIORITY_PACKED` (high 16 bits of the weight, for Preemption-Threshold), `WAIT_ORDER_PERIOD` (shortest period, Rate-Monotonic), `WAIT_ORDER_DEADLINE_FIXED` (shortest configured deadline, Deadline-Monotonic), `WAIT_ORDER_AUTO` (resolved to `IKernelService::GetDefaultWaitOrder()` when a waiter is selected). The deadline/period orders are `KERNEL_HRT` only. See [Wait order](#wait-order) |

**Interfaces defined here:**

- `ITask` — user task contract (`Run`, `GetStack`, `GetStackSize`, `GetAccessMode`, `GetWeight`, `GetTimeSlice`, `OnDeadlineMissed`, `OnExit`, `GetTraceName`; `GetTimeSlice()` is the per-task time-slice quantum used with `KERNEL_TIMESLICE`, see [Time-slicing](#time-slicing-kernel_timeslice)), plus two optional hardware-isolation hooks: `GetSecureStackMemory()` (ARM TrustZone-only, defaults to `nullptr`) and `GetMpuRegions()` (returns a `const MpuRegionList *` of up to `STK_MPU_TASK_REGIONS - 1` application-defined MPU regions per task — e.g. 1 region in 2-region mode, 3 in 4-region mode, 5 in 6-region mode; `STK_MPU_TASK_REGIONS` may also be 8, 12 or 16 — consulted only when `STK_MPU_STACK_GUARD` is enabled; see [MPU Configuration API](#mpu-configuration-api)).
- `IStackMemory` — stack buffer abstraction.
- `IKernelTask` — kernel-side per-task descriptor (extends `ITask` with scheduling metadata).
- `ITaskSwitchStrategy` — scheduling strategy base, a compile-time interface: all task-related functions are non-virtual member templates parametrized by the task type (`template <class TTask> TTask *GetNext()`, `GetFirst<TTask>()`, `AddTask(TTask *)`, ...). The kernel instantiates them with its final task type, so every per-task call a strategy makes (`GetWeight()`, `IsSleeping()`, ...) is a direct call; code which holds only `IKernelTask` pointers calls them as `strategy->GetNext<IKernelTask>()`. `GetSize()` is the only virtual function (usable through the type-erased `IKernel::GetSwitchStrategy()`, the concrete `Kernel` returns its concrete strategy type). Functions: (`AddTask`, `RemoveTask`, `GetNext`, `GetFirst`, `GetSize`, `OnTaskSleep`, `OnTaskWake`, `IsPreemptedBy` (optional, default `false`: asks whether a just-woken task shall preempt the running one right away, see [Wake-up preemption](#wake-up-preemption)), `OnTaskYield`, `OnTaskTimeSlice`, `OnTaskDeadlineMissed`, `OnTaskWeightChange`); a strategy may also declare the optional `EConfig::WAIT_ORDER_HINT` constant, see [Wait order](#wait-order).
- `IPlatform` — platform driver interface (`Initialize`, `Start`, `Stop`, `InitStack`, `GetTickResolution`, `ForceContextSwitch(id)` (called by the kernel from task context with `hw::CriticalSection` held: the driver pends the switch and it is taken when the critical section is left; the caller may be unprivileged), `ProcessTick` (`ProcessTick(elapsed_ticks)` with `STK_TICKLESS_IDLE`), `ProcessHardFault`, `SetEventOverrider`, `Suspend`, `Resume`, `SetCpuFrequency(core_id, frequency)` (notifies the scheduler of a core's operating frequency for tick/tickless timing accuracy; pass `0xFF` as `core_id` to set the frequency for all cores at once — call it whenever a core's clock speed changes), etc.).
- `IPlatform::IEventOverrider` — optional hook interface for extending the platform driver from user-space, registered via `IPlatform::SetEventOverrider(overrider, non_secure = false)` (the `non_secure` slot is TrustZone-only, for a separate Non-Secure-side overrider). Covers `OnSleep`, `OnHardFault`, `OnException` (per-exception fault reporting), and `OnConfigureMpu()` — returns a `const MpuConfig *` of global/background MPU regions applied underneath every task's own regions (see [MPU Configuration API](#mpu-configuration-api)).
- `IKernel` — kernel control interface (`Initialize`, `AddTask` (two overloads, both returning `EAddResult`: plain, and with HRT periodicity/deadline/start-delay), `RemoveTask`, `ScheduleTaskRemoval`, `SuspendTask`, `ResumeTask`, `CancelTaskWait`, `GetTaskState` (`KERNEL_TELEMETRY`; fills a `TaskStateInfo` with an `ETaskState`), `EnumerateKernelTasks`, `EnumerateTasks`, `EnumerateTasksT<N>`, `Start`, `GetState` (`EKernelState`: `KSTATE_INACTIVE`, `KSTATE_READY`, `KSTATE_RUNNING`, `KSTATE_SUSPENDED`, `KSTATE_LOCKED`), `GetPlatform`, `GetSwitchStrategy`).
- `IKernelService` — runtime service interface available to running tasks (`GetTid`, `GetTicks`, `GetTickResolution`, `Delay`, `Sleep`, `SleepUntil`, `SleepCancel`, `SwitchToNext`, `ExitTask`, `Wait`, `Wake`, `WakeDeleted` (wakes every waiter of a sync object with `WAIT_RESULT_DELETED`; used by `~SyncObjectBase` on TrustZone Non-Secure builds), `Suspend`, `Resume`, `InheritWeight`, `RestoreWeight`, `SetWeight`, `GetWeight` (effective run-time weight of a task: the inherited one while boosted by priority inheritance, otherwise the base weight), `GetDefaultWaitOrder` (the concrete `EWaitOrder` that suits the kernel mode and strategy, never `WAIT_ORDER_AUTO`), `SetTimeSlice`, `LockScheduler`, `UnlockScheduler`, `RestoreSchedulerLock`, plus the `ScopedSchedulerLock` RAII guard, see [Scheduler lock](#scheduler-lock)).
- `ISyncObject`, `IWaitObject`, `IMutex`, `ITraceable` — synchronization building blocks. `ISyncObject` gained `GetWaitOrder()` (the configured `EWaitOrder`), `GetNextWaiter()` (id of the task `WakeOne()` would serve next, replaces `GetFirstWaiterTid()`) and the static `FindNextWaiter(wlist, order)`; `ISyncObject::WakeOne(wlist, order = WAIT_ORDER_FIFO)` takes the policy as an optional argument. `IWaitObject` gained `GetKernelTask()`, used to read the current weight/deadline of a waiter. The wait list itself is always kept in arrival order (O(1) insertion); the policy is applied when a waiter is selected (O(1) for FIFO, O(n) otherwise), so run-time weight changes and priority inheritance of blocked tasks are honored. `IKernelTask::GetHrtRelativeDeadline()` is now valid for a task blocked in a sync-object wait (the budget left when the wait began). See [Wait order](#wait-order). `IWaitObject` also gained `WakeDeleted()` (pure virtual, releases the waiter with `WAIT_RESULT_DELETED`, state `STATE_DELETED`) and `ISyncObject` the static `DeleteAll(wlist)` that applies it to every entry of a wait list; a user-defined `IWaitObject` must implement `WakeDeleted()` and a user-defined `IKernelService` must implement `WakeDeleted(ISyncObject *)`. See [Deleting a primitive that has waiters](#deleting-a-primitive-that-has-waiters).
- `StackMemoryDef<N>` — stack memory array type helper.

---

### `stk_arch.h` — Hardware Abstraction Layer

**Included by:** `stk_helper.h`

This header performs two jobs. First, it selects exactly one architecture back-end header based on the active `_STK_ARCH_*` macro and sets `_STK_ARCH_DEFINED`:

| Macro                    | Back-end included                           |
|--------------------------|---------------------------------------------|
| `_STK_ARCH_ARM_CORTEX_M` | `arch/arm/cortex-m/stk_arch_arm-cortex-m.h` |
| `_STK_ARCH_RISC_V`       | `arch/risc-v/stk_arch_risc-v.h`             |
| `_STK_ARCH_X86_WIN32`    | `arch/x86/win32/stk_arch_x86-win32.h`       |

Second, it declares and implements the portable `stk::hw` namespace used throughout the kernel:

| Symbol                                         | Description                                                   |
|------------------------------------------------|---------------------------------------------------------------|
| `hw::PtrToWord<T>(ptr)`                        | Cast pointer to `Word` (register-width integer)               |
| `hw::WordToPtr<T>(word)`                       | Cast `Word` back to typed pointer                             |
| `hw::IsInsideISR()`                            | Returns `true` when called from interrupt context             |
| `hw::IsPrivilegedContext()`                    | Returns `true` when called from a Privileged CPU context      |
| `hw::GetCallerContext()`                       | ISR-safe snapshot of the caller's `SP` and active exception id `EXC` (`0` in thread context) as `hw::CallerContext` |
| `hw::GetTls()` / `hw::SetTls(word)`            | Read/write raw thread-local storage register                  |
| `hw::GetTlsPtr<T>()` / `hw::SetTlsPtr<T>(ptr)` | Type-safe TLS wrappers                                        |
| `hw::CriticalSection::Enter/Exit`              | Nestable interrupt-disable critical section                   |
| `hw::CriticalSection::ScopedLock`              | RAII wrapper for `CriticalSection`                            |
| `hw::SpinLock::Lock/Unlock/TryLock/IsLocked`   | Hardware atomic spinlock (SMP); `IsLocked()` is a non-synchronizing snapshot, not for use as an acquisition check |
| `hw::HiResClock` (constructor)                 | Instance-based clock (time origin is architecture-specific, see below) |
| `hw::HiResClock::GetCycles()`                  | 64-bit counter value (CPU cycles on ARM, see below)           |
| `hw::HiResClock::GetFrequency()`               | Counter frequency in Hz                                       |
| `hw::HiResClock::GetTimeUs()`                  | Elapsed microseconds                                          |
| `hw::ReadVolatile64<T>(addr)`                  | Lock-free 64-bit volatile read (hi-lo retry on 32-bit)        |
| `hw::WriteVolatile64<T>(addr, val)`            | Lock-free 64-bit volatile write (hi before lo)                |
| `STK_KERNEL_PANIC(id)`                         | Trigger hardware breakpoint then call `STK_PANIC_HANDLER(id)` |

`hw::HiResClock` is instance-based: each caller (task, ISR) owns its own instance, so there is no shared driver state and no critical section is needed. The time origin is architecture-specific: only on ARM Cortex-M3+ does it start at construction, the other back-ends are stateless (Cortex-M0/M0+: kernel start; RISC-V: `mtime`/`mcycle` origin; x86-Win32: first use), so measure intervals as the difference of two readings. An instance is not re-entrant (do not share one between contexts), requires a Privileged/Secure context, and on Cortex-M3+ must be polled at least once per 2^32 CPU cycles to catch a wrap of the 32-bit DWT counter. The C binding exposes it as `stk_hires_clock_t` (see the C interface README).

---

### `stk_helper.h` — User-Facing Task Helpers

**Included by:** `stk.h`

Provides the concrete building blocks that application code uses directly:

**`Task<StackSize, AccessMode>`** — The standard base class for user tasks. Owns its stack memory array (16-byte aligned). Provides default no-op `OnDeadlineMissed`, `OnExit`, `GetWeight` (returns 1), `GetId` (returns `this` address), `GetTraceName` (returns `nullptr`). Override `Run()` (pure virtual from `ITask`) to implement task logic.

```cpp
template <stk::EAccessMode Mode>
class MyTask : public stk::Task<256, Mode>
{
    void Run() override
    {
        while (true) { /* work */ }
    }
};
```

**`TaskW<Weight, StackSize, AccessMode>`** — Variant of `Task` with a compile-time scheduling weight for use with `sched::SwitchStrategySWRR`. Incompatible with `KERNEL_HRT`.

**`ScopedSchedulerLock`** — RAII guard for the [scheduler lock](#scheduler-lock) (`typedef IKernelService::ScopedSchedulerLock ScopedSchedulerLock` in `stk::`): locks on construction and restores the state that was in effect before on destruction, so guards nest safely.

**`StackMemoryWrapper<StackSize>`** — Adapter that wraps an externally-owned stack array (e.g. placed in a specific linker section) as an `IStackMemory` for passing to the kernel.

**`SyncObjectBase`** — Default, storage-owning base implementation of `ISyncObject` used by all built-in `stk::sync` primitives (`Mutex`, `FastMutex`, `UnfairMutex`, `UnfairFastMutex`, `Event`, `Semaphore`, `ConditionVariable`, ...). Owns the intrusive wait list and provides the standard add/remove/wake bookkeeping; a synchronization object with a different storage strategy (e.g. a cross-domain TrustZone wrapper) may implement `ISyncObject` directly instead. The constructor takes an `EWaitOrder` (default `STK_SYNC_WAIT_ORDER_DEFAULT`) and `SetWaitOrder(order)` changes it at any time (the wait list is never pre-sorted, so this is always safe); `GetWaitOrder()` returns the configured value, which may still be `WAIT_ORDER_AUTO`. The destructor releases every task still blocked on the object with `WAIT_RESULT_DELETED` (inside a critical section), so destroying a primitive that has waiters is defined behaviour; see [Deleting a primitive that has waiters](#deleting-a-primitive-that-has-waiters).

**Free functions** (all delegate to `IKernelService::GetInstance()`):

| Function                             | ISR-safe | Description                                                                                               |
|--------------------------------------|:--------:|-----------------------------------------------------------------------------------------------------------|
| `GetTid()`                           |   Yes    | Task identifier of the calling task                                                                       |
| `GetTicks()`                         |   Yes    | Ticks elapsed since kernel start                                                                          |
| `GetTickResolution()`                |   Yes    | Microseconds per tick                                                                                     |
| `GetTicksFromMs(ms)`                 |   Yes    | Convert ms → ticks (queries resolution)                                                                   |
| `GetTicksFromMs(ms, res)`            |   Yes    | Convert ms → ticks (explicit resolution)                                                                  |
| `GetMsFromTicks(ticks, res)`         |   Yes    | Convert ticks → ms                                                                                        |
| `GetTimeNowMs()`                     |   Yes    | Milliseconds since kernel start                                                                           |
| `Sleep(ticks)`                       |    No    | Suspend calling task for N ticks                                                                          |
| `SleepMs(ms)`                        |    No    | Suspend calling task for N milliseconds                                                                   |
| `SleepUntil(timestamp)`              |    No    | Suspend until absolute tick timestamp                                                                     |
| `SleepCancel(task_id)`               |   Yes    | Cancel a task's pending sleep                                                                             |
| `Yield()`                            |    No    | Cooperatively yield to the next task                                                                      |
| `ExitTask()`                         |    No    | Terminate the calling task (`KERNEL_DYNAMIC` only), does not return                                       |
| `SetTimeSlice(tid, ticks)`           |    No    | Change a task's time-slice quantum (`KERNEL_TIMESLICE` only); returns the previous quantum                |
| `SetTimeSlice(ticks)`                |    No    | Same for the calling task                                                                                 |
| `GetTicksFromMsClampedToTimeout(ms)` |   Yes    | Convert ms → ticks (queries resolution), clamped to `Timeout` (`WAIT_INFINITE`)                          |
| `GetWeight(tid)`                     |   Yes    | Effective weight of a task: inherited while boosted by priority inheritance, otherwise the base weight (`DEFAULT_WEIGHT` without `WEIGHT_API`). Snapshot |
| `GetWeight()`                        |    No    | Same for the calling task (ISR-unsafe)                                                                    |
| `GetDefaultWaitOrder()`              |   Yes    | Concrete `EWaitOrder` recommended for the kernel mode and strategy, never `WAIT_ORDER_AUTO`. Needs a running kernel: do not call from a constructor of a static object, pass `WAIT_ORDER_AUTO` instead, see [Wait order](#wait-order) |
| `SetWeight(tid, weight)`             |    No    | Change a task's base weight (needs `WEIGHT_API` + `RUNTIME_WEIGHT_API`); returns the previous weight |
| `SetWeight(weight)`                  |    No    | Same for the calling task (ISR-unsafe)                                                                    |
| `LockScheduler()`                    |    No    | Disable task switching, returns the previous state (`ELockResult`), see [Scheduler lock](#scheduler-lock) |
| `UnlockScheduler()`                  |    No    | Re-enable task switching, returns the previous state (`ELockResult`)                                      |
| `RestoreSchedulerLock(locked)`       |    No    | Set the lock to a state saved earlier (nesting), returns the new state (`ELockResult`)                    |
| `Delay(ticks)`                       |    No    | Busy-wait for N ticks (spins, no sleep)                                                                   |
| `DelayMs(ms)`                        |    No    | Busy-wait for N milliseconds                                                                              |

---

### `stk.h` — Top-Level Single Include

**This is the only header most application code needs to include.**

It pulls in `stk_helper.h` and all the built-in strategy headers, then defines the `Kernel` class template.

**`Kernel<TMode, TSize, TStrategy, TPlatform>`:**

| Parameter   | Description                                                |
|-------------|------------------------------------------------------------|
| `TMode`     | Bitmask of `EKernelMode` flags (see table below)           |
| `TSize`     | Maximum concurrent tasks (must be > 0)                     |
| `TStrategy` | Scheduling strategy class (e.g. `sched::SwitchStrategyRR`) |
| `TPlatform` | Platform driver class (e.g. `PlatformDefault`)             |

**`TMode` flag combinations:**

| Flag              | Meaning                                                                                                                                                                                                                      |
|-------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `KERNEL_STATIC`   | Task list fixed before `Start()`; tasks cannot exit                                                                                                                                                                          |
| `KERNEL_DYNAMIC`  | Tasks may be added (also from an ISR) or removed at runtime; exit is allowed                                                                                                                                                 |
| `KERNEL_HRT`      | Hard Real-Time mode — tasks have deadlines and periods. Must combine with `KERNEL_STATIC` or `KERNEL_DYNAMIC`. Incompatible with `KERNEL_TICKLESS` and weighted strategies                                                   |
| `KERNEL_SYNC`     | Enables `sync::` primitives (Mutex, Event, Semaphore, etc.)                                                                                                                                                                  |
| `KERNEL_TICKLESS` | Low-power tickless idle. Requires `STK_TICKLESS_IDLE=1` in `stk_config.h`. Incompatible with `KERNEL_HRT`                                                                                                                    |
| `KERNEL_TELEMETRY`| Introspection for diagnostics: enables `IKernel::GetTaskState()` (compiled out and reports failure without it). Combines with any other mode                                                                                 |
| `KERNEL_TIMESLICE`| Per-task time-slicing: a running task is rotated behind its same-priority peers when its quantum expires. Requires a strategy with `TIMESLICE_API = 1` (e.g. `sched::SwitchStrategyPT32_TS`). Incompatible with `KERNEL_HRT` |

`KERNEL_STATIC` and `KERNEL_DYNAMIC` are mutually exclusive. All illegal combinations are caught at compile time by `STK_STATIC_ASSERT`.

**Typical usage:**

```cpp
#include <stk.h>

// Define tasks
class Task1 : public stk::Task<512, stk::ACCESS_USER>
{
    void Run() override { while (true) { stk::SleepMs(100); } }
};

// Instantiate kernel with Round-Robin, 3 tasks, default platform
static stk::Kernel<stk::KERNEL_STATIC | stk::KERNEL_SYNC,
                   3,
                   stk::sched::SwitchStrategyRR,
                   stk::PlatformDefault> kernel;

static Task1 task1, task2, task3;

int main()
{
    kernel.Initialize();
    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);
    kernel.Start(); // never returns
}
```

---

### Adding and removing tasks at runtime (`KERNEL_DYNAMIC`)

`IKernel::AddTask(ITask *)` (and the HRT overload `AddTask(task, periodicity, deadline, start_delay)`, see below) returns an `EAddResult`. The task is added **immediately**, inside a critical section: no request is deferred to the tick, the caller does not yield or wait, and the task is scheduled from the next tick. It can be called before `Start()`, from a task, and from an ISR.

| `EAddResult`         | Meaning                                                                                                                                                                            |
|----------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `ADD_OK`             | The task was added                                                                                                                                                                 |
| `ADD_FAIL_POOL_FULL` | No free kernel slot (`TSize` reached). Retry once a task has exited                                                                                                                |
| `ADD_FAIL_DUPLICATE` | The task or its stack is already added, or the task is still being removed. Application design error                                                                               |
| `ADD_FAIL_INVALID`   | `nullptr` task, kernel not initialized, `KERNEL_HRT` (plain overload), `KERNEL_STATIC` after `Start()`, or (HRT overload) invalid timing parameters or a call outside `KERNEL_HRT` |

- **Error handling depends on the mode** (same for both overloads). `KERNEL_DYNAMIC` only *returns* a failure and never asserts: the caller must check the result, otherwise the task is silently not added. `KERNEL_STATIC` asserts on a failure (a design error), in a release build the failure is only returned and the task is not added. The kernel is not changed by a failed call, and the task and stack collision check always runs, also in a release build.
- **ISR callers:** the whole add (stack initialization, MPU setup and the `ITask` getters) runs with interrupts masked, so use a modest stack and a low-priority ISR. On Cortex-M the ISR priority must be numerically above `STK_CORTEX_M_SVCALL_ISR_PRIORITY`. With `KERNEL_TICKLESS`, a task added from an ISR while every task sleeps starts when the already armed timer fires, not on the next tick. Kernels are assumed to be per-core.
- **HRT:** `EAddResult AddTask(task, periodicity, deadline, start_delay)` must be called before `Start()`; adding an HRT task at runtime is not supported, not even from an ISR or in `KERNEL_DYNAMIC`, because the HRT schedule is built from the complete task set and is not recomputed at runtime. Periodicity and deadline must be > 0 and < `INT32_MAX`, start delay must be >= 0. `ADD_FAIL_INVALID` is returned for a `nullptr` task, an uninitialized or already started kernel, invalid timing parameters, or a call outside `KERNEL_HRT` (use the plain overload there instead); the kernel is not changed by a failed call. The plain `AddTask(ITask *)` is rejected in `KERNEL_HRT` (`ADD_FAIL_INVALID`), so a component which registers its own tasks, such as `time::TimerHost` in task mode, must be used in its task-less polled mode there (see [`include/time`](#includetime--time-utilities)).

```cpp
const stk::EAddResult res = kernel.AddTask(&worker);
if (res == stk::ADD_FAIL_POOL_FULL)
{
    // no free slot: retry later
}
```

**Leaving and restarting.** A task ends by returning from `Run()`, by calling `stk::ExitTask()` (`IKernelService::ExitTask()`: can be called from a nested call, does not return, local objects are not unwound) or when another context calls `IKernel::ScheduleTaskRemoval()`. The kernel completes the removal on the next tick: `ITask::OnExit()` is called and the slot is freed in one atomic step. Once `OnExit()` has been observed, the kernel no longer references the `ITask`, its stack or its slot, so they can be released or reused, and **the same task object can be added again** with `AddTask()` (a restart). Until then `AddTask()` of that task returns `ADD_FAIL_DUPLICATE`.

---

### Time-slicing (`KERNEL_TIMESLICE`)

Optional ThreadX-style time-slicing with a per-task quantum, enabled by the `KERNEL_TIMESLICE` mode flag together with a strategy that reports `TIMESLICE_API = 1` (currently the `_TS` variants of Preemption-Threshold: `sched::SwitchStrategyPT32_TS`, `sched::SwitchStrategyPT64_TS` or `sched::SwitchStrategyPreemptionThreshold<N, true>` with up to 1024 levels, see [`include/strategy/README.md`](include/strategy/README.md)). Without the flag there is no per-task accounting and no extra memory per task.

| API                                                     | Where           | Description                                                                                                                                                                                                                    |
|---------------------------------------------------------|-----------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `ITask::GetTimeSlice()`                                 | task            | Quantum in ticks; `NO_TIME_SLICE` (default) = run until the task blocks, yields or is preempted. Read once in `AddTask()`                                                                                                      |
| `IKernelService::SetTimeSlice(tid, ticks)`              | run-time        | Change the quantum of a task and reload its slice; returns the previous quantum (pass it back to restore). `NO_TIME_SLICE` disables slicing for the task                                                                       |
| `stk::SetTimeSlice(tid, ticks)` / `SetTimeSlice(ticks)` | `stk_helper.h`  | Free-function wrappers (the one-argument form applies to the calling task, ISR-unsafe)                                                                                                                                         |
| `ITaskSwitchStrategy::OnTaskTimeSlice(task)`            | strategy        | Called from the tick handler when the quantum of the running task expires; the strategy rotates to a same-priority peer and returns `true`, or returns `false` (no peer, task held by a preemption-threshold, or not runnable) |
| `ITaskSwitchStrategy::EConfig::TIMESLICE_API`           | strategy        | `1` if `GetNext()` is *sticky* (does not rotate same-priority peers by itself) and `OnTaskTimeSlice()` rotates them                                                                                                            |

**How it works:**

- On every tick the kernel charges the running task (`left -= elapsed ticks`, tickless-aware). When `left` reaches 0 the slice is reloaded and the strategy is asked to rotate via `OnTaskTimeSlice()`. If the strategy declines, the task simply keeps running with a fresh slice.
- The slice is reloaded when the task goes to sleep (`Sleep`, wait on a sync object, suspend) or yields, so its next run starts with a full quantum.
- Time-slicing only affects tasks of the same priority level; it never hands the CPU to a lower priority task.
- `SetTimeSlice()` takes the kernel critical section internally and may be called from task context; the kernel must be built with `KERNEL_TIMESLICE`, otherwise it asserts.
- Compile-time checks: `TIMESLICE_HRT_CONFLICT` (not combinable with `KERNEL_HRT`) and `TIMESLICE_STRATEGY_UNSUPPORTED` (strategy must have `TIMESLICE_API = 1`).

```cpp
class Worker : public stk::Task<256, stk::ACCESS_USER>
{
    stk::Timeout GetTimeSlice() const override { return 10; } // 10 ticks
    stk::Weight  GetWeight()    const override { return stk::sched::SwitchStrategyPT32_TS::MakeWeight(5, 5); }

    void Run() override { while (true) { /* work */ } }
};

static stk::Kernel<stk::KERNEL_STATIC | stk::KERNEL_TIMESLICE, 3,
                   stk::sched::SwitchStrategyPT32_TS, stk::PlatformDefault> kernel;

// later, from a task:
const stk::Timeout prev = stk::SetTimeSlice(20); // calling task: 20 ticks from now on
stk::SetTimeSlice(prev);                         // restore
```

---

### Wake-up preemption

When a task signals a `stk::sync` object (or calls `IKernelService::Wake()`) and thereby makes a higher-priority task runnable, the woken task takes the CPU as soon as the signaling task leaves its outermost critical section, **not on the next tick**.

| Step | Component                                    | Role                                                                                                                                                  |
|------|----------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------------|
| 1    | `ITaskSwitchStrategy::IsPreemptedBy(running, woken)` | Strategy decision, called after `OnTaskWake()`; must not change the strategy state. Default `false`.                                      |
| 2    | `Kernel::PreemptCurrent()`                   | Called once per `Wake()` after all waiters are runnable (several wake-ups in one critical section pend a single switch).                              |
| 3    | `IPlatform::ForceContextSwitch(id)`          | Driver pends the switch; it is taken when the outermost `hw::CriticalSection` is left, so the sync object finishes its state update first (e.g. mutex ownership hand-over). |

| Strategy                                                  | The woken task preempts the running one if                       |
|-----------------------------------------------------------|------------------------------------------------------------------|
| `SwitchStrategyFixedPriority` (`FP32`, `FP64`, `<N>`)     | its priority is strictly higher                                  |
| `SwitchStrategyPreemptionThreshold` (`PT32`, `PT64`, `_TS`) | its priority is above the **threshold** of the running task      |
| all other strategies                                      | never (default), the switch happens on the next tick             |

- Nothing is switched while the [scheduler lock](#scheduler-lock) is held, and a lower-priority waiter never preempts.
- A task woken on **another core** is not preempted from here: that core's own tick switches to it.
- A task that signals and then blocks inside the same critical section is switched out correctly although a switch is already pending.
- A custom strategy opts in by overriding `IsPreemptedBy()`.
- Tests: [`test/preempt`](../test/preempt/README.md).

---

### Scheduler lock

Disables task switching while ticks, sleep timers, timeouts and ISRs keep running (the equivalent of CMSIS-RTOS2 `osKernelLock()` / `osKernelUnlock()` / `osKernelRestoreLock()`). While locked, `IKernel::GetState()` reports `KSTATE_LOCKED`. It is a soft critical section among tasks only: it does **not** protect data shared with ISRs (use `ScopedCriticalSection` for that).

| API                                                                                  | Description                                                                            |
|--------------------------------------------------------------------------------------|----------------------------------------------------------------------------------------|
| `IKernelService::LockScheduler()` / `stk::LockScheduler()`                           | Lock; returns `LOCK_WAS_UNLOCKED` / `LOCK_WAS_LOCKED`                                  |
| `IKernelService::UnlockScheduler()` / `stk::UnlockScheduler()`                       | Unlock; returns the previous state                                                     |
| `IKernelService::RestoreSchedulerLock(locked)` / `stk::RestoreSchedulerLock(locked)` | Set the lock to a saved state; returns the **new** state                               |
| `stk::ScopedSchedulerLock`                                                           | RAII guard, restores the previous state on destruction                                 |

**Rules:**

- **Not nested.** The lock is binary. To nest, save the value returned by `LockScheduler()` and pass `(prev == LOCK_WAS_LOCKED)` to `RestoreSchedulerLock()`; `ScopedSchedulerLock` does this for you.
- **Failure results.** `LOCK_FAIL_ISR` when called from an ISR; `LOCK_FAIL` in `KERNEL_HRT` mode and when the kernel is not running (not started, or suspended).
- **The holder must keep the CPU.** While locked, `Sleep()`, `SleepUntil()`, `Yield()`, `Wait()` and suspending the calling task must not be called: they `STK_ASSERT` in debug builds and are no-ops in release builds (`SleepUntil()` returns `false`, `Wait()` returns `WAIT_RESULT_FAIL`, `SuspendTask()` returns `SUSPEND_FAIL`). `Delay()` and suspending *another* task are allowed.
- **Exit.** A task exit (`ExitTask()` or returning from `Run()`) cannot be refused: it asserts in debug builds; in release builds the task exits and the lock is released when it leaves the CPU, so it never passes on to another task.
- **`stk::sync` primitives.** Only non-blocking use is valid: `NO_WAIT` / `Try*()` variants and acquisitions that succeed immediately. A call that would have to block asserts in debug builds; in release builds the timed / `bool` / `EWaitResult` variants return `WAIT_RESULT_FAIL`, while the void `Lock()` / `ReadLock()` of `Mutex`, `FastMutex`, `UnfairMutex`, `UnfairFastMutex` and `RWMutex` panic with `KERNEL_PANIC_ASSERT` (a contended lock under a scheduler lock is a deadlock). `sync::Barrier::WaitEx()` returns `BARRIER_FAILED`.
- **Time-slicing continues.** With `KERNEL_TIMESLICE` the running task is still charged while locked; rotation of an expired slice is deferred until unlock.
- **Wake-up preemption.** Do not call `LockScheduler()` inside a critical section after a sync object was signaled there and the woken task preempts the caller (see [Wake-up preemption](#wake-up-preemption)): the switch is already pended and would give the lock to the task switched in. Asserts in debug builds.
- **Unlock latency.** A switch that became due while locked happens on the next tick after unlock.
- **Tickless.** `IKernelService::Suspend()` (tickless idle) drops the lock; the state becomes `KSTATE_SUSPENDED`.
- **`time::TimerHost`.** Commands are still accepted, but the `*Sync()` calls cannot wait and behave as in an ISR (`RES_QUEUED`); handlers and the tick task run after unlock.

```cpp
// RAII: nests and restores the previous state
{
    const stk::ScopedSchedulerLock lock;
    // ... touch state shared among tasks (not ISRs) without being preempted ...
}

// manual, nesting-safe
const stk::ELockResult prev = stk::LockScheduler();
// ... short, non-blocking work ...
stk::RestoreSchedulerLock(prev == stk::LOCK_WAS_LOCKED);
```

The CMSIS-RTOS2 wrapper maps `osKernelLock()` / `osKernelUnlock()` / `osKernelRestoreLock()` onto these calls and reports `KSTATE_LOCKED` as `osKernelLocked`.

---

### Critical section vs. scheduler lock

STK offers two different ways to protect shared data. They are **not interchangeable**: they protect against different things and have a very different cost.

|                                   | `sync::ScopedCriticalSection` / `hw::CriticalSection`                                            | `stk::ScopedSchedulerLock`                                                              |
|-----------------------------------|--------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------|
| **Level**                         | Hardware: masks interrupts on the calling core (and, on SMP, takes a global cross-core spinlock) | Kernel: disables task switching only                                                    |
| **ISRs**                          | Blocked for the whole duration                                                                   | Keep running (no ISR latency added)                                                     |
| **Other tasks on this core**      | Cannot run (no interrupt, no tick, no switch)                                                    | Cannot run (no task switch)                                                             |
| **Other CPU cores**               | Excluded (cross-core spinlock)                                                                   | **Not excluded**: it is a per-kernel (per-core) lock                                    |
| **Ticks, sleep timers, timeouts** | Delayed while interrupts are masked                                                              | Keep advancing                                                                          |
| **Jitter / latency**              | Adds interrupt latency for every cycle spent inside; can cause missed deadlines                  | None on ISRs; a task switch due while locked is performed on the next tick after unlock |
| **Callable from an ISR**          | Yes                                                                                              | No (`LOCK_FAIL_ISR`)                                                                    |
| **Nesting**                       | Yes (counted)                                                                                    | Binary; nest with the returned state / `ScopedSchedulerLock`                            |
| **Available in `KERNEL_HRT`**     | Yes                                                                                              | No (`LOCK_FAIL`)                                                                        |
| **Cost**                          | Very short sections only                                                                         | Cheap; the section may be longer, but must stay non-blocking (see the rules above)      |

> **WARNING: use `sync::ScopedCriticalSection` / `hw::CriticalSection` whenever the shared data is read or modified by an ISR, or is shared between multiple CPU cores.** `ScopedSchedulerLock` does **not** stop interrupts, so an ISR can run in the middle of your update and observe or corrupt a half-written state; and it does not stop tasks running on another core. Only a critical section protects against both.

**Rule of thumb**

- Data shared between **tasks on the same core only** (no ISR ever touches it): use the lightweight `stk::ScopedSchedulerLock`. It does not interfere with ISRs and therefore does not add interrupt latency or jitter, which a critical section would.
- Data touched by an **ISR**, or shared across **cores** (`STK_ARCH_CPU_COUNT > 1`): use `sync::ScopedCriticalSection` (or `hw::CriticalSection::ScopedLock`) and keep the section as short as possible.
- `KERNEL_HRT` kernels, or code that may run before the kernel is started or while it is suspended: the scheduler lock is unavailable (the call fails and the guard then gives **no protection**, the failure is not reported by `ScopedSchedulerLock`), use a critical section.
- Need to sleep, wait or take a contended lock inside the protected region? The scheduler lock forbids blocking (see the rules above) and a critical section must stay very short. Use a `sync::Mutex` (or another `stk::sync` primitive) instead.
- `hw::SpinLock` is a bare cross-core lock without interrupt masking, it is not a substitute for either of the two.

```cpp
#include <stk.h>

// shared between the ISR and a task: a critical section is required
static volatile uint32_t g_RxCount;

void UART_IRQHandler()
{
    ++g_RxCount; // ISR side
}

uint32_t TakeRxCount()
{
    const stk::sync::ScopedCriticalSection cs; // masks the UART ISR: read-and-clear must be atomic
    const uint32_t n = g_RxCount;
    g_RxCount = 0U;
    return n;
}

// shared between tasks of one core only: the lightweight scheduler lock is enough
static Node g_List; // never touched by an ISR

void AddNode(Node *n)
{
    const stk::ScopedSchedulerLock lock; // ISRs keep running, no added jitter
    g_List.Append(n);
}
```

---

## `include/arch` — Architecture Back-Ends

### `stk_arch_common.h` — Shared Platform Context

Defines `PlatformContext` — the base class inherited by every concrete platform class. Contains the fields shared by all platforms: `m_handler` (kernel event handler), `m_service` (kernel service), `m_stack_idle`, `m_stack_active`, `m_tick_resolution`. Also defines the `GetContext()` macro (SMP-indexed per-CPU context access) and `ConvertTimeUsToClockCycles()`.

---

### ARM Cortex-M Port

**Headers:** `arch/arm/cortex-m/stk_arch_arm-cortex-m.h`  
**Implementation:** `src/arch/arm/cortex-m/stk_arch_arm-cortex-m.cpp`  
**Enable with:** `#define _STK_ARCH_ARM_CORTEX_M` in `stk_config.h`

**Supported cores:**

| Core                 | ISA                | FPU      | DWT  | Privilege  | TrustZone  |
|----------------------|--------------------|----------|------|------------|------------|
| Cortex-M0 / M0+ / M1 | ARMv6-M            | No       | No   | No         | No         |
| Cortex-M3            | ARMv7-M            | No       | Yes  | Yes        | No         |
| Cortex-M4            | ARMv7-M            | Optional | Yes  | Yes        | No         |
| Cortex-M7            | ARMv7-M            | Optional | Yes  | Yes        | No         |
| Cortex-M23           | ARMv8-M Baseline   | No       | No   | Yes        | Optional   |
| Cortex-M33           | ARMv8-M Mainline   | Optional | Yes  | Yes        | Optional   |
| Cortex-M35P          | ARMv8-M Mainline   | Optional | Yes  | Yes        | Optional   |
| Cortex-M52           | ARMv8.1-M Mainline | Optional | Yes  | Yes        | Optional   |
| Cortex-M55           | ARMv8.1-M Mainline | Optional | Yes  | Yes        | Optional   |
| Cortex-M85           | ARMv8.1-M Mainline | Optional | Yes  | Yes        | Optional   |

Context switching uses **SysTick** (tick source) → **PendSV** (lowest-priority, deferred context switch) → **SVC** (scheduler start, privileged critical section entry/exit, `SVC_FORCE_SWITCH` for `IPlatform::ForceContextSwitch()` of an unprivileged caller; a privileged caller is served directly). The core variant is auto-detected from the CMSIS `__CORTEX_M` macro.

**Provides:** `PlatformArmCortexM` class, `typedef PlatformArmCortexM PlatformDefault`, TLS via `r9`, `__stk_dmb()` = `dmb sy`, `SetCpuFrequency(core_id, frequency)` for runtime per-core clock updates (see `STK_CORE_FREQ_UNIFIED`).

**Key configuration macros** (set in `stk_config.h` before including STK):

| Macro                          |      Default      | Description                                     |
|--------------------------------|:-----------------:|-------------------------------------------------|
| `STK_SYSTICK_HANDLER`          | `SysTick_Handler` | SysTick ISR name                                |
| `STK_PENDSV_HANDLER`           | `PendSV_Handler`  | PendSV ISR name                                 |
| `STK_SVC_HANDLER`              |   `SVC_Handler`   | SVC ISR name                                    |
| `STK_TICKLESS_IDLE`            |        `0`        | Enable tickless low-power idle                  |
| `STK_TICKLESS_USE_ARM_DWT`     |        `1`        | Use DWT for tickless drift correction (M3+)     |
| `STK_ARCH_CPU_COUNT`           |        `1`        | Number of cores (2 for RP2040/RP2350 dual-core) |
| `STK_ARCH_GET_CPU_ID()`        |        `0`        | Expression returning current core index         |
| `STK_MPU`                      |        `0`        | Enable MPU support (Cortex-M3+ with MPU present)|
| `STK_MPU_STACK_GUARD`          |        `0`        | Enable dynamic per-task MPU regions (requires `STK_MPU=1`) |
| `STK_MPU_TASK_REGIONS`         |        `2`        | Hardware regions per task: `2`, `4`, `6`, `8`, `12` or `16` (TrustZone Non-Secure side: `STK_MPU_TASK_REGIONS_NS`, same default) (see [MPU Configuration API](#mpu-configuration-api)) |
| `STK_CORTEX_M_MPU_REGIONS_MAX` |        `8`        | Total hardware MPU regions available on the core; override only if your part implements fewer/more than 8 |
| `STK_CORE_FREQ_UNIFIED`        |        `1`        | `1` if all cores share the same clock frequency; set `0` on SMP targets with per-core frequencies and update each core via `SetCpuFrequency(core_id, frequency)` |

`SystemCoreClock` must be set to the correct CPU frequency before `Initialize()` is called.

> See `include/arch/arm/cortex-m/README.md` for the full configuration reference, ISR override examples, platform-specific configs (RP2350, RP2040, STM32), and an FAQ.

#### MPU Configuration API

Declared in `stk_arch_arm-cortex-m.h` (`stk::MpuRegionConfig`, `stk::hw::mpu::*`) and `stk_common.h` (`stk::MpuRegionList`, `stk::MpuConfig`, `stk::TaskMpu`). Available when `STK_MPU=1`.

- **`stk::MpuRegionConfig`** — one region descriptor: `addr` (`Word`), `size` (`size_t`), `access_perm` (`hw::mpu::EMpuAccess`), `mem_type` (`hw::mpu::EMpuType`), `share` (`hw::mpu::EMpuShare`), `exec` (`hw::mpu::EMpuExec`). Used both for per-task regions (`ITask::GetMpuRegions()`) and global/static regions (`IPlatform::IEventOverrider::OnConfigureMpu()`).
- **`stk::hw::mpu` enums** — `EMpuAccess` (`ACCESS_FULL`, `ACCESS_PRIV_RW_USER_NO`, `ACCESS_PRIV_RO_USER_RO`, `ACCESS_PRIV_RO_USER_NO`, plus `ACCESS_NONE` as a disabled-slot sentinel; ARMv7-M additionally has `ACCESS_PRIV_RW_USER_RO`/`ACCESS_HW_NO_ACCESS`, not available on ARMv8-M), `EMpuExec` (`EXEC_ALLOWED`/`EXEC_NEVER`), `EMpuType` (`TYPE_STRONGLY_ORDERED`, `TYPE_DEVICE`, `TYPE_NORMAL_NON_CACHE`, `TYPE_NORMAL_CACHEABLE`), `EMpuShare` (`SHARE_NON`, `SHARE_OUTER`, `SHARE_INNER`). Underlying storage type and exact values differ between the ARMv7-M (PMSAv7) and ARMv8-M (PMSAv8) builds, selected automatically via `STK_ARCH_ARMV8_M`.
- **`stk::hw::mpu::EMpuConfigFlags`** — mode flags for `MpuConfig::mode`: `MPU_CFG_PRIVILEGED_BG_MEM` (enable Cortex-M's default privileged background map, `CTRL.PRIVDEFENA`), `MPU_CFG_IN_FAULTS` (keep the MPU active during HardFault/NMI, `CTRL.HFNMIENA`), `MPU_CFG_CLEAR_ON_INIT` (wipe all region registers before applying the static table), and `MPU_CFG_NONSECURE_MPU` (TrustZone only — target the Non-Secure `MPU_NS` instance instead of the Secure `MPU`; must match the overrider slot the config came from, or an `STK_ASSERT` fires).
- **Per-task dynamic regions (`STK_MPU_STACK_GUARD`)** — each task owns `STK_MPU_TASK_REGIONS` (2, 4, or 6) hardware region slots, fully reprogrammed by the kernel on every context switch (`stk::TaskMpu` inside `Stack::mpu`, plus `Stack::mpu_ns` under TrustZone):
  - Region 0 is always the automatic stack guard, computed by the driver from the task's own stack bounds — the application never defines it.
  - Regions 1..`STK_MPU_TASK_REGIONS - 1` are supplied by the task via `ITask::GetMpuRegions()`, most commonly used to sandbox the task's own class instance (`this`) or a private data buffer.
- **Global/static regions (`IPlatform::IEventOverrider::OnConfigureMpu()`)** — background regions (Flash, general RAM, shared code/data windows) applied once at boot, underneath every task's own regions. Independent of and evaluated separately from per-task regions.
- **`STK_MPU_SHARED_DATA_SECTION` / `STK_MPU_SHARED_CODE_SECTION` / `STK_MPU_SHARED_BSS_SECTION`** — linker-section attribute macros (declared in `stk_arch.h`) for placing globals/functions into the recommended shared MPU windows: `.stk_mpu_shared_data`/`.stk_mpu_shared_bss` (`ACCESS_FULL`, `EXEC_NEVER` — readable/writable by every task) and `.stk_mpu_shared_code` (`ACCESS_PRIV_RO_USER_RO`, `EXEC_ALLOWED` — executable, read-only). No-ops when `STK_MPU=0`.
- **`STK_MPU_KERNEL_DATA_SECTION` / `STK_MPU_KERNEL_CODE_SECTION` / `STK_MPU_KERNEL_BSS_SECTION`** — linker-section attribute macros (declared in `stk_arch.h`) for placing globals/functions into privileged-only kernel windows: `.stk_mpu_kernel_data`/`.stk_mpu_kernel_bss` (`ACCESS_PRIV_RW_USER_NO`, `EXEC_NEVER` — read/write for privileged code only) and `.stk_mpu_kernel_code` (`ACCESS_PRIV_RO_USER_NO`, `EXEC_ALLOWED` — execute/read for privileged code only). Use for scheduler internals or application data/entry points that must stay unreachable from unprivileged tasks even without `MPU_CFG_PRIVILEGED_BG_MEM`. No-ops when `STK_MPU=0`.
- **TrustZone dual-instance MPU** — on ARMv8-M TrustZone builds, `IPlatform::SetEventOverrider(overrider, non_secure)` registers up to two independent `IEventOverrider` instances — one per security state — each with its own `OnConfigureMpu()` global regions and, for Non-Secure tasks, its own per-task stack guard/region set (`Stack::mpu_ns`), reprogrammed independently of the Secure side on every context switch.

---

### RISC-V Port

**Headers:** `arch/risc-v/stk_arch_risc-v.h`  
**Implementation:** `src/arch/risc-v/stk_arch_risc-v.cpp`  
**Enable with:** `#define _STK_ARCH_RISC_V` in `stk_config.h`

Supports RV32I, RV32E, RV64I, with optional F/D FPU extensions and optional **PMP** memory protection / **U-mode** task privilege separation (the RISC-V counterpart of the Cortex-M MPU). Context switching uses the **CLINT MTIMER** as the tick source and machine-mode exception/interrupt handlers. An optional `_STK_RISCV_USE_PENDSV` mode emulates ARM-style deferred context switching using the MSIP (Machine Software Interrupt) for platforms with a preemptible interrupt controller (CLIC); for standard M-mode the single-handler path is preferred.

**Provides:** `PlatformRiscV` class with `ISpecificEventHandler` for custom exception callbacks, `typedef PlatformRiscV PlatformDefault`, TLS via `tp` (x4) register, `__stk_dmb()` = `fence rw,rw`.

**Key configuration macros:**

| Macro                               | Default                                            | Description                                                                                                                                      |
|-------------------------------------|----------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------|
| `STK_SYSTICK_HANDLER`               | `riscv_mtvec_mti`                                  | Machine timer interrupt handler name                                                                                                             |
| `STK_SVC_HANDLER`                   | `riscv_mtvec_exception`                            | Machine exception handler name                                                                                                                   |
| `STK_RISCV_CLINT_BASE_ADDR`         | `0x2000000`                                        | CLINT base address                                                                                                                               |
| `STK_TIMER_CLOCK_FREQUENCY`         | `1 000 000`                                        | MTIME clock frequency (Hz)                                                                                                                       |
| `STK_RISCV_CLINT_MTIMECMP_PER_HART` | `1`                                                | Per-hart MTIMECMP (set 0 for shared)                                                                                                             |
| `STK_ARCH_GET_CPU_ID()`             | `read_csr(mhartid)`                                | Hart ID expression                                                                                                                               |
| `STK_SYSTEM_CORE_CLOCK_FREQUENCY`   | `150 000 000`                                      | CPU frequency (Hz)                                                                                                                               |
| `STK_RISCV_USER_MODE`               | follows `STK_MPU`                                  | `ACCESS_USER` tasks run in U-mode, `ACCESS_PRIVILEGED` in M-mode. Can be set to `1` without `STK_MPU` (privilege separation without PMP regions) |
| `STK_MPU`                           | `0`                                                | Enable PMP memory protection (requires `STK_RISCV_USER_MODE=1`, implied)                                                                         |
| `STK_MPU_STACK_GUARD`               | `0`                                                | Enable dynamic per-task PMP regions (requires `STK_MPU=1`)                                                                                       |
| `STK_MPU_TASK_REGIONS`              | `2`                                                | PMP entries per task: `2`, `4`, `6`, `8`, `12` or `16`                                                                                           |
| `STK_RISCV_PMP_REGIONS_MAX`         | `16`                                               | PMP entries implemented by the hart (up to 16 supported)                                                                                         |
| `STK_RISCV_PMP_TASK_REGION_IDX`     | `STK_RISCV_PMP_REGIONS_MAX - STK_MPU_TASK_REGIONS` | First PMP entry of the per-task block, entries below are for static regions                                                                      |
| `STK_RISCV_PMP_PRESENT`             | `1`                                                | Only for `STK_RISCV_USER_MODE=1` without `STK_MPU`: set `0` if the hart has no PMP                                                               |
| `STK_RISCV_PMP_RX_SWAPPED`          | `0`                                                | Set `1` if R/X bits of `pmpcfg` are swapped (RP2350 Hazard3, erratum RP2350-E6)                                                                  |

#### PMP Configuration API

Declared in `stk_arch_risc-v.h` (`stk::MpuRegionConfig`, `stk::hw::mpu::*`, `stk::FaultContext`) and `stk_common.h` (`stk::MpuRegionList`, `stk::MpuConfig`, `stk::TaskMpu`). The API is the same as for the Cortex-M MPU (see [MPU Configuration API](#mpu-configuration-api)), so protected code is portable between both architectures. Available when `STK_MPU=1`.

- **Privilege model** — unlocked PMP entries restrict only U-mode: `ACCESS_USER` tasks run in U-mode (restricted by PMP), `ACCESS_PRIVILEGED` tasks and the kernel run in M-mode (never restricted, equivalent of `MPU_CFG_PRIVILEGED_BG_MEM`, implied). Requires a hart with M+U privilege levels. `MPU_CFG_IN_FAULTS` (needs Smepmp) is not supported.
- **Simplified use (`STK_RISCV_USER_MODE=1`, no `STK_MPU`)** — `ACCESS_PRIVILEGED` / `ACCESS_USER` can be used without programming any PMP regions. The driver programs a single permissive PMP entry (RWX, whole address space) because U-mode accesses matching no entry fail on a hart with PMP. This gives CPU privilege separation only, with no memory isolation.
- **`stk::MpuRegionConfig`** — same layout as on Cortex-M. Regions are **NAPOT**: `size` must be a power of two (>= 8) and `addr` aligned to `size`. `access_perm` maps to the U-mode R/W bits, `exec` to the X bit; `mem_type` and `share` are ignored (attributes are fixed by hardware PMAs).
- **Per-task dynamic regions (`STK_MPU_STACK_GUARD`)** — the last `STK_MPU_TASK_REGIONS` PMP entries are reloaded on every context switch. The driver builds the table from `ITask::GetMpuRegions()` (application regions first) followed by the automatic stack guard (U-mode read/write, execute-never) computed from the task's stack, which must be power-of-two sized and aligned. A task that returns no regions gets no stack guard; the guard is dropped if a task region overlaps the stack.
- **Global/static regions (`IPlatform::IEventOverrider::OnConfigureMpu()`)** — applied once at boot into the low PMP entries. PMP gives priority to the lowest entry index, so the driver treats any overlap between static and per-task regions as `KERNEL_PANIC_BAD_MEMORY_REGION`.
- **`STK_MPU_SHARED_*` / `STK_MPU_KERNEL_*` section macros** — same macros as on Cortex-M (`stk_arch.h`). The linker script must provide `.stk_mpu_shared_code` with `__stk_mpu_shared_code_start` / `__stk_mpu_shared_code_end`: privilege boost from U-mode is accepted only from code in that range.
- **Faults** — a PMP violation of a U-mode task (`mcause` 1, 5, 7) is passed to `IPlatform::IEventOverrider::OnException()` as `HW_EXCEPT_MEMACCESS` with a `stk::FaultContext` (`mcause`, `mepc`, `mtval`, `mstatus`, `pmpcfg`/`pmpaddr` snapshot). If handled, the faulting load/store is skipped; an instruction access fault is always fatal.
- **Multi-hart** — with U-mode and `STK_ARCH_CPU_COUNT > 1`, `STK_ARCH_GET_CPU_ID()` must be readable from U-mode (the default `mhartid` read traps in U-mode).

Examples: `build/example/blinky_mpu_riscv`, Eclipse projects `build/example/project/eclipse/risc-v/mpu` (QEMU) and `build/example/project/eclipse/rpi/blinky_mpu_riscv-rp2350w` (RP2350).

> See `include/arch/risc-v/README.md` for full porting details.

---

### x86 Win32 Port (Simulation)

**Headers:** `arch/x86/win32/stk_arch_x86-win32.h`  
**Implementation:** `src/arch/x86/win32/stk_arch_x86-win32.cpp`  
**Enable with:** `#define _STK_ARCH_X86_WIN32` in `stk_config.h`

This port simulates the RTOS on Windows for development and testing. Each task maps to a Win32 thread (`CreateThread`). The scheduler tick is driven by a dedicated timer thread using `timeBeginPeriod(1)`. `Suspend`/`Resume` tickless mode is not supported on this platform.

**Provides:** `PlatformX86Win32` class, `typedef PlatformX86Win32 PlatformDefault`, `__stk_dmb()` = `_mm_mfence()` (MSVC) / `__sync_synchronize()` (GCC/Clang). TLS uses Win32 `TlsAlloc`/`TlsGetValue`/`TlsSetValue`.

> See `include/arch/x86/win32/README.md` for further details.

---

## `include/strategy` — Scheduling Strategies

> **Full reference:** [`include/strategy/README.md`](include/strategy/README.md)

All strategies are **header-only** classes deriving from `ITaskSwitchStrategy`. The `Kernel` is templated on the strategy type — selection happens at compile time with zero runtime overhead: strategy functions are not virtual and the kernel calls them with its final task type, so the per-task calls inside a strategy are devirtualized too. A user-defined strategy provides `AddTask`, `RemoveTask`, `GetFirst`, `GetNext`, `OnTaskSleep`, `OnTaskWake` as `template <class TTask>` members (taking/returning `TTask *`) and `GetSize() const override`; the optional `OnTaskYield`, `IsPreemptedBy`, `OnTaskTimeSlice`, `OnTaskDeadlineMissed` and `OnTaskWeightChange` default to the templates of `ITaskSwitchStrategy`. Each strategy maintains two intrusive lists: `m_tasks` (runnable) and `m_sleep` (blocked), and reports six capability flags (`WEIGHT_API`, `SLEEP_EVENT_API`, `DEADLINE_MISSED_API`, `PRIORITY_INHERITANCE_API`, `NOSLEEP_YIELD_API`, `TIMESLICE_API`) as compile-time `enum EConfig` values. `DEADLINE_MISSED_API` gates whether the kernel calls `OnTaskDeadlineMissed()` to let a strategy absorb an HRT budget overrun instead of hard-faulting; `PRIORITY_INHERITANCE_API` gates `OnTaskWeightChange()` notifications used for priority-inheritance support, and the optional `RUNTIME_WEIGHT_API` (defaults to `PRIORITY_INHERITANCE_API`) gates `SetWeight()`; `NOSLEEP_YIELD_API` gates `OnTaskYield()` (the yielding task stays runnable); `TIMESLICE_API` gates `OnTaskTimeSlice()` and a sticky `GetNext()` for `KERNEL_TIMESLICE` (see [Time-slicing](#time-slicing-kernel_timeslice)). Each built-in strategy additionally declares an optional `WAIT_ORDER_HINT` constant in its `EConfig`: the `EWaitOrder` that sync objects with `WAIT_ORDER_AUTO` use, see [Wait order](#wait-order).

**Available strategies at a glance:**

| Header                     | Class / Alias                                                                                          | `WEIGHT_API` | `SLEEP_EVENT_API` | Requires                     | License       |
|----------------------------|--------------------------------------------------------------------------------------------------------|:------------:|:-----------------:|------------------------------|---------------|
| `stk_strategy_rrobin.h`    | `sched::SwitchStrategyRR`                                                                              |      0       |         1         | —                            | MIT           |
| `stk_strategy_swrrobin.h`  | `sched::SwitchStrategySWRR`                                                                            |      1       |         1         | —                            | MIT           |
| `stk_strategy_fpriority.h` | `sched::SwitchStrategyFP32` / `FP64`, `sched::SwitchStrategyFixedPriority<N>` (N ≤ 1024)               |      1       |         1         | —                            | MIT           |
| `stk_strategy_pthreshold.h`| `sched::SwitchStrategyPT32` / `PT64` + `_TS`, `sched::SwitchStrategyPreemptionThreshold<N>` (N ≤ 1024) |      1       |         1         | `KERNEL_TIMESLICE` for `_TS` | MIT           |
| `stk_strategy_edf.h`       | `sched::SwitchStrategyEDF`                                                                             |      0       |         1         | `KERNEL_HRT`                 | MIT           |
| `stk_strategy_monotonic.h` | `sched::SwitchStrategyRM` / `sched::SwitchStrategyDM`                                                  |      0       |         0         | `KERNEL_HRT`                 | MIT           |
| `stk_strategy_mcas.h`      | `sched::SwitchStrategyMCAS`                                                                            |      —       |         —         | —                            | 🔒 Commercial |
| `stk_strategy_mcas4.h`     | `sched::SwitchStrategyMCAS4`                                                                           |      —       |         —         | —                            | 🔒 Commercial |

The `_NSY` ("no sleep yield") variants `SwitchStrategyRR_NSY`, `SwitchStrategySWRR_NSY`, `SwitchStrategyFP32_NSY` and `SwitchStrategyFP64_NSY` set `NOSLEEP_YIELD_API = 1`: `Yield()` leaves the task runnable instead of sleeping it for a tick. Preemption-Threshold always has this behaviour.

`SwitchStrategyFixedPriority` and `SwitchStrategyPreemptionThreshold` implement `ITaskSwitchStrategy::IsPreemptedBy()`, so a task woken with a sufficiently high priority preempts the running one immediately, see [Wake-up preemption](#wake-up-preemption). All other strategies keep the default (`false`).

**Quick selection guide:**

```
Is CPU time equal for all tasks?
├── Yes → sched::SwitchStrategyRR
└── No
    ├── Static weights, proportional fairness  → sched::SwitchStrategySWRR
    ├── Hard priorities, classic RTOS model    → sched::SwitchStrategyFP32 (FP64 for 33–64 levels, sched::SwitchStrategyFixedPriority<N> up to 1024)
    ├── Hard priorities + preemption-threshold → sched::SwitchStrategyPT32 (PT64 for 33–64 levels, sched::SwitchStrategyPreemptionThreshold<N> up to 1024)
    ├── ...and per-task time-slices            → sched::SwitchStrategyPT32_TS (sched::SwitchStrategyPreemptionThreshold<N, true> up to 1024) + KERNEL_TIMESLICE
    ├── Periodic tasks, formal guarantees      → sched::SwitchStrategyRM / sched::SwitchStrategyDM
    ├── Dynamic deadlines, max utilisation     → sched::SwitchStrategyEDF
    ├── Mixed-criticality (2-level)            → sched::SwitchStrategyMCAS   [commercial]
    └── Mixed-criticality (4-level)            → sched::SwitchStrategyMCAS4  [commercial]
```

**Priority levels.** `SwitchStrategyFixedPriority<N>` and `SwitchStrategyPreemptionThreshold<N>` accept any `N` from 1 up to 1024 out of the box. The ready bitmap type is selected automatically (`uint32_t` up to 32 levels, `uint64_t` up to 64, the two-level `PriorityBitmap<>` from `stk_priority_bitmap.h` above that), and all bitmap operations stay O(1). RAM grows linearly with `N` (a task list head and a cursor per level, plus a held-task pointer per level for Preemption-Threshold). A user-defined bitmap can be supplied as the last template parameter for more than 1024 levels (up to 32768).

For algorithm details, capability flag semantics, `KERNEL_HRT` requirements, offline schedulability analysis (`SchedulabilityCheck::IsSchedulableWCRT()`), and commercial licensing, see [`include/strategy/README.md`](include/strategy/README.md).

---

## `include/sync` — Synchronization Primitives

> **Full reference:** [`include/sync/README.md`](include/sync/README.md)

Include the umbrella header to access all primitives:

```cpp
#include <sync/stk_sync.h>
```

Requires `KERNEL_SYNC` in the kernel mode bitmask for most primitives. `ScopedCriticalSection` is always available regardless of kernel mode.

**Primitives at a glance:**

| Class                         | Header                       | Description                                                                                                                                                                                                                                                                                                                                                                                     |
|-------------------------------|------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `sync::ScopedCriticalSection` | `stk_sync_cs.h`              | RAII interrupt-disable critical section. Always available, ISR-safe. For data shared with ISRs or other cores, see [Critical section vs. scheduler lock](#critical-section-vs-scheduler-lock)                                                                                                                                                                                                   |
| `sync::ConditionVariable`     | `stk_sync_cv.h`              | Monitor-style wait/notify. Foundation for Pipe, MessageQueue, EventFlags, BlockMemoryPool, BytePool                                                                                                                                                                                                                                                                                             |
| `sync::Mutex`                 | `stk_sync_mutex.h`           | Recursive mutex. `Lock`, `TryLock`, `TimedLock`, `Unlock`. Direct handover on unlock to the next waiter per [wait order](#wait-order)                                                                                                                                                                                                                                                           |
| `sync::FastMutex`             | `stk_sync_fastmutex.h`       | Non-recursive (binary) mutex, smaller and faster than `Mutex`. Self-lock fails/asserts. Handover per [wait order](#wait-order)                                                                                                                                                                                                                                                                  |
| `sync::UnfairMutex`           | `stk_sync_unfairmutex.h`     | Recursive mutex with "release" unlock semantic (counterpart of `Mutex` without direct hand-off): `Unlock()` frees the lock and wakes one waiter to compete for it, so the unlocker may take it again and no lock convoy forms under contention. No FIFO guarantee and no bound on the waiting time; the [wait order](#wait-order) only selects which waiter is woken first. Same API as `Mutex` |
| `sync::UnfairFastMutex`       | `stk_sync_unfairfastmutex.h` | Non-recursive (binary) mutex with the same "release" unlock semantic as `UnfairMutex` (counterpart of `FastMutex`). Self-lock panics with `KERNEL_PANIC_SYNC_DEADLOCK`. Same API as `FastMutex`                                                                                                                                                                                                 |
| `sync::SpinLock`              | `stk_sync_spinlock.h`        | Recursive spinlock for ultra-short sections. ISR-unsafe                                                                                                                                                                                                                                                                                                                                         |
| `sync::RWMutex`               | `stk_sync_rwmutex.h`         | Non-recursive reader-writer lock with writer-preference policy. Wait order is configurable for waiting writers only (`RWMutex(writer_order)`). RAII guards included                                                                                                                                                                                                                             |
| `sync::SemaphoreT<T>`         | `stk_sync_semaphore.h`       | Counting semaphore with a selectable unsigned counter type (`uint8_t`/`uint16_t`/`uint32_t`/`uint64_t`). Direct handover on `Signal()`, `TrySignal()` (optionally with a per-call ceiling)                                                                                                                                                                                                      |
| `sync::Semaphore`             | `stk_sync_semaphore.h`       | `typedef SemaphoreT<uint16_t> Semaphore`: default counting semaphore with a 16-bit counter (max count 0xFFFF)                                                                                                                                                                                                                                                                                   |
| `sync::Event`                 | `stk_sync_event.h`           | Binary signal. Auto-reset or manual-reset. `Set`, `Reset`, `Wait`, `TryWait`, `Pulse`                                                                                                                                                                                                                                                                                                           |
| `sync::EventFlagsT<T>`        | `stk_sync_eventflags.h`      | Multi-flag group with a selectable unsigned flags word (`uint8_t`/`uint16_t`/`uint32_t`/`uint64_t`; MSB reserved for errors, so 7/15/31/63 usable flags). `OPT_WAIT_ANY` / `OPT_WAIT_ALL` / `OPT_NO_CLEAR`. Error sentinels. `Set`, `Clear`, `And`, `Get`, `Wait`, `WaitEx`, `Sync` (rendezvous)                                                                                                |
| `sync::EventFlags`            | `stk_sync_eventflags.h`      | `typedef EventFlagsT<uint32_t> EventFlags`: default 32-bit group (31 usable flags), source-compatible with earlier releases                                                                                                                                                                                                                                                                     |
| `sync::Pipe`                  | `stk_sync_pipe.h`            | Runtime-sized FIFO ring-buffer over an external buffer, element size in bytes (`Pipe(buf, count, element_size)`), payloads copied with `memcpy`. Single-element and bulk read/write; `*Ex()` variants tell a timeout from a cancellation                                                                                                                                                        |
| `sync::PipeT<T, N>`           | `stk_sync_pipe.h`            | Compile-time-sized, type-safe `Pipe` with internal storage and direct typed assignment                                                                                                                                                                                                                                                                                                          |
| `sync::MessageQueue`          | `stk_sync_msgqueue.h`        | Opaque-message FIFO over external buffer. `Put/Get`, `TryPut/TryGet`, `Reset`                                                                                                                                                                                                                                                                                                                   |
| `sync::Barrier`               | `stk_sync_barrier.h`         | Cyclic rendezvous point for a fixed-size group of tasks. `Wait` returns `true` for the last arriver; `WaitEx` reports cancellation (`BARRIER_CANCELED`) or a kernel failure (`BARRIER_FAILED`); `BARRIER_DELETED` if the barrier was destroyed meanwhile                                                                                                                                        |
| `sync::MessageQueueT<N, MSG>` | `stk_sync_msgqueue.h`        | `MessageQueue` with compile-time capacity and internal storage                                                                                                                                                                                                                                                                                                                                  |

**ISR safety at a glance:**

| Primitive                                                                                      | ISR-safe operations                                                               |
|------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------|
| `ScopedCriticalSection`                                                                        | All                                                                               |
| `Event`                                                                                        | `Set()`, `Pulse()`, `Reset()`, `TryWait()`                                        |
| `EventFlagsT<T>` / `EventFlags`                                                                | `Set()`, `Clear()`, `And()`, `Get()`, `TryWait()`, `TryWaitEx()`, `Wait(NO_WAIT)` |
| `SemaphoreT<T>` / `Semaphore`                                                                  | `Signal()`, `TrySignal()`, `TryWait()`, `GetCount()`                              |
| `ConditionVariable`                                                                            | `NotifyOne()`, `NotifyAll()`, `Wait(NO_WAIT)`                                     |
| `Pipe`                                                                                         | All `Try*` and `NO_WAIT` variants                                                 |
| `MessageQueue`                                                                                 | `Put(NO_WAIT)`, `TryPut()`, `Get(NO_WAIT)`, `TryGet()`, `Reset()`                 |
| `SpinLock` / `Mutex` / `FastMutex` / `UnfairMutex` / `UnfairFastMutex` / `RWMutex` / `Barrier` | None                                                                              |

> While the [scheduler is locked](#scheduler-lock), only the non-blocking forms (`NO_WAIT`, `Try*()`, immediately successful acquisitions) may be used from the lock holder.

> Calling a blocking method from an ISR is undefined behaviour. In debug builds `STK_ASSERT` halts execution if an ISR-unsafe method is called from interrupt context.

> `EventFlagsT<T>::Get()` and `SemaphoreT<T>::GetCount()` are plain loads when `T` is not wider than a pointer; for wider types (e.g. `uint64_t` on a 32-bit MCU) they are read inside a critical section so the value cannot be torn. All flag/counter mutators always run inside the critical section.

### Wait order

When a synchronization object wakes a blocked task (`Mutex::Unlock()` handing over ownership, `Semaphore::Signal()`, `Event::Set()`, `ConditionVariable::NotifyOne()`, `Pipe` / `MessageQueue` producers and consumers, ...), the task is chosen by an `EWaitOrder` policy. Previously this was always FIFO.

| `EWaitOrder`                 | Serves first                                                                  | Notes                                                                                  |
|------------------------------|-------------------------------------------------------------------------------|----------------------------------------------------------------------------------------|
| `WAIT_ORDER_FIFO`            | Task that started waiting first                                               | Fair, O(1)                                                                             |
| `WAIT_ORDER_PRIORITY`        | Highest `IKernelTask::GetWeight()` (effective weight, inherited one included) | Meaningful for strategies with `WEIGHT_API`; degenerates to FIFO otherwise             |
| `WAIT_ORDER_PRIORITY_PACKED` | Highest priority = high 16 bits of the weight                                 | Preemption-Threshold weights (`priority << 16 \| threshold`); the threshold is ignored |
| `WAIT_ORDER_DEADLINE`        | Least `GetHrtRelativeDeadline()` (EDF, dynamic)                               | `KERNEL_HRT` only (asserts otherwise)                                                  |
| `WAIT_ORDER_PERIOD`          | Shortest `GetHrtPeriodicity()` (Rate-Monotonic, static)                       | `KERNEL_HRT` only                                                                      |
| `WAIT_ORDER_DEADLINE_FIXED`  | Shortest configured `GetHrtDeadline()` (Deadline-Monotonic, static)           | `KERNEL_HRT` only                                                                      |
| `WAIT_ORDER_AUTO` (default)  | Resolved to `IKernelService::GetDefaultWaitOrder()` when a waiter is selected | Lazy, so static objects may be constructed before the kernel exists                    |

Ties are always broken by arrival order. The wait list is kept in arrival order and the policy is evaluated at wake time (O(1) for FIFO, O(n) in the number of waiters otherwise), so a weight change or priority inheritance that happens while a task is blocked is honored.

**What `WAIT_ORDER_AUTO` resolves to.** The kernel uses the `WAIT_ORDER_HINT` constant of the strategy's `EConfig` when present; a strategy without it (e.g. user-defined) is classified by capabilities: `KERNEL_HRT` → `WAIT_ORDER_DEADLINE`; `WEIGHT_API` + `PRIORITY_INHERITANCE_API` → `WAIT_ORDER_PRIORITY`; otherwise `WAIT_ORDER_FIFO`.

| Strategy                                                   | `WAIT_ORDER_HINT`            |
|------------------------------------------------------------|------------------------------|
| `SwitchStrategyRR`                                         | `WAIT_ORDER_FIFO`            |
| `SwitchStrategySWRR` (weight is a CPU share, not urgency)  | `WAIT_ORDER_FIFO`            |
| `SwitchStrategyFixedPriority` (`FP32`/`FP64`)              | `WAIT_ORDER_PRIORITY`        |
| `SwitchStrategyPreemptionThreshold` (`PT32`/`PT64`, `_TS`) | `WAIT_ORDER_PRIORITY_PACKED` |
| `SwitchStrategyEDF`                                        | `WAIT_ORDER_DEADLINE`        |
| `SwitchStrategyRM`                                         | `WAIT_ORDER_PERIOD`          |
| `SwitchStrategyDM`                                         | `WAIT_ORDER_DEADLINE_FIXED`  |

**Configuring it.** Every primitive accepts an `EWaitOrder` as its last constructor argument (default `STK_SYNC_WAIT_ORDER_DEFAULT`): `Mutex`, `FastMutex`, `UnfairMutex`, `UnfairFastMutex`, `ConditionVariable`, `Event(manual_reset, initial_state, order)`, `SemaphoreT(initial, max, order)`, `Pipe`, `PipeT`, `MessageQueue`, `MessageQueueT`. `RWMutex(writer_order)` applies it to waiting writers only (readers are released together with `NotifyAll`, writer preference is unchanged). `EventFlagsT` serves waiters in arrival order and wakes only those whose flags condition is met (`IKernelService::WakeSatisfied()`), `Barrier` wakes all waiters at once, so the order does not apply. Any object derived from `SyncObjectBase` can be changed later with `SetWaitOrder()`.

```cpp
stk::sync::Mutex      g_Bus;                                   // WAIT_ORDER_AUTO: follows the kernel strategy
stk::sync::Mutex      g_Log(stk::WAIT_ORDER_FIFO);             // always fair
stk::sync::Semaphore  g_Pool(4, stk::sync::Semaphore::COUNT_MAX, stk::WAIT_ORDER_PRIORITY);

stk::TId next = g_Bus.GetNextWaiter();                         // who would be served next (TID_NONE if nobody)
```

To keep the old behaviour everywhere, define `STK_SYNC_WAIT_ORDER_DEFAULT` as `stk::WAIT_ORDER_FIFO` in `stk_config.h`.

**Migration notes.**

- `ISyncObject::GetFirstWaiterTid()` was replaced by `GetNextWaiter()`: it reports the task that `WakeOne()` would serve under the configured order (identical to the old result for FIFO). It is also exposed by `EventFlagsT`, `BlockMemoryPool` and `BytePool`.
- A user-defined `ISyncObject` must implement `GetWaitOrder()` (pure virtual; return `WAIT_ORDER_FIFO` to keep the old behaviour), and a user-defined `IWaitObject` must implement `GetKernelTask()`. A user-defined `IKernelService` must implement `GetWeight()` and `GetDefaultWaitOrder()`.
- Strategies written before this change keep compiling; `WAIT_ORDER_HINT` is optional and detected at compile time. Declare it when the capability-based guess would be wrong (e.g. a custom rate-monotonic strategy should use `WAIT_ORDER_PERIOD`).
- With a priority-based strategy the default is now `WAIT_ORDER_PRIORITY` instead of FIFO. Define `STK_SYNC_WAIT_ORDER_DEFAULT` as `stk::WAIT_ORDER_FIFO` if you rely on arrival order.

**`sync::EventFlagsT<T>` usage:**

```cpp
stk::sync::EventFlags            g_Flags;    // 32-bit, 31 usable flags
stk::sync::EventFlagsT<uint64_t> g_Channels; // 64-bit, 63 usable flags
stk::sync::EventFlagsT<uint8_t>  g_Small;    // 8-bit, 7 usable flags (object size may not shrink due to padding)

uint32_t raised = g_Flags.Wait(FLAG_GPS | FLAG_IMU, stk::sync::EventFlags::OPT_WAIT_ALL, 5000);
if (stk::sync::EventFlags::IsError(raised)) { /* ERROR_TIMEOUT, ERROR_CANCELED, ... */ }
```

**`sync::SemaphoreT<T>` usage:**

```cpp
stk::sync::Semaphore             g_Limiter(3);  // 16-bit counter (SemaphoreT<uint16_t>)
stk::sync::SemaphoreT<uint8_t>   g_Slots(0, 8); // 8-bit counter, max count 8
stk::sync::SemaphoreT<uint32_t>  g_Credits(0);  // 32-bit counter (e.g. bytes or credits)
stk::sync::SemaphoreT<uint64_t>  g_Ticket(0);   // 64-bit counter

if (g_Limiter.Wait(1000)) { /* ... */ g_Limiter.Signal(); }
```

> `T` must be an unsigned integer type for both `EventFlagsT<T>` and `SemaphoreT<T>` (enforced at compile time). Forward declarations written as `class EventFlags;` or `class Semaphore;` no longer compile, because both are now typedefs.

For full API reference, C API (`stk_c.h`), C++ and C usage examples, and Eclipse project links, see [`include/sync/README.md`](include/sync/README.md).

### Deleting a primitive that has waiters

Destroying a primitive while tasks are blocked on it is supported. Every built-in primitive derives from `SyncObjectBase`, whose destructor releases **all** waiters with `WAIT_RESULT_DELETED` (the equivalent of `TX_DELETED` in ThreadX) instead of asserting. The release runs inside a critical section and also covers the internal `ConditionVariable` members of composite primitives (`RWMutex`, `Pipe`, `MessageQueue`, `EventFlags`, `BlockMemoryPool`, `BytePool`, ...).

**Rule for the waiter:** once it observes `WAIT_RESULT_DELETED` it must not touch any member of the destroyed object. The built-in primitives follow this rule internally (they return without withdrawing from queues, re-locking mutexes or updating counters), and report the event as follows:

| Primitive                                       | How a waiter learns the object was deleted                                                                  |
|-------------------------------------------------|-------------------------------------------------------------------------------------------------------------|
| `Mutex` / `FastMutex` / `UnfairMutex` / `UnfairFastMutex` `TimedLockEx()` | Returns `WAIT_RESULT_DELETED`                                                                               |
| `RWMutex` `TimedLockEx()`, `TimedReadLockEx()`  | Returns `WAIT_RESULT_DELETED`; the writer queue is not touched                                              |
| `Event`, `SemaphoreT`, `ConditionVariable`      | `WaitEx()` returns `WAIT_RESULT_DELETED`                                                                |
| `EventFlagsT` `*Ex()` waits                     | Error flag `ERROR_DELETED` (`ERROR_MASK \| 0x20`) in the returned word; the actual-flags output is `0`      |
| `Barrier::WaitEx()`                             | `BARRIER_DELETED`; no bookkeeping is rolled back                                                            |
| `Pipe`, `MessageQueue`, `BlockMemoryPool`, `BytePool` | The `*Ex()` / timed variants return `WAIT_RESULT_DELETED` (`TimedAllocEx()` additionally leaves `*block` as `nullptr`) |

Notes:

- **Void lock calls still panic.** `Mutex::Lock()`, `FastMutex::Lock()`, `UnfairMutex::Lock()`, `UnfairFastMutex::Lock()`, `RWMutex::ReadLock()` / `WriteLock()` have no way to report a result, so a `WAIT_RESULT_DELETED` there ends in `KERNEL_PANIC_ASSERT`, the same as for any other failed wait. Use `TimedLockEx()` where the lock may be destroyed under the waiter. `bool`-returning waits (`Event::Wait()`, `Semaphore::Wait()`, `ConditionVariable::Wait()`) return `false`.
- **Destroying a still-owned mutex.** Waiters are released with `WAIT_RESULT_DELETED`, but a task that owned the mutex keeps the priority it inherited from those waiters; nothing restores it. Unlock before destroying when priority inheritance matters.
- **Destructor assertions.** The destructors of the primitives no longer assert that the object is idle when tasks are waiting, since a task can only wait on a held lock or an exhausted pool. `RWMutex` still asserts that it is unlocked unless writers or readers are waiting; `BlockMemoryPool` and `BytePool` assert that all blocks were returned unless tasks are waiting for one.
- **Ordering.** Waiters are made ready in wait-list (arrival) order, not in [wait order](#wait-order) order; the scheduler then runs them according to the active strategy. All of them become ready within the one critical section, so none can observe a half-destroyed object.
- **Kernel mode.** `IKernelService::WakeDeleted()` is available with `KERNEL_SYNC` only (asserts otherwise). Without `KERNEL_SYNC` a wait cannot block, so no waiter can exist.
- **ARM TrustZone.** Wait objects live in Secure memory, so the Non-Secure `~SyncObjectBase` calls `IKernelService::WakeDeleted(this)` (only when the wait list is not empty) rather than walking the list itself. It goes through the new `NSC_stk_KernelService_WakeDeleted` gateway, which finds the Secure proxy and wakes its waiters. `CmseISyncObjectProxy::Free()` now also unlinks the proxy from the kernel tick list, so a freed proxy is never visited by the tick processing. See the [ARM Cortex-M README](include/arch/arm/cortex-m/README.md).
- **ThreadX shim.** `WAIT_RESULT_DELETED` maps to `TX_DELETED` (0x01).

```cpp
stk::sync::Mutex *m = new stk::sync::Mutex();

// task A
stk::EWaitResult r = m->TimedLockEx(stk::WAIT_INFINITE);
if (r == stk::WAIT_RESULT_DELETED)
    return;                       // 'm' is gone: do not unlock, do not touch it

// task B (later)
delete m;                         // wakes task A with WAIT_RESULT_DELETED
```

---

## `include/memory` — Memory Allocation

> **Full reference:** [`include/memory/README.md`](include/memory/README.md)

Include the umbrella header:

```cpp
#include <memory/stk_memory.h>
```

Two pool allocators are available (alongside them: the `MemoryAllocator` backend hooks and `PoolPtr` in `stk_memory_allocator.h`, and the fixed-storage `StaticBlockPool` / `StaticBytePool` wrappers; see the memory README). Both support a caller-supplied static buffer (zero heap, preferred for embedded) or a heap-owned buffer (check `IsStorageValid()` after construction when exceptions are disabled), and both block on a `ConditionVariable` rather than spinning.

| Class                    | Block size            | Alloc / Free cost                | Fragmentation                 | Use when                                                 |
|--------------------------|-----------------------|----------------------------------|-------------------------------|----------------------------------------------------------|
| `memory::BlockMemoryPool`| Fixed, set at creation| O(1), constant time              | None                          | The same size is allocated repeatedly (packets, records) |
| `memory::BytePool`       | Any size per request  | O(n) in the number of blocks     | Possible (first-fit, merging) | Sizes vary (messages, strings, protocol frames)          |

**`memory::BlockMemoryPool`** provides O(1) alloc/free via an intrusive singly-linked free-list with zero heap fragmentation.

**Key operations:**

| Method                          | Blocking            | ISR-safe  |
|---------------------------------|---------------------|-----------|
| `TryAlloc()` / `TryAllocT<T>()` | No                  | Yes       |
| `Free(ptr)`                     | No                  | Yes       |
| `TimedAlloc(NO_WAIT)`           | No                  | Yes       |
| `Alloc()` / `AllocT<T>()`       | Yes — indefinite    | No        |
| `TimedAlloc(timeout > 0)`       | Yes — up to timeout | No        |

Blocking paths (`Alloc`, `TimedAlloc` with non-zero timeout) require `KERNEL_SYNC`. `TryAlloc` and `Free` are always available.

```cpp
// External static storage (zero heap)
alignas(sizeof(void*)) static uint8_t
    g_Buf[N * stk::memory::BlockMemoryPool::AlignBlockSize(sizeof(MyType))];
stk::memory::BlockMemoryPool pool(N, sizeof(MyType), g_Buf, sizeof(g_Buf));
```

**`memory::BytePool`** serves requests of arbitrary size from one contiguous area. Every block is preceded by an 8-byte header (size + state marker), so no separate metadata is needed and returned pointers are 8-byte aligned. Allocation is first-fit with block splitting; `Free()` merges the freed block with the free blocks that follow it, and scans merge the rest lazily. A request that is zero or larger than `GetMaxRequest()` can never succeed and fails immediately instead of blocking. Every `Free()` wakes all waiters, because their requests differ in size and each must re-check its own; a timed wait uses an absolute deadline, so repeated wake-ups never extend it.

**Key operations** (the allocation size is the first argument):

| Method                                   | Blocking            | ISR-safe                     |
|------------------------------------------|---------------------|------------------------------|
| `TryAlloc(size)` / `TryAllocT<T>()`      | No                  | Yes (time grows with blocks) |
| `Free(ptr)`                              | No                  | Yes (time grows with blocks) |
| `TimedAlloc(size, NO_WAIT)`              | No                  | Yes                          |
| `Alloc(size)` / `AllocT<T>()`            | Yes — indefinite    | No                           |
| `TimedAlloc(size, timeout > 0)`          | Yes — up to timeout | No                           |
| `TimedAllocEx(&block, size, timeout)`    | Yes — up to timeout | Only with `NO_WAIT`          |
| `GetInfo(available, largest, fragments)` | No                  | Yes (O(n))                   |

`TimedAllocEx()` returns the full `EWaitResult`, so a timeout can be told apart from a cancellation. The same `KERNEL_SYNC` rule applies as for `BlockMemoryPool`. If the pool is destroyed while a task is waiting, that task gets `WAIT_RESULT_DELETED` and `*block` is `nullptr` (see [Deleting a primitive that has waiters](#deleting-a-primitive-that-has-waiters)).

```cpp
// External static storage (zero heap)
alignas(8) static uint8_t g_Heap[4096];
stk::memory::BytePool pool(g_Heap, sizeof(g_Heap));

char *msg = static_cast<char *>(pool.TimedAlloc(64U, stk::GetTicksFromMs(100)));
if (msg != nullptr)
{
    FormatMessage(msg, 64U);
    pool.Free(msg);
}
```

For constructor signatures, typed API (`AllocT<T>`, `TryAllocT<T>`), utility/query methods (`AlignBlockSize` / `AlignSize`, `RequiredSize`, `GetInfo`), ISR safety table, and usage examples (ISR receiver, typed blocking alloc, timed alloc, variable-size messages), see [`include/memory/README.md`](include/memory/README.md).

---

## `include/time` — Time Utilities

> **Full reference:** [`include/time/README.md`](include/time/README.md)

Include the umbrella header:

```cpp
#include <time/stk_time.h>
```

Three building blocks cover the range of timing needs:

**`time::PeriodicTrigger`** (`stk_time_util.h`) — Lightweight polling trigger requiring no kernel involvement. Stores an absolute next-fire tick and advances it by the configured period on each `true` return, keeping the long-term rate stable regardless of call jitter. Not thread-safe; intended for a single task or ISR.

```cpp
stk::time::PeriodicTrigger trigger(stk::GetTicksFromMs(500), /*start=*/true);
// Inside task loop:
if (trigger.Poll()) { ReadSensor(); }
```

**`time::Stopwatch`** (`stk_time_util.h`) — Elapsed-cycle measurement with a caller-supplied time source (function pointer, lambda or functor), independent of any hardware counter. `Start(now_func)` captures the reference point, `Update(now_func)` returns the cycles elapsed since the previous call. Wrap-around safe. Not thread-safe.

**`time::TimerHost` + `time::TimerHost::Timer`** (`stk_time_timer.h`) — Software timer multiplexer with two operating modes. Subclass `Timer` and override `OnExpired()`. Key commands: `Start`, `Stop`, `Reset`, `Restart` (atomic stop+start), `StartOrReset` (TOCTOU-safe), `SetPeriod`, `Shutdown`; all are asynchronous (queued, applied by the tick task or by the next `Process()`).

- **Task mode** — `Initialize(kernel, mode, cfg)`: fixed overhead of one tick task plus N handler tasks (`STK_TIMER_THREADS_COUNT`, default 1) regardless of how many timers are active; callbacks run in a handler task. The optional `TimerHost::Config` sets the weights of the tick and handler tasks and external stack buffers; the returned `EAddResult` reports a failed registration. A weight is strategy-specific and forwarded unchanged: set it explicitly, in particular with `sched::SwitchStrategyPreemptionThreshold`, where `DEFAULT_WEIGHT` decodes as priority 0 / threshold 1 and would hold every timer task while it runs.
- **Polled mode** — `InitializePolled()` + `Process()`: no kernel tasks. The application calls `Process()` periodically from one context of its own (a task loop or an HRT job); each call applies pending commands and runs the callbacks of expired timers **inline**, never blocks, and returns the ticks until the earliest deadline (`NO_WAIT` if overdue, `WAIT_INFINITE` if no timer is active). The call period is the timer resolution and the callbacks count against the caller's time budget.

`TimerHost` requires `KERNEL_SYNC` (its queues are `sync::Pipe` based). Task mode also needs `KERNEL_DYNAMIC` and cannot be used with `KERNEL_HRT`; polled mode works with `KERNEL_HRT`.

```cpp
// Task mode: weights of the host tasks (strategy-specific), result of the registration
stk::time::TimerHost::Config cfg;
cfg.tick_weight    = stk::sched::SwitchStrategyPT32::MakeWeight(5, 5);   // threshold == priority: no hold
cfg.handler_weight = stk::sched::SwitchStrategyPT32::MakeWeight(4, 4);

if (g_TimerHost.Initialize(&kernel, stk::ACCESS_USER, cfg) != stk::ADD_OK) { /* e.g. no free task slots */ }
```

```cpp
// Polled mode in an HRT kernel: a periodic HRT job drives the timers
g_TimerHost.InitializePolled();

class TimerJob : public stk::Task<256, stk::ACCESS_USER>
{
public:
    void Run()
    {
        for (;;)
        {
            g_TimerHost.Process(); // expired callbacks run inline
            stk::Yield();          // job completed, sleep until the next period
        }
    }
};
// stk::EAddResult res = kernel.AddTask(&job, period_ticks, deadline_ticks, start_delay_ticks);
```

**When to use which:**

| Criterion           |   `PeriodicTrigger`    |                       `TimerHost::Timer`                        |
|---------------------|:----------------------:|:---------------------------------------------------------------:|
| Kernel required     |           No           |                      Yes (`KERNEL_SYNC`)                        |
| `KERNEL_HRT` kernel | Yes (no kernel needed) |                 Polled mode only (`Process()`)                  |
| Task overhead       |     None (polling)     |           1+ shared tasks; none in polled mode                  |
| Timers per instance |           1            |                              Many                               |
| Callback model      | Inline in calling task | Handler task (task mode), inline from `Process()` (polled mode) |
| ISR-safe            |  Yes (single context)  |                 Command API: task context only                  |

For full API tables, `Config` and weight semantics per strategy, polled-mode and HRT examples, watchdog/debounce/runtime-period-change examples, and configuration macros (`STK_TIMER_THREADS_COUNT`, `STK_TIMER_HANDLER_STACK_SIZE`, `STK_TIMER_COUNT_MAX`), see [`include/time/README.md`](include/time/README.md).

---

## `src/arch` — Architecture Implementations

Each file under `src/arch/` implements the `Platform*` class declared in the corresponding header under `include/arch/`. All files are guarded by `#ifdef _STK_ARCH_*` so only the selected back-end is compiled.

| File                                              | Class implemented    | Guard                    |
|---------------------------------------------------|----------------------|--------------------------|
| `src/arch/arm/cortex-m/stk_arch_arm-cortex-m.cpp` | `PlatformArmCortexM` | `_STK_ARCH_ARM_CORTEX_M` |
| `src/arch/risc-v/stk_arch_risc-v.cpp`             | `PlatformRiscV`      | `_STK_ARCH_RISC_V`       |
| `src/arch/x86/win32/stk_arch_x86-win32.cpp`       | `PlatformX86Win32`   | `_STK_ARCH_X86_WIN32`    |

Every implementation file begins with:

```cpp
#include "stk_config.h"   // must be customized and copied to /include by the user
#ifdef _STK_ARCH_*
#include "stk_arch.h"
#include "arch/stk_arch_common.h"
```

The `stk_config.h` note is a reminder: the config file lives in the repository root and must be copied to `include/` and customized for your target before building.

All three files implement the same `IPlatform` interface — `Initialize`, `Start`, `Stop`, `InitStack`, `GetTickResolution`, `ForceContextSwitch`, `ProcessTick` (`ProcessTick(elapsed_ticks)` with `STK_TICKLESS_IDLE`), `ProcessHardFault`, `SetEventOverrider`, `Suspend`, `Resume`, `SetCpuFrequency` — and the `hw::` namespace definitions (`CriticalSection::Enter/Exit`, `SpinLock::Lock/Unlock/TryLock`, `IsInsideISR`, `GetCallerContext`, `HiResClock` constructor and `GetCycles/GetFrequency`).

---

## Dependencies

```
User application code
        │
        ▼
    stk.h  ◄────────────────────────────────────────────────────────┐
        │                                                           │
        ├── stk_helper.h  (Task<>, TaskW<>, free functions)         │
        │       ├── stk_common.h  (IKernel, ITask, etc.)            │
        │       │       ├── stk_linked_list.h  (intrusive list)     │
        │       │       └── stk_defs.h  (macros, stk_config.h)
        │       │               └── stk_version.h  (version macros, optional stk_revision.h)
        │       └── stk_arch.h  (hw:: namespace, arch selection; also includes stk_defs.h)
        │
        ├── strategy/stk_strategy_*.h  (compile-time strategy selection)
        │
        └── Kernel<TMode, TSize, TStrategy, TPlatform>
                │
                ├── TStrategy  (one of the stk_strategy_*.h classes)
                │
                └── TPlatform  (PlatformDefault from the active arch header)
                        │
                        └── src/arch/**/*.cpp  (compiled once per build)

Optional modules (included independently by user code):
    sync/stk_sync.h      → 12 synchronization primitive headers
    memory/stk_memory.h  → MemoryAllocator, BlockMemoryPool, BytePool (+ Static*Pool, PoolPtr)
    time/stk_time.h      → PeriodicTrigger, Stopwatch, TimerHost
```

The kernel itself allocates no heap. All storage — `KernelTask` slots, the sleep trap stack, the optional exit trap stack, the sync object list, and the strategy and platform objects — lives inside the `Kernel` template instance, which is typically declared as a global static.

---

## Quick Start

**Step 1 — Copy and customize `stk_config.h`**

Get the template from the repository root, place it in `include/`, and set your architecture macro:

```cpp
// stk_config.h
#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

#include <your_device.h>       // provides SystemCoreClock, __CORTEX_M, SysTick, etc.

#define _STK_ARCH_ARM_CORTEX_M // or _STK_ARCH_RISC_V / _STK_ARCH_X86_WIN32

// Optional overrides:
// #define STK_SYSTICK_HANDLER  isr_systick   // override if SDK uses non-CMSIS names
// #define STK_PENDSV_HANDLER   isr_pendsv
// #define STK_SVC_HANDLER      isr_svcall

#endif
```

**Step 2 — Define your tasks**

```cpp
#include <stk.h>
#include <sync/stk_sync.h>

stk::sync::Mutex g_Mutex;

class SensorTask : public stk::Task<512, stk::ACCESS_USER>
{
    void Run() override
    {
        while (true)
        {
            g_Mutex.Lock();
            ReadSensor();
            g_Mutex.Unlock();
            stk::SleepMs(100);
        }
    }
};
```

**Step 3 — Instantiate kernel and start**

```cpp
static stk::Kernel<stk::KERNEL_STATIC | stk::KERNEL_SYNC,
                   2,
                   stk::sched::SwitchStrategyRR,
                   stk::PlatformDefault> kernel;

static SensorTask sensor;
static LogTask    logger;

int main()
{
    SystemCoreClockUpdate(); // ARM: must be called before Initialize()

    kernel.Initialize();
    kernel.AddTask(&sensor);
    kernel.AddTask(&logger);
    kernel.Start();          // never returns
}
```

---

## Tickless with your own timer (`STK_EXTERNAL_TICK`)

With `STK_EXTERNAL_TICK=1` and `STK_TICKLESS_IDLE=1` the platform driver does not touch any tick timer. Your interrupt tells the kernel how many ticks have passed, and `ProcessTick()` returns the number of ticks after which it must be called again:

```cpp
// stk_config.h
#define STK_EXTERNAL_TICK 1
#define STK_TICKLESS_IDLE 1
```

The example below is for Cortex-M. `MyTimer_*` stands for your hardware: a free-running 32-bit up-counter which keeps running while the core sleeps, with a compare interrupt which wakes it.

```cpp
#include <stk.h>

// Your timer driver:
uint32_t MyTimer_Count();                // current value of the counter
void     MyTimer_SetAlarm(uint32_t at);  // interrupt at counter == at, at once if 'at' is already in the past
void     MyTimer_ClearFlag();            // clear the compare interrupt flag

#define COUNTS_PER_TICK (1000U)          // 1 ms tick with a 1 MHz counter
#define MAX_SLEEP_TICKS ((stk::Timeout)(0x7FFFFFFFU / COUNTS_PER_TICK)) // keeps the alarm within the counter range

static stk::Kernel<stk::KERNEL_STATIC | stk::KERNEL_SYNC | stk::KERNEL_TICKLESS,
                   2,
                   stk::sched::SwitchStrategyRR,
                   stk::PlatformDefault> g_Kernel;

static uint32_t s_last; // counter value at the last tick boundary given to the kernel

extern "C" void MyTimer_IRQHandler()
{
    MyTimer_ClearFlag();

    const stk::IKernel::EKernelState state = g_Kernel.GetState();

    if (state == stk::IKernel::KSTATE_SUSPENDED)
        return; // see Suspend/Resume below

    if ((state != stk::IKernel::KSTATE_RUNNING) && (state != stk::IKernel::KSTATE_LOCKED))
    {
        s_last = MyTimer_Count(); // not started yet: try again in one tick
        MyTimer_SetAlarm(s_last + COUNTS_PER_TICK);
        return;
    }

    const uint32_t elapsed = (MyTimer_Count() - s_last) / COUNTS_PER_TICK;
    s_last += elapsed * COUNTS_PER_TICK; // the remainder is kept: no drift

    stk::Timeout next = g_Kernel.GetPlatform()->ProcessTick(static_cast<stk::Timeout>(elapsed));
    if (next > MAX_SLEEP_TICKS)
        next = MAX_SLEEP_TICKS; // calling earlier than requested is allowed

    MyTimer_SetAlarm(s_last + static_cast<uint32_t>(next) * COUNTS_PER_TICK);
}

void StartKernel() // call from main() after SystemCoreClockUpdate() and your timer's initialization
{
    static SensorTask sensor; // tasks as in Quick Start
    static LogTask    logger;

    g_Kernel.Initialize(COUNTS_PER_TICK); // tick resolution in microseconds, must match the timer
    g_Kernel.AddTask(&sensor);
    g_Kernel.AddTask(&logger);

    // same (lowest) priority as PendSV
    NVIC_SetPriority(MyTimer_IRQn, (1U << __NVIC_PRIO_BITS) - 1U);
    NVIC_EnableIRQ(MyTimer_IRQn);

    s_last = MyTimer_Count();
    MyTimer_SetAlarm(s_last + COUNTS_PER_TICK);

    g_Kernel.Start(); // never returns
}
```

**Waking a task from another interrupt.** The alarm which is already set does not move when another ISR signals a semaphore (or wakes a task in any other way) while the core is idle. Pend the timer interrupt after it, otherwise the task waits until that alarm:

```cpp
extern "C" void MySensor_IRQHandler()
{
    g_DataReady.Signal();             // stk::sync::Semaphore
    NVIC_SetPendingIRQ(MyTimer_IRQn); // MyTimer_IRQHandler() re-arms the alarm, the task runs on the next tick
}
```

**Suspend/Resume.** `Suspend()` does not stop your timer. After a `Suspend()`, give `Resume()` all ticks which passed since the last `ProcessTick()` call and restart the alarm for one tick:

```cpp
const uint32_t slept = (MyTimer_Count() - s_last) / COUNTS_PER_TICK;
s_last += slept * COUNTS_PER_TICK;

g_Kernel.GetPlatform()->Resume(static_cast<stk::Timeout>(slept));
MyTimer_SetAlarm(s_last + COUNTS_PER_TICK);
```

On RISC-V the logic is the same, only the interrupt setup and pending calls differ; see also the rules for `STK_EXTERNAL_TICK` in [the port's README](include/arch/risc-v/README.md).

---

## Configuration Reference (stk_config.h)

All macros below can be defined in `stk_config.h`. Macros marked **required** must be set; all others have the shown defaults.

| Macro                          |        Default         | Description                                                                                                                                                                                                                                                          |
|--------------------------------|:----------------------:|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `_STK_ARCH_ARM_CORTEX_M`       |           —            | **Required (one arch)** — select ARM Cortex-M port                                                                                                                                                                                                                   |
| `_STK_ARCH_RISC_V`             |           —            | **Required (one arch)** — select RISC-V port                                                                                                                                                                                                                         |
| `_STK_ARCH_X86_WIN32`          |           —            | **Required (one arch)** — select x86 Win32 simulation port                                                                                                                                                                                                           |
| `STK_TICKLESS_IDLE`            |          `0`           | `1` = enable tickless low-power idle                                                                                                                                                                                                                                 |
| `STK_TICKLESS_USE_ARM_DWT`     |          `1`           | `1` = use DWT for tickless drift correction (Cortex-M3+)                                                                                                                                                                                                             |
| `STK_TICKLESS_TICKS_MAX`       |         `1000`         | Maximum ticks the timer may be suppressed per idle interval                                                                                                                                                                                                          |
| `STK_ARCH_CPU_COUNT`           |          `1`           | Number of CPU cores (SMP)                                                                                                                                                                                                                                            |
| `STK_ARCH_GET_CPU_ID()`        |          `0`           | Expression returning the calling core's index                                                                                                                                                                                                                        |
| `STK_CORE_FREQ_UNIFIED`        |          `1`           | `1` = all CPU cores share the same clock frequency. Set `0` on SMP targets with independent per-core clocks and call `IPlatform::SetCpuFrequency(core_id, frequency)` to report each core's frequency at runtime                                                     |
| `STK_STACK_SIZE_MIN`           |     arch-dependent     | Minimum stack size in `Word` elements (see [stk_defs.h](#stk_defsh--compiler--configuration-foundations) for the per-architecture values)                                                                                                                                                                                                                                |
| `STK_SLEEP_TRAP_STACK_SIZE`    |  `STK_STACK_SIZE_MIN`  | Sleep trap stack size                                                                                                                                                                                                                                                |
| `STK_STACK_MEMORY_ALIGN`       |     arch-dependent     | Required stack buffer alignment (bytes)                                                                                                                                                                                                                              |
| `STK_STACK_GUARD`              |          `1`           | `1` = kernel checks stack health on every context switch                                                                                                                                                                                                             |
| `STK_CS_NESTINGS_MAX`          |          `16`          | Maximum critical section nesting depth                                                                                                                                                                                                                               |
| `STK_STRICT_COMPLIANCY`        |          `0`           | `1` = disable workarounds that break MISRA/safety-critical rules                                                                                                                                                                                                     |
| `STK_TLS`                      |          `0`           | `1` = enable per-task thread-local storage                                                                                                                                                                                                                           |
| `STK_TLS_PREFER_REGISTER`      |  `0` (`1` on RISC-V)   | `1` = keep the TLS pointer in a CPU register (`r9`/`tp`) instead of `Stack::tls`                                                                                                                                                                                     |
| `STK_MPU`                      |          `0`           | `1` = enable MPU (Cortex-M) / PMP (RISC-V) support                                                                                                                                                                                                                   |
| `STK_MPU_STACK_GUARD`          |          `0`           | `1` = give each task `STK_MPU_TASK_REGIONS` dynamic MPU/PMP regions (auto stack guard + app-defined), reprogrammed every context switch. Requires `STK_MPU=1`                                                                                                        |
| `STK_MPU_TASK_REGIONS`         |          `2`           | Dynamic MPU regions per task when `STK_MPU_STACK_GUARD=1`: `2`, `4`, `6`, `8`, `12` or `16`. One region is always the automatic stack guard (region 0 on Cortex-M, the last used slot on RISC-V); the rest are supplied via `ITask::GetMpuRegions()`                 |
| `STK_RISCV_USER_MODE`          |   follows `STK_MPU`    | RISC-V: `1` = `ACCESS_USER` tasks run in U-mode (can be used without `STK_MPU`, see [PMP Configuration API](#pmp-configuration-api))                                                                                                                                 |
| `STK_SEGGER_SYSVIEW`           |          `0`           | `1` = enable SEGGER SystemView tracing                                                                                                                                                                                                                               |
| `STK_SYNC_DEBUG_NAMES`         |          `0`           | `1` = enable debug names for sync objects                                                                                                                                                                                                                            |
| `STK_SYNC_WAIT_ORDER_DEFAULT`  | `stk::WAIT_ORDER_AUTO` | Default `EWaitOrder` of all sync objects (`SyncObjectBase`). `WAIT_ORDER_AUTO` defers to the order the kernel recommends for its mode and strategy; define as `stk::WAIT_ORDER_FIFO` to keep arrival order everywhere. Overridable per object, see [Wait order](#wait-order) |
| `STK_SYSTICK_HANDLER`          |   `SysTick_Handler`    | ARM: SysTick ISR symbol name                                                                                                                                                                                                                                         |
| `STK_PENDSV_HANDLER`           |    `PendSV_Handler`    | ARM: PendSV ISR symbol name                                                                                                                                                                                                                                          |
| `STK_SVC_HANDLER`              |     `SVC_Handler`      | ARM/RISC-V: SVC/exception handler symbol name                                                                                                                                                                                                                        |
| `STK_TIMER_THREADS_COUNT`      |          `1`           | TimerHost: number of callback handler tasks                                                                                                                                                                                                                          |
| `STK_TIMER_HANDLER_STACK_SIZE` |         `256`          | TimerHost: handler task stack size (words)                                                                                                                                                                                                                           |
| `STK_TIMER_COUNT_MAX`          |          `32`          | TimerHost: max concurrently active timers                                                                                                                                                                                                                            |
| `STK_PANIC_HANDLER(id)`        |       spin loop        | Override with a platform-specific fault handler                                                                                                                                                                                                                      |
