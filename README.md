<p align="center">
  <img src="docs/img/stk_logo.svg" width="200">
</p>
<h1 align="center">SuperTinyKernel™ RTOS</h1>

<p align="center"><strong>Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems</strong></p>

---

[![MIT License](https://img.shields.io/badge/License-MIT-yellow.svg)](https://github.com/SuperTinyKernel-RTOS/stk/blob/main/LICENSE)
[![Version](https://img.shields.io/badge/version-1.06.x-red.svg)](https://github.com/SuperTinyKernel-RTOS/stk/releases)
[![Build Status](https://img.shields.io/github/actions/workflow/status/SuperTinyKernel-RTOS/stk/cmake-test-generic-stm32.yml)](https://github.com/SuperTinyKernel-RTOS/stk/actions)
[![Test Coverage](https://img.shields.io/badge/coverage-100%25-brightgreen)](https://github.com/SuperTinyKernel-RTOS/stk)
[![Platform: Arm Cortex-M](https://img.shields.io/badge/Platform-Arm%20Cortex--M-blue.svg)](https://developer.arm.com/ip-products/processors/cortex-m)
[![Platform: Arm Cortex-R](https://img.shields.io/badge/Platform-Arm%20Cortex--R-blue.svg)](https://developer.arm.com/ip-products/processors/cortex-r)
[![Platform: Arm Cortex-A](https://img.shields.io/badge/Platform-Arm%20Cortex--A-blue.svg)](https://developer.arm.com/ip-products/processors/cortex-a)
[![Platform: RISC-V](https://img.shields.io/badge/Platform-RISC--V-blue.svg)](https://riscv.org/)
[![membrowse](https://membrowse.com/badge.svg)](https://membrowse.com/public/supertinykernel-rtos/stk)
[![SBOM: SPDX 2.3](https://img.shields.io/badge/SBOM-SPDX%202.3-informational.svg)](https://github.com/SuperTinyKernel-RTOS/stk/blob/main/build/sbom/README.md)

---

## Overview

**SuperTinyKernel™ RTOS** (STK) is a lightweight, deterministic real-time operating system for resource-constrained embedded systems. Instead of providing large peripheral abstraction layers (HAL), STK focuses on a highly optimized preemptive scheduler with minimal runtime overhead and a very small memory footprint.

STK combines the control and transparency of bare-metal development with the structure and maintainability of modern, type-safe C++.

You get:

- **C++ native RTOS** - Built so the C++ compiler can efficiently optimize your STK-based application for maximum speed and ultra-low overhead.
- **Safe code from day one** - Thoughtful OOP design enforces strict encapsulation and type safety to deliver secure, robust, and high-performance firmware.
- **Full-featured RTOS** - A comprehensive suite of thread synchronization, memory, and time management primitives. You only need to bring your own HAL.
- **Safety-critical ready** - Built for strict compliance with MISRA standards. Looking for a safe C++ RTOS for your certified device? Explore our [Services](#services). 
- **Deterministic execution** - Zero dynamic memory allocation (`malloc`/`free`) and zero heap fragmentation. Memory usage is fully predictable at compile time.
- **Clean C++ design** - No STL dependencies, exceptions, RTTI, or heavy runtime abstractions. Readable internals simplify debugging and tracing.
- **Verbose-free code** - A clean C++ API makes your implementation highly concise, making it significantly easier to maintain, refactor, and debug than standard C-only APIs.
- **Portable design** - Minimal BSP (Board Support Package) footprint with complete independence from specific board and MCU peripherals.
- **Reduced hardware requirements** - Compact kernel footprint that allows you to deploy on lower-RAM, lower-cost MCU variants.
- **Higher CPU availability** - More time for your application logic. Benchmarks show up to **~12% more application CPU time** compared to FreeRTOS under comparable workloads (see [Benchmark](#benchmark)).
- **Lower power consumption** - Features ultra-low power, tickless scheduling paired with reduced overhead, enabling the use of lower-frequency MCUs to save battery of your portable design.
- **Native C support** - Includes a fully featured C API wrapper, allowing you to seamlessly use STK in pure C projects.
- **Simplified migration** - Drop-in compatibility layers for FreeRTOS, CMSIS-RTOS2, ThreadX, Infineon Abstraction RTOS and POSIX (pthreads, semaphores, message queues, clocks and timers, C11 threads) to help you migrate legacy codebases with minimal application changes, plus a Newlib shim that makes the C library thread-safe.
- **B2B professional support** - Engineered for seamless integration into commercial projects. Explore our [Services](#services) for enterprise-grade support and custom engineering.

> STK does not attempt to abstract or manage MCU peripherals, similarly to FreeRTOS or CMSIS-RTOS2.

STK is an open-source project developed at https://github.com/SuperTinyKernel-RTOS.

---

## Key Features

|                                                                 |                                                                                                                                                                                                                                                                                                                                                                                                                                                |
|-----------------------------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| **Soft real-time**                                              | No strict time slots, mixed cooperative (by tasks) and preemptive (by kernel) scheduling                                                                                                                                                                                                                                                                                                                                                       |
| **Hard real-time (`KERNEL_HRT`)**                               | Guaranteed execution window, deadline monitoring by the kernel with invocation of `ISwitchStrategy::OnTaskDeadlineMissed(task)` and `ITask::OnDeadlineMissed()` on deadline miss                                                                                                                                                                                                                                                               |
| **Static task model (`KERNEL_STATIC`)**                         | Tasks created once at startup                                                                                                                                                                                                                                                                                                                                                                                                                  |
| **Dynamic task model (`KERNEL_DYNAMIC`)**                       | Tasks can be created and exit at runtime                                                                                                                                                                                                                                                                                                                                                                                                       |
| **Time-slicing (`KERNEL_TIMESLICE`)**                           | Optional ThreadX-style per-task time quantum (`ITask::GetTimeSlice()`), adjustable at run-time with `SetTimeSlice()`; same-priority tasks rotate on quantum expiry (`sched::SwitchStrategyPT32_TS`)                                                                                                                                                                                                                                            |
| **Rich scheduling capabilities**                                | All major scheduling strategies are supported: priority-less (Round-Robin), fixed-priority and preemption-threshold with optional time-slicing (PTS), both up to 1024 priority levels, weighted (SWRR), earliest-deadline-first (EDF), and mixed-criticality adaptive (MCAS/MCAS4)                                                                                                                                                             |
| **Mixed-criticality**                                           | MCAS (2-level) and MCAS4 (4-level) adaptive strategies featuring SWRR-based group scheduling, automatic cascade escalation/recovery, and elastic CPU share adaptation driven by per-group EWMA execution-pressure estimation                                                                                                                                                                                                                   |
| **Tick or Tickless modes**                                      | Fixed-interval periodic interrupts (Tick) for simplicity, or dynamic timer-based wakeups (Tickless, `KERNEL_TICKLESS`) to maximize CPU sleep duration and power efficiency                                                                                                                                                                                                                                                                     |
| **Extensible via C++ interfaces**                               | Kernel functionality can be extended by implementing available C++ interfaces                                                                                                                                                                                                                                                                                                                                                                  |
| **Multi-core support (AMP)**                                    | One STK instance per physical core for optimal, lock-free performance                                                                                                                                                                                                                                                                                                                                                                          |
| **Arm Cortex-R and Cortex-A support** 🔒                        | Commercial ports for Arm Cortex-R (R5, R52, R82) and Cortex-A (A7, A8, A15, A32/A53/A57; other ARMv7-A cores need only a BSP): privileged and unprivileged tasks, tickless idle, TLS, fault reporting, SEGGER SystemView, and memory protection through the Cortex-R MPU or the Cortex-A MMU (see [Hardware Support](#hardware-support))                                                                                                       |
| **Memory Protection/Management Unit (MPU / MMU / PMP) support** | Cortex-M/R MPU, Cortex-A MMU 🔒 and RISC-V PMP (the Cortex-R MPU and Cortex-A MMU ports are commercial): privileged `ACCESS_PRIVILEGED` and non-privileged tasks `ACCESS_USER`, memory access partition - static and dynamic up to 6 per-task memory regions reprogrammed on every context switch (see [ARM MPU](#arm-mpu-support), [Cortex-R MPU & Cortex-A MMU](#arm-cortex-r-mpu--cortex-a-mmu-support), [RISC-V PMP](#risc-v-pmp-support)) |
| **Low-power aware**                                             | MCU enters sleep when no task is runnable (sleeping)                                                                                                                                                                                                                                                                                                                                                                                           |
| **Synchronization API**                                         | Rich set of primitives in `stk::sync` namespace with priority inheritance and [priority-based waiting](#priority-based-waiting) (the highest-priority blocked task is served first, mitigating priority inversion)                                                                                                                                                                                                                             |
| **Memory API**                                                  | Heap-free allocators in `stk::memory` namespace: deterministic fixed-size `BlockMemoryPool` and variable-size `BytePool`                                                                                                                                                                                                                                                                                                                       |
| **Thread-Local Storage (TLS)**                                  | Per-task TLS via a dedicated CPU register via inline zero-overhead helpers                                                                                                                                                                                                                                                                                                                                                                     |
| **Per-task MPU stack guard (`STK_MPU_STACK_GUARD`)**            | Hardware-enforced stack overflow protection (Cortex-M/R MPU, Cortex-A MMU 🔒 and RISC-V PMP), plus 2, 4 or 6 dynamic per-task regions (auto stack guard + task-instance/user-defined) reprogrammed on every context switch                                                                                                                                                                                                                     |
| **Tiny footprint**                                              | Minimal code unrelated to scheduling                                                                                                                                                                                                                                                                                                                                                                                                           |
| **ARM TrustZone support**                                       | Secure-only task scheduling, or Non-Secure + Secure task scheduling with kernel residing in a Secure binary                                                                                                                                                                                                                                                                                                                                    |
| **Independent per-zone MPU hardening (TrustZone)**              | Separate MPU (Secure) and MPU_NS (Non-Secure) region tables, task privilege separation, and stack guards - each zone configured, enabled, and enforced fully independently of the other                                                                                                                                                                                                                                                        |
| **Safety-critical systems ready**                               | No dynamic heap memory allocation - a required baseline for IEC 61508 / ISO 26262 / DO-178C certification. See [Professional Services](#services) for certification support.                                                                                                                                                                                                                                                                   |
| **C++ and C API**                                               | Can be used easily in C++ and C projects                                                                                                                                                                                                                                                                                                                                                                                                       |
| **CMSIS-RTOS2 compatible**                                      | Full CMSIS-RTOS2 wrapper (`cmsis_os2_stk.cpp`) maps the standard ARM CMSIS-RTOS2 C API onto STK, enabling drop-in compatibility with STM32CubeMX, MCUXpresso, and other CMSIS-aware middleware                                                                                                                                                                                                                                                 |
| **FreeRTOS compatible**                                         | Full FreeRTOS wrapper (`freertos_stk.cpp`) maps the standard FreeRTOS C API onto STK, enabling drop-in migration of existing FreeRTOS codebases with minimal or no application changes                                                                                                                                                                                                                                                         |
| **ThreadX compatible**                                          | Full ThreadX wrapper (`threadx_stk.cpp`) maps the standard Eclipse ThreadX (Azure RTOS) C API onto STK, enabling drop-in migration of existing ThreadX codebases, including preemption-threshold and time-slicing                                                                                                                                                                                                                              |
| **Infineon Abstraction RTOS compatible**                        | Full Infineon Abstraction RTOS wrapper (`cyabs_rtos_stk.cpp`) maps the `cy_rtos_*` C API (`cyabs_rtos.h`) onto STK, enabling drop-in use of Infineon middleware and connectivity libraries                                                                                                                                                                                                                                                     |
| **Rust support**                                                | Safe `no_std` Rust crate over the native C++ API (`interop/rust`), see [Rust interface](#rust-interface)                                                                                                                                                                                                                                                                                                                                       |
| **POSIX compatible**                                            | POSIX-named API (`interop/posix`) maps pthreads (threads, mutexes, condition variables, read-write locks, spinlocks, barriers, priorities, cancellation), semaphores, message queues, clocks, timers and C11 threads onto STK, usable from C and C++                                                                                                                                                                                           |
| **Thread-safe C library (Newlib)**                              | Newlib retargetable-locking shim (`interop/newlib`) maps `__retarget_lock_*` onto STK mutexes, so `malloc`, `printf`, `fopen` and friends are safe to call from multiple tasks, with no heap use                                                                                                                                                                                                                                               |
| **Easy porting**                                                | Requires very small to none BSP surface                                                                                                                                                                                                                                                                                                                                                                                                        |
| **Traceable**                                                   | Scheduling is fully traceable with a SEGGER SystemView                                                                                                                                                                                                                                                                                                                                                                                         |
| **Development mode (x86)**                                      | Run the same threaded application on Windows                                                                                                                                                                                                                                                                                                                                                                                                   |
| **100% test coverage**                                          | Every source-code line of scheduler logic is covered by unit tests                                                                                                                                                                                                                                                                                                                                                                             |
| **QEMU test coverage**                                          | All repository commits are automatically covered by unit tests executed on QEMU for Cortex-M and RISC-V (the commercial Cortex-R and Cortex-A ports 🔒 are verified on QEMU too, Cortex-R82 on the Arm FVP)                                                                                                                                                                                                                                    |
| **Supply-chain transparency**                                   | Per-configuration SPDX 2.3 SBOM generated by CMake (`-DENABLE_SBOM=ON`) and REUSE-style per-file license metadata (`REUSE.toml`, `LICENSES/`), see [SBOM](#software-bill-of-materials-sbom)                                                                                                                                                                                                                                                    |

---

## Modes of Operation

### Soft Real-Time (Default)

* Tasks cooperate using `Sleep()` or `Yield()`
* Timing is a best-effort
* Preemptive scheduling: tasks can not block execution of other tasks even if they do not cooperate (see **Built-in Scheduling Strategies**)
* Optional per-task time-slicing with the `KERNEL_TIMESLICE` flag (see [Time-Slicing](#time-slicing-kernel_timeslice))
* Wake-up preemption: with `sched::SwitchStrategyFixedPriority` and `sched::SwitchStrategyPreemptionThreshold` a task which wakes a higher-priority task (e.g. by signaling a `stk::sync` object) is preempted right after its outermost critical section ends, without waiting for the next tick
* Dedicated task switching strategies (`sched::SwitchStrategyRoundRobin`, `sched::SwitchStrategyFixedPriority`, `sched::SwitchStrategyPreemptionThreshold`, `sched::SwitchStrategySmoothWeightedRoundRobin`)

```cpp
// task is added without any time constraints
void AddTask(ITask *user_task)
```

### Hard Real-Time (HRT)

* Separate kernel mode of operation set by the `KERNEL_HRT` flag
* Periodic tasks with strict execution windows
* Tasks must notify kernel when the work is done by using `Yield()`
* Kernel enforces deadlines
* Any violation fails the application deterministically (`ITask::OnDeadlineMissed(uint32_t duration)` callback is called, where `duration` is the overrun amount in ticks)
* Dedicated HRT task switching strategies (`sched::SwitchStrategyRoundRobin`, `sched::SwitchStrategyRM`, `sched::SwitchStrategyDM`, `sched::SwitchStrategyEDF`)

```cpp
// task is added time constraints: periodicity, deadline and start delay
AddTask(ITask *user_task, Timeout periodicity_tc, Timeout deadline_tc, Timeout start_delay_tc)
```

#### Static vs Dynamic

* `KERNEL_STATIC`: tasks are created once at startup, kernel never returns to `main()`.
* `KERNEL_DYNAMIC`: tasks may exit, kernel returns to `main()` when all tasks exit.

### Time-Slicing (`KERNEL_TIMESLICE`)

Optional ThreadX-style time-slicing with a **per-task quantum**, enabled by the `KERNEL_TIMESLICE` mode flag together with a strategy that supports it (currently the `_TS` variants of Preemption-Threshold: `sched::SwitchStrategyPT32_TS`, `sched::SwitchStrategyPT64_TS` or `sched::SwitchStrategyPreemptionThreshold<N, true>` with up to 1024 levels, see [stk/strategy](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/stk/include/strategy)). Without the flag there is no per-task time accounting and no extra memory per task.

* Each task declares its quantum, in ticks, by overriding `ITask::GetTimeSlice()`; the default `NO_TIME_SLICE` means the task runs until it blocks, yields or is preempted
* When the running task's quantum expires the kernel calls `ITaskSwitchStrategy::OnTaskTimeSlice()` and the strategy rotates the CPU to the next task **of the same priority**; time-slicing never hands the CPU to a lower priority task
* A task without a same-priority peer keeps running with a fresh quantum (as in ThreadX)
* A task held by a preemption threshold (`threshold > priority`) is never time-sliced
* The quantum is reloaded when the task sleeps, waits or yields, so the next run starts with a full slice
* Quantum can be changed at run-time with `IKernelService::SetTimeSlice(tid, ticks)` or the helpers `stk::SetTimeSlice(tid, ticks)` / `stk::SetTimeSlice(ticks)` (calling task); the previous quantum is returned so it can be restored
* Compile-time checked: not combinable with `KERNEL_HRT`, and the strategy must report `TIMESLICE_API = 1`

```cpp
class Worker : public stk::Task<256, ACCESS_USER>
{
    stk::Timeout GetTimeSlice() const override { return 10; } // 10 ticks
    stk::Weight  GetWeight()    const override { return stk::sched::SwitchStrategyPT32_TS::MakeWeight(5, 5); }

    void Run() override { while (true) { /* work */ } }
};

static stk::Kernel<KERNEL_STATIC | KERNEL_TIMESLICE, 3, stk::sched::SwitchStrategyPT32_TS, PlatformDefault> kernel;

// later, from a task:
const stk::Timeout prev = stk::SetTimeSlice(20); // calling task: 20 ticks from now on
stk::SetTimeSlice(prev);                         // restore
```

See [stk](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/stk) for the full API reference.

#### Examples
* Blinky for ARM Cortex-M MCUs: [blinky_time-slice-stm32f407g-disc1](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/stm/blinky_time-slice-stm32f407g-disc1)

---

### Tick / Tickless Context Switching

#### Tick-Based Mode (Default)

* Kernel time advances in fixed periodic interrupts (ticks)
* Hardware timer generates interrupts at a constant frequency
* Scheduler decisions are evaluated on each tick
* Simple and predictable behavior
* Suitable for systems where:
    * Timing granularity is fixed and acceptable
    * Power consumption is not critical
* Lower implementation complexity, but may introduce unnecessary CPU wakeups

#### Tickless Mode

* Separate kernel mode of operation set by the `KERNEL_TICKLESS` flag and `STK_TICKLESS_IDLE=1`
* Kernel suppresses periodic ticks and schedules timer interrupts dynamically
* Next interrupt is programmed based on the nearest upcoming event (task wakeup, deadline, etc.)
* Reduces CPU wakeups and improves power efficiency
* Especially beneficial for:
    * Low-power / battery-powered systems
    * Systems with infrequent task activity
* Maintains timing correctness while minimizing Idle overhead
* Slightly higher implementation complexity due to dynamic timer reprogramming

##### Examples
* Blinky for ARM Cortex-M MCUs: [blinky-stm32f407g-disc1](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/stm/blinky-stm32f407g-disc1)
* Blinky for RISC-V MCUs: [blinky-rp2350w-riscv](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/rpi/blinky-rp2350w-riscv)

---

### Built-in Scheduling Strategies
STK is one of the few lightweight RTOSes that offers all popular switching strategies to match any usage scenario, see [stk/strategy](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/stk/include/strategy) for more details.

| Strategy Name                                                                                             | Mode       | Description                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 |
|-----------------------------------------------------------------------------------------------------------|------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `sched::SwitchStrategyRoundRobin` / `sched::SwitchStrategyRR`                                             | Soft / HRT | Round-Robin scheduling strategy (Default). Each runnable task receives one time slice per tick in turn. Allows 100% CPU utilization.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                        |
| `sched::SwitchStrategySmoothWeightedRoundRobin` / `sched::SwitchStrategySWRR`                             | Soft / HRT | Smooth Weighted Round-Robin (SWRR). Distributes CPU time proportionally to per-task weights with burst-free interleaving. On each tick: every task's current weight is incremented by its static weight; the task with the highest current weight runs and then has the total weight sum deducted. Includes a wake-up priority boost to prevent I/O-bound task starvation.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                  |
| `sched::SwitchStrategyFixedPriority`                                                                      | Soft / HRT | Fixed-Priority Round-Robin. Tasks have fixed priorities (up to 1024 levels: `sched::SwitchStrategyFixedPriority<N>`, aliases `sched::SwitchStrategyFP32` / `sched::SwitchStrategyFP64`, plus `_NSY` no-sleep-yield variants); same-priority tasks are scheduled in Round-Robin order. Kernel supports Priority Inheritance automatically. A task woken with a strictly higher priority than the running one preempts it immediately. Behavior is similar to FreeRTOS's scheduler.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                      |
| `sched::SwitchStrategyPreemptionThreshold` / `sched::SwitchStrategyPT32` / `sched::SwitchStrategyPT32_TS` | Soft       | Preemption-Threshold Scheduling (PTS), modelled on Eclipse ThreadX. Each task has a priority `P` and a threshold `T >= P`; a running task can only be preempted by a task with priority strictly greater than `T`, which reduces unnecessary context switches and priority inversion among cooperating tasks. Template `sched::SwitchStrategyPreemptionThreshold<MAX_PRIORITIES>` (1-1024 levels), aliases `sched::SwitchStrategyPT32` and `sched::SwitchStrategyPT64`. Weight is built with `MakeWeight(priority, threshold)` or `FromThreadX()`; threshold can be changed at run-time via `stk::SetWeight()`. Supports Priority Inheritance and non-sleep `Yield()`. A woken task preempts the running one immediately if its priority is above the running task's threshold. `sched::SwitchStrategyPT32_TS` / `sched::SwitchStrategyPT64_TS` add per-task time-slicing (`KERNEL_TIMESLICE`) with ThreadX semantics: same-priority rotation on quantum expiry, held (threshold > priority) tasks are never sliced. |
| `sched::SwitchStrategyRM`                                                                                 | HRT        | Rate-Monotonic (RM). Assigns fixed priorities based on task periodicity - shorter period means higher priority. Optimal among all fixed-priority policies for independent periodic tasks. Includes WCRT schedulability analysis.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| `sched::SwitchStrategyDM`                                                                                 | HRT        | Deadline-Monotonic (DM). Assigns fixed priorities based on task deadlines - shorter deadline means higher priority. Generalizes RM; optimal when deadlines ≤ periods. Includes WCRT schedulability analysis.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                |
| `sched::SwitchStrategyEDF`                                                                                | HRT        | Earliest Deadline First (EDF). Selects the runnable task with the smallest relative deadline (`deadline − elapsed_duration`) via an O(n) linear scan each tick. Provably optimal for single-processor systems - if a feasible schedule exists, EDF will find it.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| `sched::SwitchStrategyMCAS` 🔒                                                                            | HRT        | Mixed-Criticality Adaptive Scheduler (2-level). SWRR within each criticality group (LO / HI) with automatic escalation to a protected HI-only mode on budget overrun. **Commercial License**                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                |
| `sched::SwitchStrategyMCAS4` 🔒                                                                           | HRT        | Mixed-Criticality Adaptive Scheduler (4-level). Extends MCAS with four criticality levels, cascade escalation/recovery, and elastic CPU share adaptation via per-group EWMA pressure estimation. **Commercial License**                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     |
| **Custom**                                                                                                | Soft / HRT | Custom algorithm implemented via the `ITaskSwitchStrategy` interface. By implementing the `ITaskSwitchStrategy` interface you can provide your own unique scheduling strategy without changing anything inside the kernel.                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                  |

> 🔒 Commercial strategies are available to commercial licensees. See the bottom of `README.md` for contact details.

---

### ARM MPU Support

Starting with ARM Cortex-M3 and all newer cores (M3/M4/M7/M33/M55/...) that implement the Armv7-M or Armv8-M architecture with the **Memory Protection Unit (MPU)**, STK uses the MPU to provide two complementary, hardware-enforced protection features: privilege separation between tasks, and a per-task stack guard.

> This section describes the Cortex-M MPU. The same application-facing API is also available on Arm Cortex-R (MPU) and Arm Cortex-A (MMU) in the commercial ports, see [ARM Cortex-R MPU & Cortex-A MMU Support](#arm-cortex-r-mpu--cortex-a-mmu-support).

#### Task Privilege Separation

STK supports explicit privilege separation between tasks.

| Access Mode                                                                      | Privileged (`ACCESS_PRIVILEGED`)                            | Unprivileged (`ACCESS_USER`)                                       |
|----------------------------------------------------------------------------------|-------------------------------------------------------------|--------------------------------------------------------------------|
| CPU privilege level                                                              | Runs in **Privileged Thread Mode**                          | Runs in **Unprivileged Thread Mode**                               |
| Direct peripheral access                                                         | Allowed (normal register/bit-band access)                   | Blocked by the hardware (BusFault on any peripheral access)        |
| Ability to call SVC / trigger PendSV                                             | Yes                                                         | No (but STK services allow Sleep, Delay, Yield, CS, ...)           |
| Ability to execute privileged instructions (CPS, MRS/MSR for control regs, etc.) | Yes                                                         | No                                                                 |
| Typical use case                                                                 | Drivers, hardware abstraction, critical infrastructure code | Application logic, protocol parsers, third-party or untrusted code |

Modern embedded systems increasingly process untrusted or complex data (network/USB packets, sensor data, firmware updates, etc.). By marking tasks that parse potentially attacker-controlled data as `ACCESS_USER`, you get **hardware-enforced isolation**:
- An erroneous or malicious write to a peripheral register immediately triggers a **hard BusFault** instead of silently corrupting hardware state.
- Only explicitly trusted tasks (marked `ACCESS_PRIVILEGED`) are allowed to touch GPIO, UART, SPI, DMA, timers, etc.
- The kernel itself and all STK services remain fully functional for unprivileged tasks (`Sleep`, `Yield`, `CriticalSection`, TLS, etc.).

##### Example

```cpp
// Trusted driver task – needs direct hardware access
class DriverTask : public stk::Task<256, ACCESS_PRIVILEGED> { ... };

// Application task that parses USB or network data – runs unprivileged
class ParserTask : public stk::Task<512, ACCESS_USER> { ... };
```

#### Per-Task MPU Stack Guard & Dynamic Regions (`STK_MPU_STACK_GUARD`)

Enabling `STK_MPU_STACK_GUARD` (on top of `STK_MPU=1`) gives every task its own **dynamic per-task MPU region set**, sized to either **2, 4 or 6** hardware regions via `STK_MPU_TASK_REGIONS`. Unlike the static/background regions configured once at boot, this per-task region set is **fully reprogrammed by the kernel on every context switch**, so the live MPU always reflects the regions belonging to whichever task is about to run:

- **Region 0 — stack guard (automatic).** Always driver-owned and computed from the incoming task's own stack bounds (full access, execute-never). Since no other region covers memory beyond those bounds, any out-of-bounds stack access — a stack overflow or underflow — immediately raises a hardware fault instead of silently corrupting adjacent RAM or another task's stack. The scheduler allocates and updates this region for every task automatically; the application never has to define it.
- **Region 1 — task instance (`this`), by convention.** The remaining regions are supplied by the task itself by overriding `ITask::GetMpuRegions()`, which returns an `stk::MpuRegionList`. The pattern used throughout STK's reference examples is to dedicate region 1 to the task's own class instance — `addr = this`, `size = sizeof(*this)` (or just its private-data member) — so a task can freely read/write its own state while staying walled off from every other task's memory, even other instances of the exact same C++ class.
- **Regions 2-5 — free for application use, when `STK_MPU_TASK_REGIONS = 6`.** In 6-region mode, four additional slots are left entirely for the application to define via the same `GetMpuRegions()` list — e.g. a restricted peripheral window, a shared read-only code/data section, or a second private buffer. In 4-region mode, 2 regions are available. In 2-region mode, only region 1 is available.
- All region descriptors for the incoming task are computed once and written to the live MPU registers in a single burst load/store during the PendSV handler, so per-task region reprogramming stays a small, fixed-cost part of every context switch regardless of whether 2, 4 or 6 regions are configured.

##### Example

```cpp
class SensorTask : public stk::Task<512, ACCESS_USER>
{
    // Private per-task scratch data, protected via region 1 below.
    struct PrivateData
    {
        uint32_t sample_count;
    } m_private;

    // Region 1: this task instance's own memory - readable/writable only by itself, even
    // though every SensorTask instance shares the same C++ type.
    const stk::MpuRegionConfig m_mpu_regions[1] =
    {
        {
            .addr        = stk::hw::PtrToWord(this),
            .size        = sizeof(SensorTask),
            .access_perm = stk::hw::mpu::ACCESS_FULL,
            .mem_type    = stk::hw::mpu::TYPE_NORMAL_CACHEABLE,
            .share       = stk::hw::mpu::SHARE_NON,
            .exec        = stk::hw::mpu::EXEC_NEVER
        }
    };
    const stk::MpuRegionList m_mpu_regions_list{ m_mpu_regions, STK_STATIC_ARRAY_SIZE(m_mpu_regions) };

public:
    // Supplies region 1 (the slot right after the automatic stack guard in region 0).
    // With STK_MPU_TASK_REGIONS=4, add up to 2 more entries here for regions 2 and 3.
    const stk::MpuRegionList *GetMpuRegions() const override { return &m_mpu_regions_list; }
};
```

---

### ARM Cortex-R MPU & Cortex-A MMU Support

> 🔒 The Cortex-R and Cortex-A architecture ports are commercial ports, available to commercial licensees. See [Services](#services) for contact details.

The Cortex-R and Cortex-A ports provide the **same application-facing memory protection API** as the Cortex-M and RISC-V ports (`ACCESS_PRIVILEGED` / `ACCESS_USER`, `STK_MPU`, `STK_MPU_STACK_GUARD`, `STK_MPU_TASK_REGIONS`, `ITask::GetMpuRegions()`, `stk::MpuRegionConfig`, `IPlatform::IEventOverrider::OnConfigureMpu()`), so MPU-protected code ports between Cortex-M, Cortex-R, Cortex-A and RISC-V with minimal changes:

* **Cortex-R** has a real **Memory Protection Unit**: PMSAv7 on Cortex-R5 (Armv7-R) and PMSAv8-32 (EL1 MPU) on Cortex-R52 (Armv8-R). Cortex-R82 (AArch64) uses the PMSAv8-64 EL1 MPU model.
* **Cortex-A** has no MPU. With `STK_MPU=1` the driver builds the very same region API on top of the **MMU** (Armv7-A short-descriptor translation tables, identity-mapped: virtual address == physical address).

| Feature                               | Cortex-R5 (Armv7-R, PMSAv7 MPU)                                   | Cortex-R52 (Armv8-R, PMSAv8-32 MPU)                                    | Cortex-A (Armv7-A and Armv8-A AArch32, MMU)                                                                  |
|---------------------------------------|-------------------------------------------------------------------|------------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------|
| `ACCESS_PRIVILEGED` tasks             | System mode                                                       | System mode                                                            | System mode                                                                                                  |
| `ACCESS_USER` tasks                   | User mode                                                         | User mode                                                              | User mode                                                                                                    |
| Per-task regions & stack guard        | Reprogrammed on every context switch                              | Reprogrammed on every context switch                                   | Regions of the running task are applied to the translation tables on every context switch                      |
| Region geometry                       | Power of two, 32 bytes or more, naturally aligned                 | Multiple of 64 bytes at any 64-byte aligned base                       | 4 KB pages (addresses and sizes are rounded to pages); 1 MB sections are split on demand into 4 KB pages     |
| Overlapping regions                   | Allowed, the highest region number wins                           | Not allowed, checked at configuration (`KERNEL_PANIC_BAD_MEMORY_REGION`) | Allowed, later regions win: boot map, background map, static regions, regions of the running task            |
| Hardware resources                    | Up to `STK_CORTEX_R_MPU_REGIONS_MAX` MPU regions (default 16, checked against `MPUIR` at start-up) | Up to `STK_CORTEX_R_MPU_REGIONS_MAX` MPU regions (default 16, checked against `MPUIR` at start-up) | Pool of L2 tables (`STK_CORTEX_A_MPU_L2_TABLES`, default 16, multiple of 4) |

Key points:
- **Privilege separation.** `ACCESS_USER` tasks run in User mode, `ACCESS_PRIVILEGED` tasks in System mode (on Cortex-R82 AArch64: EL0t and EL1t). Without memory protection, User mode restricts only privileged instructions and system registers; with `STK_MPU` it also isolates memory.
- **Kernel calls from unprivileged tasks.** On Cortex-R the kernel is not accessible from User mode, so an unprivileged task calls it through a *privilege boost*: code placed in `STK_MPU_SHARED_CODE_SECTION` executes `SVC`, and the handler accepts the request only from that shared code window, so user code cannot elevate itself. `Sleep`, `Yield`, `CriticalSection`, mutexes, TLS and the other STK services therefore stay available to `ACCESS_USER` tasks with no extra code.
- **Stack guard and dynamic regions.** With `STK_MPU_STACK_GUARD`, every task that returns a region list from `GetMpuRegions()` gets its own set of `STK_MPU_TASK_REGIONS` regions, the first unused slot holding the automatic stack guard (the whole task stack, read/write, execute-never); a task returning `nullptr` gets neither regions nor a guard (use it for privileged tasks). Same behavior as described in [Per-Task MPU Stack Guard & Dynamic Regions](#per-task-mpu-stack-guard--dynamic-regions-stk_mpu_stack_guard).
- **Linker scripts.** Memory protection needs the MPU linker scripts of the port (`<board>-mpu.ld`, selected by CMake with `ENABLE_MPU=ON`); they define the `__stk_mpu_*` window symbols and the `STK_MPU_SHARED_DATA_SECTION` / `STK_MPU_SHARED_BSS_SECTION` / `STK_MPU_SHARED_CODE_SECTION` sections for objects shared with unprivileged tasks. On Cortex-A they also place the translation tables.
- **Background map.** `MPU_CFG_PRIVILEGED_BG_MEM` lets privileged code (the kernel, interrupt handlers, privileged tasks) use the default memory map where no region matches; without it, static regions must also cover kernel code and data, all stacks and peripherals.
- **Fault reporting.** A violation reaches `IPlatform::IEventOverrider::OnException()` (`STK_USE_FAULT_HANDLERS=1`) with a snapshot of the MPU state in `stk::FaultContext` (on Cortex-A: `TTBR0`, `DACR`, the table walk of `DFAR`/`IFAR` and the active task regions).
- **Cost.** Per-task regions are written on every context switch, the cost grows with `STK_MPU_TASK_REGIONS`.
- **Limits.** Not supported: memory protection on Cortex-A in AArch64 state, and TrustZone-style Non-Secure MPU instances (`MPU_CFG_NONSECURE_MPU`) on Cortex-R. Both ports are single-core (see [Multi-Core Support](#multi-core-support)).

##### Examples and tests (commercial ports)

* `example/blinky_mpu-r5` - Cortex-R5 (PMSAv7): unprivileged LED tasks, a privileged "hardware" task, memory access violation mode.
* `example/blinky_mpu-r52` - Cortex-R52 (PMSAv8): the same scenario for Armv8-R.
* `test/mpu` - regression tests for both the Cortex-R MPU and the Cortex-A MMU (a violation that `OnException()` must report: write to kernel data, write to the stack of another task, execution of data, privileged instruction; on Cortex-A also a write to the translation table and to the page past a stack), run on QEMU.
* `test/usermode` (Cortex-A) - unprivileged tasks and fault reports without memory protection.

---

### RISC-V PMP Support

STK supports the RISC-V **Physical Memory Protection (PMP)** unit as the counterpart of the Cortex-M MPU, using the same application-facing API (`ACCESS_PRIVILEGED` / `ACCESS_USER`, `STK_MPU`, `STK_MPU_STACK_GUARD`, `STK_MPU_TASK_REGIONS`, `ITask::GetMpuRegions()`, `stk::MpuRegionConfig`, `IPlatform::IEventOverrider::OnConfigureMpu()`), so MPU-protected code ports between Cortex-M and RISC-V with minimal changes.

| Feature                                | Cortex-M MPU                                    | RISC-V PMP                                                                                       |
|----------------------------------------|-------------------------------------------------|--------------------------------------------------------------------------------------------------|
| `ACCESS_PRIVILEGED` tasks              | Privileged Thread Mode                          | **M-mode** (not restricted by unlocked PMP entries)                                              |
| `ACCESS_USER` tasks                    | Unprivileged Thread Mode                        | **U-mode** (restricted by PMP, requires a hart with M+U privilege levels)                        |
| Per-task regions & stack guard         | Reprogrammed on every context switch            | Reprogrammed on every context switch (last `STK_MPU_TASK_REGIONS` PMP entries by default)        |
| Region geometry                        | Architecture-dependent (power-of-two on v7-M)   | **NAPOT**: size is a power of two (>= 8 bytes), base address aligned to the size                 |
| Memory type / shareability attributes  | Supported                                       | Not applicable (fixed by hardware PMAs), accepted for source compatibility and ignored           |
| PMP entries                            | 8 / 16 MPU regions                              | Up to 16 entries (`STK_RISCV_PMP_REGIONS_MAX`)                                                   |

Key points:
- **Privilege separation.** Tasks marked `ACCESS_USER` run in U-mode and can access only memory covered by PMP regions, while `ACCESS_PRIVILEGED` tasks run in M-mode. The kernel services (`Sleep`, `Yield`, `CriticalSection`, ...) remain available to U-mode tasks.
- **Stack guard and dynamic regions.** With `STK_MPU_STACK_GUARD`, one of the per-task regions is an automatic stack guard (U-mode read/write, execute-never; the stack must be power-of-two sized and aligned) and the remaining ones are supplied by the task via `GetMpuRegions()`, similar to the Cortex-M behavior described in [Per-Task MPU Stack Guard & Dynamic Regions](#per-task-mpu-stack-guard--dynamic-regions-stk_mpu_stack_guard). An out-of-bounds access raises a PMP access fault, reported via `IPlatform::IEventOverrider::OnException()` with a PMP register snapshot in `stk::FaultContext`. Details: [RISC-V port README](include/arch/risc-v/README.md#memory-protection-pmp-and-u-mode).
- **PMP priority.** The lowest PMP entry index wins, therefore static (background) regions occupy low indices and have priority over the per-task regions placed at the end of the PMP table.
- **Simplified use: privilege separation without PMP regions.** If `STK_RISCV_USER_MODE` is defined (set to `1`, e.g. in `stk_config.h`) without `STK_MPU`, you can use `ACCESS_PRIVILEGED` / `ACCESS_USER` tasks without programming any PMP regions: `ACCESS_USER` tasks run in U-mode and `ACCESS_PRIVILEGED` tasks in M-mode, while the driver programs a single permissive PMP entry (RWX, whole address space) so U-mode can still reach memory. This gives CPU privilege separation only (U-mode tasks cannot execute privileged instructions or access M-mode CSRs) with no memory isolation; set `STK_RISCV_PMP_PRESENT` to `0` if the hart has no PMP at all. Define `STK_MPU` on top of it to get memory protection (static regions, per-task regions and stack guard).

##### Examples

* [build/example/blinky_mpu_riscv](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/blinky_mpu_riscv) - RISC-V PMP example application.
* [build/example/project/eclipse/risc-v/mpu](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/risc-v/mpu) - ready-to-import Eclipse project for QEMU.
* [build/example/project/eclipse/rpi/blinky_mpu_riscv-rp2350w](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/rpi/blinky_mpu_riscv-rp2350w) - ready-to-import Eclipse project for Raspberry Pi Pico 2 W (RP2350, Hazard3 RISC-V cores).

---

### ARM TrustZone Support

On ARMv8-M cores with **ARM TrustZone** (Cortex-M23/M33/M35P/M55/M85 and other Armv8-M/Armv8.1-M implementations), STK can run split across the Secure and Non-Secure worlds, giving your application hardware-enforced isolation on top of the scheduler itself.

The open-source Cortex-M architecture driver (`stk_arch_arm-cortex-m.cpp`) already implements the core, low-level TrustZone plumbing needed to run STK on a Secure/Non-Secure split system:
* Saving and restoring the additional Secure-state register frame (`PSPLIM`, `PSPLIM_NS`, `PSP_NS`, `CONTROL_NS`) on every context switch, so a task can be interrupted and resumed transparently regardless of whether it was executing Secure or Non-Secure code at the time.
* Secure/Non-Secure FPU lazy-stacking setup (CP10/CP11 access for both states).
* Detecting which security state a task was running in (S-bit) when a context switch occurs.

This is enough to build a **Secure-only** system, where the kernel and all tasks it schedules reside entirely in the Secure binary. A Non-Secure image may still exist and run on the chip (e.g. bootloader-provided or third-party Non-Secure code) - STK simply does not schedule, wrap, or otherwise manage any tasks running there.

The **full-featured TrustZone interface** - enabling a proper split system where the kernel lives in the Secure binary and schedules both Secure *and* Non-Secure tasks - is available under the [commercial license](#-professional-services--commercial-licensing). This interface (`stk_arch_arm-tz.h` / `stk_arch_arm-tz.cpp`) provides:
* CMSE (`ARM_CMSE`)-based Non-Secure callable (NSC) gateway functions exposing kernel services (`AddTask`, `RemoveTask`, `SuspendTask`, `ResumeTask`, `Sleep`, `Delay`, `Wait`, `GetTid`, `GetTicks`, critical sections, spinlocks, etc.) to the Non-Secure world.
* Lightweight `ITask`/`ISyncObject`/`IMutex` wrapper structures (`CmseITaskWrapper`, `CmseISyncObjectWrapper`, `CmseIMutexWrapper`) that bridge Non-Secure task objects and synchronization primitives across the security boundary, so a Non-Secure task looks and behaves like a regular STK task to the Secure-side scheduler.
* A drop-in Non-Secure `stk::tz::nsec::Kernel` / `KernelService` facade, so Non-Secure application code uses the same familiar STK API (`AddTask`, `Start`, `Sleep`, `Wait`, ...) without needing to know it is actually calling across the Secure boundary.

#### Two supported deployment models

| Model                                     | Description                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    |
|-------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| **Secure-only**                           | The STK kernel and all its tasks reside in the Secure binary. A Non-Secure world may be present and running on the chip, but STK does not schedule or manage any tasks in it - only Secure tasks are ever scheduled. Achievable with the open-source Cortex-M driver alone.                                                                                                                                                                                                                    |
| **Non-Secure + Secure (full protection)** | The STK kernel and its trusted tasks reside in the **Secure** binary, while application tasks run in a separate **Non-Secure** binary. The kernel schedules both worlds, but Non-Secure code can only reach the kernel through explicit, CMSE-checked NSC gateway functions - it can never call into, inspect, or corrupt Secure-side kernel state or Secure task memory directly. Requires the [commercial](#services) full-featured TrustZone interface, or you can freely develop your own. |

> 🔒 Commercial STK Interface for ARM TrustZone is available to commercial licensees for faster time-to-market development. See the bottom of `README.md` for [contact details](#services).

**Secure-only:** kernel and all scheduled tasks live in one Secure binary. A Non-Secure world may exist on the chip, but STK does not schedule any tasks there.

![STK TrustZone Secure-only mode](docs/img/stk_trustzone_secure-only.svg)

**Non-Secure + Secure (full protection):** the Secure kernel schedules both worlds, but Non-Secure tasks can only reach it through CMSE-checked NSC gateway functions - direct access to Secure memory or kernel state is blocked by hardware.

![STK TrustZone Non-Secure + Secure mode](docs/img/stk_trustzone_ns-plus-secure.svg)

In the Non-Secure + Secure model, the Non-Secure application is **fully protected from the Secure world's perspective**: hardware (SAU/IDAU + MPU) prevents Non-Secure code from ever accessing Secure memory or peripherals, while the kernel itself lives entirely on the trusted, Secure side - so a compromised or buggy Non-Secure task can, at worst, disrupt only the Non-Secure world, never the Secure kernel or Secure tasks.

#### Independent MPU Hardening per Security State

Armv8-M TrustZone cores expose **two separate hardware MPU instances**, Secure `MPU` and its Non-Secure alias `MPU_NS`, on top of the SAU/IDAU memory partitioning. STK's Cortex-M driver treats these as two fully independent protection domains, so you can configure, enable, and harden each side of the Secure/Non-Secure boundary to its own threat model, without either side's configuration being able to leak into or override the other:

* **Per-side static regions.** `IPlatform::IEventOverrider::OnConfigureMpu()` returns an `stk::MpuConfig` describing the region table for *one* MPU instance. Register up to two overriders, one per security state, via `IPlatform::SetEventOverrider(overrider, non_secure)`. The `hw::mpu::MPU_CFG_NONSECURE_MPU` bit in `MpuConfig::mode` marks which physical instance a config targets, and the driver asserts that flag matches the overrider slot it was returned from, so a table meant for `MPU_NS` can never be written into the Secure `MPU`, or vice versa.
* **Per-side task privilege separation.** `ACCESS_PRIVILEGED` / `ACCESS_USER` is enforced against whichever MPU instance backs the security state a task is currently executing in, so the same task can be Privileged on one side of the boundary and Unprivileged on the other if your NSC gateway design calls for it.
* **Per-side stack guard.** With `STK_MPU_STACK_GUARD` enabled, the kernel reprograms **both** MPU instances on every context switch for a Non-Secure task: the Secure per-task guard region protects the Secure-side register frame saved for that task, while a completely separate Non-Secure guard region protects the task's actual Non-Secure stack - an overflow on the Non-Secure side raises a fault against `MPU_NS` alone, without the kernel ever needing to touch or trust Secure region state to catch it.
* **Per-side fault diagnostics.** `stk::FaultContext` carries independent `mpu` (Secure) and `mpu_ns` (Non-Secure) region-table snapshots, so a single Secure-side fault handler can inspect and report the live configuration of *both* MPU instances at once, making it easy to tell a Non-Secure task probing Secure memory (SAU/IDAU violation) apart from a Non-Secure task simply overrunning its own region table (`MPU_NS` violation).

![STK TrustZone + MPU mode](docs/img/stk-mpu-trustzone.svg)

In practice this lets you run, for example, strict W^X plus a Privileged-only "secrets" partition on the Secure side, and a separate, independently-tuned (or entirely absent) region table on the Non-Secure side, each enforced by its own hardware MPU instance.

##### Example

```cpp
// Secure-side background regions, registered against the Secure MPU instance.
class SecureMpuOverrider final : public stk::IPlatform::IEventOverrider
{
    const stk::MpuConfig *OnConfigureMpu() const override
    {
        static const stk::MpuRegionConfig regions[] = 
        { /* Secure Flash / RAM / "secrets" partition */ };
        
        static const stk::MpuConfig cfg(
            stk::MpuRegionList(regions, STK_STATIC_ARRAY_SIZE(regions)),
             hw::mpu::MPU_CFG_PRIVILEGED_BG_MEM | hw::mpu::MPU_CFG_CLEAR_ON_INIT);
             
        return &cfg;
    }
};

// Non-Secure-side background regions, registered against the Non-Secure (MPU_NS) instance.
class NonSecureMpuOverrider final : public stk::IPlatform::IEventOverrider
{
    const stk::MpuConfig *OnConfigureMpu() const override
    {
        static const stk::MpuRegionConfig regions[] = 
        { /* Non-Secure Flash / RAM only */ };
        
        static const stk::MpuConfig cfg(
            stk::MpuRegionList(regions, STK_STATIC_ARRAY_SIZE(regions)),
            hw::mpu::MPU_CFG_NONSECURE_MPU | hw::mpu::MPU_CFG_CLEAR_ON_INIT);
        
        return &cfg;
    }
};

static SecureMpuOverrider    s_secure_overrider;
static NonSecureMpuOverrider s_nsec_overrider;

kernel.GetPlatform()->SetEventOverrider(&s_secure_overrider);     // Secure side (non_secure = false, default)
kernel.GetPlatform()->SetEventOverrider(&s_nsec_overrider, true); // Non-Secure side (non_secure = true)
```

> A complete reference implementation of this pattern - a Secure task sandboxed to just the hardware it needs (`GetMpuRegions()`) behind Secure background regions, plus a Non-Secure task whose deliberate out-of-bounds access is caught and reported by the Non-Secure MPU alone is available in the `blinky_mpu-trustzone-sc` / `blinky_mpu-trustzone-ns` example pair.

#### Examples

Ready-to-try TrustZone examples for the Raspberry Pi Pico 2 W (RP2350, Cortex-M33).

**TrustZone only**:
* [build/example/blinky-trustzone-ns](https://github.com/SuperTinyKernel-RTOS/stk/tree/port/build/example/blinky-trustzone-ns) - Non-Secure application example.
* [build/example/blinky-trustzone-sc](https://github.com/SuperTinyKernel-RTOS/stk/tree/port/build/example/blinky-trustzone-sc) - Secure application example.
* [build/example/project/eclipse/rpi/blinky-trustzone-ns-rp2350w](https://github.com/SuperTinyKernel-RTOS/stk/tree/port/build/example/project/eclipse/rpi/blinky-trustzone-ns-rp2350w) - ready-to-import Eclipse project (Non-Secure side).
* [build/example/project/eclipse/rpi/blinky-trustzone-sc-rp2350w](https://github.com/SuperTinyKernel-RTOS/stk/tree/port/build/example/project/eclipse/rpi/blinky-trustzone-sc-rp2350w) - ready-to-import Eclipse project (Secure side).

**TrustZone + MPU**:
* [build/example/blinky_mpu-trustzone-ns](https://github.com/SuperTinyKernel-RTOS/stk/tree/port/build/example/blinky_mpu-trustzone-ns) - Non-Secure application example.
* [build/example/blinky_mpu-trustzone-sc](https://github.com/SuperTinyKernel-RTOS/stk/tree/port/build/example/blinky_mpu-trustzone-sc) - Secure application example.
* [build/example/project/eclipse/rpi/blinky_mpu-trustzone-ns-rp2350w](https://github.com/SuperTinyKernel-RTOS/stk/tree/port/build/example/project/eclipse/rpi/blinky_mpu-trustzone-ns-rp2350w) - ready-to-import Eclipse project (Non-Secure side).
* [build/example/project/eclipse/rpi/blinky_mpu-trustzone-sc-rp2350w](https://github.com/SuperTinyKernel-RTOS/stk/tree/port/build/example/project/eclipse/rpi/blinky_mpu-trustzone-sc-rp2350w) - ready-to-import Eclipse project (Secure side).

---

### Multi-Core Support

STK supports multicore embedded microcontrollers (e.g., ARM Cortex-M55, dual-core Cortex-M33/M7/M0, or multicore RISC-V devices) through a **per-core instance model** (Asymmetric Multi-Processing). 

> The commercial Cortex-R and Cortex-A ports 🔒 currently drive a single core (`STK_ARCH_CPU_COUNT > 1` is rejected at compile time), although their BSP hooks are already core-aware.

AMP design delivers maximum performance while keeping STK kernel extremely lightweight:

| Feature                    | Description                                                                              |
|----------------------------|------------------------------------------------------------------------------------------|
| Zero intercore overhead    | No cross-core communication inside STK itself                                            |
| Minimal latency            | Scheduling decisions are local to the core                                               |
| Full cache efficiency      | All kernel data structures stay in the local core’s L1 cache                             |
| Independent timing domains | One core can run hard real-time tasks while another runs soft real-time or dynamic tasks |
| Simple and predictable     | No complex SMP synchronization logic required in the kernel                              |
| No core congestion         | Highest possible performance and deterministic timing on each individual core            |

STK provides a rich set of synchronization primitives (see [stk/sync](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/stk/include/sync)) which are suitable for multicore synchronization with multiple STK instances.

#### Usage Example (Dual-Core System)

```cpp
void start_core0()
{
    // Core 0 – Real-time control tasks
    static stk::Kernel<KERNEL_STATIC, 8, stk::sched::SwitchStrategyRoundRobin, PlatformDefault> kernel_core0;

    kernel_core0.Initialize(PERIODICITY_1MS); // Hard real-time tick
    kernel_core0.AddTask(&motor_control_task);
    kernel_core0.AddTask(&sensor_task);
    // ...
    kernel_core0.Start();
}

void start_core1()
{
    // Core 1 – Communication & logging tasks
    static stk::Kernel<KERNEL_DYNAMIC, 6, stk::sched::SwitchStrategyRoundRobin, PlatformDefault> kernel_core1;

    kernel_core1.Initialize(PERIODICITY_10MS); // Softer timing
    kernel_core1.AddTask(&ethernet_task);
    kernel_core1.AddTask(&logging_task);
    // ...
    kernel_core1.Start();
}
```

There is a dual-core example for Raspberry Pico 2 W board with RSP2350 MCU in `build/example/project/eclipse/rpi/blinky-smp-rp2350w` directory.

---

### Ultra-Low Power Scheduling

STK provides a first-class ultra-low power scheduling mode that goes beyond simple tickless idle. By combining `KERNEL_TICKLESS` with a custom `stk::IPlatform::IEventOverrider`, the application can select the deepest appropriate hardware sleep state on each idle entry with full kernel suspension and graceful resume support.

#### How It Works

When all tasks are sleeping, the kernel calls `IEventOverrider::OnSleep(sleep_ticks)` instead of spinning. The application overrides this hook to drive the MCU into the most power-efficient state that still guarantees a wake-up within the required deadline.

```cpp
bool OnSleep(stk::Timeout sleep_ticks) override
{
    if (sleep_ticks >= TICKS_DEEP_SLEEP)
    {
        stk::IKernelService *kernel = stk::IKernelService::GetInstance();

        Board::RtcWakeupArm(sleep_ticks);   // 1. arm RTC wakeup timer
        kernel->Suspend();                  // 2. stop SysTick / task switching
        Board::AdcSuspend();                // 3. cut ADC quiescent current
        Board::CpuEnterDeepSleepMode();     // 4+5. STOP + restore HSE/PLL
        Board::RtcWakeupDisarm();           // 6. clear RTC & EXTI flags
        Board::AdcResume();                 // 7. re-enable ADC
        kernel->Resume(sleep_ticks);        // 8. advance kernel clock

        return false; // let the driver re-enter idle; SysTick closes the gap
    }
    // ...
}
```

#### Graceful Kernel Suspension and Resume

STK supports **ISR-safe** kernel suspension, allowing an interrupt handler to pause and resume all task scheduling without race conditions. This is useful for entering a low-activity state (e.g. user-triggered standby) where tasks should be fully frozen until an external event occurs.

```cpp
// In an ISR (e.g. button press - EXTI0_IRQHandler):
stk::IKernelService *kernel = stk::IKernelService::GetInstance();

// Suspend: returns ticks until the nearest scheduled wake-up.
// All task switching and SysTick firings are frozen.
kernel->Suspend();

// ... CPU can now enter deep sleep indefinitely (no RTC timer armed) ...
// ... Only an external IRQ (e.g. button EXTI) will wake the CPU ...

// Resume: pass 0 when the sleep duration is unknown (e.g. waking from
// indefinite suspension is analogous to restoring from hibernation).
kernel->Resume(0);
```

#### Full Example

A complete ultra-low power demo targeting the [STM32F407G-DISC1](https://www.st.com/en/evaluation-tools/stm32f4discovery.html) board is available:

[`STK C++ API low_power`](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/low_power/README.md)

[`STK C API low_power_c`](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/low_power_c/README.md)

---

## Hardware Support

### CPU Architectures

* ARM Cortex-M (ARMv6-M, ARMv7-M, ARMv7E-M, ARMv8-M, ARMv8.1-M)
* ARM Cortex-R (ARMv7-R, ARMv8-R AArch32 and AArch64) 🔒 - Cortex-R5, Cortex-R52, Cortex-R82; with optional MPU memory protection (see [ARM Cortex-R MPU & Cortex-A MMU Support](#arm-cortex-r-mpu--cortex-a-mmu-support))
* ARM Cortex-A (ARMv7-A, ARMv8-A AArch32 and AArch64) 🔒 - Cortex-A7, A8, A15 and A32/A53/A57; other ARMv7-A cores such as Cortex-A9 need only a board support package; with optional MMU-based memory protection (AArch32 only, see [ARM Cortex-R MPU & Cortex-A MMU Support](#arm-cortex-r-mpu--cortex-a-mmu-support))
* RISC-V RV32I (RV32IMA_ZICSR) - with optional PMP memory protection and U-mode (see [RISC-V PMP Support](#risc-v-pmp-support))
* RISC-V RV32E (RV32EMA_ZICSR) - including very small RAM devices
* RISC-V RV64I (RV64IMAFDC_ZICSR_ZIFENCEI, e.g. `-march=rv64gc_zicsr_zifencei -mabi=lp64d -mcmodel=medany`) - see [supported toolchain configurations](stk/include/arch/risc-v/README.md#supported-toolchain-configurations)
* RISC-V RV64E (RV64EMA_ZICSR) - 16-register variant of RV64

> 🔒 Commercial ports are available to commercial licensees. See the bottom of `README.md` for contact details.

> The Cortex-R and Cortex-A ports are verified on QEMU (Cortex-R82 on the Arm FVP), not yet on silicon. The bundled board support packages target these emulated machines and serve as templates: the interrupt controller (GIC) and tick timer are not part of the Cortex-R/Cortex-A architecture, so for your SoC you provide a small set of board support hooks (the same hooks serve both ports).

### Floating-point

* Soft
* Hard (on RISC-V: single precision `F` and double precision `D` extensions; on Cortex-A: VFPv3/VFPv4 and Advanced SIMD (NEON); on Cortex-R: single precision, D16 or D32)

---

## Dependencies

* CMSIS (Arm Cortex-M platforms only, the Cortex-R and Cortex-A ports 🔒 need no device header)
* MCU vendor BSP (RPI only)

> **Note:** A minimal set of CMSIS/BSP API is used by STK.

> **Note:** Which third-party code ends up in a build depends on its configuration (target, CPU family, tracing). The exact list is produced as an [SBOM](#software-bill-of-materials-sbom).

---

## Compiler

* GCC
* Clang/ARMCC 6 and higher
* IAR EWARM 8.0 and higher (ARM Cortex-M only)

> The Cortex-R and Cortex-A ports 🔒 require GCC (or a GCC-compatible Clang); IAR and ARMCC are rejected at compile time.

---

## Language

* Minimal: C++11
* Recommended: C++17 and higher

---

## Dedicated C interface

For seamless integration with C projects, STK provides a dedicated, fully-featured C API. See [interop/c](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/c) for the full reference and examples.

**Quick example:**

```c
#include <stk_c.h>

#define STACK_WORDS 256
static stk_word_t g_stack0[STACK_WORDS];
static stk_word_t g_stack1[STACK_WORDS];

void task_led(void *arg)
{
    while (1)
    {
        /* toggle LED */
        stk_sleep_ms(500);
    }
}

void task_sensor(void *arg)
{
    while (1)
    {
        /* read sensor */
        stk_sleep_ms(100);
    }
}

int main(void)
{
    stk_kernel_t *k = stk_kernel_create(0);       /* core 0 */
    stk_kernel_init(k, STK_PERIODICITY_DEFAULT);  /* 1 ms tick */

    stk_task_t *t0 = stk_task_create_privileged(task_led,    NULL, g_stack0, STACK_WORDS);
    stk_task_t *t1 = stk_task_create_privileged(task_sensor, NULL, g_stack1, STACK_WORDS);

    stk_kernel_add_task(k, t0);
    stk_kernel_add_task(k, t1);

    stk_kernel_start(k);                          /* never returns for KERNEL_STATIC */
    STK_C_ASSERT(false);                          /* should not reach here */
}
```

---

## Rust interface

STK has a `no_std` Rust crate, `stk`, built directly on the native C++ API. It offers safe wrappers for tasks,
the kernel, synchronization primitives, memory pools, timers, TLS and tickless operation. Cargo compiles STK
itself, so you need Rust and an Arm (or RISC-V) C++ cross-compiler such as `arm-none-eabi-g++`.

See [interop/rust](interop/rust) for setup, configuration, the API mapping and what is not wrapped yet.

**Quick example** (with [cortex-m-rt](https://crates.io/crates/cortex-m-rt); the panic handler and the build
files are omitted):

```rust
use stk::kernel::Kernel;
use stk::task::{Access, Task};
use stk::{thread, Static};

#[no_mangle]
#[allow(non_upper_case_globals)]
static mut SystemCoreClock: u32 = 16_000_000; // your core clock

static LED: Static<Task<512>> = Static::new();
static SENSOR: Static<Task<512>> = Static::new();

fn led_task(period_ms: &'static u32) {
    loop {
        /* toggle LED */
        thread::sleep_ms(*period_ms);
    }
}

fn sensor_task(period_ms: &'static u32) {
    loop {
        /* read sensor */
        thread::sleep_ms(*period_ms);
    }
}

#[cortex_m_rt::entry]
fn main() -> ! {
    let kernel = Kernel::take().unwrap();
    kernel.initialize(1000); // 1 ms tick

    // a kernel without the "dynamic" feature asserts instead of returning an error
    let _ = kernel.add_task(LED.spawn_with(Access::Privileged, led_task, &500));
    let _ = kernel.add_task(SENSOR.spawn_with(Access::Privileged, sensor_task, &100));

    kernel.start();
    panic!("a static kernel does not return");
}
```

**Ready-to-run examples** in [interop/rust/examples](interop/rust/examples): Blinky and a self-test for the
STM32F4-Discovery (board or QEMU), and two self-tests for QEMU `mps2-an385`. They can also be built and tested
with the root CMake build (`-DBUILD_RUST=ON`), see [CMake](interop/rust/README.md#cmake).

> The Rust interface has been tested in QEMU, on Arm Cortex-M. The RISC-V port is selected by its build script
> but has not been built yet.

---

## Migration and Interoperability (CMSIS-RTOS2, FreeRTOS, ThreadX, Infineon Abstraction RTOS, POSIX, Newlib)

STK ships ready-made compatibility wrappers that let you swap out your existing RTOS backend and replace it with STK without rewriting application code. The CMSIS-RTOS2, FreeRTOS, ThreadX, Infineon Abstraction RTOS and POSIX wrappers live under `interop/` and share the same design principles: thin translation of the source API onto STK primitives, ISR-safe where the original API requires it, and zero heap usage when the caller supplies static memory (the Infineon Abstraction RTOS wrapper uses the STK memory allocator for thread control blocks and queue buffers). The Newlib shim (`interop/newlib`) is not a wrapper of an RTOS API: it makes the C library itself safe to use next to STK.

### CMSIS-RTOS2 Wrapper ([interop/cmsis/rtos2](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/cmsis/rtos2))

STK provides a complete **CMSIS-RTOS2** compatibility layer (`cmsis_os2_stk.cpp`) that maps the standard ARM [CMSIS-RTOS2 C API](https://arm-software.github.io/CMSIS_6/latest/RTOS2/group__CMSIS__RTOS.html) (`cmsis_os2.h` **v2.3.0**) onto the STK C++ kernel. This allows you to use STK as a drop-in RTOS backend in any project that targets the CMSIS-RTOS2 interface, including code generated by STM32CubeMX, MCUXpresso, or any other CMSIS-aware IDE or middleware stack.

**Covered API groups:** Kernel Management, Thread Management, Thread Flags, Event Flags, Mutex, Semaphore, Timer, Message Queue, Memory Pool.

**Quick integration:**

```make
# 1. Add wrapper source
SRCS     += libs/stk/interop/cmsis/rtos2/src/cmsis_os2_stk.cpp

# 2. Add include paths
INCLUDES += -Ilibs/stk/include
INCLUDES += -Ilibs/stk/interop/cmsis/rtos2/include
```

```c
// 3. No application changes required - existing CMSIS-RTOS2 calls work as-is
#include "cmsis_os2.h"

int main(void)
{
    osKernelInitialize();
    osThreadNew(app_thread, NULL, NULL);
    osKernelStart();   // never returns
}
```

See [interop/cmsis/rtos2](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/cmsis/rtos2) for the full API coverage table, design notes, and configuration macros.

Ready to use CMSIS-RTOS2 examples:
- **Blinky**: [Code (blinky_c-cmsis-rtos2)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/blinky_c-cmsis-rtos2), [Eclipse Project (blinky-cmsis-rtos2-stm32f407g-disc1)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/stm/blinky-cmsis-rtos2-stm32f407g-disc1)
- **Priority-Inheritance Demo**: [Code (blinky_c-cmsis-rtos2-prio)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/blinky_c-cmsis-rtos2), [Eclipse Project (blinky-cmsis-rtos2-prio-stm32f407g-disc1)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/stm/blinky-cmsis-rtos2-prio-stm32f407g-disc1)

---

### FreeRTOS Wrapper ([interop/freertos](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/freertos))

STK provides a complete **FreeRTOS** compatibility layer (`freertos_stk.cpp`) that maps the standard FreeRTOS C API onto the STK C++ kernel. Existing FreeRTOS projects can migrate to STK with minimal or no changes to application code, while immediately gaining STK's lower scheduling overhead, reduced jitter, and smaller RAM footprint (see [Benchmark](#benchmark) above).

**Covered API groups:** Kernel Control, Task Management, Queue, Semaphore / Mutex, Software Timers, Event Groups, Task Notifications.

**Quick integration:**

```make
# 1. Add wrapper source
SRCS     += libs/stk/interop/freertos/src/freertos_stk.cpp

# 2. Add include paths
INCLUDES += -Ilibs/stk/include
INCLUDES += -Ilibs/stk/interop/freertos/include
```

```c
// 3. No application changes required - existing FreeRTOS calls work as-is
#include "FreeRTOS.h"
#include "task.h"

int main(void)
{
    xTaskCreate(app_task, "app", 256, NULL, 2, NULL);
    vTaskStartScheduler();   // never returns
}
```

See [interop/freertos](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/freertos) for the full API coverage table, design notes, known limitations, and `FreeRTOSConfig.h` requirements.

Ready to use FreeRTOS **Blinky** example: [Code (blinky_c-freertos)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/blinky_c-freertos), [Eclipse Project (blinky-freertos-stm32f407g-disc1)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/stm/blinky-freertos-stm32f407g-disc1).

---

### ThreadX Wrapper ([interop/threadx](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/threadx))

STK provides a complete **ThreadX** compatibility layer (`threadx_stk.cpp`) that maps the standard Eclipse ThreadX (Azure RTOS ThreadX) C API (`tx_api.h`) onto the STK C++ kernel. Existing ThreadX projects can migrate to STK with minimal or no changes to application code. The wrapper keeps the ThreadX scheduling model (fixed priority + preemption-threshold + per-thread time-slicing, up to 1024 priority levels) by using `sched::SwitchStrategyPreemptionThreshold<TX_MAX_PRIORITIES, true>`. Control blocks are caller-allocated as in ThreadX and no heap is used.

**Covered API groups:** Kernel / System, Thread, Mutex, Semaphore, Event Flags, Message Queue, Block Memory Pool, Byte Memory Pool, Application Timer.

**Quick integration:**

```make
# 1. Add wrapper source
SRCS     += libs/stk/interop/threadx/src/threadx_stk.cpp

# 2. Add include paths
INCLUDES += -Ilibs/stk/include
INCLUDES += -Ilibs/stk/interop/threadx/include
```

```c
// 3. No application changes required - existing ThreadX calls work as-is
#include "tx_api.h"

void tx_application_define(void *first_unused_memory)
{
    // create threads, queues, etc. (first_unused_memory is always NULL with STK,
    // use statically allocated stacks and pools)
    tx_thread_create(&g_thread, "app", app_thread, 0, g_stack, sizeof(g_stack),
                     10, 10, TX_NO_TIME_SLICE, TX_AUTO_START);
}

int main(void)
{
    tx_kernel_enter();   // never returns
}
```

See [interop/threadx](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/threadx) for the full API coverage table, design notes, known limitations, and configuration macros (`TX_MAX_PRIORITIES`, `TX_TIMER_TICKS_PER_SECOND`, `TX_STK_MAX_THREADS`).

Ready to use ThreadX examples:
- **Blinky (C)**: [Code (blinky_c-threadx)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/blinky_c-threadx), [Eclipse Project (blinky_c-threadx-stm32f407g-disc1)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/stm/blinky_c-threadx-stm32f407g-disc1)
- **Blinky**: [Code (blinky-threadx)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/blinky-threadx), [Eclipse Project (blinky-threadx-stm32f407g-disc1)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/stm/blinky-threadx-stm32f407g-disc1)

---

### Infineon Abstraction RTOS Wrapper ([interop/cyabs_rtos](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/cyabs_rtos))

STK provides a complete **Infineon Abstraction RTOS** compatibility layer (`cyabs_rtos_stk.cpp`) that maps the [abstraction-rtos](https://github.com/Infineon/abstraction-rtos) C API (`cyabs_rtos.h`, `cy_rtos_*`) onto the STK C++ kernel. Infineon middleware and libraries written against this API (ModusToolbox connectivity and cloud libraries, the Wi-Fi Host Driver, `cy_worker_thread`, etc.) run on STK without changes. The wrapper uses `sched::SwitchStrategyFixedPriority<CY_RTOS_STK_PRIORITY_LEVELS>`: fixed priority preemptive scheduling with round-robin inside a level, priority inheritance for mutexes and up to 1024 priority levels. The `cy_*_t` objects are caller-allocated and embed the STK objects; only thread control blocks, stacks passed as `NULL` and queue buffers use the heap (`stk::memory::MemoryAllocator`).

**Covered API groups:** Thread (including join and notifications), Scheduler, Mutex, Semaphore, Event Flags, Message Queue, Timer, Time. The abstraction layer has no call to start the scheduler, so the port adds `cy_rtos_stk_kernel_enter()` (or `cy_rtos_stk_kernel_init()` + `cy_rtos_stk_kernel_start()`).

**Quick integration:**

```make
# 1. Add wrapper source
SRCS     += libs/stk/interop/cyabs_rtos/source/cyabs_rtos_stk.cpp

# 2. Add include paths
INCLUDES += -Ilibs/stk/include
INCLUDES += -Ilibs/stk/interop/cyabs_rtos/include
INCLUDES += -Ilibs/abstraction-rtos/include
```

```c
// 3. No application changes required - existing cy_rtos_* calls work as-is
#include "cyabs_rtos.h"
#include "cyabs_rtos_stk.h"

static void app_init(void)
{
    // create threads, queues, etc. (stack == NULL: allocated with the thread control block)
    cy_rtos_thread_create(&g_thread, app_thread, "app", NULL, 1024,
                          CY_RTOS_PRIORITY_NORMAL, 0);
}

int main(void)
{
    cy_rtos_stk_kernel_enter(app_init);   // does not return while threads are alive
}
```

See [interop/cyabs_rtos](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/cyabs_rtos) for the full API coverage table, design notes, known limitations, and configuration macros (`CY_RTOS_STK_PRIORITY_LEVELS`, `CY_RTOS_STK_MAX_THREADS`, `CY_RTOS_STK_TICK_PERIOD_US`).

Ready to use Infineon Abstraction RTOS example:
- **Blinky (C)**: [Code (blinky_c-cyabs_rtos)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/blinky_c-cyabs_rtos), [Eclipse Project (blinky_c-cyabs_rtos-stm32f407g-disc1)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/stm/blinky_c-cyabs_rtos-stm32f407g-disc1)

---

### Wrapper Comparison

|                     | CMSIS-RTOS2                                     | FreeRTOS                                          | ThreadX                                                                                                        | Infineon Abstraction RTOS                                                                                           |
|---------------------|-------------------------------------------------|---------------------------------------------------|----------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------|
| Source file         | `cmsis_os2_stk.cpp`                             | `freertos_stk.cpp`                                | `threadx_stk.cpp`                                                                                              | `cyabs_rtos_stk.cpp`                                                                                                |
| Header to include   | `cmsis_os2.h`                                   | `FreeRTOS.h`, `task.h`                            | `tx_api.h`                                                                                                     | `cyabs_rtos.h`, `cyabs_rtos_stk.h`                                                                                  |
| Priority model      | Linear map: `osPriority` 1–56 → STK levels 0–31 | Direct clamp: FreeRTOS 0–N → STK levels 0–31      | Inverted map: ThreadX 0 (highest) – N-1 → STK levels N-1 – 0, N = `TX_MAX_PRIORITIES` (default: 32, max: 1024) | Direct map: `cy_thread_priority_t` → STK levels 0 – N-1, N = `CY_RTOS_STK_PRIORITY_LEVELS` (default: 32, max: 1024) |
| Max tasks macro     | `CMSIS_STK_MAX_THREADS` (default: 16)           | `FREERTOS_STK_MAX_TASKS` (default: 16)            | `TX_STK_MAX_THREADS` (default: 16)                                                                             | `CY_RTOS_STK_MAX_THREADS` (default: 16)                                                                             |
| Default stack macro | `CMSIS_STK_DEFAULT_STACK_WORDS` (default: 256)  | `FREERTOS_STK_DEFAULT_STACK_WORDS` (default: 256) | Not applicable: stack is always caller-supplied to `tx_thread_create`                                          | `CY_RTOS_STK_MIN_STACK_BYTES` (minimum only); `NULL` stack = allocated from the heap                                |
| Static allocation   | `cb_mem` / `cb_size` attributes                 | `xTaskCreateStatic` / `xQueueCreateStatic`        | Caller-allocated control blocks, stacks and pool areas                                                         | Caller-allocated `cy_*_t` objects, optional caller stacks; thread blocks and queue buffers from the heap            |
| Scheduler backend   | `sched::SwitchStrategyFP32`                     | `sched::SwitchStrategyFP32`                       | `sched::SwitchStrategyPreemptionThreshold<N, true>`                                                            | `sched::SwitchStrategyFixedPriority<N>`                                                                             |
| Tickless support    | `STK_TICKLESS_IDLE=1`                           | `STK_TICKLESS_IDLE=1`                             | `STK_TICKLESS_IDLE=1`                                                                                          | `STK_TICKLESS_IDLE=1`                                                                                               |


> **Note:** Wrapper is missing important API your project is using? Contact with inquiry: [contact@supertinykernel.org](mailto:contact@supertinykernel.org)

---

### POSIX API ([interop/posix](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/posix))

STK provides a minimal, POSIX-named layer (`stk_c_pthread.cpp`, `stk_c_threads.cpp`) that maps POSIX threads and the real-time extensions onto the STK kernel and its `stk::sync` primitives. Code written against `<pthread.h>`, `<semaphore.h>`, `<mqueue.h>` and friends can be ported to STK with few or no changes. The layer is built directly on the STK C++ API (it does **not** depend on the STK C interface) and its public headers are plain C, so it can be used from both C and C++ projects. It is deliberately a subset of POSIX, scoped to what maps cleanly onto STK's task and synchronization model.

**Covered API groups:**

| Header                                   | Coverage                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               |
|------------------------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `<pthread.h>`                            | Thread lifecycle and attributes (`create/join/detach/exit/self/equal`, timed and non-blocking join, stack size, caller-supplied stack, detach state, thread names), scheduling priorities (attributes, `pthread_setschedparam()` at run-time), cooperative cancellation with cleanup handlers, `pthread_kill()` (`0` / `SIGKILL` / `SIGTERM`), Mutex (normal, recursive, error-checking, priority inheritance), Condition Variable, Read-Write Lock, Spinlock, Barrier, `pthread_once()`, Thread-Specific Data (keys with destructors) |
| `<semaphore.h>`                          | Unnamed counting semaphores: `sem_init/wait/trywait/timedwait/post/getvalue/destroy`                                                                                                                                                                                                                                                                                                                                                                                                                                                   |
| `<mqueue.h>`                             | Named message queues with priorities: `mq_open/send/receive/timedsend/timedreceive/close/unlink`                                                                                                                                                                                                                                                                                                                                                                                                                                       |
| `<time.h>`, `<sys/time.h>`, `<unistd.h>` | `clock_gettime()`, `nanosleep()`, `sleep()`, `usleep()`, POSIX timers (`timer_create()` and friends), `gettimeofday()`, `time()`, `sysconf()`, `getpid()`                                                                                                                                                                                                                                                                                                                                                                              |
| `<sched.h>`                              | `sched_yield()`, `sched_get/setscheduler()`, `sched_get/setparam()`, priority range queries                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| `<threads.h>`                            | C11 threads: `thrd_*`, `mtx_*`, `cnd_*`, `tss_*`, `call_once()`                                                                                                                                                                                                                                                                                                                                                                                                                                                                        |

**Not supported:** signals (other than the `pthread_kill()` values above), processes (`fork`, `exec*`), named semaphores, asynchronous cancellation, file-descriptor based I/O multiplexing (`poll`, `select`).

**Quick integration:** add `interop/posix/src/stk_c_pthread.cpp` to your build (and `stk_c_threads.cpp` if you use `<threads.h>`). To compile existing code that includes `<pthread.h>`, `<semaphore.h>`, `<time.h>`, ... unchanged, add `interop/posix/include` to the compiler include path (`-I`) **ahead of** the toolchain's system include directories: the layer's `time.h`, `sys/time.h`, `unistd.h` and `signal.h` extend the toolchain's headers (`#include_next`) instead of hiding them. Otherwise include `stk_c_pthread.h` directly.

```c
#include <stk_c.h>
#include <pthread.h>

#define MAIN_STACK_WORDS 256
static stk_word_t g_main_stack[MAIN_STACK_WORDS];

static pthread_mutex_t g_lock    = PTHREAD_MUTEX_INITIALIZER;
static int             g_counter = 0;

static void *worker(void *arg)
{
    pthread_mutex_lock(&g_lock);
    ++g_counter;
    pthread_mutex_unlock(&g_lock);
    return arg;
}

static void main_entry(void *arg)
{
    pthread_t th;

    pthread_create(&th, NULL, worker, NULL);
    pthread_join(th, NULL);
}

int main(void)
{
    stk_kernel_t *k = stk_kernel_create(0);        /* core 0, kernel type includes KERNEL_DYNAMIC | KERNEL_SYNC */
    stk_kernel_init(k, STK_PERIODICITY_DEFAULT);   /* 1 ms tick */
    stk_pthread_bind_kernel(k);                    /* once, before the first pthread_create() */

    stk_task_t *t = stk_task_create_user(main_entry, NULL, g_main_stack, MAIN_STACK_WORDS);
    stk_kernel_add_task(k, t);

    stk_kernel_start(k);
    STK_C_ASSERT(false);                           /* should not reach here */
}
```

Ready to use POSIX **Blinky** example: [Code (blinky_pthread)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/blinky_pthread), [Eclipse Project (blinky_pthread-stm32f407g-disc1)](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/stm/blinky_pthread-stm32f407g-disc1).

See [interop/posix](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/posix) for the source code and the full documentation: API coverage tables, return codes, configuration macros, toolchain integration notes and limitations.

---

### Newlib Thread-Safety Shim ([interop/newlib](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/newlib))

Newlib (and Newlib-nano), the C library of `arm-none-eabi-gcc` toolchains, protects its internal state (the heap free list, open `FILE` streams, the `atexit` table, the environment, ...) with locks it does not implement itself: it calls `__retarget_lock_*` hooks and expects the RTOS to provide them. Without them `malloc()`, `printf()`, `fopen()` and other library calls are **not thread-safe** when made from several tasks.

STK provides a small shim (`interop/newlib/src/stk_newlib.cpp`) that maps the Newlib retargetable-locking API onto `stk::sync::FastMutex` (non-recursive locks) and `stk::sync::Mutex` (recursive locks), with priority inheritance and FIFO hand-over. It has no public header and needs no application changes: link it and the C library becomes safe to use from multiple tasks. It complements the POSIX layer, whose threads typically call into the C library.

**Quick integration:** add `interop/newlib/src/stk_newlib.cpp` to your build and `stk/include` to the include path; optionally override the defaults:

```make
SRCS     += libs/stk/interop/newlib/src/stk_newlib.cpp
INCLUDES += -Ilibs/stk/include

CXXFLAGS += -DSTK_NEWLIB_MAX_LOCKS=12U      # standard streams + the largest number of open FILE streams
```

See [interop/newlib](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/interop/newlib) for the complete list of covered hooks, design notes and known limitations.

---

## Synchronization API (`stk/stk_sync.h`)

STK provides a feature-rich synchronization API which is located in [stk/sync](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/stk/include/sync) and resides in a dedicated namespace `stk::sync`. It is a high-performance framework designed for both single-core and multicore embedded systems and provides a robust mechanism for inter-task and inter-core communication.

| Primitive                    | Description                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   |
|------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `hw::CriticalSection`        | Low-level primitive (including RAII version `hw::CriticalSection::ScopedLock`) that ensures atomicity by preventing preemption. Always available and independent of `KERNEL_SYNC` mode.                                                                                                                                                                                                                                                                                                                       |
| `hw::SpinLock`               | High-performance non-recursive primitive for short critical sections. A key primitive for inter-core synchronization. Always available and independent of `KERNEL_SYNC` mode.                                                                                                                                                                                                                                                                                                                                 |
| `sync::ScopedCriticalSection`| RAII wrapper around `hw::CriticalSection` (disables interrupts + multicore guard). Used as a building brick by all other `stk::sync` primitives. Always available, independent of `KERNEL_SYNC` mode.                                                                                                                                                                                                                                                                                                         |
| `sync::ConditionVariable`    | Monitor-pattern signaling used with an `IMutex`-compatible lock. Atomically releases the lock and blocks the caller; re-acquires it on wake. Supports `Wait()`, `NotifyOne()`, and `NotifyAll()`, plus critical-section variants `NotifyOne_CS()`/`NotifyAll_CS()`. `WaitEx()` reports a cancelled wait (via `IKernel::CancelTaskWait()`) distinctly from a timeout.                                                                                                                                          |
| `sync::Event`                | Binary state-based signaling object. Supports manual-reset (wake all) and auto-reset (wake one) modes. Also provides `Pulse()` (Win32-compatible semantics) and non-blocking `TryWait()`.                                                                                                                                                                                                                                                                                                                     |
| `sync::EventFlags`           | Multi-flag synchronization group, 32-bit by default (31 usable flags). Each bit is an independent event; tasks can wait for any one (`OPT_WAIT_ANY`) or all (`OPT_WAIT_ALL`) requested bits. Matched bits are auto-cleared on wake; pass `OPT_NO_CLEAR` to keep them set. ISR-safe `Set()`, `Clear()`, and `Get()`. **Extended:** `sync::EventFlagsT<T>` selects the flags word (`uint8_t`/`uint16_t`/`uint32_t`/`uint64_t`) for up to **63 flags** with `uint64_t`; `EventFlags` is `EventFlagsT<uint32_t>`. |
| `sync::Mutex`                | Recursive mutual exclusion primitive with priority inheritance (temporarily boosts the owner's priority to avoid inversion). Tracks ownership and recursion depth; the same task may lock multiple times. Ownership transfers directly to the next waiter on `Unlock()`: the highest-priority one with priority-based strategies, the longest-waiting one (FIFO) otherwise, see [Priority-Based Waiting](#priority-based-waiting).                                                                                                                                                                                                                              |
| `sync::FastMutex`            | Lightweight non-recursive (binary) mutex with ownership tracking and priority inheritance. No recursion counter, so lock/unlock paths are shorter and the object is smaller than `sync::Mutex`. Re-locking by the owner is a contract violation that triggers `KERNEL_PANIC_SYNC_DEADLOCK`. Ownership transfers directly to the next waiter on `Unlock()`, selected by the [wait order](#priority-based-waiting).                                                                                                                                            |
| `sync::RWMutex`              | Reader-Writer Lock for shared (read) and exclusive (write) access. Implements a Writer Preference policy to prevent writer starvation. Non-recursive — a task must release before re-acquiring. Provides RAII guards `ScopedTimedLock` and `ScopedTimedReadMutex`.                                                                                                                                                                                                                                            |
| `sync::SpinLock`             | High-performance recursive spinlock for very short critical sections where context-switch overhead is unacceptable. Busy-waits until the lock is free; ISR-unsafe (use `hw::CriticalSection` from ISR context).                                                                                                                                                                                                                                                                                               |
| `sync::Semaphore`            | Counting semaphore for resource throttling and signaling. Features a Direct Handover policy: `Signal()` passes the token directly to the next waiting task (selected by the [wait order](#priority-based-waiting)) without touching the internal counter. `TrySignal()` posts without exceeding `max_count`, returning `false` instead of asserting. **Extended:** `sync::SemaphoreT<T>` selects the counter type (`uint8_t`/`uint16_t`/`uint32_t`/`uint64_t`); `Semaphore` is `SemaphoreT<uint16_t>`.                                                               |
| `sync::Pipe`                 | Thread-safe, runtime-sized FIFO ring buffer over a caller-supplied external byte buffer. Parameterised on element size (bytes) rather than a C++ type; payloads transfer via `memcpy`, suitable for heterogeneous or C-ABI structs. Supports blocking/non-blocking single-element and bulk (`WriteBulk`/`ReadBulk`) I/O, plus `ReadBulkTriggered()` which blocks until a minimum element count is available before draining.                                                                                  |
| `sync::PipeT<T, Capacity>`   | Thread-safe, compile-time-sized, type-safe FIFO pipe with internal storage. Parameterised on a concrete element type `T` and capacity; uses direct typed assignment for scalar types (and a per-element fallback otherwise). Zero dynamic memory allocation.                                                                                                                                                                                                                                                  |
| `sync::MessageQueue`         | Fixed-capacity, fixed-message-size FIFO queue backed by a caller-supplied byte buffer. Parameterised on a byte count rather than a type, making it suitable for C-ABI structs or heterogeneous payloads. Supports FIFO insertion/removal (`Put`/`Get`/`Peek`) and priority front-insertion (`PutFront`/`PeekFront`) for urgent messages.                                                                                                                                                                      |
| `sync::MessageQueueT<N, MSG>`| Compile-time-sized variant of `sync::MessageQueue` that owns its storage internally (capacity `N`, message size `MSG` bytes) — no external buffer required.                                                                                                                                                                                                                                                                                                                                                   |
| `sync::Barrier`              | Cyclic rendezvous point that blocks a fixed-size group of tasks until all of them have called `Wait()`, then releases the group and automatically resets for the next round. `WaitEx()` reports the full outcome (`BARRIER_LAST_ARRIVAL`, `BARRIER_RELEASED`, `BARRIER_CANCELED`). Built on `sync::Mutex` and `sync::ConditionVariable`.                                                                                                                                                                      |
| Custom                       | Extensible: any class inheriting from `ISyncObject` (or `SyncObjectBase`, which already provides the wait list and wait order) can implement custom synchronization logic integrated with the kernel scheduler.                                                                                                                                                                                                                                                                                                                                                                          |

> **Note:** Synchronization can be enabled in the kernel selectively by adding `KERNEL_SYNC` flag. If application does not need `sync` primitives and `KERNEL_SYNC` is not set to the kernel then synchronization-related implementation is stripped by the compiler saving FLASH and RAM.

### Priority-Based Waiting

When several tasks are blocked on the same synchronization object, STK serves them by a configurable **wait order** (`stk::EWaitOrder`) instead of strictly first-come-first-served. This addresses a problem that plain FIFO queues have in a priority-driven system:

* **Priority inversion in the wait queue** - with FIFO, a high-priority task that arrives late waits behind every lower-priority task already queued, so the most urgent work is delayed by the least urgent. With `WAIT_ORDER_PRIORITY` the highest-priority waiter receives the mutex, semaphore token, event or message first.
* **Unbounded blocking** - priority inheritance only boosts the *owner* of a mutex. Combined with priority-ordered hand-over, the high-priority task is also first in line when the lock is released, which keeps its blocking time bounded by the critical section length rather than by the queue length.
* **Deterministic latency for urgent tasks** - the weight is sampled when a waiter is picked, so run-time priority changes (`SetWeight()`) and priority inheritance of blocked tasks are honored.
* **Deadline-aware waiting** - in `KERNEL_HRT` mode waiters can be served by earliest deadline (`WAIT_ORDER_DEADLINE`) or by Rate-/Deadline-Monotonic rank (`WAIT_ORDER_PERIOD`, `WAIT_ORDER_DEADLINE_FIXED`).

By default (`WAIT_ORDER_AUTO`) the order follows the scheduling strategy: priority order for Fixed-Priority and Preemption-Threshold, earliest deadline for EDF, period/deadline rank for RM/DM, and arrival order (FIFO, fair) for Round-Robin and Smooth Weighted Round-Robin. It can be overridden per object, or globally with `STK_SYNC_WAIT_ORDER_DEFAULT`:

```cpp
stk::sync::Mutex     g_Bus;                         // follows the scheduling strategy
stk::sync::Mutex     g_Log(stk::WAIT_ORDER_FIFO);   // always fair, no starvation of low-priority tasks
```

> Priority ordering can starve low-priority waiters if high-priority tasks contend continuously; use `WAIT_ORDER_FIFO` where fairness matters more than urgency. See [`stk/include/sync/README.md`](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/stk/include/sync) for the full list of orders and per-primitive behaviour.


---

## Memory API (`stk/stk_memory.h`)

STK provides a memory allocation module located in [stk/memory](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/stk/include/memory) under the `stk::memory` namespace. It is designed for embedded systems where dynamic heap allocation is undesirable or prohibited by coding standards (e.g. MISRA C++ Rule 18-4-1). Two allocators are available, both working over a caller-supplied static buffer (zero heap) or an optional heap-owned buffer, and both blocking tasks on a condition variable instead of spinning:

| Class                     | Block size             | Alloc / Free                 | Fragmentation | Use when                                                 |
|---------------------------|------------------------|------------------------------|---------------|----------------------------------------------------------|
| `memory::BlockMemoryPool` | Fixed, set at creation | O(1), constant time          | None          | The same size is allocated repeatedly                    |
| `memory::BytePool`        | Any size per request   | O(n) in the number of blocks | Possible      | Sizes vary (messages, strings, protocol frames)          |

### `memory::BlockMemoryPool`

A fixed-size block allocator for scenarios where the same block size is repeatedly allocated and released, such as: packet buffers, sensor records, or message payloads.

Internally the pool maintains an intrusive singly-linked free-list inside the storage array itself. No separate metadata array is required, alloc and free are therefore O(1) with a minimal critical section.

**Key properties:**

- **Zero fragmentation**: fixed block size eliminates heap fragmentation over any run duration.
- **O(1) alloc and free**: constant-time operation with minimal critical section.
- **Typed wrappers**: `AllocT<T>()` / `TryAllocT<T>()` eliminate manual casts and assert type–size compatibility at allocation time.
- **Debug diagnostics**: double-free detection (O(n) free-list walk), bounds checking, and alignment validation in debug builds; all checks compile away in release.
- **Non-copyable, non-movable**: safe for use as a global or static object.

### `memory::BytePool`

A variable-size allocator for scenarios where allocation sizes vary, such as: message payloads, strings, or protocol frames. It trades the constant-time guarantee and fragmentation immunity of `BlockMemoryPool` for flexibility.

Internally every block, free or used, is preceded by an 8-byte header (size + state marker) and blocks follow each other back to back inside the storage area. No separate metadata is required and returned pointers are 8-byte aligned.

**Key properties:**

- **First-fit with splitting**: a free block larger than the request is split when the remainder can hold a block of its own.
- **Coalescing**: `Free()` merges the freed block with the free blocks that follow it, and allocation scans merge the rest, so adjacent free blocks always act as one.
- **Task-blocking semantics**: `Alloc()` / `TimedAlloc()` suspend the caller until enough contiguous memory is freed; every `Free()` wakes all waiters (requests differ in size) and each re-checks its own. A timed wait uses an absolute deadline, so wake-ups never extend it, and `TimedAllocEx()` tells a timeout from a cancellation.
- **Fail-fast requests**: a request of zero bytes, or larger than `GetMaxRequest()`, can never succeed and fails immediately instead of blocking forever.
- **Diagnostics**: `GetInfo()` reports available bytes, the largest free fragment and the fragment count; `Free()` validates range, alignment and the block state (double-free), with an extra block-start check in debug builds.
- **ISR usage**: `TryAlloc()` and `Free()` are ISR-safe, but their run time grows with the number of blocks, so keep them out of time-critical ISRs on large pools.
- **Non-copyable, non-movable**: safe for use as a global or static object.

```cpp
alignas(8) static uint8_t g_Heap[4096];
stk::memory::BytePool pool(g_Heap, sizeof(g_Heap));

char *msg = static_cast<char *>(pool.TimedAlloc(64U, stk::GetTicksFromMs(100)));
if (msg != nullptr)
{
    FormatMessage(msg, 64U);
    pool.Free(msg);
}
```

---

## Ports

STK provides ready-to-use ports for third-party libraries, located in `deps/port`:

| Component              | Path / Link                                                                                  |
|:-----------------------|:---------------------------------------------------------------------------------------------|
| **lwIP**               | [deps/port/lwip](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/deps/port/lwip)       |
| **mbedTLS**            | [deps/port/mbedtls](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/deps/port/mbedtls) |
| **TinyUSB**            | [deps/port/tinyusb](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/deps/port/tinyusb) |
| **Raspberry Pico SDK** | [deps/port/rpi](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/deps/port/rpi)         |

---

## Traceable by SEGGER SystemView

Scheduling can be analyzed with the [SEGGER SystemView](https://www.segger.com/products/development-tools/systemview). There is a ready to try Blinky example with SEGGER SystemView tracing enabled: [blinky-stm32f407g-disc1-segger](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/project/eclipse/stm/blinky-stm32f407g-disc1-segger).

Tracing is also supported by the commercial Cortex-R and Cortex-A ports 🔒 (`example/blinky_segger-r`, `example/blinky_segger-a`), optionally with the tick driven by the application (`STK_EXTERNAL_TICK`).

![SEGGER SystemView](docs/img/SEGGER_SystemView_STK_tasks_screenshot.png)

---

## Development Mode (x86)

STK includes a full scheduling emulator for Windows to speed up a prototype development:
* Run the same embedded application on x86
* Debug threads using Visual Studio or Eclipse
* Perform unit testing without hardware
* Mock or simulate peripherals

---

## Test Boards

Use these development boards for STK testing and running its examples:

* STM STM32F0DISCOVERY (Cortex-M0)
* STM NUCLEO-F103RB (Cortex-M3)
* NXP FRDM-K66F (Cortex-M4F)
* STM STM32F4DISCOVERY (Cortex-M4F) - main development board of STK for Cortex-M4
* NXP MIMXRT1050 EVKB (Cortex-M7)
* Raspberry Pi Pico 2 W (Cortex-M33 / RISC-V variant) - main development board of STK for Cortex-M33 and RISC-V

Commercial ports 🔒 (verified on emulation):

* Cortex-R5, Cortex-R52 - QEMU `realview-pb-a8` (`-cpu cortex-r5f`), QEMU `mps3-an536`
* Cortex-R82 (AArch64) - Arm FVP Base RevC AEM Armv8-R (`FVP_BaseR_AEMv8R`)
* Cortex-A7, A15, A32/A53/A57 - QEMU `virt`; Cortex-A8 - QEMU `realview-pb-a8`

> **Note:** The list of tested boards does not limit STK’s compatibility. STK does not depend on a specific board and relies only on the underlying CPU architecture. As long as target CPU is supported, STK can be integrated with your hardware platform.

---

## Test Coverage

| Coverage                  | Description                                       |
|---------------------------|---------------------------------------------------|
| Platform-independent code | 100% unit test coverage                           |
| Platform-dependent code   | tested under QEMU for each supported architecture |

---

## Benchmark

Board: **STM32F407G-DISC1**, MCU: **STM32F407VG** (Cortex-M4 168MHz)

Update: **August 2026**

Compiler: **GCC 14.2.1 (arm-none-eabi-gcc)**

This table compares **SuperTinyKernel RTOS v.1.08.x** and **FreeRTOS V11.2.0** across two compiler optimization levels: `-Os` and `-Ofast`. The workload consists of a CRC32-based synthetic task running across multiple tasks/threads to measure scheduling overhead and timing determinism. Benchmark projects are located in `build/benchmark/eclipse` and the benchmark suite is located in `build/benchmark/perf`.

The benchmark suite uses CRC32 hash calculations as the task payload. The score represents the number of CRC32 calculations performed by the task within a fixed time window. A higher score indicates a more efficient scheduler, meaning the tasks have more available CPU time.

### Benchmark Results: STK vs. FreeRTOS (Cortex-M4 168MHz)

| Kernel       | Tasks  |   Opt    | Throughput  |   Average   | Jitter  | Flash Size  |  RAM Used   |
|:-------------|:------:|:--------:|:-----------:|:-----------:|:-------:|:-----------:|:-----------:|
| **STK**      |   16   | `-Ofast` | **993,937** | **62,121**  | **754** |   24.4 KB   | **19.8 KB** |
| **FreeRTOS** |   16   | `-Ofast` |   966,017   |   60,376    |   909   | **15.0 KB** |   22.2 KB   |
| **STK**      |   16   |  `-Os`   | **753,038** | **47,064**  | **425** |   14.9 KB   | **19.8 KB** |
| **FreeRTOS** |   16   |  `-Os`   |   735,342   |   45,958    |   472   | **12.6 KB** |   22.2 KB   |
| ---          |  ---   |   ---    |     ---     |     ---     |   ---   |     ---     |     ---     |
| **STK**      |   8    | `-Ofast` | **989,477** | **123,684** |   867   |   23.1 KB   | **11.1 KB** |
| **FreeRTOS** |   8    | `-Ofast` |   932,654   |   116,581   | **613** | **14.4 KB** |   13.3 KB   |
| **STK**      |   8    |  `-Os`   | **753,622** | **94,202**  |   659   |   14.9 KB   | **11.1 KB** |
| **FreeRTOS** |   8    |  `-Os`   |   713,292   |   89,161    | **468** | **12.6 KB** |   13.2 KB   |
| ---          |  ---   |   ---    |     ---     |     ---     |   ---   |     ---     |     ---     |
| **STK**      |   4    | `-Ofast` | **989,830** | **247,457** |   742   |   22.6 KB   | **6.7 KB**  |
| **FreeRTOS** |   4    | `-Ofast` |   881,082   |   220,270   | **671** | **14.5 KB** |   8.8 KB    |
| **STK**      |   4    |  `-Os`   | **753,891** | **188,472** |   565   |   14.9 KB   | **6.7 KB**  |
| **FreeRTOS** |   4    |  `-Os`   |   673,845   |   168,461   | **510** | **12.6 KB** |   8.8 KB    |

### Conclusion

* **Throughput:** STK consistently outperforms FreeRTOS, delivering **~12% more computational work** in direct head-to-head benchmarks. Furthermore, STK scales exceptionally well with aggressive compiler optimizations, yielding a **31% performance boost** when moving from size-optimized (`-Os`) to speed-optimized (`-Ofast`) configurations.
* **Scheduling Overhead:** STK demonstrates exceptional scaling stability. Total throughput remains remarkably flat regardless of task count, indicating near-zero context-switching friction even as the system reaches 16 concurrent threads.
* **Determinism:** For timing-critical applications, STK is the superior choice. In high-load scenarios (16 tasks at `-Ofast`), STK provides **~17% lower jitter** than FreeRTOS, ensuring the precise temporal alignment required for time-sensitive tasks.
* **Resource Efficiency:** STK achieves a class-leading RAM footprint, utilizing **~24% less RAM** than FreeRTOS in 4-task scenarios and maintaining an **~11% RAM advantage** at 16 tasks.

---

## Quick Start (1 minute)

The fastest way to evaluate STK is to build and run one of the bundled examples on your local machine - **no hardware required**.

**Prerequisites:** Git, CMake 3.20+, and either Visual Studio (Windows) or GCC via Eclipse CDT (Windows/Linux/macOS).

### 1. Clone repository

```bash
git clone https://github.com/SuperTinyKernel-RTOS/stk.git
cd stk
```

### 2. Build example for x86 development mode

You can build and run examples **without any hardware** on Windows.

with Visual Studio:

```bash
cd build/example/project/msvc
```
* `blinky` – emulates toggling of Red, Green, Blue LEDs
* `critical_section` – demonstrates support for Critical Section synchronization primitive
* `tls` - demonstrates the use of Thread-local storage (TLS)

with Eclipse CDT:

```bash
cd build/example/project/eclipse
```
* `blinky-mingw32` – emulates toggling of Red, Green, Blue LEDs

To import project into Eclipse workspace:

```
File → Import... → Existing Projects into Workspace → Select root directory → Browse... → build/example/project/eclipse/blinky-mingw32
```

### 3. Run on a hardware

* Import the STM32, RPI (Raspberry Pico) or NXP example in Eclipse CDT IDE or MCUXpresso IDE
* Example folders provide Eclipse `.launch` files for launching on QEMU, Segger J-Link, OpenOCD 
* Build and flash your target MCU

---

## Building and Running Examples

> You can use your own tools, below specified tools are just for a quick evaluation of STK's functionality using the provided examples.

### Required tools for building examples

For STM32, RPI platforms:
* Eclipse Embedded CDT
* xPack GNU ARM Embedded GCC
* xPack QEMU ARM emulator

For NXP platforms:
* MCUXpresso IDE (includes GCC)

For RISC-V platforms:
* xPack GNU RISC-V Embedded GCC
* xPack QEMU RISC-V

> If you are targeting only ARM, RISC-V tools are not required.

### Examples

All examples are located in `build/example/project/eclipse` folder.

Examples are grouped by platform:
* `stm` – STM32, for QEMU or hardware
* `rpi` – Raspberry Pico
* `risc-v` - RISC-V, for QEMU or hardware
* `x86` – Windows emulator

#### Import into Eclipse CDT

```
File → Import... → Existing Projects into Workspace → Select root directory → build/example/project/eclipse
```

STM32 and Raspberry Pico examples include SDK files located in `deps/target` folder.

STK also provides ports for IoT functionality — lwIP and async_context/cyw43 from the Pico SDK — located in [deps/port/lwip](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/deps/port/lwip) and [deps/port/rpi](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/deps/port/rpi). Check [IoT example](https://github.com/SuperTinyKernel-RTOS/stk/tree/main/build/example/httpd) based on `Raspberry Pi Pico 2 W` board.

#### NXP Examples

Located in `build/example/project/nxp-mcuxpresso` folder.

Compatible with:
* Kinetis K66/K26
* i.MX RT1050
* other compatible NXP MCUs with ARM Cortex-M0/M3/M4/M7/M33/...

---

#### Example Code

Below example toggles RGB LEDs on a development board. Each LED is controlled by its own thread, switching at 1s intervals:

```cpp
#include <stk.h>
#include <sync/stk_sync_eventflags.h>

using namespace bsp;

enum { TASK_STACK_SIZE = 256 };

static const uint32_t FLAGS_ALL[] = {
    (1U << LED_RED),
    (1U << LED_ORANGE),
    (1U << LED_GREEN),
    (1U << LED_BLUE)
};
static stk::sync::EventFlags g_TaskFlags(FLAGS_ALL[LED_RED]);
static stk::Ticks g_Timeline = 0;

template <stk::EAccessMode _AccessMode>
class MyTask : public stk::Task<TASK_STACK_SIZE, _AccessMode>
{
    uint8_t  m_task_id;
    uint32_t m_my_flag;
    uint32_t m_next_flag;

public:
    MyTask(uint8_t task_id) : m_task_id(task_id), m_my_flag(FLAGS_ALL[task_id]),
          m_next_flag(FLAGS_ALL[(task_id + 1) % LED_MAX])
    {}

private:
    void Run() override
    {
        const stk::Timeout period = stk::GetTicksFromMs(1000);
        g_Timeline = stk::GetTicks();

        while (true)
        {
            uint32_t result = g_TaskFlags.Wait(m_my_flag, stk::sync::EventFlags::OPT_WAIT_ANY);
            if (stk::sync::EventFlags::IsError(result))
                continue;

            {
                stk::hw::CriticalSection::ScopedLock __guard;
                Led::SwitchOnExclusive(static_cast<LedId>(m_task_id));
            }

            stk::SleepUntil(g_Timeline += period);

            g_TaskFlags.Set(m_next_flag);
        }
    }
};

void RunExample()
{
    using namespace stk;

    Led::InitAll(false);

    const uint8_t KernelMode = KERNEL_STATIC | KERNEL_SYNC | (STK_TICKLESS_IDLE ? KERNEL_TICKLESS : 0);

    static Kernel<KernelMode, 4, sched::SwitchStrategyRR, PlatformDefault> kernel;

    static MyTask<ACCESS_PRIVILEGED> task1(LED_RED);
    static MyTask<ACCESS_PRIVILEGED> task2(LED_ORANGE);
    static MyTask<ACCESS_PRIVILEGED> task3(LED_GREEN);
    static MyTask<ACCESS_PRIVILEGED> task4(LED_BLUE);

    kernel.Initialize();

    kernel.AddTask(&task1);
    kernel.AddTask(&task2);
    kernel.AddTask(&task3);
    kernel.AddTask(&task4);

    kernel.Start();

    STK_ASSERT(false);
}
```

---

## Adding STK to your project

### Add using Git & CMake:

#### 1. Clone STK into your project

You can include STK in your project using `git submodule` or by copying the source into a `libs/` or `third_party/` folder:
```bash
# Example: using git submodule
cd your-project
git submodule add https://github.com/SuperTinyKernel-RTOS/stk.git libs/stk_rtos
git submodule update --init
```

#### 2. Modify your `CMakeLists.txt`

Add the STK directory and link against STK:
```cmake
# In your project CMakeLists.txt

# 1. Add STK as a subdirectory
add_subdirectory(libs/stk_rtos/stk)

# 2. Link STK into your executable or firmware target
target_link_libraries(your_firmware_target PUBLIC stk)

# 3. Include STK headers
target_include_directories(your_firmware_target
    PUBLIC
    ${CMAKE_SOURCE_DIR}/libs/stk_rtos/stk/include
)
```

#### 3. Build

Run your normal build procedure. STK will now be compiled and linked with your project.

> **Tip:** Configure with `-DENABLE_SBOM=ON` to also get an SPDX SBOM of the STK part of your build, see [SBOM](#software-bill-of-materials-sbom).

#### 4. Initialize STK in your code

```cpp
#include "stk.h"
// ...
static Kernel<KERNEL_STATIC, 3, sched::SwitchStrategyRoundRobin, PlatformDefault> kernel;
// add tasks, start scheduling …
```

#### 5. Testing & Simulation

- Use STK’s x86 development mode for rapid development
- Deploy to MCU when ready

### Add using PlatformIO:

STK is available as a [PlatformIO](https://platformio.org) library (`SuperTinyKernel`), so it can be added to a PlatformIO project of any platform and framework without cloning or copying anything manually.

#### 1. Add STK to `platformio.ini`

```ini
[env:disco_f407vg]
platform = ststm32
board = disco_f407vg
debug_tool = jlink
upload_protocol = jlink
framework = arduino
lib_deps =
    SuperTinyKernel @ ^1.9.0
build_flags =
    -Iinclude
```

To build from the Git repository instead of the PlatformIO Registry (e.g. to try the latest `main` or a tag):
```ini
lib_deps =
    https://github.com/SuperTinyKernel-RTOS/stk.git
    ; or a specific tag: https://github.com/SuperTinyKernel-RTOS/stk.git#1.9.0
```

#### 2. Create stk_config.h

Create `include/stk_config.h` in your PlatformIO project (next to `src/`). It selects the target architecture and carries all STK configuration options:
```cpp
#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

// Device header of your MCU (provided by your framework or the MCU vendor), e.g. for STM32F4:
#include "stm32f4xx.h"

// Target architecture: _STK_ARCH_ARM_CORTEX_M or _STK_ARCH_RISC_V
#define _STK_ARCH_ARM_CORTEX_M

// Use osSystickHandler of `arduino` for STK_SYSTICK_HANDLER
#define STK_SYSTICK_HANDLER osSystickHandler

#endif /* STK_CONFIG_H_ */
```
The package includes `stk_config_template.h` (in `.pio/libdeps/<env>/SuperTinyKernel/`) which lists all available options (tickless mode, TLS, MPU, handler names, ...), use it as a starting point.

#### 3. Initialize STK in your code

Include `stk_config.h` and `stk.h` and continue as described in [Initialize STK in your code](#4-initialize-stk-in-your-code) above.

> **Notes:**
> - PlatformIO compiles all architecture sources of STK, only the one which matches `_STK_ARCH_xxx` in `stk_config.h` produces code.
> - The ready-made memory allocator backends (`memory/stk_memory_allocator_default.h`, `memory/stk_memory_allocator_malloc.h`) are not compiled into the library. If you need one, include its header in exactly one source file of your project.

#### Additional packages

Optional layers are published as separate PlatformIO packages, each one depends on `SuperTinyKernel` (it is installed automatically) and is released with the same version number as the kernel:

| Package                       | Provides                                                   | Source folder        |
|-------------------------------|------------------------------------------------------------|----------------------|
| `SuperTinyKernel-C`           | C interface (`stk_c.h`) for pure C projects                | `interop/c`          |
| `SuperTinyKernel-FreeRTOS`    | FreeRTOS API on top of STK                                 | `interop/freertos`   |
| `SuperTinyKernel-ThreadX`     | Eclipse ThreadX API on top of STK                          | `interop/threadx`    |
| `SuperTinyKernel-CMSIS-RTOS2` | CMSIS-RTOS2 API on top of STK                              | `interop/cmsis/rtos2`|
| `SuperTinyKernel-Newlib`      | Newlib retargetable locking (thread-safe `malloc`, stdio)  | `interop/newlib`     |

```ini
lib_deps =
    SuperTinyKernel-C @ ^1.8.0
```

- Each package has its own README in the source folder listed above, with its configuration options.
- The FreeRTOS, ThreadX and CMSIS-RTOS2 layers each instantiate their own kernel, use only one of them in a firmware and do not combine them with the original RTOS.
- The options of the C interface (`STK_C_KERNEL_MAX_TASKS`, `STK_C_CPU_COUNT`, `STK_C_KERNEL_TYPE_CPU_0`, ...) must be the same for the library and for your code, define them in `stk_config.h`.
- The FreeRTOS layer needs your `FreeRTOSConfig.h` in the include path of the project (see `interop/freertos/README.md`).
- The POSIX and Infineon abstraction layers are not published as PlatformIO packages (the POSIX layer provides headers such as `time.h` and `signal.h` which would replace the toolchain's ones), copy `interop/posix` or `interop/cyabs_rtos` into your project if you need them.

#### Building the packages (maintainers)

The packages are described by `library.json` in the repository root and by `interop/**/library.json`, all of them carry the version of `version.txt` (`update_version.py` keeps them in sync). To build the package tarballs configure with `-DBUILD_PLATFORMIO_PACKAGES=ON` (requires [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/index.html), `pio` must be in `PATH` or passed as `-DPLATFORMIO_EXECUTABLE=<path>`) and build the `pio_packages` target:

```sh
cmake -S . -B build-pio -DBUILD_PLATFORMIO_PACKAGES=ON
cmake --build build-pio --target pio_packages
```

The `<name>-<version>.tar.gz` files are written to `build-pio/pio-packages`, publish them with `pio pkg publish <tarball>`. Configuration fails if a manifest is out of sync with `version.txt`.

### Alternative Method 1: Copy STK directly into project files manually:

STK can be integrated by simply copying its source files from `stk/` folder.

This method is suitable for:
- vendor-delivered projects (MCUXpresso, STM32CubeIDE, Keil, IAR, ...)
- closed-source or isolated environments
- projects without CMake or external dependency management

#### 1. Copy STK folders

From the root of STK repository, copy:
```
stk/
```

into your project's source tree, for example:
```
your_project/
  src/
  drivers/
  libs/
    stk/   ← copied here
```

#### 2. Add STK include paths

Add the following include path to your project configuration:
```
your_project/libs/stk/include
```

In CMake:
```cmake
target_include_directories(your_firmware_target
    PUBLIC
    ${CMAKE_SOURCE_DIR}/libs/stk/include
)
```

In GCC/Makefile:
```make
-Ilibs/stk/include
```

#### 4. Create stk_config.h and add it to includes

For example, for ARM Cortex-M4 project:
```cpp
#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

#include "core_device.h"

// Undefine if MCU is Arm Cortex-M4
#define _STK_ARCH_ARM_CORTEX_M

#ifdef _STK_ARCH_ARM_CORTEX_M
    // Redefine if SysTick handler name is different from SysTick_Handler
    //#define STK_SYSTICK_HANDLER SysTick_Handler

    // Redefine if PendSv handler name is different from PendSV_Handler
    //#define STK_PENDSV_HANDLER PendSV_Handler

    // Redefine if SVC handler name is different from SVC_Handler
    //#define STK_SVC_HANDLER SVC_Handler
#endif

#endif /* STK_CONFIG_H_ */
```

#### 5. Add STK source files to build

You must compile STK core sources from:
```
stk/src
```

Minimum required sources:
```
stk/src/arch/<your-platform>/...
```

Example (GCC, ARM Cortex-M MCU):
```make
SRCS += libs/stk/src/arch/arm/cortex-m/stk_arch_arm-cortex-m.cpp
```

#### 6. Build

Build your project normally - STK will now be compiled together with it.

### Alternative Method 2: Copy only STK kernel to your project using Git Sparse Clone method:

> **Note:** With this method only `/stk` folder containing STK kernel files is cloned, examples, deps and anything else is omitted.

#### 1. Clone the repo metadata without downloading any files (--no-checkout) and only get the latest commit (--depth 1)
```git clone --depth 1 --filter=blob:none --no-checkout https://github.com/SuperTinyKernel-RTOS/stk.git```

#### 2. Enter the folder
```cd stk```

#### 3. Initialize sparse-checkout
```git sparse-checkout init --cone```

#### 4. Tell Git which folder you actually want
```git sparse-checkout set stk```

#### 5. Checkout the files
```git checkout```

---

## Porting & Extending

Porting STK to a new platform is straightforward. Platform-dependent files are located in:
```
stk/src/arch
stk/include/arch
```

STK's OOD design allows easy extension of its functionality. For example, you can develop and attach your own scheduling algorithm by inheriting `ITaskSwitchStrategy` interface.

---

## License

STK is released under the **MIT Open Source License**. 

You may freely use it in projects of any type:
* Commercial
* Closed-Source
* Open-Source
* Academic
* etc. (if in doubt, please contact us)

### Third-party code and REUSE

The STK kernel and its tooling are MIT-licensed. Some target support files are vendored from third parties and keep their original licenses (for example BSD-3-Clause for the STMicroelectronics HAL and Arm CMSIS-DSP headers, Apache-2.0 for Arm CMSIS-Core).

Licensing is machine-readable and follows the [REUSE Specification](https://reuse.software/spec/):

* every file either carries its own `SPDX-License-Identifier` / `SPDX-FileCopyrightText` header, or is covered by an annotation in [`REUSE.toml`](REUSE.toml),
* the license texts are stored in [`LICENSES/`](LICENSES), one file per SPDX identifier (custom licenses as `LicenseRef-*`).

To check the repository with the [REUSE tool](https://github.com/fsfe/reuse-tool):

```bash
pip install reuse
reuse lint
```

> **Status:** The REUSE metadata covers the STK library with its Arm Cortex-M (STM32), RISC-V and generic targets, tests and build scripts. The Raspberry Pi target (`deps/target/rpi`, vendored Pico SDK sources) is not annotated yet, so `reuse lint` still reports files there as lacking license information and STK is **not yet fully REUSE-compliant**. For the same reason the [SBOM](#software-bill-of-materials-sbom) does not cover Raspberry Pi builds.

---

## Software Bill of Materials (SBOM)

STK can generate a Software Bill of Materials in [SPDX](https://spdx.dev/) 2.3 JSON format for **one build configuration** of the library. Which third-party code is listed depends on how STK is configured (target, CPU family, tracing), so there is no single static SBOM file: it is generated per configuration and lists what that configuration brings in.

### Generate

SBOM generation is controlled by the CMake option `ENABLE_SBOM` (`OFF` by default) and requires Python 3, which STK needs anyway.

When building STK from its repository root (add your usual target options and toolchain file):

```bash
cmake -S . -B build-sbom -DBUILD_LIB=ON -DENABLE_SBOM=ON
cmake --build build-sbom
```

The result is `build-sbom/sbom/stk.spdx.json`, i.e. `<build-dir>/sbom/stk.spdx.json`. It is created when CMake configures the project and refreshed on every build; `cmake --install` also copies it to `<prefix>/sbom/`.

When STK is added to your project with `add_subdirectory(.../stk)` (see [Adding STK to your project](#adding-stk-to-your-project)), pass `-DENABLE_SBOM=ON` when configuring *your* project. The file is then written to your own build tree: `<your-build-dir>/sbom/stk.spdx.json`.

### What it lists

| Configuration                                              | Third-party packages listed                                                                                                            |
|------------------------------------------------------------|----------------------------------------------------------------------------------------------------------------------------------------|
| Host (x86 / Windows), generic Arm Cortex-M (no `VENDOR_*`) | none (STK only)                                                                                                                        |
| `-DVENDOR_STM32=ON`                                        | Arm CMSIS-Core, Arm CMSIS-DSP headers, µOS++ startup/glue and the ST HAL with CMSIS device files of the selected family (F0 / F1 / F4) |
| RISC-V (`RISCV`)                                           | RISC-V CSR encoding header, startup code and vector table, SiFive linker script                                                        |
| `-DENABLE_SEGGER_SYSVIEW=ON` (any target)                  | SEGGER RTT and SystemView (`LicenseRef-SEGGER-SystemView`)                                                                             |

For each package the SBOM records the name, version (where known), supplier, SPDX license, copyright, location in the source tree and its relationship to STK. The STK package itself carries the version from `version.txt`, the git revision (and whether the working tree was modified) and the CMake options in effect. Licenses without an SPDX identifier are embedded with their full text. Where the upstream license of a file could not be verified, the SBOM says `NOASSERTION` instead of guessing.

The output is deterministic: its creation time is `SOURCE_DATE_EPOCH` if set, otherwise the commit date. Broken SBOM metadata (for example a listed path that no longer exists) fails the CMake configuration, because a wrong SBOM is worse than none.

> **Note:** SEGGER RTT and SystemView are not stored in the repository. Fetch them with `python deps/scripts/fetch_deps.py segger-rtt segger-systemview` before building with `ENABLE_SEGGER_SYSVIEW=ON`.

### Scope

* **Covered:** the STK library and the third-party code its build configuration brings in.
* **Not covered (yet):** examples, benchmarks, tests (CppUTest), the interop adapters, the middleware ports (lwIP, mbedTLS, TinyUSB) and the Raspberry Pi target. A build with `-DVENDOR_RPI=ON` prints `STK SBOM: skipped` and generates no file, it does not fail.
* The SBOM describes STK only. Your application code and other dependencies are not part of it: merge it into your product-level SBOM as a component.

### Validate

```bash
pip install spdx-tools
pyspdxtools -i build-sbom/sbom/stk.spdx.json
```

Maintainers who add or update a vendored component: see [`build/sbom/README.md`](build/sbom/README.md).

---

## Services

While **SuperTinyKernel™ RTOS** is provided under the permissive MIT license, we offer dedicated professional services for organizations integrating STK into production-grade, mission-critical, or regulated environments.

### 🛡️ Legal & Compliance
* **Warranty of Title:** Full intellectual property (IP) indemnification and provenance guarantees required by corporate legal departments.
* **Safety-Critical Compliance:** Expert assistance in achieving **IEC 61508** (Industrial), **IEC 62304** (Medical), **ISO 26262** (Automotive), or **DO-178C** (Aerospace) certification for STK-based systems.
* **Custom Licensing:** Tailored Enterprise License Agreements (ELA) for organizations with strict open-source procurement policies.
* **Audit & Due Diligence:** Code audit and licensing assessment to satisfy corporate or regulatory requirements.

### 🛠️ Engineering & Optimization
* **Architecture Porting:** Custom development for specialized ARM, RISC-V, or other architectures, including embedded SoCs and microcontrollers.
* **Commercial Arm Ports 🔒:** Arm Cortex-R and Cortex-A ports (with MPU / MMU memory protection), the full-featured ARM TrustZone interface and commercial scheduling strategies, plus board support packages for your Cortex-R / Cortex-A SoC.
* **Real-Time Performance Tuning:** Hard real-time optimization, latency profiling, and jitter reduction for mission-critical applications.
* **Custom Driver & Peripheral Integration:** STK integration with complex peripherals (High-Speed USB, I2S/TDM audio, networking stacks, DMA engines, etc.).

### 📞 Enterprise Support & Maintenance
* **SLA-Backed Support:** Guaranteed response times for technical inquiries and critical bug fixes, with priority escalation paths.
* **Architectural Consulting:** Deep-dive code reviews, system design guidance, and reliability analysis for your firmware.
* **Long-Term Maintenance Contracts:** Versioned updates, patch management, and minor feature requests for commercial products.
* **Training & Knowledge Transfer:** Remote workshops, RTOS best practices, and team training for engineers working with STK.

**For inquiries, contact:** [contact@supertinykernel.org](mailto:contact@supertinykernel.org)
