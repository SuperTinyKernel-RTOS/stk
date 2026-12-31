# STK Scheduling Strategies

**Path:** `stk/include/strategy/`

Each strategy is a standalone header-only class that derives from `ITaskSwitchStrategy`. The kernel is templated on the strategy type, so you select a scheduling policy at compile time with zero runtime overhead. Strategy functions are non-virtual templates on the task type (`GetNext<TTask>()`, `OnTaskSleep(TTask *)`, ...): the kernel passes its final task type so per-task calls are direct, other code calls them with `IKernelTask`, e.g. `strategy->GetNext<IKernelTask>()`.

All strategies and the priority bitmap types live in the `stk::sched` namespace. Names in the tables and descriptions below are given without the `stk::sched::` prefix.

---

## Strategy Overview

| File                        | Class                                          | Alias                                                  | Availability  |
|-----------------------------|------------------------------------------------|--------------------------------------------------------|---------------|
| `stk_strategy_rrobin.h`     | `SwitchStrategyRoundRobin`                     | `SwitchStrategyRR` / `SwitchStrategyRR_NSY` ¹          | ✅ Free (MIT)  |
| `stk_strategy_swrrobin.h`   | `SwitchStrategySmoothWeightedRoundRobin`       | `SwitchStrategySWRR` / `SwitchStrategySWRR_NSY` ¹      | ✅ Free (MIT)  |
| `stk_strategy_fpriority.h`  | `SwitchStrategyFixedPriority<N>`               | `SwitchStrategyFP32` / `SwitchStrategyFP64` + `_NSY` ¹ | ✅ Free (MIT)  |
| `stk_strategy_pthreshold.h` | `SwitchStrategyPreemptionThreshold<N>`         | `SwitchStrategyPT32` / `SwitchStrategyPT64` + `_TS` ²  | ✅ Free (MIT)  |
| `stk_strategy_edf.h`        | `SwitchStrategyEDF`                            | —                                                      | ✅ Free (MIT)  |
| `stk_strategy_monotonic.h`  | `SwitchStrategyMonotonic<Type>`                | `SwitchStrategyRM` / `SwitchStrategyDM`                | ✅ Free (MIT)  |
| `stk_strategy_mcas.h`       | `SwitchStrategyMCAS`                           | —                                                      | 🔒 Commercial |
| `stk_strategy_mcas4.h`      | `SwitchStrategyMCAS4`                          | —                                                      | 🔒 Commercial |

¹ `_NSY` = **N**o-**S**leep **Y**ield variant (`SwitchStrategyFixedPriority<N, true>`): `Yield()` keeps the task runnable instead of putting it to sleep for one tick. The long form of the Round-Robin variant is `SwitchStrategyRoundRobinNoSleepYield`. See [Yield Behaviour](#yield-behaviour).

² `_TS` = **T**ime-**S**lice variant (`SwitchStrategyPreemptionThreshold<N, true>`, available as `SwitchStrategyPT32_TS` and `SwitchStrategyPT64_TS`): per-task time-slice quanta for use with `KERNEL_TIMESLICE`. See [Time-slicing](#time-slicing-switchstrategypt32_ts).

---

## Free Strategies

### Round-Robin (`SwitchStrategyRR`)
**File:** `stk_strategy_rrobin.h`

The simplest fair scheduling policy. Each runnable task is given one time slice (one kernel tick) in turn, cycling continuously. Tasks that call `Sleep()` are moved to a separate sleep list and skipped until they wake.

**Algorithm:** An intrusive circular list with a single cursor (`m_prev`). `GetNext()` advances the cursor one step — O(1) per tick. When the task under the cursor leaves the runnable set (sleep/removal) the cursor is repositioned so the rotation continues uninterrupted; removing any other task leaves the rotation untouched.

**No-sleep yield (`SwitchStrategyRR_NSY`):** `Yield()` keeps the task runnable and the cursor is set to the yielding task, so the next tick goes to its successor (or back to the task itself if it is the only runnable one).

**Capability flags:** `WEIGHT_API = 0`, `SLEEP_EVENT_API = 1`, `NOSLEEP_YIELD_API = 0` (`1` for `_NSY`), `WAIT_ORDER_HINT = WAIT_ORDER_FIFO`

**Best for:**
- Simple systems where all tasks are considered equal.
- Prototyping, early bring-up, and systems with no real-time deadline requirements.
- Small, fixed task counts.

---

### Smooth Weighted Round-Robin (`SwitchStrategySWRR`)
**File:** `stk_strategy_swrrobin.h`

Proportional CPU distribution with burst-free interleaving. A task with weight 3 receives three times as much CPU time as one with weight 1, but the extra slices are spread evenly across time rather than delivered in a block.

**Algorithm:** Each task carries a static weight and a dynamic *current weight*. Per `GetNext()` call: (1) increment every runnable task's current weight by its static weight; (2) select the task with the highest current weight; (3) deduct the total runnable weight sum from the winner. O(n) per tick. On wake-up, the task receives a boost (`current_weight = total_weight`) so it is scheduled on the very next tick, preventing I/O-bound starvation.

**No-sleep yield (`SwitchStrategySWRR_NSY`):** `Yield()` keeps the task runnable. The next selection excludes the yielding task (one-shot), unless it is the only runnable task. It still accrues its static weight in that step, so the proportional accounting is preserved.

**Run-time weight change:** `stk::SetWeight()` changes a task's share while it runs or sleeps. The accumulated current weight is preserved; a sleeping task's new weight is counted when it wakes.

**Capability flags:** `WEIGHT_API = 1`, `SLEEP_EVENT_API = 1`, `RUNTIME_WEIGHT_API = 1`, `NOSLEEP_YIELD_API = 0` (`1` for `_NSY`), `WAIT_ORDER_HINT = WAIT_ORDER_FIFO` (a weight is a CPU share, not urgency)

**Best for:**
- Mixed workloads with meaningfully different CPU demands.
- Systems that need proportional fairness without bursty scheduling artefacts.
- Applications upgrading from plain Round-Robin that need finer CPU share control.

---

### Fixed-Priority (`SwitchStrategyFP32` / `SwitchStrategyFP64`)
**File:** `stk_strategy_fpriority.h`

Classic fixed-priority preemptive scheduling. Tasks are assigned a numeric priority (0 = lowest; 31 = highest for the `FP32` alias, 63 for `FP64`). The highest-priority runnable task always executes. Equal-priority tasks share the CPU in round-robin.

**Algorithm:** A ready bitmap where bit *i* is set whenever priority level *i* has at least one runnable task. `GetNext()` finds the highest set bit in O(1) via `CountLeadingZeros()` (a 64-bit bitmap is scanned as two 32-bit halves, a multi-word `PriorityBitmap<>` as a summary word plus one word), then advances the per-level round-robin cursor. The template parameter `MAX_PRIORITIES` can be 1 up to the capacity of the bitmap type (32 for `uint32_t`, 64 for `uint64_t`, up to 1024 for `PriorityBitmap<>`, see [Priority bitmap](#priority-bitmap-stk_priority_bitmaph)). The bitmap type is the third template parameter (`SwitchStrategyFixedPriority<MAX_PRIORITIES, NoSleepYield, ReadyBitmap>`) and defaults to `uint32_t` for up to 32 priorities, `uint64_t` for up to 64 and `PriorityBitmap<>` above that, so `SwitchStrategyFP32` is unchanged, `SwitchStrategyFP64` (`SwitchStrategyFixedPriority<64>`) uses a 64-bit bitmap and e.g. `SwitchStrategyFixedPriority<200>` or `SwitchStrategyFixedPriority<1024>` work without further configuration. A task's priority is its weight (`GetWeight()`), which must be in [0, `MAX_PRIORITIES` - 1] (asserted). Every level costs one task list head and one cursor pointer in the strategy, so its RAM grows linearly with `MAX_PRIORITIES`. On 32-bit targets a 64-bit bitmap costs two registers and a two-step scan, prefer `FP32` unless more than 32 levels are needed.

**No-sleep yield (`SwitchStrategyFP32_NSY`, `SwitchStrategyFP64_NSY`):** `Yield()` keeps the task runnable and hands the CPU to the next task at the **same** priority level (or continues if the task is alone at its level). A yield never hands the CPU to a lower priority level, unlike the legacy sleep-based yield.

**Priority constants:** the class provides ready-made levels scaled to `MAX_PRIORITIES`: `PRIORITY_HIGHEST` (`MAX_PRIORITIES - 1`), `PRIORITY_HIGH`, `PRIORITY_ABOVE_NORMAL`, `PRIORITY_NORMAL` (`MAX_PRIORITIES / 2`), `PRIORITY_BELOW_NORMAL`, `PRIORITY_LOWER`, `PRIORITY_ABOVE_LOWEST` and `PRIORITY_LOWEST` (0), e.g. `SwitchStrategyFP32::PRIORITY_HIGH` (23 on `FP32`).

**Capability flags:** `WEIGHT_API = 1` (weight = priority level), `SLEEP_EVENT_API = 1`, `PRIORITY_INHERITANCE_API = 1`, `RUNTIME_WEIGHT_API = 1`, `NOSLEEP_YIELD_API = 0` (`1` for `_NSY`), `WAIT_ORDER_HINT = WAIT_ORDER_PRIORITY`

**Best for:**
- Systems with clearly defined task importance tiers.
- Hard real-time workloads where specific tasks must always take precedence.
- Developers migrating from FreeRTOS, Zephyr, or ThreadX.

---

### Preemption-Threshold (`SwitchStrategyPT32` / `SwitchStrategyPT64`)
**File:** `stk_strategy_pthreshold.h`

Fixed-priority scheduling with ThreadX-style preemption-threshold. Each task has a priority *P* and a threshold *T* ≥ *P*; while it runs it can be preempted only by tasks whose priority is strictly greater than *T*. With *T* = *P* a task behaves exactly like a normal fixed-priority task. Priorities follow the STK convention (higher number = higher priority); use `FromThreadX()` to convert ThreadX (priority, threshold) pairs.

**Algorithm:** Same per-level round-robin structure as Fixed-Priority (ready bitmap, O(1) level selection) plus a *held* bitmap. All bitmaps (ready, held and, with `_TS`, advance) share one type, the third template parameter `ReadyBitmap` (`SwitchStrategyPreemptionThreshold<MAX_PRIORITIES, TIMESLICE, ReadyBitmap>`), which defaults to `uint32_t` for up to 32 priorities, `uint64_t` for up to 64 and `PriorityBitmap<>` above that. `SwitchStrategyPT64` / `SwitchStrategyPT64_TS` provide 64 priority levels. A task becomes *held* when it is selected while *T* > *P*. A held task keeps (or resumes) the CPU as long as no ready task is above its threshold, and is never time-sliced. The hold ends when the task sleeps, is removed, yields, or its threshold is lowered to its priority. Priority and threshold are packed into the task weight as `(priority << 16) | threshold`, 16 bits each (`MakeWeight()` / `FromThreadX()`); the weight is a signed `int32_t`, so the priority stays in [0, 32767]. The number of levels is bounded by the bitmap type: up to 1024 with the default `PriorityBitmap<>`. Priority inheritance raises the effective priority only; the effective threshold is `max(configured threshold, current priority)`. The threshold can be changed at run-time with `ChangeThreshold()` (equivalent of `tx_thread_preemption_change`). `Yield()` is always handled by the strategy (`tx_thread_relinquish` semantics): the hold is released and the CPU goes to the next task of the same priority.

#### Time-slicing (`SwitchStrategyPT32_TS`)

`SwitchStrategyPT32_TS` (`SwitchStrategyPreemptionThreshold<32, true>`; `SwitchStrategyPT64_TS` for 64 levels) adds ThreadX-style per-task time-slices. Use it with the `KERNEL_TIMESLICE` kernel mode (not compatible with `KERNEL_HRT`):

```cpp
static stk::Kernel<stk::KERNEL_STATIC | stk::KERNEL_TIMESLICE, 3, stk::sched::SwitchStrategyPT32_TS, stk::PlatformDefault> kernel;
```

- **Quantum:** returned by `ITask::GetTimeSlice()` (ticks, read once when the task is added); `NO_TIME_SLICE` (default) means the task runs until it blocks, yields or is preempted. Change it at run-time with `stk::SetTimeSlice()` / `IKernelService::SetTimeSlice()` (equivalent of `tx_thread_time_slice_change`), which also reloads the slice.
- **Rotation:** `GetNext()` is *sticky*: the selected task keeps the CPU until its quantum expires (`OnTaskTimeSlice()`), it yields, or it leaves the runnable set. Only the highest ready priority level is rotated, a lower level never runs while a higher one is ready. When the quantum expires the level rotates to the next task of the same priority; a task alone at its level just continues with a fresh slice.
- **Held tasks are not time-sliced** (as in ThreadX): a task holding its threshold (*T* > *P*) keeps the CPU until it sleeps, yields or is removed. The slice is reloaded when a task goes to sleep or yields.
- **Without `_TS`** (`SwitchStrategyPT32`) the slice is fixed at 1 tick: every `GetNext()` rotates the highest ready level.

**Capability flags:** `WEIGHT_API = 1` (weight = encoded priority/threshold), `SLEEP_EVENT_API = 1`, `PRIORITY_INHERITANCE_API = 1`, `RUNTIME_WEIGHT_API = 1`, `NOSLEEP_YIELD_API = 1`, `TIMESLICE_API = 0` (`1` for `_TS`), `WAIT_ORDER_HINT = WAIT_ORDER_PRIORITY_PACKED` (priority = high 16 bits of the weight, threshold ignored)

**Differences from ThreadX:** STK priority numbering, the number of priority levels is limited by the bitmap type (32 for `PT32`, 64 for `PT64`, up to 1024 with `PriorityBitmap<>`); without `_TS` the time slice is fixed at 1 tick with no per-task length, with `_TS` the quantum is in kernel ticks.

**Best for:**
- Protecting short sequences of cooperating tasks from preemption by mid-priority tasks without using mutexes, and reducing needless context switches.
- Migrating ThreadX applications that rely on preemption-threshold.

---

### Priority bitmap (`stk_priority_bitmap.h`)
**File:** `stk_priority_bitmap.h`

The bitmap-based priority strategies (`SwitchStrategyFixedPriority`, `SwitchStrategyPreemptionThreshold`) do not touch the bitmap directly, all operations go through `stk::sched::PriorityBitmapTraits<T>`, so the bitmap type can be replaced without changing the scheduling logic:

- **Native integers:** `uint8_t`, `uint16_t`, `uint32_t` and `uint64_t` are supported out of the box. The default type is selected by `stk::sched::ReadyBitmapSelect`: `uint32_t` for up to 32 priorities, `uint64_t` for up to 64, `PriorityBitmap<>` above that.
- **65 to 1024 priorities:** `stk::sched::PriorityBitmap<BITS>` (BITS = 96, 128, 160, 192, 224, 256, ..., 1024, i.e. 64 + x * 32; any multiple of 32 up to 1024 is accepted, the limit is the 32-bit summary word). It is a two-level bitmap: an array of 32-bit words plus a 32-bit summary word with one bit per non-zero word, so `Set()`, `Clear()`, `IsEmpty()` and `HighestSet()` stay O(1) (at most two `CountLeadingZeros()` calls, no loops). It occupies `BITS / 8 + 4` bytes (36 bytes for 256 priorities, 132 bytes for 1024). It is selected automatically, `SwitchStrategyFixedPriority<200>` uses `PriorityBitmap<224>`, or can be given explicitly: `SwitchStrategyFixedPriority<256, false, PriorityBitmap<256>>`.
- **Custom bitmaps:** write a bitmap class (default-constructible into the empty state) and a full specialization of `PriorityBitmapTraits` for it, then pass it as the last template parameter, e.g. `SwitchStrategyFixedPriority<128, false, MyBitmap>`. The specialization provides `CAPACITY`, `Set()`, `Clear()`, `IsSet()`, `IsEmpty()` and `HighestSet()` (index of the most significant set bit):

```cpp
namespace stk {
namespace sched {
template <> struct PriorityBitmapTraits<MyBitmap>
{
    enum { CAPACITY = 128 };
    static void     Set(MyBitmap &b, uint32_t bit);
    static void     Clear(MyBitmap &b, uint32_t bit);
    static bool     IsSet(const MyBitmap &b, uint32_t bit);
    static bool     IsEmpty(const MyBitmap &b);
    static uint32_t HighestSet(const MyBitmap &b); // b is not empty
};
} // namespace sched
} // namespace stk
```

- **Compile-time check:** instantiating a strategy with `MAX_PRIORITIES` outside `[1, CAPACITY]` fails with a `static_assert`. Both `SwitchStrategyFixedPriority` and `SwitchStrategyPreemptionThreshold` support up to 1024 levels with the stock bitmaps (the largest `PriorityBitmap<>`). Beyond that a custom bitmap can be used, up to 32768 levels: `SwitchStrategyFixedPriority` stores the priority as `uint16_t`, and `SwitchStrategyPreemptionThreshold` packs priority and threshold into one `int32_t` task weight as two 16-bit fields, keeping the priority below 32768. `MAX_PRIORITIES` is a `uint16_t` template parameter for this reason. Note that RAM grows linearly with `MAX_PRIORITIES` (a task list head and a cursor per level, plus a held-task pointer per level for `SwitchStrategyPreemptionThreshold`).

---

### Earliest Deadline First (`SwitchStrategyEDF`)
**File:** `stk_strategy_edf.h`

Dynamic scheduling that always runs the task closest to missing its deadline. EDF is provably optimal for single-processor systems — if a feasible schedule exists, EDF will find it.

**Algorithm:** O(n) linear scan over runnable tasks each tick, comparing `GetHrtRelativeDeadline()` (= deadline − elapsed duration). The task with the minimum value wins. Ties go to the task nearest the list head: tasks keep the order in which they were added, except that a task which sleeps and wakes is re-appended at the back (implementation-defined, not guaranteed stable across versions). No per-task state is maintained between ticks. Requires `KERNEL_HRT` mode; outside it every relative deadline is 0, so the first runnable task always wins and the others starve until it sleeps.

**Capability flags:** `WEIGHT_API = 0`, `SLEEP_EVENT_API = 1`, `WAIT_ORDER_HINT = WAIT_ORDER_DEADLINE`

**Best for:**
- Hard real-time systems where deadlines vary and fixed-priority assignment is difficult.
- Systems that need to push processor utilisation close to 100%.
- Tasks with similar priorities but differing deadlines.

---

### Rate-Monotonic & Deadline-Monotonic (`SwitchStrategyRM` / `SwitchStrategyDM`)
**File:** `stk_strategy_monotonic.h`

Two classic static-priority real-time algorithms in a single templated class:

- **Rate-Monotonic (RM)** — shorter period → higher fixed priority. Optimal among all fixed-priority policies for independent periodic tasks.
- **Deadline-Monotonic (DM)** — shorter deadline → higher fixed priority. Generalises RM, optimal when deadlines ≤ periods.

**Algorithm:** `AddTask()` performs an O(n) insertion sort by `GetHrtPeriodicity()` (RM) or `GetHrtDeadline()` (DM). `GetNext()` simply returns the first non-sleeping task from the sorted list. Sleeping tasks stay in-place and are skipped inline — no separate sleep list. Includes a `SchedulabilityCheck::IsSchedulableWCRT()` companion utility for offline WCRT analysis. Requires `KERNEL_HRT` mode.

**Capability flags:** `WEIGHT_API = 0`, `SLEEP_EVENT_API = 0`, `WAIT_ORDER_HINT = WAIT_ORDER_PERIOD` for RM, `WAIT_ORDER_DEADLINE_FIXED` for DM

**Best for:**
- Strictly periodic hard real-time workloads (control loops, sensor sampling, comms protocols).
- Systems requiring formal schedulability guarantees and offline WCRT analysis.
- Safety-critical applications where static, certified priority assignment is mandatory.

---

## Commercial Strategies

The following strategies are **not included** in the open-source repository. They are available to commercial licensees only.

For licensing enquiries contact: **[contact@supertinykernel.org](mailto:contact@supertinykernel.org)**

---

### Mixed-Criticality Adaptive Scheduler — 2-level (`SwitchStrategyMCAS`)
**File:** `stk_strategy_mcas.h` | 🔒 **Commercial License**

A two-level mixed-criticality scheduler combining SWRR fairness within each criticality group with automatic escalation to a protected safety mode on budget overrun. Tasks are tagged LO or HI in the upper byte of their weight value. In normal mode both groups share CPU at a configurable ratio (default 60 % HI / 40 % LO) via token-bucket interleaving. When a HI task overruns its budget for more than a configurable streak of consecutive ticks, the scheduler escalates: LO tasks are suspended in-place (no list mutation) and only HI tasks run until a cooldown period passes.

**Capability flags:** `WEIGHT_API = 1`, `SLEEP_EVENT_API = 1`, `DEADLINE_MISSED_API = 1`, `NOSLEEP_YIELD_API = 0`

**Best for:** Systems mixing safety-critical and best-effort tasks — automotive ECUs, industrial controllers, medical devices — that need guaranteed CPU isolation for critical work under overload.

---

### Mixed-Criticality Adaptive Scheduler — 4-level with Elastic Shares (`SwitchStrategyMCAS4`)
**File:** `stk_strategy_mcas4.h` | 🔒 **Commercial License**

A generalisation of MCAS to four criticality levels (CRIT_0–CRIT_3) with cascade escalation, cascade recovery, and per-group elastic share adaptation driven by an EWMA execution-pressure estimator. Overruns at level K raise the mode to K (not unconditionally to the top); recovery decrements one level at a time with per-level cooldown counters. Under load, a group can borrow token-percent from its immediate lower-criticality neighbour, increasing effective CPU share without altering WCRT guarantees. Includes a `SchedulabilityCheckMCAS4` companion for offline WCRT analysis.

**Capability flags:** `WEIGHT_API = 1`, `SLEEP_EVENT_API = 1`, `DEADLINE_MISSED_API = 1`, `NOSLEEP_YIELD_API = 0`

**Best for:** Multi-function domain controllers, high-integrity industrial automation, and platform software hosting both safety and non-safety partitions — wherever more than two criticality tiers are needed or static share allocation is too conservative.

---

## Choosing a Strategy
```
Is CPU time equal for all tasks?
├── Yes → SwitchStrategyRR
└── No
    ├── Static weights, proportional fairness  → SwitchStrategySWRR
    ├── Hard priorities, classic RTOS model    → SwitchStrategyFP32 (SwitchStrategyFP64 for 33–64 levels, SwitchStrategyFixedPriority<N> up to 1024)
    ├── Hard priorities + preemption-threshold → SwitchStrategyPT32 (SwitchStrategyPT64 for 33–64 levels, SwitchStrategyPreemptionThreshold<N> up to 1024)
    ├── ...and per-task time-slices (ThreadX-like) → SwitchStrategyPT32_TS / PT64_TS (SwitchStrategyPreemptionThreshold<N, true> up to 1024) + KERNEL_TIMESLICE
    ├── Periodic tasks, formal guarantees      → SwitchStrategyRM / SwitchStrategyDM
    ├── Dynamic deadlines, max utilisation     → SwitchStrategyEDF
    ├── Mixed-criticality (2-level)            → SwitchStrategyMCAS   [commercial]
    └── Mixed-criticality (4-level)            → SwitchStrategyMCAS4  [commercial]
```

---

## Yield Behaviour

`Yield()` behaves differently depending on the kernel mode and the strategy (`NOSLEEP_YIELD_API`):

| Mode / strategy                                  | Behaviour of `Yield()`                                                                                       |
|--------------------------------------------------|--------------------------------------------------------------------------------------------------------------|
| Non-HRT, `NOSLEEP_YIELD_API = 0` (default)       | Legacy yield: the task sleeps for one tick (`YIELD_TICKS`); lower-priority tasks may run during that tick.   |
| Non-HRT, `MCAS`, `MCAS4`                         | Legacy yield (`NOSLEEP_YIELD_API = 0`).                                                                      |
| Non-HRT, `RR_NSY`                                | Task stays runnable; the CPU goes to the next task in rotation.                                              |
| Non-HRT, `SWRR_NSY`                              | Task stays runnable; it is skipped in the next selection (unless it is the only runnable task).              |
| Non-HRT, `FP32_NSY`, `FP64_NSY`                  | Task stays runnable; the CPU goes to the next task of the **same** priority only.                            |
| Non-HRT, `PT32`, `PT32_TS`, `PT64`, `PT64_TS`    | Always handled by the strategy; releases the task's threshold hold, then as `FP32_NSY`. `_TS` also restarts the slice. |
| HRT (`EDF`, `RM`, `DM`)                          | `Yield()` signals completion of the current job: the task sleeps until its next period. Flag is ignored.     |

If a strategy declines a yield (for example the task is not in its runnable set), the kernel falls back to the legacy one-tick sleep.

---

## Capability Flags Reference

| Flag                       | Value | Meaning                                                                                                                                 |
|----------------------------|:-----:|-----------------------------------------------------------------------------------------------------------------------------------------|
| `WEIGHT_API`               | `0`   | Strategy ignores `GetWeight()` / `SetCurrentWeight()`                                                                                   |
| `WEIGHT_API`               | `1`   | Strategy uses `GetWeight()` for priority or SWRR weighting                                                                              |
| `SLEEP_EVENT_API`          | `0`   | Strategy does **not** use `OnTaskSleep()` / `OnTaskWake()`                                                                              |
| `SLEEP_EVENT_API`          | `1`   | Strategy **requires** `OnTaskSleep()` / `OnTaskWake()` from the kernel                                                                  |
| `PRIORITY_INHERITANCE_API` | `0`   | Strategy does not handle `OnTaskWeightChange()` events                                                                                  |
| `PRIORITY_INHERITANCE_API` | `1`   | Strategy handles `OnTaskWeightChange()` (priority inheritance, `SetWeight()`); requires `WEIGHT_API = 1`                                |
| `RUNTIME_WEIGHT_API` (optional) | `0` / `1` | `1`: strategy handles `OnTaskWeightChange()` for `SetWeight()`; requires `WEIGHT_API = 1`. If omitted it equals `PRIORITY_INHERITANCE_API` |
| `NOSLEEP_YIELD_API`        | `0`   | Kernel performs the legacy yield: the task sleeps for one tick                                                                          |
| `NOSLEEP_YIELD_API`        | `1`   | Strategy implements `OnTaskYield()`; the yielding task stays runnable (non-HRT modes only)                                              |
| `TIMESLICE_API`            | `0`   | Strategy does not support `KERNEL_TIMESLICE` (`OnTaskTimeSlice()` is never called)                                                      |
| `TIMESLICE_API`            | `1`   | `GetNext()` is sticky (does not rotate same-priority peers itself) and `OnTaskTimeSlice()` rotates them; required by `KERNEL_TIMESLICE` |
| `WAIT_ORDER_HINT` (optional) | an `EWaitOrder` | Wait order used by synchronization objects with `WAIT_ORDER_AUTO` (the default): what "most urgent" means for this strategy. If omitted the kernel derives it, see [Wait Order Hint](#wait-order-hint) |

---

## Wait Order Hint

`stk::sync` objects choose which blocked task to serve next by an `EWaitOrder` policy. With the default `WAIT_ORDER_AUTO` the choice is delegated to the strategy through the optional `WAIT_ORDER_HINT` constant of its `EConfig` (see [`include/sync/README.md`](../sync/README.md#wait-order)). Only the strategy knows what "urgent" means for it, e.g. a weight is a priority in Fixed-Priority but a CPU share in SWRR, where serving the largest weight first would starve the small shares.

| Strategy                                                           | `WAIT_ORDER_HINT`            | Waiter served first                              |
|--------------------------------------------------------------------|------------------------------|--------------------------------------------------|
| `SwitchStrategyRR`                                                 | `WAIT_ORDER_FIFO`            | Longest-waiting                                  |
| `SwitchStrategySWRR`                                               | `WAIT_ORDER_FIFO`            | Longest-waiting                                  |
| `SwitchStrategyFP32` / `FP64` / `FixedPriority<N>`                 | `WAIT_ORDER_PRIORITY`        | Highest effective weight (inherited included)    |
| `SwitchStrategyPT32` / `PT64` / `PreemptionThreshold<N>` (+ `_TS`) | `WAIT_ORDER_PRIORITY_PACKED` | Highest priority (high 16 bits of the weight)    |
| `SwitchStrategyEDF`                                                | `WAIT_ORDER_DEADLINE`        | Least remaining relative deadline                |
| `SwitchStrategyRM`                                                 | `WAIT_ORDER_PERIOD`          | Shortest period                                  |
| `SwitchStrategyDM`                                                 | `WAIT_ORDER_DEADLINE_FIXED`  | Shortest configured deadline                     |

The hint is **optional**: a strategy that does not declare it (a user-defined one, and presumably the commercial MCAS/MCAS4, whose sources are not covered here) keeps compiling and the kernel classifies it by mode and capabilities: `KERNEL_HRT` gives `WAIT_ORDER_DEADLINE`; `WEIGHT_API = 1` together with `PRIORITY_INHERITANCE_API = 1` gives `WAIT_ORDER_PRIORITY`; anything else gives `WAIT_ORDER_FIFO`. Declare the hint when that guess would be wrong, for example a custom rate-monotonic strategy should use `WAIT_ORDER_PERIOD` rather than the remaining deadline. The `WAIT_ORDER_DEADLINE`, `WAIT_ORDER_PERIOD` and `WAIT_ORDER_DEADLINE_FIXED` orders require `KERNEL_HRT`.

```cpp
enum EConfig
{
    WEIGHT_API               = 1,
    SLEEP_EVENT_API          = 1,
    DEADLINE_MISSED_API      = 0,
    PRIORITY_INHERITANCE_API = 1,
    NOSLEEP_YIELD_API        = 0,
    TIMESLICE_API            = 0,
    WAIT_ORDER_HINT          = stk::WAIT_ORDER_PRIORITY // optional
};
```

---

## License

Free strategies are distributed under the **MIT License** — see `LICENSE` at the repository root.

Commercial strategies (`stk_strategy_mcas.h`, `stk_strategy_mcas4.h`) are subject to a separate commercial license agreement. Contact [contact@supertinykernel.org](mailto:contact@supertinykernel.org).