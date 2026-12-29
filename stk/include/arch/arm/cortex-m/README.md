# STK ARM Cortex-M Architecture Port

**SuperTinyKernel RTOS** — Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.

This document is the configuration and porting reference for the ARM Cortex-M architecture port of STK (`stk\src\arch\arm\cortex-m`). It covers all available configuration defines, ISR handler names, clock and timer setup, high-resolution timing, privilege modes, TrustZone, multi-core support, and ready-to-use platform examples.

---

## Table of Contents

- [Overview](#overview)
- [Supported Cores](#supported-cores)
- [Minimum Requirements](#minimum-requirements)
- [Quick Start](#quick-start)
- [Configuration Reference](#configuration-reference)
  - [Architecture Enable](#architecture-enable)
  - [ISR Handler Names](#isr-handler-names)
  - [Clock Configuration](#clock-configuration)
  - [High-Resolution Clock](#high-resolution-clock)
  - [Tickless Idle](#tickless-idle)
  - [Privilege Modes](#privilege-modes)
  - [Thread-Local Storage (TLS)](#thread-local-storage-tls)
  - [TrustZone (Cortex-M33 / ARMv8-M)](#trustzone-cortex-m33--armv8-m)
  - [Memory Protection (MPU)](#memory-protection-mpu)
  - [Multi-Core (SMP)](#multi-core-smp)
  - [Spinlock Deadlock Detection](#spinlock-deadlock-detection)
  - [Stack Configuration](#stack-configuration)
  - [Kernel Tuning](#kernel-tuning)
  - [Fault Handling](#fault-handling)
  - [STM32 HAL Integration](#stm32-hal-integration)
- [Platform Examples](#platform-examples)
  - [RP2350 (Raspberry Pi Pico 2, Cortex-M33)](#rp2350-raspberry-pi-pico-2-cortex-m33)
  - [RP2040 (Raspberry Pi Pico, dual-core M0+)](#rp2040-raspberry-pi-pico-dual-core-m0)
  - [STM32 (any series)](#stm32-any-series)
  - [Generic Cortex-M bare-metal](#generic-cortex-m-bare-metal)
- [Frequently Asked Questions](#frequently-asked-questions)

---

## Overview

The Cortex-M port targets both privileged and unprivileged thread modes. Context switching is performed by the PendSV interrupt (lowest hardware priority), driven by a SysTick timer tick. Scheduler startup is triggered via SVC. The port supports:

- ARMv6-M (Cortex-M0, M0+, M1) — Thumb-1 ISA, no hardware privilege separation
- ARMv7-M (Cortex-M3, M4, M7) — Thumb-2, full privilege/unprivilege separation, DWT cycle counter
- ARMv8-M (Cortex-M23, M33, M35P) — ARMv8-M Baseline and Mainline, optional TrustZone
- ARMv8.1-M (Cortex-M52, M55, M85) — ARMv8.1-M Mainline, optional TrustZone
- Optional FPU (single and double precision, auto-detected via `__FPU_PRESENT` / `__FPU_USED`)
- Single-core and SMP (dual-core) configurations
- Tickless idle with DWT-based drift correction on M3+
- Two high-resolution clock backends: DWT CYCCNT (M3+) and SysTick-based (M0/M0+)
- Optional MPU support (PMSAv7/PMSAv8) with per-task stack-guard regions, auto-detected via `__MPU_PRESENT`
- Optional register-based thread-local storage (r9) with a memory-based fallback
- Optional MemManage/HardFault trapping with a captured fault context (registers, MPU state, fault status registers)
- Optional Pointer Authentication Code (PAC) signing of the saved link register on ARMv8.1-M+ cores with `__ARM_FEATURE_PA_BITS` (e.g. Cortex-M85), auto-detected — no user-facing define

---

## Supported Cores

| Core | ISA | FPU | DWT | Privilege | TrustZone | MPU |
|------|-----|-----|-----|-----------|-----------|-----|
| Cortex-M0 / M0+ / M1 | ARMv6-M (Thumb-1) | No | No | No | No | No |
| Cortex-M3 | ARMv7-M | No | Yes | Yes | No | Optional (PMSAv7) |
| Cortex-M4 | ARMv7-M | Optional | Yes | Yes | No | Optional (PMSAv7) |
| Cortex-M7 | ARMv7-M | Optional | Yes | Yes | No | Optional (PMSAv7) |
| Cortex-M23 | ARMv8-M Baseline | No | No | Yes | Optional | Optional (PMSAv8) |
| Cortex-M33 | ARMv8-M Mainline | Optional | Yes | Yes | Optional | Optional (PMSAv8) |
| Cortex-M35P | ARMv8-M Mainline | Optional | Yes | Yes | Optional | Optional (PMSAv8) |
| Cortex-M52 / M55 / M85 | ARMv8.1-M Mainline | Optional | Yes | Yes | Optional | Optional (PMSAv8) |

MPU presence is auto-detected from CMSIS's `__MPU_PRESENT`; `STK_MPU`/`STK_MPU_STACK_GUARD` only need to be defined to turn the feature on, not to select the register layout.

The core variant is auto-detected from the `__CORTEX_M` macro provided by CMSIS. No manual selection is needed.

---

## Minimum Requirements

- GCC, Clang/LLVM (ARM Compiler), or IAR with Cortex-M support
- CMSIS device headers providing `__CORTEX_M`, `SysTick`, `SCB`, and optionally `DWT`
- `SystemCoreClock` variable set to the correct CPU frequency before `Initialize()` is called

---

## Quick Start

Create `stk_config.h` in your project and include it before any STK headers:

```cpp
#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

#include <your_device.h>  // provides __CORTEX_M, SysTick, SystemCoreClock

// Select ARM Cortex-M architecture port
#define _STK_ARCH_ARM_CORTEX_M

#endif /* STK_CONFIG_H_ */
```

For most Cortex-M3/M4/M7 targets with standard CMSIS headers this is all that is needed. ISR handler names, clock source, and DWT all have correct defaults.

---

## Configuration Reference

### Architecture Enable

| Define | Description |
|--------|-------------|
| `_STK_ARCH_ARM_CORTEX_M` | **Required.** Selects the Cortex-M port. Must be defined in `stk_config.h`. |

---

### ISR Handler Names

STK registers three interrupt handlers that must match the symbol names in your vector table. The defaults follow CMSIS naming conventions and work out of the box for most bare-metal and STM32 HAL projects.

| Define | Default | Description |
|--------|---------|-------------|
| `STK_SYSTICK_HANDLER` | `SysTick_Handler` | SysTick interrupt. Fires at every scheduler tick, calls the scheduler, and pends PendSV if a context switch is needed. |
| `STK_PENDSV_HANDLER` | `PendSV_Handler` | PendSV interrupt. Performs the actual register save/restore and stack switch. Always configured at the lowest hardware priority. |
| `STK_SVC_HANDLER` | `SVC_Handler` | SVC (SuperVisor Call) interrupt. Used for scheduler startup, critical section entry/exit and pending a forced context switch (`SVC_FORCE_SWITCH`) from unprivileged thread mode. |

Override when your SDK or RTOS uses non-standard names:
```cpp
// pico-sdk (RP2350 Cortex-M33)
#define STK_SYSTICK_HANDLER  isr_systick
#define STK_PENDSV_HANDLER   isr_pendsv
#define STK_SVC_HANDLER      isr_svcall
```

> **Important:** If any of these handlers are already defined elsewhere (e.g. by STM32 HAL's `stm32xx_it.c` template), either remove the duplicate or rename it — two definitions of the same weak symbol will cause a linker error or silent override.

**Driving the tick yourself (`STK_EXTERNAL_TICK`):** if your application owns the tick source (its own `SysTick_Handler`, a hardware timer, a test harness), disable the built-in tick and call `IPlatform::ProcessTick()` from your own interrupt on every tick:
```cpp
// In stk_config.h:
#define STK_EXTERNAL_TICK 1
```
With `STK_EXTERNAL_TICK=1`:

- `STK_SYSTICK_HANDLER` is not defined and the handler is not generated, defining both is a compile-time error.
- The driver does **not** start, configure or stop SysTick, nor change its priority: the timer is entirely yours (it can be SysTick itself). Your tick interrupt must run at the lowest priority (`STK_CORTEX_M_ISR_PRIORITY_LOWEST`, the one of PendSV), and call `ProcessTick()` once per tick resolution period.
- With `STK_TICKLESS_IDLE=1`, `ProcessTick()` is replaced by `Timeout ProcessTick(Timeout elapsed_ticks)`: pass the ticks passed since the previous call and arm your timer for the returned number of ticks. After an interrupt which wakes a task while the core is idle, pend your tick interrupt.
- `ProcessTick()` is an error (assert) without `STK_EXTERNAL_TICK=1`: the tick is served by the driver then.
- On Cortex-M0/M0+/M23 `hw::HiResClock` reads SysTick (Cortex-M3+ use DWT): it is meaningful only if SysTick runs with the tick resolution period.
- SEGGER SystemView: the entry/exit of your tick interrupt is not recorded by the driver, add `SEGGER_SYSVIEW_RecordEnterISR()` / `SEGGER_SYSVIEW_RecordExitISR()` around `ProcessTick()` if you need it.

`PendSV_Handler`/`STK_PENDSV_HANDLER` and `SVC_Handler`/`STK_SVC_HANDLER` do not have an equivalent disable mechanism — STK always provides those two.

---

### Clock Configuration

The scheduler tick period is derived from `SystemCoreClock` at the time `Initialize()` is called. The SysTick timer is programmed in CPU clock cycles using `SysTick_Config()`.

| Variable / Define | Description |
|--------|-------------|
| `SystemCoreClock` | **Required.** CPU core clock frequency in Hz. Must be set correctly before `PlatformArmCortexM::Initialize()` is called. Provided by CMSIS and typically updated by `SystemCoreClockUpdate()` or your clock init code. Used only to seed the driver's internal frequency cache at `Initialize()` time — if `SetCpuFrequency()` (see below) has already been called with a nonzero value beforehand, that value is used instead and `SystemCoreClock` is not re-read. |
| `STK_CORE_FREQ_UNIFIED` | `1` | Set to `0` on SMP targets where cores run at independent clock frequencies. When `1` (default), a single cached frequency value serves all cores; when `0`, the driver keeps one cached value per core (indexed by `STK_ARCH_GET_CPU_ID()`) and each core's frequency must be reported individually via `SetCpuFrequency()`. |

**Runtime frequency changes:** if your application changes the CPU clock speed after `Initialize()` (e.g. dynamic frequency scaling), call `IPlatform::SetCpuFrequency(core_id, frequency)` immediately afterward so the driver's tick/tickless timing math and spin-lock timeout budget (see [Spinlock Deadlock Detection](#spinlock-deadlock-detection)) stay accurate. Pass `core_id = 0xFF` to update all cores at once (or on a `STK_CORE_FREQ_UNIFIED=1` build, where there is only one cached value regardless of `core_id`). `SetCpuFrequency()` is ISR-safe.

> **Common mistake:** Calling `Initialize()` before the PLL is configured, or before `SystemCoreClockUpdate()` is called. The tick period will be calculated from the wrong frequency and all sleep durations and timeouts will be proportionally wrong.

STM32 example:
```cpp
HAL_Init();                // configures SysTick at default frequency
SystemClock_Config();      // reconfigures PLL
SystemCoreClockUpdate();   // updates SystemCoreClock to match new PLL
kernel.Initialize(...);    // now safe to initialize STK
```

---

### High-Resolution Clock

`stk::hw::HiResClock` provides `GetCycles()`, `GetFrequency()`, and `GetTimeUs()` for high-precision measurements. The backend is selected automatically based on the core:

| Core | Backend | Source | Precision | Notes |
|------|---------|--------|-----------|-------|
| Cortex-M3 / M4 / M7 / M33 | `HiResClockDWT` | DWT `CYCCNT` | ~ns (CPU clock rate) | 32-bit CYCCNT with 64-bit software accumulator. DWT is enabled automatically in `Initialize()`. |
| Cortex-M0 / M0+ / M1 | `HiResClockM0` | SysTick + OS tick counter | ~tick resolution | Combines coarse OS ticks with the fine-grained SysTick down-counter to produce a monotonic cycle estimate. |

`GetFrequency()` returns `SystemCoreClock` on both backends. `GetTimeUs()` computes:
```cpp
(GetCycles() * 1000000ULL) / GetFrequency()
```

**DWT backend notes (M3+):**

- DWT `CYCCNT` is a 32-bit counter that wraps at 2³² cycles (~28 seconds at 150 MHz). STK maintains a 64-bit software accumulator by calling `Update()` inside `GetCycles()` to detect and accumulate wraps. Call `GetCycles()` at least once per wrap period (~28 s at 150 MHz) to avoid missing a wrap.
- On Cortex-M7, `DWT->LAR` must be unlocked with the CoreSight magic key (`0xC5ACCE55`) before `CYCCNT` can be written. STK handles this automatically in `HW_DWTEnableCounter()`.
- DWT is enabled by `Initialize()` when `STK_TICKLESS_USE_ARM_DWT` is set, and again independently by the `HiResClockDWT` constructor on first `GetCycles()` call.

**M0 backend notes:**

- No DWT is available on M0/M0+. The `HiResClockM0` backend synthesizes a cycle count from the kernel tick counter (`stk::GetTicks()`) multiplied by the tick resolution, plus the remaining SysTick down-counter value.
- Precision is bounded by the SysTick reload value (one tick period), typically 1 ms. Sub-millisecond measurements within a single tick are accurate; measurements spanning tick boundaries accumulate the tick granularity as error.

---

### Tickless Idle

Tickless idle suppresses SysTick interrupts during idle periods, reducing power consumption. On Cortex-M3+, DWT `CYCCNT` is used to measure the elapsed time during the idle period for accurate timer rearm without drift accumulation.

| Define | Default | Description |
|--------|---------|-------------|
| `STK_TICKLESS_IDLE` | `0` | Set to `1` to enable tickless idle mode. |
| `STK_TICKLESS_TICKS_MAX` | `1000` | Maximum number of ticks the scheduler may skip in a single idle period. Must not exceed `100000`. |
| `STK_TICKLESS_USE_ARM_DWT` | `1` | When `1` and `__CORTEX_M > 1`: uses DWT `CYCCNT` to measure the actual elapsed time during tickless sleep and compensate for rearm overhead. Has no effect on Cortex-M0/M0+. Set to `0` to disable DWT use even on M3+ (not recommended). |

> `STK_TICKLESS_USE_ARM_DWT` has no effect on RISC-V targets.

---

### Privilege Modes

On Cortex-M3 and higher (where `CONTROL_nPRIV_Msk` is defined), STK supports per-task privilege levels. Each task stack carries an `ACCESS_PRIVILEGED` or `ACCESS_USER` flag that is applied to the `CONTROL` register on every context switch.

- **Privileged tasks** run with full access to all registers and peripherals.
- **Unprivileged tasks** are restricted by the MPU (if configured). Critical section entry/exit from unprivileged mode is performed via SVC to escalate privilege temporarily.
- **Forced context switch.** `IPlatform::ForceContextSwitch()` is called by the kernel from task context with `hw::CriticalSection` already held (it is how a sleeping, waiting or yielding task, or a task preempted by a task it woke, is switched out as soon as the critical section is left). A privileged caller pends PendSV directly (it has `PRIMASK`/`BASEPRI` set, an SVC would escalate to HardFault); an unprivileged caller goes through `SVC_FORCE_SWITCH`, which is not masked by `BASEPRI` and does not enter a critical section of its own.

On **Cortex-M0/M0+** there is no privilege separation — all tasks run in privileged mode regardless of the stack flag.

No user-facing define is required to enable this feature. It is automatically active when `CONTROL_nPRIV_Msk` is present in your CMSIS headers.

---

### Thread-Local Storage (TLS)

STK can give each task a private TLS pointer, accessed through `stk::hw::GetTls()` / `stk::hw::SetTls()`.

| Define | Default | Description |
|--------|---------|-------------|
| `STK_TLS` | `0` | Set to `1` to enable per-task TLS storage. |
| `STK_TLS_PREFER_REGISTER` | `0` | When `1` (together with `STK_TLS=1`), TLS is kept in register `r9` (the ARM EABI "platform register", AAPCS §5.2.2) instead of a memory slot. `GetTls()`/`SetTls()` become inline `MOV` instructions, and `r9` is saved/restored by PendSV on every context switch. |

```cpp
#define STK_TLS                  1
#define STK_TLS_PREFER_REGISTER  1
```

> **Requires `-ffixed-r9`** on every translation unit that contains task code (including any library code a task calls that touches `r9`) when `STK_TLS_PREFER_REGISTER` is enabled. Without this flag, the compiler treats `r9` as an ordinary callee-saved register — it may spill it to the stack, overwrite it with an intermediate value (e.g. during 64-bit arithmetic), and restore it in the function epilogue, silently corrupting the TLS pointer. If `-ffixed-r9` is unavailable or undesirable, leave `STK_TLS_PREFER_REGISTER` at `0`; STK falls back to a memory-based TLS slot with a small additional load/store per access.

---

### TrustZone (Cortex-M33 / ARMv8-M)

STK includes optional TrustZone-aware SVC handling for Cortex-M33 (ARMv8-M Mainline) and Cortex-M23 (ARMv8-M Baseline) targets.

| Define | Default | Description |
|--------|---------|-------------|
| `_STK_CORTEX_M_TRUSTZONE` | *(undefined / disabled)* | Define to enable TrustZone-aware SVC dispatch. When enabled, the SVC handler inspects `LR` bits to determine whether the call originated from Secure or Non-Secure state and reads the correct stack pointer (`MSP`/`PSP`/`MSP_NS`/`PSP_NS`) accordingly. Also grows the per-task stack frame by 4 words (`PSPLIM`, `PSPLIM_NS`, `PSP_NS`, `CONTROL_NS`) to preserve Non-Secure state across context switches. |
| `_STK_CORTEX_M_TRUSTZONE_NON_SECURE` | *(undefined)* | Define **only** when building the Non-Secure binary of a TrustZone project (i.e. compiled without `-mcmse`). STK validates this against `__ARM_FEATURE_CMSE` at compile time and raises a `#error` if the binary is accidentally compiled as Secure while this is set. |

```cpp
// In stk_config.h:
#define _STK_CORTEX_M_TRUSTZONE
```

> **Note:** the define carries a leading underscore (`_STK_CORTEX_M_TRUSTZONE`), matching the naming used by `_STK_ARCH_ARM_CORTEX_M`. It is checked with `#ifdef`, so any non-empty definition (or none at all) enables it — there is no `0`/`1` value to set.

> Only define `_STK_CORTEX_M_TRUSTZONE` if your application genuinely uses TrustZone with Secure/Non-Secure state transitions. Enabling it on a non-TrustZone project (or a project where all code runs in the Secure state) adds unnecessary SVC dispatch overhead and a larger per-task stack frame without benefit.

---

### Memory Protection (MPU)

STK includes optional MPU support for both the legacy ARMv7-M/PMSAv7 layout (Cortex-M3/M4/M7) and the ARMv8-M/PMSAv8 layout (Cortex-M23/M33), auto-selected from `STK_ARCH_ARMV8_M`. It covers static, boot-time regions (flash/RAM/peripheral/null-guard) as well as a per-task stack-guard region applied on every context switch.

| Define | Default | Description |
|--------|---------|-------------|
| `STK_MPU` | `0` | Set to `1` to enable MPU support. Requires an MPU to actually be present (`__MPU_PRESENT == 1` from CMSIS) — enabling it on a core without an MPU is a build-time `#error`. |
| `STK_MPU_STACK_GUARD` | `0` | Set to `1` to additionally enable a per-task stack-guard MPU region, reconfigured on every context switch from each task's `TaskMpu` state. Requires `STK_MPU=1` (a build-time `#error` otherwise). |
| `STK_MPU_TASK_REGIONS` | `2` | Number of hardware MPU region slots reserved per task (`stk::TaskMpu::NUM_REGIONS`), only consumed when `STK_MPU_STACK_GUARD=1`. Slot 0 is always the automatic stack guard; the remaining `STK_MPU_TASK_REGIONS - 1` slots are available to the application via `ITask::GetMpuRegions()`. **Supported values: `2`, `4`, `6`, `8`, `12`, or `16` only** — anything else is a build-time `#error`. A smaller value frees up more MPU regions for static/global use (see `STK_CORTEX_M_MPU_TASK_REGION_IDX` below) at the cost of fewer application-defined per-task regions. |
| `STK_CORTEX_M_MPU_REGIONS_MAX` | `8` | Number of MPU regions supported by the MPU peripheral. Override if your device has more or fewer than 8 regions. |
| `STK_CORTEX_M_MPU_TASK_REGION_IDX` | `STK_CORTEX_M_MPU_REGIONS_MAX - STK_MPU_TASK_REGIONS` | First MPU region index reserved for per-task regions (the stack guard and any per-task `GetMpuRegions()` entries occupy the last `STK_MPU_TASK_REGIONS` regions). Must not collide with your statically-configured regions. **Alignment constraint:** the context-switch burst write uses RBAR aliases that wrap within 4-region hardware blocks. For `STK_MPU_TASK_REGIONS <= 4`, the index must satisfy `(IDX % 4) <= (4 - STK_MPU_TASK_REGIONS)`. For `STK_MPU_TASK_REGIONS > 4` (`6`, `8`, `12`, `16`), the burst is split into consecutive 4-region blocks (plus a final 2-region block for `6`), so the base index must be block-aligned: `(IDX % 4) == 0`. Violating this is a build-time `static_assert` failure. |
| `STK_MPU_TASK_REGIONS_NS` | `STK_MPU_TASK_REGIONS` | TrustZone only: per-task region slots for the Non-Secure MPU bank. Same supported values (`2`, `4`, `6`, `8`, `12`, `16`). |
| `STK_CORTEX_M_MPU_TASK_REGION_IDX_NS` | `STK_CORTEX_M_MPU_REGIONS_MAX - STK_MPU_TASK_REGIONS_NS` | Non-Secure counterpart of `STK_CORTEX_M_MPU_TASK_REGION_IDX`, subject to the same alignment `static_assert`. |

The low-level region-programming functions (`ConfigureRegion`, `ConfigureStatic`, `ConfigureDynamic`, `ApplyRegion`, `DisableRegion`, `Enable`) live in `stk::hw::mpu` but are declared and defined entirely inside `stk_arch_arm-cortex-m.cpp` — **they are driver-internal and not exposed by any public header**, so application code cannot call them directly. Applications configure the MPU exclusively through the two hooks below; the driver translates both into these internal calls automatically:

| Hook | Scope | When applied |
|------|-------|--------------|
| `ITask::GetMpuRegions()` | Per-task, dynamic | Every context switch (`STK_MPU_STACK_GUARD=1` only) |
| `IPlatform::IEventOverrider::OnConfigureMpu()` | Global/static, per security state | Once, during platform `Initialize()` |

A task opts into a per-task region set by overriding `GetMpuRegions()` and returning a `const MpuRegionList *` — a view over an array of `MpuRegionConfig` entries (address, size, access permission, memory type, shareability, execute-never; array position implicitly maps to task-relative region index `i + 1`, i.e. the slots following the automatic stack guard in region 0). See the class docs in `stk_arch_arm-cortex-m.h` for a worked example, including the recommended shared-region layout below.

Three attribute macros place code/data in regions shared between privileged and unprivileged tasks:

| Macro | Section | Access |
|-------|---------|--------|
| `STK_MPU_SHARED_DATA_SECTION` | `.stk_mpu_shared_data` | Read/write for privileged and unprivileged tasks, execute-never. |
| `STK_MPU_SHARED_CODE_SECTION` | `.stk_mpu_shared_code` | Read-only + executable for privileged and unprivileged tasks (used for system entry points such as privilege-escalation trampolines). |
| `STK_MPU_SHARED_BSS_SECTION` | `.stk_mpu_shared_bss` | Same permissions as `STK_MPU_SHARED_DATA_SECTION`, but zero-initialized at boot instead of copied from flash — use for large scratch buffers that don't need a non-zero initializer, to avoid wasting flash on a stored image of zeros. |

> On ARMv8-M TrustZone builds, the Secure and Non-Secure MPU instances (`MPU`/`MPU_NS`) are configured independently. Register a second `IEventOverrider` for the Non-Secure side via `IPlatform::SetEventOverrider(overrider, /*non_secure=*/true)`; its `OnConfigureMpu()` must set `hw::mpu::MPU_CFG_NONSECURE_MPU` in `MpuConfig::mode` (an `STK_ASSERT` fires if it's registered against the wrong side). Internally, every low-level region-programming function above also takes a `non_secure` parameter to target the correct register alias (`MPU_NS`/`SCB_NS`); this is not exposed to application code.

> MPU configuration is not accessible from non-privileged, non-Secure contexts.

---

### Multi-Core (SMP)

STK allocates per-core kernel context instances indexed by core ID. On Cortex-M SMP targets the core ID is typically read from a dedicated hardware register rather than a CPU CSR.

| Define | Default | Description |
|--------|---------|-------------|
| `STK_ARCH_CPU_COUNT` | `1` | Number of physical CPU cores. Set to `2` for dual-core targets (RP2350, RP2040). |
| `STK_ARCH_GET_CPU_ID` | `(0)` | Expression that returns the calling core's ID (0-based). **Must be overridden for multi-core builds** — the default always returns 0. |

**Spin-lock backend selection** is automatic based on included headers:

| Platform | Spin-lock implementation |
|----------|--------------------------|
| Cortex-M3/M4/M7 (general) | GCC `__atomic_test_and_set` / `__atomic_clear` with `dmb ishst` barrier |
| RP2040 (`RP2040_H` defined) | SIO hardware spinlock 31 (`SIO->SPINLOCK31`) with DMB — required because M0+ has no LDREX/STREX |
| Cortex-M0/M0+ (single-core fallback) | PRIMASK-based critical section around test-and-set |

> **RP2040 note:** STK reserves SIO hardware spinlock 31 (`SIO->SPINLOCK31`) for its internal critical section. Do not use `SPINLOCK31` anywhere else in your application.

> On RP2350 with the ARM Cortex-M33 cores, the generic atomic spin-lock (GCC builtins) is used — no SIO spinlock is needed because M33 provides LDREX/STREX.

---

### Spinlock Deadlock Detection

`hw::CriticalSection` and `hw::SpinLock` are both backed by the same internal spin-lock primitive (`HW_SpinLockLock`/`HW_SpinLockUnlock`), regardless of which backend from the table above is active. Blocking acquisition (`HW_SpinLockLock`) retries in a tight loop with a `__stk_relax_cpu()` back-off hint between attempts, bounded by a real-time timeout rather than a fixed iteration count — so the timeout does not need re-tuning when optimization level, LTO, or core clock speed change.

| Define | Default | Description |
|--------|---------|-------------|
| `STK_SPINLOCK_TIMEOUT_US` | `5000000` (5 s) | Maximum wall-clock time, in microseconds, a blocking spin-lock acquisition will retry before concluding the lock owner exited without releasing it. On expiry, triggers `STK_KERNEL_PANIC(KERNEL_PANIC_SPINLOCK_DEADLOCK)`. |
| `STK_SPINLOCK_MIN_CYCLES_PER_ITER` | `4` | Conservative lower-bound estimate of CPU cycles consumed per retry-loop iteration (load, test-and-set, compare, branch, relax hint), used to convert `STK_SPINLOCK_TIMEOUT_US` into a retry-iteration budget. Deliberately underestimated so the derived budget guarantees at least `STK_SPINLOCK_TIMEOUT_US` of real wall-clock retrying before timing out. Increase if `__stk_relax_cpu()` expands to a multi-cycle sequence on your toolchain/core. |

The retry budget is computed once per core during `Initialize()` (`HW_InitSpinlockTimeout()`), from `STK_SPINLOCK_TIMEOUT_US` and the core clock frequency reported by `SystemCoreClock` / `SetCpuFrequency()`. Releasing a lock that the caller does not hold is also treated as an unrecoverable error and triggers `KERNEL_PANIC_SPINLOCK_DEADLOCK` immediately, without waiting for a timeout.

> This applies to every spin-lock backend (GCC atomic, RP2040 SIO hardware spinlock, and the Cortex-M0 PRIMASK fallback) since they all share the same blocking wrapper. It is a change from unbounded spinning: a critical section held too long, or a bug that acquires a lock without a matching release, now surfaces as a deterministic kernel panic instead of hanging silently.

---

### Stack Configuration

| Define | Default | Description |
|--------|---------|-------------|
| `STK_STACK_SIZE_MIN` | `64` (`96` with FPU, `__ARM_FP`) | Minimum stack size in `Word` elements. Enforced at stack allocation. The default covers the full hardware exception frame plus callee-saved registers and optional LR/FPU slots saved on a context switch. |
| `STK_STACK_MEMORY_ALIGN` | `4` (Cortex-M) | Required stack alignment in bytes. AAPCS requires 8-byte alignment on function calls; the stack base itself is aligned to 4 bytes by STK. |
| `STK_STACK_MEMORY_FILLER` | `0xDEADBEEF` (32-bit targets), `0xDEADBEEFDEADBEEF` (64-bit targets) | Sentinel value written to the entire stack at init for overflow detection and peak usage watermarking. |
| `STK_SLEEP_TRAP_STACK_SIZE` | `STK_STACK_SIZE_MIN` | Stack size for the idle/sleep trap task. Increase if `IEventOverrider::OnSleep()` uses significant stack depth. |

---

### Kernel Tuning

| Define | Default | Description |
|--------|---------|-------------|
| `STK_CS_NESTINGS_MAX` | `16` | Maximum allowable nesting depth for `hw::CriticalSection`. Exceeding this triggers `KERNEL_PANIC_CS_NESTING_OVERFLOW`. Can be overridden in `stk_config.h` based on Worst-Case Stack Usage (WCSU) analysis. |
| `STK_SEGGER_SYSVIEW` | `0` | Enable SEGGER SystemView trace integration. Automatically enables `STK_STACK_NEEDS_TASK_ID` and `STK_SYNC_DEBUG_NAMES`. When enabled, `Initialize()` calls `SEGGER_SYSVIEW_Init()` and the SysTick/PendSV handlers emit trace records. |
| `STK_SYSVIEW_TIMESTAMP_SYSTICK` | `1` on Cortex-M0/M0+/M1/M23, else `0` | With `STK_SEGGER_SYSVIEW=1`: provide `SEGGER_SYSVIEW_X_GetTimestamp()` from SysTick. SystemView reads the DWT `CYCCNT` register directly on the other cores (the driver starts the counter when `STK_SEGGER_SYSVIEW=1`, also with `STK_TICKLESS_USE_ARM_DWT=0`) but needs this function on cores without DWT. The function is weak, the application can define its own. The SysTick timestamps are not corrected for tickless idle (`STK_TICKLESS_IDLE`). Set to `0` if the application provides the function and the weak one must not be built. |
| `STK_SYNC_DEBUG_NAMES` | `0` | Attach string names to synchronization primitives for trace tools. Automatically forced to `1` when `STK_SEGGER_SYSVIEW=1`. |
| `STK_STACK_NEEDS_TASK_ID` | `0`* | Adds a `tid` field to the `Stack` descriptor so trace/fault tooling can identify which task a context switch or fault belongs to. *Automatically forced to `1` whenever `STK_SEGGER_SYSVIEW=1` or `STK_MPU_STACK_GUARD=1` — don't define this manually, enable one of those instead. |

---

### Fault Handling

STK can optionally trap the `MemManage` and `HardFault` exceptions itself and hand a captured `FaultContext` to your application instead of leaving the default CMSIS weak handler (typically an infinite loop) in place.

| Define | Default | Description |
|--------|---------|-------------|
| `STK_USE_MEMMANAGE_HANDLER` | `0` | Set to `1` to have STK provide `STK_MEMMANAGE_HANDLER`. Not processed by STK by default. |
| `STK_MEMMANAGE_HANDLER` | `MemManage_Handler` | Symbol name STK defines when `STK_USE_MEMMANAGE_HANDLER=1`. Override if your vector table expects a different name. |
| `STK_USE_HARDFAULT_HANDLER` | `0` | Set to `1` to have STK provide `STK_HARDFAULT_HANDLER`. Not processed by STK by default. |
| `STK_HARDFAULT_HANDLER` | `HardFault_Handler` | Symbol name STK defines when `STK_USE_HARDFAULT_HANDLER=1`. Override if your vector table expects a different name. |

When either handler fires and an `IEventOverrider` is registered (via `SetEventOverrider()`), STK builds a `FaultContext` and calls `IEventOverrider::OnException()` with the exception kind, the active task's ID (when `STK_STACK_NEEDS_TASK_ID` is enabled — this is set automatically when `STK_MPU_STACK_GUARD=1`), and a pointer to the context. `FaultContext` captures:

- The 8-word hardware exception frame (`R0`–`R3`, `R12`, `LR`, `PC`, `xPSR`)
- `EXC_RETURN` and the current `CONTROL` register
- On ARMv7-M/ARMv8-M only: `CFSR`, `HFSR`, `AFSR`, and `MMFAR`/`BFAR` together with their valid-bit flags (ARMv6-M has none of these registers, so they read back as zero/invalid)
- When `STK_MPU=1`: a full snapshot of `MPU->CTRL` (plus `MAIR0`/`MAIR1` on ARMv8-M) and every configured region's `RBAR`/`RASR` (or `RBAR`/`RLAR` on ARMv8-M)

If `OnException()` returns `false` (or no overrider is registered), STK breaks into the debugger (if attached) and then issues `NVIC_SystemReset()` — there is no return path from a trapped fault.

`PlatformArmCortexM::ProcessHardFault()` is also available as a public API entry point for application code that wants to trigger the same fault-reporting path outside of the two hardware handlers above.

> Enabling these handlers only replaces the fault ISR — it does not by itself recover execution. Use `OnException()` for logging, persisting a crash record, or a controlled shutdown before the reset.

---

### STM32 HAL Integration

When STM32 HAL is used (`HAL_MODULE_ENABLED` is defined), STK automatically integrates with the HAL tick mechanism:

- In **normal mode**: `HAL_IncTick()` is called from inside `STK_SYSTICK_HANDLER` so that HAL timing functions (`HAL_Delay`, `HAL_GetTick`) continue to work correctly.
- In **tickless mode**: `uwTick` is incremented by `sleep_ticks * tick_resolution` each time the scheduler wakes, preserving HAL tick accuracy across variable-length idle periods.
- The STM32 HAL initializes SysTick during `HAL_Init()`. STK detects this and guards the SysTick handler with a `m_started` check to avoid a crash on NULL handler before STK's `Start()` is called.

No additional defines are needed — the integration activates automatically when `HAL_MODULE_ENABLED` is present.

> **Important:** Call `SystemCoreClockUpdate()` after `SystemClock_Config()` and before `PlatformArmCortexM::Initialize()`. STM32 HAL's `HAL_Init()` configures SysTick at the default HSI frequency; your clock init changes the frequency without automatically updating `SystemCoreClock`.

---

## Platform Examples

### RP2350 (Raspberry Pi Pico 2, Cortex-M33)

The RP2350 contains two Cortex-M33 cores alongside two RISC-V Hazard3 cores. This example targets the M33 cores.

Ready-to-use project examples are available in:
```
build/example/project/eclipse/rpi
```

RP2350 Cortex-M33 characteristics relevant to STK:
- Core ID is read from the SIO peripheral (`SIO_BASE + SIO_CPUID_OFFSET`), equivalent to pico-sdk `get_core_num()`
- ISR handler names are defined in `crt0.S` of pico-sdk
- No SIO hardware spinlock is needed — M33 has LDREX/STREX for atomic operations
- Core 1 is started separately via `multicore_launch_core1()`
- `SystemCoreClock` is updated by pico-sdk during board init

**`stk_config.h` for RP2350 Cortex-M33 (single-core):**
```cpp
#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

#include <RP2350.h>
#include <pico.h>

// Select ARM Cortex-M port (M33 cores of RP2350)
#define _STK_ARCH_ARM_CORTEX_M

// ISR handler names from pico-sdk crt0.S
#define STK_SYSTICK_HANDLER  isr_systick
#define STK_PENDSV_HANDLER   isr_pendsv
#define STK_SVC_HANDLER      isr_svcall

#endif /* STK_CONFIG_H_ */
```

**`stk_config.h` for RP2350 Cortex-M33 (dual-core):**
```cpp
#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

#include <RP2350.h>
#include <pico.h>

// Select ARM Cortex-M port (M33 cores of RP2350)
#define _STK_ARCH_ARM_CORTEX_M

// Enable both cores
#define STK_ARCH_CPU_COUNT    2
#define STK_ARCH_GET_CPU_ID() (*(uint32_t *)(SIO_BASE + SIO_CPUID_OFFSET)) // equivalent to get_core_num()

// ISR handler names from pico-sdk crt0.S
#define STK_SYSTICK_HANDLER  isr_systick
#define STK_PENDSV_HANDLER   isr_pendsv
#define STK_SVC_HANDLER      isr_svcall

#endif /* STK_CONFIG_H_ */
```

---

### RP2040 (Raspberry Pi Pico, dual-core M0+)

The RP2040 has two Cortex-M0+ cores. Because M0+ has no LDREX/STREX, STK uses SIO hardware spinlock 31 for inter-core mutual exclusion when `RP2040_H` is detected.

```cpp
#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

#include <RP2040.h>
#include <pico.h>

// Select ARM Cortex-M port (M0+ cores of RP2040)
#define _STK_ARCH_ARM_CORTEX_M

// Enable both cores
#define STK_ARCH_CPU_COUNT    2
#define STK_ARCH_GET_CPU_ID() (*(uint32_t *)(SIO_BASE + SIO_CPUID_OFFSET))

// ISR handler names from pico-sdk crt0.S
#define STK_SYSTICK_HANDLER  isr_systick
#define STK_PENDSV_HANDLER   isr_pendsv
#define STK_SVC_HANDLER      isr_svcall

#endif /* STK_CONFIG_H_ */
```

> Do **not** use `SIO->SPINLOCK31` anywhere else in your application — STK reserves it for its inter-core critical section.

---

### STM32 (any series)

```cpp
#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

#include "stm32xx_hal.h"  // provides __CORTEX_M, SystemCoreClock, HAL_MODULE_ENABLED

// Select ARM Cortex-M port
#define _STK_ARCH_ARM_CORTEX_M

// Default ISR names (SysTick_Handler, PendSV_Handler, SVC_Handler) match
// STM32 HAL's vector table — no overrides needed.

// Optional: enable tickless idle with DWT drift correction (M3/M4/M7 only)
// #define STK_TICKLESS_IDLE            1
// #define STK_TICKLESS_USE_ARM_DWT     1

#endif /* STK_CONFIG_H_ */
```

Initialization order for STM32 HAL projects:
```cpp
HAL_Init();             // init HAL, sets SysTick at default HSI frequency
SystemClock_Config();   // configure PLL
SystemCoreClockUpdate();// update SystemCoreClock to match new PLL — required before STK init
kernel.Initialize(...); // safe to initialize STK now
kernel.Start();
```

> If `SysTick_Handler`, `PendSV_Handler`, or `SVC_Handler` appear in your `stm32xx_it.c` from CubeMX, remove them — STK provides its own definitions.

---

### Generic Cortex-M bare-metal

Minimal config for any Cortex-M target with a CMSIS device header:

```cpp
#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

#include <your_device_cmsis.h>  // must define __CORTEX_M and SystemCoreClock

// Select ARM Cortex-M port
#define _STK_ARCH_ARM_CORTEX_M

#endif /* STK_CONFIG_H_ */
```

---

## Frequently Asked Questions

**Scheduler tick period is wrong / all timeouts are proportionally off**

`SystemCoreClock` was not updated before `Initialize()`. The SysTick period is calculated from `SystemCoreClock` at init time. Call `SystemCoreClockUpdate()` (or set `SystemCoreClock` manually) after your PLL configuration and before `PlatformArmCortexM::Initialize()`.

**Hard fault immediately on `Start()` or first context switch**

Check that `STK_PENDSV_HANDLER` is set to the lowest possible interrupt priority. STK sets this automatically via NVIC during `Initialize()`. If something else raises PendSV priority or if the symbol name is wrong and a different handler fires instead, a priority inversion hard fault will occur.

**Linker error: multiple definition of `SysTick_Handler` (or `PendSV_Handler`, `SVC_Handler`)**

Your project (e.g. STM32 CubeMX-generated `stm32xx_it.c`) already defines one of these. Remove the duplicate from your project — STK owns these handlers. Alternatively rename them in both places using the `STK_SYSTICK_HANDLER` / `STK_PENDSV_HANDLER` / `STK_SVC_HANDLER` defines.

**`HiResClock::GetCycles()` stops incrementing or wraps unexpectedly**

On M3+ the DWT `CYCCNT` is a 32-bit register that wraps every 2³² cycles (~28 seconds at 150 MHz). STK maintains a 64-bit accumulator but only updates it when `GetCycles()` is called. If more than one wrap period elapses between calls, wraps will be missed and the result will be incorrect. Ensure `GetCycles()` is called at least once every ~28 seconds (at 150 MHz; proportionally longer at lower frequencies).

**`GetTimeUs()` returns wrong values**

`SystemCoreClock` is incorrect. Both `HiResClockDWT` and `HiResClockM0` use `SystemCoreClock` as their frequency source. Verify it matches the actual running CPU frequency.

**On RP2040 dual-core: deadlock or crash in critical section**

Something else in your application is also using `SIO->SPINLOCK31`. STK reserves this spinlock for inter-core critical section exclusion. Use a different SIO spinlock (0–30) for application purposes.

**Kernel panics with `KERNEL_PANIC_SPINLOCK_DEADLOCK`**

Either a spin-lock (`hw::SpinLock` or the internal lock behind `hw::CriticalSection`) was held longer than `STK_SPINLOCK_TIMEOUT_US` (default 5 s) without being released — typically a task that panicked, got stuck, or was killed while holding the lock — or `Unlock()`/`Exit()` was called on a lock the caller never acquired. Check for a missing `Unlock()` on an error path, or a `ScopedLock` that was bypassed. If long critical sections are expected by design (e.g. very slow peripheral access under lock), increase `STK_SPINLOCK_TIMEOUT_US` rather than disabling the check — see [Spinlock Deadlock Detection](#spinlock-deadlock-detection).

**Build error: `static_assert` on `STK_CORTEX_M_MPU_TASK_REGION_IDX` alignment**

The MPU per-task region burst-copy uses RBAR aliases that wrap within 4-region hardware blocks, which constrains where the task-region window may start. For `STK_MPU_TASK_REGIONS <= 4`, `STK_CORTEX_M_MPU_TASK_REGION_IDX % 4` must be `<= 4 - STK_MPU_TASK_REGIONS`; for `STK_MPU_TASK_REGIONS > 4` (6, 8, 12 or 16) the index must be block-aligned (`% 4 == 0`). Adjust your static/global region allocation so the task-region window lands on a valid boundary, or override `STK_CORTEX_M_MPU_TASK_REGION_IDX` explicitly.

**On Cortex-M0: `HiResClock::GetTimeUs()` is jittery**

Expected — the M0 backend combines the OS tick counter with the SysTick down-counter. Within a single tick the value is smooth; at tick boundaries there is a step of exactly one tick resolution. For finer resolution on M0 consider decreasing the tick period (increasing the tick frequency) at the cost of higher ISR overhead.

**SVC handler crashes when called from unprivileged thread mode**

Ensure `STK_SVC_HANDLER` has higher priority than `STK_PENDSV_HANDLER` (SVC must be able to pre-empt PendSV). STK configures this automatically. Do not manually lower SVC priority below PendSV.

**Stack overflow or memory corruption on first context switch**

On Cortex-M the minimum stack (`STK_STACK_SIZE_MIN = 64`, `96` with FPU) covers the hardware exception frame plus callee-saved registers and optional EXC_RETURN / FPU slots. If your task stack is smaller than this, the first context switch will corrupt adjacent memory silently. Always allocate task stacks larger than `STK_STACK_SIZE_MIN`.

**Build error: "MPU is not present on this platform, STK_MPU feature is not supported!"**

`STK_MPU` (or `STK_MPU_STACK_GUARD`) is defined as `1` but CMSIS reports `__MPU_PRESENT == 0` (or the macro is missing) for your device header. Confirm your target actually has an MPU and that the correct CMSIS device header is included before `stk_config.h` takes effect.

**Build error: "Enable MPU support (STK_MPU=1) to use per-task MPU feature (STK_MPU_STACK_GUARD=1)!"**

`STK_MPU_STACK_GUARD` requires `STK_MPU` to also be `1` — the stack guard is implemented on top of the general MPU API. Set both, or disable the stack guard.

**MemManage/HardFault still falls into the default infinite-loop handler**

`STK_USE_MEMMANAGE_HANDLER` / `STK_USE_HARDFAULT_HANDLER` default to `0` — STK does not touch these vectors unless explicitly enabled. Set the relevant define to `1`, and if your SDK's vector table expects a different symbol name, override `STK_MEMMANAGE_HANDLER` / `STK_HARDFAULT_HANDLER` accordingly. Register an `IEventOverrider` and implement `OnException()` to receive the `FaultContext` before the automatic `NVIC_SystemReset()`.

**Corrupted or wrong TLS value on task switch after enabling `STK_TLS_PREFER_REGISTER`**

Some translation unit containing task code (or a library it calls) was compiled without `-ffixed-r9`, so the compiler reused `r9` as a normal scratch/callee-saved register. Add `-ffixed-r9` to the build flags of every such translation unit, or disable `STK_TLS_PREFER_REGISTER` and use the memory-based TLS fallback instead.

**Old `stk_config.h` defines `STK_CORTEX_M_TRUSTZONE` but TrustZone dispatch doesn't activate**

The define was renamed to `_STK_CORTEX_M_TRUSTZONE` (leading underscore, matching `_STK_ARCH_ARM_CORTEX_M`). Update `stk_config.h` to use the new name.
