# STK ARM Architecture Ports: Cortex-M, Cortex-R and Cortex-A

**SuperTinyKernel RTOS** — Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.

This document describes how the three ARM ports of STK relate to each other: the Cortex-M port (`stk_arch_arm-cortex-m.cpp`), the Cortex-R port (`stk_arch_arm-cortex-r.cpp`, `stk_arch_arm-cortex-r.h`, `stk_arch_arm-cortex-r-bsp.h`) and the Cortex-A port (`stk_arch_arm-cortex-a.cpp`, `stk_arch_arm-cortex-a.h`, `stk_arch_arm-cortex-a-bsp.h`). Use it to pick a port, to find the equivalent of a Cortex-M mechanism in the Cortex-R or Cortex-A driver (and back), and to know what an application has to provide for each.

It is a comparison, not a configuration reference. Configuration defines, platform examples and FAQ are in the README of each port:

- Cortex-M: the README of the Cortex-M port (`stk\src\arch\arm\cortex-m`)
- Cortex-R: `stk-arm-cortex-r\deps\target\arm-r\README.md` (integration requirements, linker script, BSP building blocks)
- Cortex-A: `stk-arm-cortex-a\deps\target\arm-a\README.md` (integration requirements, linker script, BSP building blocks)

The Cortex-R and Cortex-A drivers share their structure and board support hooks: where a Cortex-A cell reads "Same as Cortex-R" the mechanism is identical, with `STK_CORTEX_A_*` / `StkCortexA_*` names in place of `STK_CORTEX_R_*` / `StkCortexR_*`.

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
- [Tracing (SEGGER SystemView)](#tracing-segger-systemview)
  - [Synchronization and Multi-Core](#synchronization-and-multi-core)
- [What the Application Provides](#what-the-application-provides)
- [Behavioral Differences to Keep in Mind](#behavioral-differences-to-keep-in-mind)
- [Source Map](#source-map)
- [Licensing](#licensing)

---

## Which Port Applies

| | Cortex-M port | Cortex-R port | Cortex-A port |
|---|---|---|---|
| Enable define | `_STK_ARCH_ARM_CORTEX_M` | `_STK_ARCH_ARM_CORTEX_R` | `_STK_ARCH_ARM_CORTEX_A` |
| Architectures | ARMv6-M, ARMv7-M, ARMv8-M Baseline / Mainline, ARMv8.1-M | ARMv8-R AArch32 (Cortex-R52, primary target), ARMv7-R (Cortex-R5 and compatible) | ARMv7-A (Cortex-A5, A7, A8, A9, A15), ARMv8-A running in AArch32 (Cortex-A32, A53, A57) |
| Not supported | — | AArch64 (Cortex-R82 and other 64-bit targets) | AArch64 (execution state), multi-core |
| Core detection | `__CORTEX_M` from the CMSIS device header | `__ARM_ARCH_7R__` / `__ARM_ARCH_8R__` compiler macros (`STK_ARCH_ARMV7_R`, `STK_ARCH_ARMV8_R`) | `__ARM_ARCH_7A__` / `__ARM_ARCH_8A__` compiler macros (`STK_ARCH_ARMV7_A`, `STK_ARCH_ARMV8_A`) |
| Compilers | GCC, Clang, IAR | GCC and Clang compatible only | GCC and Clang compatible only |
| Cores per kernel | single or multi-core (`STK_ARCH_CPU_COUNT`, `STK_ARCH_GET_CPU_ID`) | single core in the current port (hooks already carry a `core_id`) | single core (`STK_ARCH_CPU_COUNT > 1` is rejected with `#error`; hooks already carry a `core_id`) |

---

## Concept Map

Every mechanism of the Cortex-M driver has a counterpart in the Cortex-R and Cortex-A drivers, but not always a one-to-one one: Cortex-R and Cortex-A have no NVIC, no PendSV, no SysTick, no hardware exception frame and no BASEPRI. The drivers replace them with software, plus a small board support layer.

### Scheduling and Interrupts

| Concept | Cortex-M | Cortex-R | Cortex-A |
|---|---|---|---|
| Context switch trigger | PendSV exception at the lowest priority (`STK_PENDSV_HANDLER`), pended by `HW_ScheduleContextSwitch()` | A switch request (`StkCortexRSwitch`) is recorded and performed by the exit path of the outermost IRQ/SVC handler (`Context::ConsumeSwitch()`). From task context the request is made visible by pending a software interrupt: `StkBsp_SwitchIrqPend()` | Same as Cortex-R (`StkCortexASwitch`, `g_StkCortexASwitch`) |
| Context switch code | `STK_PENDSV_HANDLER` (naked), `OnTaskStart()` for a restore without a save | `STK_ASM_EXCEPTION_BODY`, shared by the SVC and IRQ handlers | Same as Cortex-R |
| Exception entry | One vector per exception, priorities set with `NVIC_SetPriority()` | One `IRQ` vector (`STK_IRQ_HANDLER`): the driver acknowledges the interrupt (`StkBsp_IrqAcknowledge()`), dispatches it, signals the end (`StkBsp_IrqEnd()`) | Same as Cortex-R |
| Application interrupts | Own vectors, standard CMSIS handlers | `StkBsp_IrqDispatch(core_id, irq)`, called in Supervisor mode with IRQ masked; a handler may re-enable IRQ to nest | Same as Cortex-R |
| SVC | `STK_SVC_HANDLER`, command read from the halfword before the stacked PC | `STK_SVC_HANDLER`, command read before the return address (Thumb or ARM encoding); extra commands `SVC_SUSPEND`, `SVC_RESUME` | Same as Cortex-R |
| Handler name defines | `STK_SYSTICK_HANDLER`, `STK_PENDSV_HANDLER`, `STK_SVC_HANDLER` | `STK_SVC_HANDLER`, `STK_IRQ_HANDLER` (no tick or switch handler: both are interrupts of the board) | `STK_SVC_HANDLER`, `STK_IRQ_HANDLER` (defaults `SVC_Handler`, `IRQ_Handler`; no tick or switch handler) |
| Interrupt priorities | PendSV and SysTick lowest, SVCall at `STK_CORTEX_M_SVCALL_ISR_PRIORITY` | Not used by the driver. `StkBsp_Initialize()` enables the tick and switch interrupts at the lowest priority the application uses | Same as Cortex-R |
| ISR detection (`hw::IsInsideISR()`) | `IPSR` (handler mode) | CPU mode plus an interrupt nesting counter (System mode can be used by a nested interrupt handler) | Same as Cortex-R |

### Task Context

| Concept | Cortex-M | Cortex-R | Cortex-A |
|---|---|---|---|
| Hardware exception frame | r0-r3, r12, LR, PC, xPSR stacked by the CPU | None: `SRS` stores PC and CPSR, the handler pushes the registers (`SvcFrame`) | Same as Cortex-R |
| Saved task frame | Software: r4-r11 and LR (EXC_RETURN) on ARMv7-M+; `PrivilegeFrame` (CONTROL); `TrustZoneFrame` (ARMv8-M with TrustZone) | Software, complete: r0-r12, LR, PC, CPSR (`TaskFrame`) | Same as Cortex-R |
| Where program status lives | xPSR in the hardware frame; CONTROL in `PrivilegeFrame` | CPSR in `TaskFrame`: mode, Thumb state and the IRQ mask of the task | Same as Cortex-R |
| FPU state | Lazy stacking by hardware; PendSV saves s16-s31 only if the task used the FPU | Saved and restored on every switch: FPSCR and d0-d15 (d0-d31 with `STK_CORTEX_R_FPU_D32`) | Same as Cortex-R: FPSCR and d0-d15, d0-d31 with `STK_CORTEX_A_FPU_D32` (auto-detected from `__ARM_NEON`; override for `-mfpu=vfpv3` / `vfpv4`) |
| Stack pointers | MSP for handlers, PSP for tasks | Supervisor-mode stack for handlers, `SP_usr` (shared by User and System modes) for tasks | Same as Cortex-R |
| Exit of the scheduler | `SaveJmp` / `RestoreJmp`; returns with `CONTROL = 0` (MSP) | `SaveJmp` / `RestoreJmp` in System mode; also saves FPSCR and d8-d15 | Same as Cortex-R |

### Critical Sections and Privilege

| Concept | Cortex-M | Cortex-R | Cortex-A |
|---|---|---|---|
| Unprivileged level | `CONTROL.nPRIV = 1` in thread mode | User mode | User mode |
| Privileged level | `CONTROL.nPRIV = 0`, handler mode | System mode (tasks), any other mode (handlers) | System mode (tasks), any other mode (handlers) |
| Critical section, privileged code | `PRIMASK` (`HW_CriticalSectionStart/End`) | `CPSR.I` (`HW_CriticalSectionStart/End`) | `CPSR.I` (`HW_CriticalSectionStart/End`) |
| Critical section, unprivileged task | `SVC_ENTER_CRITICAL`: the handler sets `BASEPRI` to `STK_CORTEX_M_BASEPRI_CS`, which masks every configurable interrupt except SVCall | `SVC_ENTER_CRITICAL`: the handler sets `CPSR.I` in the saved status of the task, so it resumes with IRQ masked (there is no `BASEPRI`) | Same as Cortex-R |
| Privilege boost (`STK_MPU`) | `SVC_BOOST_PRIV` clears `CONTROL.nPRIV` | `SVC_BOOST_PRIV` rewrites the saved mode to System | Same as Cortex-R |
| Boost check | Return address inside the shared code window | Same | Same |
| Order of `ScopedPrivilegeBoost` and `ScopedHwIrqLock` | Boost first, lock second: SVC can not activate with `PRIMASK = 1` | Boost first, lock second: `CPSR.I` can not be restored in User mode | Same as Cortex-R |
| Kernel service for unprivileged tasks | `KernelServiceSvcProxy`; `Suspend()` and `Resume()` not allowed | Same | Same |

### Time

| Concept | Cortex-M | Cortex-R | Cortex-A |
|---|---|---|---|
| Tick source | SysTick (24-bit down-counter, `LOAD` reload value) | Board timer through `StkBsp_TimerCount()`, `StkBsp_TimerFrequencyHz()`, `StkBsp_TimerSetDeadline()`, `StkBsp_TimerStop()`, `StkBsp_TickIrqId()`: an absolute 64-bit deadline that advances by one period per tick, so it does not drift | Same hooks and scheme as Cortex-R (ARM Generic Timer on `virt`, SP804 on `realview-pb-a8`) |
| Core clock | `SystemCoreClock` (CMSIS), or `PlatformArmCortexM::SetCpuFrequency()` | `StkBsp_GetCoreClockHz()`, or `PlatformArmCortexR::SetCpuFrequency()` | `StkBsp_GetCoreClockHz()`, or `PlatformArmCortexA::SetCpuFrequency()` |
| High-resolution clock (`hw::HiResClock`) | DWT `CYCCNT` on Cortex-M3+, SysTick based on Cortex-M0/M0+/M23 | PMU cycle counter `PMCCNTR` (32-bit, readable from User mode once enabled) | PMU cycle counter `PMCCNTR`, enabled by the driver when the CPU implements a PMU (`ID_DFR0.PerfMon`); a CPU or emulator model without a PMU reads 0 |
| Tickless idle | `Context::ReloadTickPeriod()`: SysTick `LOAD` is 24-bit, so the period is clamped; the reload overhead is compensated with DWT | The deadline advances by several periods; the range is that of the board timer | Same as Cortex-R |
| Early timer interrupt | Not applicable | Allowed: the driver re-arms the same deadline | Same as Cortex-R |
| Tickless from unprivileged code | `Suspend()` / `Resume()` of the service proxy are not allowed | Same for the service proxy; `PlatformArmCortexR::Suspend()` / `Resume()` use `SVC_SUSPEND` / `SVC_RESUME` for unprivileged callers | Same for the service proxy; `PlatformArmCortexA::Suspend()` / `Resume()` use `SVC_SUSPEND` / `SVC_RESUME` |

### Memory Protection

| Concept | Cortex-M | Cortex-R | Cortex-A |
|---|---|---|---|
| Mechanism | MPU: PMSAv7-M, PMSAv8-M; `MPU_NS` with TrustZone | MPU: PMSAv7-R (`DRBAR` / `DRSR` / `DRACR`, region selected with `RGNR`), PMSAv8-R (`PRBAR` / `PRLAR`, region selected with `PRSELR`) | No MPU: the same API is built on the MMU, VMSAv7 short-descriptor format. Identity map (virtual == physical), domain 0 as client (`DACR`), `AP[2:0]`, `XN`, `TEX` / `C` / `B`, `S` |
| Availability | Auto-detected, `__MPU_PRESENT` | Checked at run time against `MPUIR`; the driver addresses up to `STK_CORTEX_R_MPU_REGIONS_MAX` (default 16) regions | Always available with `STK_MPU=1`; no region count limit, the limit is the L2 table pool `STK_CORTEX_A_MPU_L2_TABLES` (default 16, multiple of 4) and the boot memory runs `STK_CORTEX_A_MPU_BOOT_RUNS_MAX` (default 16). Running out panics with `KERNEL_PANIC_BAD_MEMORY_REGION` |
| Region index of per-task regions | `STK_CORTEX_M_MPU_TASK_REGION_IDX`, alignment rules for the burst write | `STK_CORTEX_R_MPU_TASK_REGION_IDX`; no alignment rule | Not applicable: regions are not indexed hardware slots. The static regions are painted into the page tables first, the regions of the running task (`STK_MPU_TASK_REGIONS`) on top; a later region wins |
| Context switch write | Burst write through `RBAR_A1..A3` aliases | One region at a time | The task regions are rewritten in the L2 tables (`StkCortexA_MpuSwitch()`), then the tables are cleaned from the data cache (`DCCMVAC`) and the TLB and branch predictor are invalidated (`TLBIALL`, `BPIALL`) |
| Region size | PMSAv8: base and limit on the granule of the architecture; PMSAv7: power of two, naturally aligned | PMSAv8-R: multiples of 64 bytes; PMSAv7-R: power of two of at least 32 bytes, naturally aligned | 4 KB granule (`STK_CORTEX_A_MPU_GRANULE`): any multiple of 4 KB, 4 KB aligned. Stacks and per-task objects must be page aligned and sized, a smaller region is rounded out to whole pages. 1 MB sections of the boot map are split into 4 KB pages on demand |
| Background map for privileged code | `MPU_CFG_PRIVILEGED_BG_MEM` (`PRIVDEFENA`) | `MPU_CFG_PRIVILEGED_BG_MEM` (`SCTLR.BR`) | `MPU_CFG_PRIVILEGED_BG_MEM`: privileged-only default map in the tables. Without it, the static regions must also cover kernel RAM, code and peripherals |
| Faults while handling an exception | `MPU_CFG_IN_FAULTS` (`HFNMIENA`) | Not used | Not used |
| Shared code window | `__stk_mpu_shared_code_start/end` (linker script) | Same | Same; the linker script includes `stk-sections-mpu.ld` (`<board>-mpu.ld`) which also places the 16 KB aligned L1 table `__stk_ttb` and the L2 pool `.stk_mmu_l2` |
| Kernel stack reachability | n/a | The Supervisor stack is used by the handlers while the MPU configuration is that of a task: it must be accessible regardless of the active task's regions | Same as Cortex-R |
| Protection of the tables | n/a | n/a | The translation tables are forced privileged-only and never executable; a region overlapping them is rejected (`OverlapsTables()`) |

### Faults

| Concept | Cortex-M | Cortex-R | Cortex-A |
|---|---|---|---|
| Handlers | MemManage, HardFault: `STK_USE_MEMMANAGE_HANDLER`, `STK_USE_HARDFAULT_HANDLER` | Undefined Instruction, Prefetch Abort, Data Abort: `STK_USE_FAULT_HANDLERS` (default `0`, the application owns these vectors) | Same as Cortex-R (`STK_UNDEF_HANDLER`, `STK_PABT_HANDLER`, `STK_DABT_HANDLER`) |
| Report | `IEventOverrider::OnException()` with a `FaultContext` (stacked registers, `CFSR`, `HFSR`, `MMFAR`, `BFAR`, MPU snapshot) | `IEventOverrider::OnException()` with a `FaultContext` (registers of the faulting mode, `DFSR` / `DFAR` / `IFSR` / `IFAR`, MPU snapshot) | `IEventOverrider::OnException()` with a `FaultContext` (registers of the faulting mode, `DFSR` / `DFAR` / `IFSR` / `IFAR`); with `STK_MPU` also `SCTLR`, `TTBR0`, `DACR`, the table walk of `DFAR` and `IFAR` (L1 and L2 descriptors) and the active task regions |
| Not handled | Break in the debugger, then `NVIC_SystemReset()` | `KERNEL_PANIC_CPU_EXCEPTION` | `KERNEL_PANIC_CPU_EXCEPTION` |
| Handled | Handler returns | The faulting instruction is retried | The faulting instruction is retried |

### Tracing (SEGGER SystemView)

| Concept | Cortex-M | Cortex-R | Cortex-A |
|---|---|---|---|
| Support | `STK_SEGGER_SYSVIEW` | Not supported yet (`#error`) | `STK_SEGGER_SYSVIEW` |
| ISR enter / exit | SysTick, PendSV, SVCall handlers (`SEGGER_SYSVIEW_RecordEnterISR()`, `RecordExitISR()`) | n/a | `StkCortexA_IrqHandlerMain()` and `StkCortexA_SvcHandlerMain()`: one enter / exit pair per IRQ and per SVC |
| Task switch events | PendSV exit (`StkSystemView_OnContextSwitch()`): `OnTaskStopReady(TRACE_EVENT_SWITCH)`, `OnTaskStartExec()` | n/a | On the exit of the handler which performs the switch (`StkSystemView_OnHandlerExit()`): the same two events |
| Interrupt ids | The exception number read from `ICSR` | n/a | Chosen by the driver: 11 = SVC, 14 = context switch interrupt, 15 = tick interrupt, other interrupt n as n + 16 (named in the system description) |
| Timestamp | DWT `CYCCNT` (SysView built-in, started by the driver), the core clock; Cortex-M0/M0+/M1/M23 (no DWT): `SEGGER_SYSVIEW_X_GetTimestamp()` from SysTick (weak, `STK_SYSVIEW_TIMESTAMP_SYSTICK`) | n/a | `SEGGER_SYSVIEW_X_GetTimestamp()` provided by the driver: PMU cycle counter, the board timer if the CPU has no PMU |
| Idle | `SEGGER_SYSVIEW_OnIdle()` in the sleep trap | n/a | Same |
| Test | `test/sysview` (`TEST_SYSVIEW=ON`, decodes the RTT up buffer): STM32F4 on QEMU `netduinoplus2` with `STK_TEST_QEMU_NO_RCC=ON` | n/a | `test/sysview`, QEMU `virt` |

### Synchronization and Multi-Core

| Concept | Cortex-M | Cortex-R | Cortex-A |
|---|---|---|---|
| Spin-lock | GCC atomics (`LDREX` / `STREX`) with `dmb ishst`; RP2040 SIO spinlock 31; `PRIMASK` fallback on Cortex-M0/M0+ | GCC atomics (`LDREX` / `STREX`) with `dmb ishst` | GCC atomics (`LDREX` / `STREX`) with `dmb ishst` |
| Global critical section lock | Taken by the outermost entry on multi-core builds | Not needed on a single core: the IRQ mask is the whole protection (the multi-core branch of `ScopedDriverLock` exists, the port itself is single-core) | Same as Cortex-R |
| Core id | `STK_ARCH_GET_CPU_ID()` (CMSIS or SoC register) | `STK_ARCH_GET_CPU_ID()`, passed to every BSP hook as `core_id` | Same as Cortex-R |

---

## What the Application Provides

| | Cortex-M | Cortex-R | Cortex-A |
|---|---|---|---|
| Device header | CMSIS device header (`__CORTEX_M`, `SysTick`, `SCB`, optionally `DWT`, `MPU`) | None required | None required |
| Core clock | `SystemCoreClock` set before `Initialize()` | `StkBsp_GetCoreClockHz()` | `StkBsp_GetCoreClockHz()` |
| Interrupt controller | NVIC (part of the core) | GIC through the BSP hooks; ready-to-use `stk_bsp_arm_gicv2.h`, `stk_bsp_arm_gicv3.h` in `deps/target/arm-r/src/bsp` | GIC through the BSP hooks; ready-to-use `stk_bsp_arm_gicv2.h` (GICv1/GICv2 memory mapped CPU interface) in `deps/target/arm-a/src/bsp` |
| Tick timer | SysTick (part of the core) | ARM Generic Timer or another board timer through the BSP hooks; ready-to-use `stk_bsp_arm_generic_timer.h` | ARM Generic Timer or another board timer (e.g. SP804) through the BSP hooks; ready-to-use `stk_bsp_arm_generic_timer.h` |
| Hooks to implement | none | `StkBsp_Initialize`, `StkBsp_GetCoreClockHz`, `StkBsp_IrqAcknowledge`, `StkBsp_IrqEnd`, `StkBsp_SwitchIrqId`, `StkBsp_SwitchIrqPend`, `StkBsp_TickIrqId`, `StkBsp_TimerCount`, `StkBsp_TimerFrequencyHz`, `StkBsp_TimerSetDeadline`, `StkBsp_TimerStop`; `StkBsp_IrqDispatch` has a weak default that panics | The same hooks, declared in `stk_arch_arm-cortex-a-bsp.h` |
| Vector table | Entries named after `STK_SYSTICK_HANDLER`, `STK_PENDSV_HANDLER`, `STK_SVC_HANDLER` | Entries named after `STK_SVC_HANDLER`, `STK_IRQ_HANDLER` (and the abort handlers when `STK_USE_FAULT_HANDLERS` is set) | Same as Cortex-R |
| Start mode | Thread mode | System mode (asserted by `Start()`) | System mode (asserted by `Start()`) |
| Memory protection (`STK_MPU`) | MPU regions from `OnConfigureMpu()` / `ITask::GetMpuRegions()` | MPU regions from the same callbacks; linker windows `__stk_mpu_*` | The same callbacks and linker windows, built with `-DENABLE_MPU=ON`; `<board>-mpu.ld` (includes `stk-sections-mpu.ld`); page aligned stacks and object windows; L2 pool sized for the number of 1 MB sections that are split |

Hook contracts (calling context, parameters, ordering) are documented in `stk_arch_arm-cortex-r-bsp.h` and `stk_arch_arm-cortex-a-bsp.h`.

---

## Behavioral Differences to Keep in Mind

1. **A context switch from task code needs interrupts.** On Cortex-M PendSV fires as soon as the switch is pended and nothing else of higher priority is running. On Cortex-R and Cortex-A the switch is performed by the exit path of an IRQ or SVC handler: from task context it requires the software interrupt to be taken, so it happens when IRQ is unmasked.
2. **A switch is postponed inside a critical section.** On Cortex-R and Cortex-A the exit path does not switch a task which has IRQ masked in its saved status; the software interrupt is pended again and fires when the task leaves the section. On Cortex-M PendSV is simply masked by `PRIMASK` / `BASEPRI` until the section ends.
3. **The whole FPU context is switched on Cortex-R and Cortex-A.** There is no lazy stacking: the stack of every task has room for the FPU registers (`STK_CORTEX_R_FRAME_WORDS`, `STK_CORTEX_A_FRAME_WORDS`), and `STK_CORTEX_R_FPU_D32` / `STK_CORTEX_A_FPU_D32` select 16 or 32 double-word registers. On Cortex-A a wrong `STK_CORTEX_A_FPU_D32` for the compiler options corrupts task contexts.
4. **Unprivileged critical sections mask more on Cortex-R and Cortex-A.** On Cortex-M the section lets SVCall and the interrupts above `BASEPRI` through; on Cortex-R and Cortex-A it masks all IRQ.
5. **The tick is as accurate as the board timer.** Cortex-R and Cortex-A use an absolute deadline of a free running counter, so the tick does not accumulate error; the board timer must provide a free running, monotonically increasing 64-bit count, may raise the interrupt early (the driver re-arms the same deadline) and must raise it promptly if the deadline is already in the past.
6. **`SaveJmp` / `RestoreJmp` differ.** The Cortex-R and Cortex-A pair must run in the same CPU mode (System), and it also restores FPSCR and the callee-saved FPU registers. The Cortex-M driver restores `CONTROL` through the exit trap and relies on the ABI for d8-d15.
7. **Unhandled faults end differently.** Cortex-M resets the device, Cortex-R and Cortex-A panic (`KERNEL_PANIC_CPU_EXCEPTION`).
8. **Cortex-A memory protection has page granularity and a cost per switch.** The 4 KB granule means smaller objects share a page with their neighbours unless the application aligns and pads them. A task switch with per-task regions rewrites page table entries and performs cache and TLB maintenance, which costs more than loading MPU registers on Cortex-M or Cortex-R. Keep the number of per-task regions (`STK_MPU_TASK_REGIONS`) small and the regions of neighbouring tasks in already split 1 MB sections.
9. **Cortex-A with `STK_MPU` replaces the translation tables of the start-up code.** The driver reads the memory types of the boot map (`ReadBootMap()`), builds its own L1 table (`__stk_ttb`) and L2 pool, and switches `TTBR0` and `DACR` to them; everything no region overrides keeps its boot attributes. Without `STK_MPU` the start-up tables are left as they are.

---

## Source Map

| Role | Cortex-M | Cortex-R | Cortex-A |
|---|---|---|---|
| Driver | `stk_arch_arm-cortex-m.cpp` | `stk_arch_arm-cortex-r.cpp` | `stk_arch_arm-cortex-a.cpp` |
| Header | `cortex-m/stk_arch_arm-cortex-m-asm.h` (assembler helpers) | `stk_arch_arm-cortex-r.h` | `stk_arch_arm-cortex-a.h` |
| Board support | none | `stk_arch_arm-cortex-r-bsp.h` (hooks), `deps/target/arm-r/src/bsp/*` (GIC, Generic Timer) | `stk_arch_arm-cortex-a-bsp.h` (hooks), `deps/target/arm-a/src/bsp/*` (GICv2, Generic Timer, `virt` and `realview-pb-a8` boards) |
| Port README | README of `stk\src\arch\arm\cortex-m` | `deps/target/arm-r/README.md` | `stk/include/arch/arm/cortex-a/README.md`, `deps/target/arm-a/README.md` |
| Frame structures | `TaskFrame`, `TrustZoneFrame`, `PrivilegeFrame`, `JmpFrame` | `TaskFrame`, `SvcFrame`, `JmpFrame` | `TaskFrame`, `SvcFrame`, `JmpFrame` |
| Handlers (C part) | `StkSVCHandlerMain`, `StkExceptionHandlerMain` | `StkCortexR_SvcHandlerMain`, `StkCortexR_IrqHandlerMain`, `StkCortexR_FaultHandlerMain` | `StkCortexA_SvcHandlerMain`, `StkCortexA_IrqHandlerMain`, `StkCortexA_FaultHandlerMain` |
| MPU namespace | `hw_int::pmsa` (PMSAv7-M / v8-M) | `hw_int::pmsa` (PMSAv7-R / v8-R) | `hw_int::mmu` (VMSAv7 short-descriptor tables) |
| MPU linker script | board linker script | board linker script | `deps/target/arm-a/src/ld/stk-sections-mpu.ld`, `<board>-mpu.ld` |

---

## Licensing

The Cortex-M driver is covered by the MIT License of the repository. The source files of the Cortex-R driver (`stk_arch_arm-cortex-r.cpp`, `stk_arch_arm-cortex-r.h`, `stk_arch_arm-cortex-r-bsp.h`) and of the Cortex-A driver (`stk_arch_arm-cortex-a.cpp`, `stk_arch_arm-cortex-a.h`, `stk_arch_arm-cortex-a-bsp.h`) carry a separate commercial license notice in their headers: check the file headers and contact `stk@neutroncode.com` for licensing terms before using the Cortex-R or Cortex-A port.
