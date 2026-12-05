# STK ARM Architecture Ports: Cortex-M and Cortex-R

**SuperTinyKernel RTOS** — Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.

This document describes how the two ARM ports of STK relate to each other: the Cortex-M port (`stk_arch_arm-cortex-m.cpp`) and the Cortex-R port (`stk_arch_arm-cortex-r.cpp`, `stk_arch_arm-cortex-r.h`, `stk_arch_arm-cortex-r-bsp.h`). Use it to pick a port, to find the equivalent of a Cortex-M mechanism in the Cortex-R driver (and back), and to know what an application has to provide for each.

It is a comparison, not a configuration reference. Configuration defines, platform examples and FAQ are in the README of each port:

- Cortex-M: the README of the Cortex-M port (`stk\src\arch\arm\cortex-m`)
- Cortex-R: `stk-arm-cortex-r\deps\target\arm-r\README.md` (integration requirements, linker script, BSP building blocks)

---

## Table of Contents

- [Which Port Applies](#which-port-applies)
- [Concept Map](#concept-map)
  - [Scheduling and Interrupts](#scheduling-and-interrupts)
  - [Task Context](#task-context)
  - [Critical Sections and Privilege](#critical-sections-and-privilege)
  - [Time](#time)
  - [Memory Protection](#memory-protection)
  - [Faults](#faults)
  - [Synchronization and Multi-Core](#synchronization-and-multi-core)
- [What the Application Provides](#what-the-application-provides)
- [Behavioral Differences to Keep in Mind](#behavioral-differences-to-keep-in-mind)
- [Source Map](#source-map)
- [Licensing](#licensing)

---

## Which Port Applies

| | Cortex-M port | Cortex-R port |
|---|---|---|
| Enable define | `_STK_ARCH_ARM_CORTEX_M` | `_STK_ARCH_ARM_CORTEX_R` |
| Architectures | ARMv6-M, ARMv7-M, ARMv8-M Baseline / Mainline, ARMv8.1-M | ARMv8-R AArch32 (Cortex-R52, primary target), ARMv7-R (Cortex-R5 and compatible) |
| Not supported | — | AArch64 (Cortex-R82 and other 64-bit targets) |
| Core detection | `__CORTEX_M` from the CMSIS device header | `__ARM_ARCH_7R__` / `__ARM_ARCH_8R__` compiler macros (`STK_ARCH_ARMV7_R`, `STK_ARCH_ARMV8_R`) |
| Compilers | GCC, Clang, IAR | GCC and Clang compatible only |
| Cores per kernel | single or multi-core (`STK_ARCH_CPU_COUNT`, `STK_ARCH_GET_CPU_ID`) | single core in the current port (hooks already carry a `core_id`) |

---

## Concept Map

Every mechanism of the Cortex-M driver has a counterpart in the Cortex-R driver, but not always a one-to-one one: Cortex-R has no NVIC, no PendSV, no SysTick, no hardware exception frame and no BASEPRI. The driver replaces them with software, plus a small board support layer.

### Scheduling and Interrupts

| Concept | Cortex-M | Cortex-R |
|---|---|---|
| Context switch trigger | PendSV exception at the lowest priority (`STK_PENDSV_HANDLER`), pended by `HW_ScheduleContextSwitch()` | A switch request (`StkCortexRSwitch`) is recorded and performed by the exit path of the outermost IRQ/SVC handler (`Context::ConsumeSwitch()`). From task context the request is made visible by pending a software interrupt: `StkBsp_SwitchIrqPend()` |
| Context switch code | `STK_PENDSV_HANDLER` (naked), `OnTaskStart()` for a restore without a save | `STK_ASM_EXCEPTION_BODY`, shared by the SVC and IRQ handlers |
| Exception entry | One vector per exception, priorities set with `NVIC_SetPriority()` | One `IRQ` vector (`STK_IRQ_HANDLER`): the driver acknowledges the interrupt (`StkBsp_IrqAcknowledge()`), dispatches it, signals the end (`StkBsp_IrqEnd()`) |
| Application interrupts | Own vectors, standard CMSIS handlers | `StkBsp_IrqDispatch(core_id, irq)`, called in Supervisor mode with IRQ masked; a handler may re-enable IRQ to nest |
| SVC | `STK_SVC_HANDLER`, command read from the halfword before the stacked PC | `STK_SVC_HANDLER`, command read before the return address (Thumb or ARM encoding); extra commands `SVC_SUSPEND`, `SVC_RESUME` |
| Handler name defines | `STK_SYSTICK_HANDLER`, `STK_PENDSV_HANDLER`, `STK_SVC_HANDLER` | `STK_SVC_HANDLER`, `STK_IRQ_HANDLER` (no tick or switch handler: both are interrupts of the board) |
| Interrupt priorities | PendSV and SysTick lowest, SVCall at `STK_CORTEX_M_SVCALL_ISR_PRIORITY` | Not used by the driver. `StkBsp_Initialize()` enables the tick and switch interrupts at the lowest priority the application uses |
| ISR detection (`hw::IsInsideISR()`) | `IPSR` (handler mode) | CPU mode plus an interrupt nesting counter (System mode can be used by a nested interrupt handler) |

### Task Context

| Concept | Cortex-M | Cortex-R |
|---|---|---|
| Hardware exception frame | r0-r3, r12, LR, PC, xPSR stacked by the CPU | None: `SRS` stores PC and CPSR, the handler pushes the registers (`SvcFrame`) |
| Saved task frame | Software: r4-r11 and LR (EXC_RETURN) on ARMv7-M+; `PrivilegeFrame` (CONTROL); `TrustZoneFrame` (ARMv8-M with TrustZone) | Software, complete: r0-r12, LR, PC, CPSR (`TaskFrame`) |
| Where program status lives | xPSR in the hardware frame; CONTROL in `PrivilegeFrame` | CPSR in `TaskFrame`: mode, Thumb state and the IRQ mask of the task |
| FPU state | Lazy stacking by hardware; PendSV saves s16-s31 only if the task used the FPU | Saved and restored on every switch: FPSCR and d0-d15 (d0-d31 with `STK_CORTEX_R_FPU_D32`) |
| Stack pointers | MSP for handlers, PSP for tasks | Supervisor-mode stack for handlers, `SP_usr` (shared by User and System modes) for tasks |
| Exit of the scheduler | `SaveJmp` / `RestoreJmp`; returns with `CONTROL = 0` (MSP) | `SaveJmp` / `RestoreJmp` in System mode; also saves FPSCR and d8-d15 |

### Critical Sections and Privilege

| Concept | Cortex-M | Cortex-R |
|---|---|---|
| Unprivileged level | `CONTROL.nPRIV = 1` in thread mode | User mode |
| Privileged level | `CONTROL.nPRIV = 0`, handler mode | System mode (tasks), any other mode (handlers) |
| Critical section, privileged code | `PRIMASK` (`HW_CriticalSectionStart/End`) | `CPSR.I` (`HW_CriticalSectionStart/End`) |
| Critical section, unprivileged task | `SVC_ENTER_CRITICAL`: the handler sets `BASEPRI` to `STK_CORTEX_M_BASEPRI_CS`, which masks every configurable interrupt except SVCall | `SVC_ENTER_CRITICAL`: the handler sets `CPSR.I` in the saved status of the task, so it resumes with IRQ masked (there is no `BASEPRI`) |
| Privilege boost (`STK_MPU`) | `SVC_BOOST_PRIV` clears `CONTROL.nPRIV` | `SVC_BOOST_PRIV` rewrites the saved mode to System |
| Boost check | Return address inside the shared code window | Same |
| Order of `ScopedPrivilegeBoost` and `ScopedHwIrqLock` | Boost first, lock second: SVC can not activate with `PRIMASK = 1` | Boost first, lock second: `CPSR.I` can not be restored in User mode |
| Kernel service for unprivileged tasks | `KernelServiceSvcProxy`; `Suspend()` and `Resume()` not allowed | Same |

### Time

| Concept | Cortex-M | Cortex-R |
|---|---|---|
| Tick source | SysTick (24-bit down-counter, `LOAD` reload value) | Board timer through `StkBsp_TimerCount()`, `StkBsp_TimerFrequencyHz()`, `StkBsp_TimerSetDeadline()`, `StkBsp_TimerStop()`, `StkBsp_TickIrqId()`: an absolute 64-bit deadline that advances by one period per tick, so it does not drift |
| Core clock | `SystemCoreClock` (CMSIS), or `PlatformArmCortexM::SetCpuFrequency()` | `StkBsp_GetCoreClockHz()`, or `PlatformArmCortexR::SetCpuFrequency()` |
| High-resolution clock (`hw::HiResClock`) | DWT `CYCCNT` on Cortex-M3+, SysTick based on Cortex-M0/M0+/M23 | PMU cycle counter `PMCCNTR` (32-bit, readable from User mode once enabled) |
| Tickless idle | `Context::ReloadTickPeriod()`: SysTick `LOAD` is 24-bit, so the period is clamped; the reload overhead is compensated with DWT | The deadline advances by several periods; the range is that of the board timer |
| Early timer interrupt | Not applicable | Allowed: the driver re-arms the same deadline |
| Tickless from unprivileged code | `Suspend()` / `Resume()` of the service proxy are not allowed | Same for the service proxy; `PlatformArmCortexR::Suspend()` / `Resume()` use `SVC_SUSPEND` / `SVC_RESUME` for unprivileged callers |

### Memory Protection

| Concept | Cortex-M | Cortex-R |
|---|---|---|
| MPU flavour | PMSAv7-M, PMSAv8-M; `MPU_NS` with TrustZone | PMSAv7-R (`DRBAR` / `DRSR` / `DRACR`, region selected with `RGNR`), PMSAv8-R (`PRBAR` / `PRLAR`, region selected with `PRSELR`) |
| Availability | Auto-detected, `__MPU_PRESENT` | Checked at run time against `MPUIR`; the driver addresses up to `STK_CORTEX_R_MPU_REGIONS_MAX` (default 16) regions |
| Region index of per-task regions | `STK_CORTEX_M_MPU_TASK_REGION_IDX`, alignment rules for the burst write | `STK_CORTEX_R_MPU_TASK_REGION_IDX`; no alignment rule |
| Context switch write | Burst write through `RBAR_A1..A3` aliases | One region at a time |
| Region size | PMSAv8: base and limit on the granule of the architecture; PMSAv7: power of two, naturally aligned | PMSAv8-R: multiples of 64 bytes; PMSAv7-R: power of two of at least 32 bytes, naturally aligned |
| Background map for privileged code | `MPU_CFG_PRIVILEGED_BG_MEM` (`PRIVDEFENA`) | `MPU_CFG_PRIVILEGED_BG_MEM` (`SCTLR.BR`) |
| Faults while handling an exception | `MPU_CFG_IN_FAULTS` (`HFNMIENA`) | Not used |
| Shared code window | `__stk_mpu_shared_code_start/end` (linker script) | Same |
| Kernel stack reachability | n/a | The Supervisor stack is used by the handlers while the MPU configuration is that of a task: it must be accessible regardless of the active task's regions |

### Faults

| Concept | Cortex-M | Cortex-R |
|---|---|---|
| Handlers | MemManage, HardFault: `STK_USE_MEMMANAGE_HANDLER`, `STK_USE_HARDFAULT_HANDLER` | Undefined Instruction, Prefetch Abort, Data Abort: `STK_USE_FAULT_HANDLERS` (default `0`, the application owns these vectors) |
| Report | `IEventOverrider::OnException()` with a `FaultContext` (stacked registers, `CFSR`, `HFSR`, `MMFAR`, `BFAR`, MPU snapshot) | `IEventOverrider::OnException()` with a `FaultContext` (registers of the faulting mode, `DFSR` / `DFAR` / `IFSR` / `IFAR`, MPU snapshot) |
| Not handled | Break in the debugger, then `NVIC_SystemReset()` | `KERNEL_PANIC_CPU_EXCEPTION` |
| Handled | Handler returns | The faulting instruction is retried |

### Synchronization and Multi-Core

| Concept | Cortex-M | Cortex-R |
|---|---|---|
| Spin-lock | GCC atomics (`LDREX` / `STREX`) with `dmb ishst`; RP2040 SIO spinlock 31; `PRIMASK` fallback on Cortex-M0/M0+ | GCC atomics (`LDREX` / `STREX`) with `dmb ishst` |
| Global critical section lock | Taken by the outermost entry on multi-core builds | Not needed on a single core: the IRQ mask is the whole protection (the multi-core branch of `ScopedDriverLock` exists, the port itself is single-core) |
| Core id | `STK_ARCH_GET_CPU_ID()` (CMSIS or SoC register) | `STK_ARCH_GET_CPU_ID()`, passed to every BSP hook as `core_id` |

---

## What the Application Provides

| | Cortex-M | Cortex-R |
|---|---|---|
| Device header | CMSIS device header (`__CORTEX_M`, `SysTick`, `SCB`, optionally `DWT`, `MPU`) | None required |
| Core clock | `SystemCoreClock` set before `Initialize()` | `StkBsp_GetCoreClockHz()` |
| Interrupt controller | NVIC (part of the core) | GIC through the BSP hooks; ready-to-use `stk_bsp_arm_gicv2.h`, `stk_bsp_arm_gicv3.h` in `deps/target/arm-r/src/bsp` |
| Tick timer | SysTick (part of the core) | ARM Generic Timer or another board timer through the BSP hooks; ready-to-use `stk_bsp_arm_generic_timer.h` |
| Hooks to implement | none | `StkBsp_Initialize`, `StkBsp_GetCoreClockHz`, `StkBsp_IrqAcknowledge`, `StkBsp_IrqEnd`, `StkBsp_SwitchIrqId`, `StkBsp_SwitchIrqPend`, `StkBsp_TickIrqId`, `StkBsp_TimerCount`, `StkBsp_TimerFrequencyHz`, `StkBsp_TimerSetDeadline`, `StkBsp_TimerStop`; `StkBsp_IrqDispatch` has a weak default that panics |
| Vector table | Entries named after `STK_SYSTICK_HANDLER`, `STK_PENDSV_HANDLER`, `STK_SVC_HANDLER` | Entries named after `STK_SVC_HANDLER`, `STK_IRQ_HANDLER` (and the abort handlers when `STK_USE_FAULT_HANDLERS` is set) |
| Start mode | Thread mode | System mode (asserted by `Start()`) |

Hook contracts (calling context, parameters, ordering) are documented in `stk_arch_arm-cortex-r-bsp.h`.

---

## Behavioral Differences to Keep in Mind

1. **A context switch from task code needs interrupts.** On Cortex-M PendSV fires as soon as the switch is pended and nothing else of higher priority is running. On Cortex-R the switch is performed by the exit path of an IRQ or SVC handler: from task context it requires the software interrupt to be taken, so it happens when IRQ is unmasked.
2. **A switch is postponed inside a critical section.** On Cortex-R the exit path does not switch a task which has IRQ masked in its saved status; the software interrupt is pended again and fires when the task leaves the section. On Cortex-M PendSV is simply masked by `PRIMASK` / `BASEPRI` until the section ends.
3. **The whole FPU context is switched on Cortex-R.** There is no lazy stacking: the stack of every task has room for the FPU registers (`STK_CORTEX_R_FRAME_WORDS`), and `STK_CORTEX_R_FPU_D32` selects 16 or 32 double-word registers.
4. **Unprivileged critical sections mask more on Cortex-R.** On Cortex-M the section lets SVCall and the interrupts above `BASEPRI` through; on Cortex-R it masks all IRQ.
5. **The tick is as accurate as the board timer.** Cortex-R uses an absolute deadline of a free running counter, so the tick does not accumulate error; the board timer must provide a free running, monotonically increasing 64-bit count, may raise the interrupt early (the driver re-arms the same deadline) and must raise it promptly if the deadline is already in the past.
6. **`SaveJmp` / `RestoreJmp` differ.** The Cortex-R pair must run in the same CPU mode (System), and it also restores FPSCR and the callee-saved FPU registers. The Cortex-M driver restores `CONTROL` through the exit trap and relies on the ABI for d8-d15.
7. **Unhandled faults end differently.** Cortex-M resets the device, Cortex-R panics (`KERNEL_PANIC_CPU_EXCEPTION`).

---

## Source Map

| Role | Cortex-M | Cortex-R |
|---|---|---|
| Driver | `stk_arch_arm-cortex-m.cpp` | `stk_arch_arm-cortex-r.cpp` |
| Header | `cortex-m/stk_arch_arm-cortex-m-asm.h` (assembler helpers) | `stk_arch_arm-cortex-r.h` |
| Board support | none | `stk_arch_arm-cortex-r-bsp.h` (hooks), `deps/target/arm-r/src/bsp/*` (GIC, Generic Timer) |
| Port README | README of `stk\src\arch\arm\cortex-m` | `deps/target/arm-r/README.md` |
| Frame structures | `TaskFrame`, `TrustZoneFrame`, `PrivilegeFrame`, `JmpFrame` | `TaskFrame`, `SvcFrame`, `JmpFrame` |
| Handlers (C part) | `StkSVCHandlerMain`, `StkExceptionHandlerMain` | `StkCortexR_SvcHandlerMain`, `StkCortexR_IrqHandlerMain`, `StkCortexR_FaultHandlerMain` |
| MPU namespace | `hw_int::pmsa` (PMSAv7-M / v8-M) | `hw_int::pmsa` (PMSAv7-R / v8-R) |

---

## Licensing

The Cortex-M driver is covered by the MIT License of the repository. The source files of the Cortex-R driver (`stk_arch_arm-cortex-r.cpp`, `stk_arch_arm-cortex-r.h`, `stk_arch_arm-cortex-r-bsp.h`) carry a separate commercial license notice in their headers: check the file headers and contact `stk@neutroncode.com` for licensing terms before using the Cortex-R port.
