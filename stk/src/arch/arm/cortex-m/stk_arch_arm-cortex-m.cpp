/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

/*! \file  stk_arch_arm-cortex-m.cpp
    \brief ARM Cortex-M platform driver (ARMv6-M, ARMv7-M, ARMv8-M Baseline/Mainline, optional TrustZone).

    Exceptions and priorities:
     - PendSV (STK_PENDSV_HANDLER) performs the context switch, at the lowest priority.
     - SysTick (STK_SYSTICK_HANDLER) is the tick source, at the lowest priority (set in Context::StartTickTimer()).
     - SVCall (STK_SVC_HANDLER) starts the scheduler, forces a switch, enters/exits critical sections for
       unprivileged tasks and boosts privileges (STK_MPU). On ARMv7-M+ it runs at STK_CORTEX_M_SVCALL_ISR_PRIORITY
       (set in Context::OnStart()): the one level which the BASEPRI critical section mask leaves open.

    Context switch:
     PendSV saves the software part of the outgoing context on its process stack (PSP), stores the new top of
     stack to Stack::SP, loads the MPU regions of the incoming task, and restores it in the reverse order. The
     hardware exception frame (r0-r3, r12, LR, PC, xPSR) is stacked and unstacked by the CPU itself. Stack layout
     of a task which is not running (low address -> high address, Stack::SP points to the first word):

       [CONTROL]                       STK_CORTEX_M_PRIVILEGE_FRAME (ARMv7-M+): PrivilegeFrame
       [PSP_NS, CONTROL_NS,
        PSPLIM, PSPLIM_NS]             _STK_CORTEX_M_TRUSTZONE: TrustZoneFrame
       [r4-r11, LR]                    LR (EXC_RETURN) only if STK_CORTEX_M_MANAGE_LR (ARMv7-M+)
       [s16-s31]                       only if the FPU context of the task is active (EXC_RETURN bit 4 clear)
       [r0-r3, r12, LR, PC, xPSR]      hw::ExceptionFrame, stacked by the hardware
       [FPU extended frame]            only with FPU: s0-s15, FPSCR, reserved (stacked by the hardware)

     The frame of a brand new task (see InitStack()) is TaskFrame (+ PrivilegeFrame/TrustZoneFrame), the FPU
     part is not present until the task first uses the FPU.

    Critical sections:
     Privileged code and handlers mask PRIMASK (HW_CriticalSectionStart()). Unprivileged tasks can not write PRIMASK
     and use SVC_ENTER_CRITICAL: the handler sets BASEPRI to STK_CORTEX_M_BASEPRI_CS, which masks every configurable
     interrupt except SVCall. Multi-core builds add a global spin-lock for inter-core exclusion on top of that.

    Tick:
     SysTick provides the tick. In tickless mode (STK_TICKLESS_IDLE) the period is reloaded for several ticks at once
     (Context::ReloadTickPeriod()), the reload error is measured with DWT CYCCNT where available
     (STK_TICKLESS_USE_ARM_DWT).

    Privilege separation (STK_MPU):
     Tasks run unprivileged (CONTROL.nPRIV = 1) and elevate themselves for the time of a kernel call through
     SVC_BOOST_PRIV, which is honoured only for a caller within the shared code window
     (STK_MPU_SHARED_CODE_SECTION). Per-task regions and the stack guard are programmed by the context switch.

    \see README.md (this folder) for the comparison of this driver with the Cortex-R driver.
*/

// note: If missing, this header must be customized (get it in the root of the source folder) and
//       copied to the /include folder manually.
#include "stk_config.h"

#ifdef _STK_ARCH_ARM_CORTEX_M

#ifdef _STK_CORTEX_M_TRUSTZONE
#include <arm_cmse.h>
#endif

#ifdef __ICCARM__
    #include <xatomic.h>
#endif

#include "stk.h"
#include "stk_arch.h"
#include "arch/stk_arch_common.h"
#include "arch/arm/cortex-m/stk_arch_arm-cortex-m-asm.h"

using namespace stk;

// ++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
#if !defined(_STK_CORTEX_M_TRUSTZONE_NON_SECURE)
// ++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++

//! Do sanity check for a compiler define, __CORTEX_M must be defined.
#ifndef __CORTEX_M
#error Expecting __CORTEX_M with value corresponding to Cortex-M model (0, 3, 4, 7, 33, ...)!
#endif

//! Driver expects at least SysTick presence.
#if !defined(SysTick)
    #error "SysTick peripheral definition is missing!"
#endif

//! Driver expects DWT when tickless mode is enabled and STK_TICKLESS_USE_ARM_DWT=1.
#if (__CORTEX_M > 1U) && STK_TICKLESS_USE_ARM_DWT && !defined(DWT)
    #error "DWT peripheral definition is missing!"
#endif

/*! \def   STK_SYSVIEW_TIMESTAMP_SYSTICK
    \brief  1: the driver provides SEGGER_SYSVIEW_X_GetTimestamp() based on SysTick (a weak definition, the application
            can replace it). Default 1 on cores without the DWT cycle counter (Cortex-M0, M0+, M1, M23): SystemView reads
            CYCCNT directly only on the other cores and needs this function on these.
    \note   Set it to 0 to provide the function in the application.
*/
#if STK_SEGGER_SYSVIEW
    #ifndef STK_SYSVIEW_TIMESTAMP_SYSTICK
        #define STK_SYSVIEW_TIMESTAMP_SYSTICK (!((__CORTEX_M >= 3U) && (__CORTEX_M != 23U)))
    #endif
#else
    #undef  STK_SYSVIEW_TIMESTAMP_SYSTICK
    #define STK_SYSVIEW_TIMESTAMP_SYSTICK (0)
#endif

//! If (1) then code assumes FPU presence on CPU.
#define STK_CORTEX_M_FPU ((__FPU_PRESENT == 1U) && (__FPU_USED == 1U))

//! If (1) then code assumes MPU presence on MCU.
#ifdef __MPU_PRESENT
    #define STK_CORTEX_M_MPU (__MPU_PRESENT == 1U)
#else
    #define STK_CORTEX_M_MPU (0)
#endif
#if !STK_CORTEX_M_MPU
    #if STK_MPU
        #error "MPU is not present on this platform, STK_MPU feature is not supported!"
    #endif
    #if STK_MPU_STACK_GUARD
        #error "MPU is not present on this platform, STK_MPU_STACK_GUARD feature is not supported!"
    #endif
#endif
#if STK_MPU_STACK_GUARD && !STK_MPU
    #error "Enable MPU support (STK_MPU=1) to use per-task MPU feature (STK_MPU_STACK_GUARD=1)!"
#endif

/*! \def     STK_CORTEX_M_MPU_TASK_REGION_IDX
    \brief   Base MPU region index reserved for per-task stack protection.
    \note    Defaults to the last \ref STK_MPU_TASK_REGIONS slots (\c STK_CORTEX_M_MPU_REGIONS_MAX - \ref STK_MPU_TASK_REGIONS).
    \warning Context-switch burst writes use RBAR aliases (RBAR_A1..A3) which wrap within 4-region hardware blocks.
             For \c STK_MPU_TASK_REGIONS \c <= \c 4, index must satisfy:
             \c (IDX \c % \c 4) \c <= \c (4 \c - \c STK_MPU_TASK_REGIONS). For \c STK_MPU_TASK_REGIONS \c > \c 4
             (i.e. \c 6, \c 8, \c 12, or \c 16), the burst is split into consecutive 4-region blocks (a first, full
             4-region block IDX..IDX+3, followed by one or more further blocks - a final 2-region block for
             \c 6, or further full 4-region blocks for \c 8, \c 12, or \c 16), which requires the base to be
             block-aligned: \c (IDX \c % \c 4) \c == \c 0.
    \see     STK_ASM_BLOCK_MPU_STACK_GUARD, STK_MPU_TASK_REGIONS
*/
#ifndef STK_CORTEX_M_MPU_TASK_REGION_IDX
    #define STK_CORTEX_M_MPU_TASK_REGION_IDX (STK_CORTEX_M_MPU_REGIONS_MAX - STK_MPU_TASK_REGIONS)
#endif

/*! \def     STK_CORTEX_M_MPU_TASK_REGION_IDX_NS
    \brief   Base MPU_NS (Non-Secure MPU instance) region index reserved for per-task stack protection.
    \note    Defaults to the last \ref STK_MPU_TASK_REGIONS_NS slots (\c STK_CORTEX_M_MPU_REGIONS_MAX - \ref STK_MPU_TASK_REGIONS_NS).
    \warning Context-switch burst writes use RBAR aliases (RBAR_A1..A3) which wrap within 4-region hardware blocks.
             For \c STK_MPU_TASK_REGIONS_NS \c <= \c 4, index must satisfy:
             \c (IDX \c % \c 4) \c <= \c (4 \c - \c STK_MPU_TASK_REGIONS_NS). For \c STK_MPU_TASK_REGIONS_NS \c > \c 4
             (i.e. \c 6, \c 8, \c 12, or \c 16), the burst is split into consecutive 4-region blocks (a first, full
             4-region block IDX..IDX+3, followed by one or more further blocks - a final 2-region block for
             \c 6, or further full 4-region blocks for \c 8, \c 12, or \c 16), which requires the base to be
             block-aligned: \c (IDX \c % \c 4) \c == \c 0.
    \see     STK_ASM_BLOCK_MPU_STACK_GUARD, STK_MPU_TASK_REGIONS_NS
*/
#ifndef STK_CORTEX_M_MPU_TASK_REGION_IDX_NS
    #define STK_CORTEX_M_MPU_TASK_REGION_IDX_NS (STK_CORTEX_M_MPU_REGIONS_MAX - STK_MPU_TASK_REGIONS_NS)
#endif

//! If (1), manage Link Register (LR) per task.
#define STK_CORTEX_M_MANAGE_LR (__CORTEX_M >= 3U)

//! If (1), enable Pointer Authentication Code (PAC) security for Armv8.1-M+.
#define STK_CORTEX_M_PAC (__ARM_FEATURE_PA_BITS && (__CORTEX_M >= 85U))

//! Exception return token.
#define STK_CORTEX_M_EXC_RETURN_THREAD_PSP (0xFFFFFFFDU) // Thread mode, PSP, basic

/*! \name  ISR priorities (8-bit values, the implemented upper __NVIC_PRIO_BITS bits are used by NVIC_SetPriority()).
    \note  PendSV and SysTick are set to the lowest priority, so that they never preempt an application interrupt.
    \note  STK_CORTEX_M_SVCALL_ISR_PRIORITY (SVCall priority, ARMv7-M+) is provided outside of this file by the
           architecture configuration. It must leave at least one lower level, see the static assert in
           StkSVCHandlerMain(): STK_CORTEX_M_BASEPRI_CS masks everything below it.
    @{
*/
#define STK_CORTEX_M_ISR_PRIORITY_HIGHEST (0U)
#define STK_CORTEX_M_ISR_PRIORITY_LOWEST  (0xFFU)
//! @}

#ifdef CONTROL_nPRIV_Msk
//! BASEPRI value that masks every configurable-priority ISR except SVCall (priority level
//! STK_CORTEX_M_SVCALL_ISR_PRIORITY). BASEPRI keeps only the top __NVIC_PRIO_BITS bits.
#define STK_CORTEX_M_BASEPRI_CS \
    (static_cast<uint32_t>(STK_CORTEX_M_SVCALL_ISR_PRIORITY + 1U) << (8U - __NVIC_PRIO_BITS))
#endif

//! Number of registers kept in the stack.
#if STK_CORTEX_M_MANAGE_LR
    #define STK_CORTEX_M_REGISTER_COUNT (17U)
#else
    #define STK_CORTEX_M_REGISTER_COUNT (16U)
#endif

/*! \def     STK_CORTEX_M_TZ_REGISTER_COUNT
    \brief   Number of additional hardware stack words pushed per context frame when TrustZone is enabled.
    \details Layout of saved TrustZone registers (low address to high address, i.e. last pushed to first pushed):
               - [0] PSP_NS    : Non-Secure Process Stack Pointer (mid-execution value)
               - [1] CONTROL_NS: Non-Secure CONTROL register (nPRIV, SPSEL)
               - [2] PSPLIM    : Secure Process Stack Pointer Limit
               - [3] PSPLIM_NS : Non-Secure Process Stack Pointer Limit
    \see     TrustZoneFrame, STK_CORTEX_M_TOTAL_REGISTER_COUNT
*/
#ifdef _STK_CORTEX_M_TRUSTZONE
    #define STK_CORTEX_M_TZ_REGISTER_COUNT (4U)
#else
    #define STK_CORTEX_M_TZ_REGISTER_COUNT (0U)
#endif

/*! \def     STK_CORTEX_M_PRIVILEGE_FRAME
    \brief   Flag enabling per-task CONTROL register saving and restoring during context switches.
    \details Controls inclusion of the CONTROL register snapshot within PrivilegeFrame to preserve
             task-specific privilege levels (nPRIV). Requires hardware privilege separation
             (ARMv7-M / ARMv8-M Mainline); automatically disabled on architectures without
             privilege distinctions (e.g., Cortex-M0/M0+).
    \see     STK_CORTEX_M_TZ_REGISTER_COUNT
*/
#ifdef CONTROL_nPRIV_Msk
    #define STK_CORTEX_M_PRIVILEGE_FRAME (1)
#else
    #define STK_CORTEX_M_PRIVILEGE_FRAME (0)
#endif

//! One extra word pushed/popped every context switch when STK_CORTEX_M_PRIVILEGE_FRAME is active.
#if STK_CORTEX_M_PRIVILEGE_FRAME
    #define STK_CORTEX_M_PRIV_REGISTER_COUNT (1U)
#else
    #define STK_CORTEX_M_PRIV_REGISTER_COUNT (0U)
#endif

//! Total words reserved at the top of each task stack.
#define STK_CORTEX_M_TOTAL_REGISTER_COUNT \
    (STK_CORTEX_M_REGISTER_COUNT + STK_CORTEX_M_TZ_REGISTER_COUNT + STK_CORTEX_M_PRIV_REGISTER_COUNT)

//! SysTick_Handler
#if !defined(STK_SYSTICK_HANDLER) && !STK_EXTERNAL_TICK
    #define STK_SYSTICK_HANDLER SysTick_Handler // default CMSIS handler
#elif defined(STK_SYSTICK_HANDLER) && STK_EXTERNAL_TICK
    #error "Bad configuration: both STK_SYSTICK_HANDLER and STK_EXTERNAL_TICK=1 are defined"
#endif

// With STK_EXTERNAL_TICK=1 SysTick belongs to the application (it may be the source of its tick, e.g. of the HAL), the
// driver does not touch it: with tickless idle the application arms its own timer, see IPlatform::ProcessTick(elapsed).

//! PendSV_Handler
#ifndef STK_PENDSV_HANDLER
    #define STK_PENDSV_HANDLER PendSV_Handler // default CMSIS handler
#endif

//! SVC_Handler
#ifndef STK_SVC_HANDLER
    #define STK_SVC_HANDLER SVC_Handler // default CMSIS handler
#endif

//! MemManage_Handler (not processed by default, define STK_USE_MEMMANAGE_HANDLER=1 to process it by STK).
#ifndef STK_USE_MEMMANAGE_HANDLER
#define STK_USE_MEMMANAGE_HANDLER (0)
#endif
#if STK_USE_MEMMANAGE_HANDLER
    #ifndef STK_MEMMANAGE_HANDLER
        #define STK_MEMMANAGE_HANDLER MemManage_Handler
    #endif
#endif

//! HardFault_Handler (not processed by default, define STK_USE_HARDFAULT_HANDLER=1 to process it by STK).
#ifndef STK_USE_HARDFAULT_HANDLER
#define STK_USE_HARDFAULT_HANDLER (0)
#endif
#if STK_USE_HARDFAULT_HANDLER
    #ifndef STK_HARDFAULT_HANDLER
        #define STK_HARDFAULT_HANDLER HardFault_Handler
    #endif
#endif

/*! \def     STK_SPINLOCK_TIMEOUT_US
    \brief   Maximum timeout duration in microseconds (us) for spinlock acquisition attempts.
    \details Defines the hardware spinlock wait threshold before an acquisition attempt
             times out and triggers KERNEL_PANIC_SPINLOCK_DEADLOCK (defaulting to 5,000,000 us / 5 seconds).
             Used in conjunction with STK_SPINLOCK_MIN_CYCLES_PER_ITER to compute the maximum retry iteration loop limit.
    \see     HW_SpinLockLock, STK_SPINLOCK_MIN_CYCLES_PER_ITER, KERNEL_PANIC_SPINLOCK_DEADLOCK
*/
#ifndef STK_SPINLOCK_TIMEOUT_US
    #define STK_SPINLOCK_TIMEOUT_US (5LL * 1000LL * 1000LL) // 5 sec
#endif

/*! \def     STK_SPINLOCK_MIN_CYCLES_PER_ITER
    \brief   Conservative lower bound on clock cycles consumed per iteration of the HW_SpinLockLock retry loop.
    \details Accounting for load, test-and-set attempt, comparison, branch, and CPU relax hint.
             Deliberately underestimated so the derived iteration budget guarantees a total wait
             duration of at least STK_SPINLOCK_TIMEOUT_US before timing out.
    \note    If __stk_relax_cpu() expands to a multi-cycle sequence on a specific architecture,
             this value should be increased accordingly.
    \see     HW_SpinLockLock, STK_SPINLOCK_TIMEOUT_US
*/
#ifndef STK_SPINLOCK_MIN_CYCLES_PER_ITER
    #define STK_SPINLOCK_MIN_CYCLES_PER_ITER (4U)
#endif

/*! \enum    ESvcCommandId
    \brief   Supervisor Call (SVC) command identifiers for kernel service requests.
    \details Enumerates system call vectors serviced by the SVC exception handler to execute
             privileged kernel operations from unprivileged thread mode. The number is the 8-bit immediate of the
             Thumb SVC instruction, the handler reads it from the halfword which precedes the stacked PC. A single
             argument is passed in r0 (SVC_FORCE_SWITCH: task id).
    \note    SVC is reserved for the kernel, the application must not use it.
    \see     STK_MPU, StkSVCHandlerMain
*/
enum ESvcCommandId : uint8_t
{
    SVC_START_SCHEDULING = 0U, //!< Initialize core scheduler and perform initial task dispatch.
    SVC_ENTER_CRITICAL,        //!< Enter a thread-level critical section.
    SVC_EXIT_CRITICAL,         //!< Exit a thread-level critical section.
    SVC_FORCE_SWITCH           //!< Pend a switch from inside of the caller's critical section, see ForceContextSwitch().
#if STK_MPU
  , SVC_BOOST_PRIV             //!< Elevate current task execution privilege mode temporarily.
#endif
};

// Shortcuts:
#define STK_ASM_EXIT_FROM_HANDLER  "BX LR"  // use in naked exception/ISR handlers
#define STK_ASM_DISABLE_INTERRUPTS "CPSID i"
#define STK_ASM_ENABLE_INTERRUPTS  "CPSIE i"

/*! \def     STK_ASM_NAKED_NO_LOCALS
    \brief   Non-zero if the compiler rejects ANY non-ASM statement inside of a naked function.
    \details Clang-based compilers (Arm Compiler 6 / armclang in Keil MDK v5, LLVM Embedded Toolchain)
             diagnose "non-ASM statement in naked function is not supported" for local variable
             declarations, including 'register T *v __asm("rN") = expr;'. GCC and IAR accept them.
             In this mode the naked handlers contain only asm: the Idle/Active stack pointers are
             fetched inside of the asm by calling StkCortexmGetStacks() and are kept in r3 (Idle) and
             r2 (Active) by convention, see STK_ASM_REG_ST_IDLE / STK_ASM_REG_ST_ACTIVE.
*/
#if defined(__clang__) && !defined(__ICCARM__)
    #define STK_ASM_NAKED_NO_LOCALS (1)
    #define STK_ASM_REG_ST_IDLE     "r3"
    #define STK_ASM_REG_ST_ACTIVE   "r2"
#else
    #define STK_ASM_NAKED_NO_LOCALS (0)
    #define STK_ASM_REG_ST_IDLE     "%[st_idle]"
    #define STK_ASM_REG_ST_ACTIVE   "%[st_active]"
#endif

/*! \brief External symbols defining the boundary addresses of the secure shared code region.

   These linker-defined symbols delineate the exact start and end of the memory region
   allocated for shared code execution. This section is configured within the MPU with
   the following hardware properties:
   - **Access Policy:**    Privileged Read-Write, Unprivileged Read-Only (@c ACCESS_PRIV_RW_USER_RO).
   - **Memory Type:**      Normal, Cacheable (@c TYPE_NORMAL_CACHEABLE).
   - **Execution Policy:** Instruction execution is permitted (@c EXEC_ALLOWED).

   \note **SECURITY ROLE:**
         These pointers are used directly by the \a SVC_BOOST_PRIV exception handler to
         verify that incoming privilege escalation requests originate strictly from authorized,
         immutable code.
*/
#if STK_MPU
   extern char __stk_mpu_shared_code_start[];
   extern char __stk_mpu_shared_code_end[];
   extern char __stk_mpu_shared_data_start[];
   extern char __stk_mpu_shared_data_end[];
#endif

/*! \var    g_StkLastPanicId
   \brief  Panic id cache for post-mortem inspection.
   \note   Intentionally outside of the anonymous namespace: external C linkage keeps an unmangled,
           stable symbol name for debuggers and tools; __stk_attr_used prevents it from being discarded.
*/
extern "C" volatile EKernelPanicId g_StkLastPanicId;
__stk_attr_used
STK_MPU_KERNEL_BSS_SECTION
volatile EKernelPanicId g_StkLastPanicId = KERNEL_PANIC_NONE;

// Wrapper to survive LTO optimization.
#if STK_SEGGER_SYSVIEW
extern "C" __stk_attr_used void StkSystemView_RecordEnterISR()
{
   SEGGER_SYSVIEW_RecordEnterISR();
}
#endif

// ****************************************************************************
namespace { // file-local block (private)
// ****************************************************************************

// ----------------------------------------------------------------------------
//! ARM Cortex-M register helpers.
namespace hw_int {
namespace reg {
// ----------------------------------------------------------------------------

// ----------------------------------------------------------------------------
//! ARM Cortex-M Program Counter (PC) register helpers.
namespace PC {
// ----------------------------------------------------------------------------

//! Mask to isolate the Thumb state bit (Bit 0) / Halfword alignment mask.
enum ERegMask : Word
{
    MASK_THUMB_BIT = (1U << 0U) //!< Bit 0: Must be 1 for execution, 0 for word alignment checks
};

//! Clear the LSB to ensure strict halfword instruction alignment.
__stk_forceinline Word ClearThumbBit(Word REG_PC) noexcept
{
    return (REG_PC & ~static_cast<Word>(ERegMask::MASK_THUMB_BIT));
}

// ----------------------------------------------------------------------------
} // namespace PC
// ----------------------------------------------------------------------------

// ----------------------------------------------------------------------------
//! ARM Cortex-M Program Status Register (xPSR / EPSR) definitions.
namespace XPSR {
// ----------------------------------------------------------------------------

//! Default initial value.
constexpr Word DEFAULT_INIT = 0U;

//! xPSR/EPSR register bits.
enum ERegMask : Word
{
    MASK_T_BIT = (1U << 24U) //!< Bit 24: Thumb state execution bit (Must be 1)
};

//! Enable Thumb state execution by setting the T bit.
__stk_forceinline Word SetThumbExecution(Word REG_XPSR) noexcept
{
    return (REG_XPSR | static_cast<Word>(ERegMask::MASK_T_BIT));
}

// ----------------------------------------------------------------------------
} // namespace XPSR
// ----------------------------------------------------------------------------

// ----------------------------------------------------------------------------
//! ARM Cortex-M CONTROL/CONTROL_NS register.
namespace CONTROL {
// ----------------------------------------------------------------------------

//! Default initial value.
constexpr Word DEFAULT_INIT = 0U;

//! CONTROL register bits.
enum ERegMask : Word
{
    MASK_nPRIV = (1U << 0), //!< Bit 0: 0 = Privileged, 1 = Unprivileged
    MASK_SPSEL = (1U << 1), //!< Bit 1: 0 = MSP, 1 = PSP
    MASK_FPCA  = (1U << 2), //!< Bit 2: Floating-point context active
    MASK_SFPA  = (1U << 3)  //!< Bit 3: Secure Floating-point active
};

//! Make unprivileged.
__stk_attr_unused inline Word SetNonPrivileged(Word REG_CONTROL) noexcept
{
    return (REG_CONTROL | static_cast<Word>(ERegMask::MASK_nPRIV));
}

//! Make privileged.
__stk_attr_unused inline Word SetPrivileged(Word REG_CONTROL) noexcept
{
    return (REG_CONTROL & ~static_cast<Word>(ERegMask::MASK_nPRIV));
}

//! Set Stack Pointer selection to PSP.
__stk_attr_unused inline Word SetSPSelectionToPSP(Word REG_CONTROL) noexcept
{
    return (REG_CONTROL | static_cast<Word>(ERegMask::MASK_SPSEL));
}

// ----------------------------------------------------------------------------
} // namespace CONTROL
// ----------------------------------------------------------------------------

// ----------------------------------------------------------------------------
} // namespace reg
} // namespace hw_int
// ----------------------------------------------------------------------------

// ############################################################################
#if STK_MPU
// ############################################################################

// ----------------------------------------------------------------------------
namespace hw_int {
namespace pmsa {
// ----------------------------------------------------------------------------

// Helpers to extract effective physical bounds [start, end_inclusive]
struct RegionBounds
{
    Word start;
    Word end;
    bool valid;
};

__stk_forceinline RegionBounds GetRegionBounds(const MpuRegionConfig &cfg)
{
    RegionBounds result = { 0U, 0U, false };

    if ((cfg.size != 0U) && (cfg.access_perm != hw::mpu::EMpuAccess::ACCESS_NONE))
    {
    #if STK_ARCH_ARMV8_M
        // PMSAv8: 32-byte aligned base and size
        result.start = cfg.addr & ~31U;
        result.end   = result.start + cfg.size - 1U;
    #else
        // PMSAv7: naturally aligned power-of-two size
        result.start = cfg.addr & ~(cfg.size - 1U);
        result.end   = result.start + cfg.size - 1U;
    #endif

        result.valid = (result.start < result.end);
    }

    return result;
}

__stk_forceinline bool IsOverlapping(const RegionBounds &a, const RegionBounds &b)
{
#if STK_ARCH_ARMV8_M
    // standard closed-interval collision test [start, end]
    return ((!a.valid || !b.valid) ? false : (a.start <= b.end) && (b.start <= a.end));
#else
    // ARMv7-M (PMSAv7) supports regions overlapping, so we always allow overlapping
    STK_UNUSED(a);
    STK_UNUSED(b);
    return false;
#endif
}

void ValidateNoOverlaps(const MpuRegionConfig dynamic_cfg_list[], size_t dynamic_cfg_count,
    const MpuRegionConfig static_cfg_list[], size_t static_cfg_count)
{
    // 1. Validate internal overlaps within dynamic list
    for (size_t i = 0U; i < dynamic_cfg_count; ++i)
    {
        const RegionBounds bounds_i = GetRegionBounds(dynamic_cfg_list[i]);
        if (!bounds_i.valid)
        {
            continue;
        }

        for (size_t j = i + 1U; j < dynamic_cfg_count; ++j)
        {
            const RegionBounds bounds_j = GetRegionBounds(dynamic_cfg_list[j]);
            if (!bounds_j.valid)
            {
                continue;
            }

            // Assert failure means two active dynamic configurations cross boundaries
            if (IsOverlapping(bounds_i, bounds_j))
            {
                STK_KERNEL_PANIC(KERNEL_PANIC_BAD_MEMORY_REGION);
            }
        }

        // 2. Validate dynamic region 'i' against static regions from overrider
        if (static_cfg_list != nullptr)
        {
            for (size_t k = 0U; k < static_cfg_count; ++k)
            {
                const RegionBounds static_bounds = GetRegionBounds(static_cfg_list[k]);
                if (!static_bounds.valid)
                {
                    continue;
                }

                // Assert failure means a dynamic region collides with a static region
                if (IsOverlapping(bounds_i, static_bounds))
                {
                    STK_KERNEL_PANIC(KERNEL_PANIC_BAD_MEMORY_REGION);
                }
            }
        }
    }
}

// ----------------------------------------------------------------------------
} // namespace pmsa
} // namespace hw_int
// ----------------------------------------------------------------------------

// ############################################################################
#endif // STK_MPU
// ############################################################################

#if defined(_STK_CORTEX_M_TRUSTZONE) && (STK_CORTEX_M_TZ_REGISTER_COUNT != 0U)
/*! \struct TrustZoneFrame
    \brief  Per-task TrustZone register snapshot saved on every context switch.

    All four words are pushed onto the Secure PSP stack BELOW the callee-saved
    register block (r4-r11, LR) by PendSV and restored before popping them.
    This makes PSP_S the single spine for the entire context frame, so the
    save/restore path never needs to branch on EXC_RETURN S-bit.

    In-memory layout (low address -> high address, i.e. lowest SP offset -> highest):
      [SP+0]  PSP_NS     – pushed last (second STMDB), popped first (first LDMIA)
      [SP+4]  CONTROL_NS
      [SP+8]  PSPLIM     – pushed first (first STMDB), popped last (second LDMIA)
      [SP+12] PSPLIM_NS

    Push sequence in PendSV (STMDB decrements then stores, lowest reg at lower addr):
      STMDB r0!, {PSPLIM, PSPLIM_NS}   -> SP+8, SP+12
      STMDB r0!, {PSP_NS, CONTROL_NS}  -> SP+0, SP+4  <- new stack top

    Member declaration order matches struct byte offsets so that InitStack can
    use hw::WordToPtr<TrustZoneFrame>(stack->SP)->field directly.
*/
struct TrustZoneFrame
{
    Word PSP_NS;     //!< Non-Secure PSP (saved mid-execution value).      SP+0
    Word CONTROL_NS; //!< Non-Secure CONTROL register (nPRIV, SPSEL).      SP+4
    Word PSPLIM;     //!< Secure PSPLIM register value.                    SP+8
    Word PSPLIM_NS;  //!< Non-Secure PSPLIM register value.                SP+12
};
#define STK_CORTEX_M_TRUSTZONE_FRAME (1)
#else
#define STK_CORTEX_M_TRUSTZONE_FRAME (0)
#endif

#if STK_CORTEX_M_PRIVILEGE_FRAME
/*! \struct PrivilegeFrame
    \brief  Per-task CONTROL register snapshot, saved/restored on every context switch.

    A single word sitting at the very bottom of the software-saved region, i.e.
    at Stack::SP while the task is inactive: pushed last (lowest address) below
    TrustZoneFrame when present, popped first.
*/
struct PrivilegeFrame
{
    Word CONTROL; //!< CONTROL register value (nPRIV, SPSEL, FPCA, SFPA) for this task
};
#endif // STK_CORTEX_M_PRIVILEGE_FRAME

/*! \struct TaskFrame
    \brief  Full initial task frame laid out at the top of a new stack.

    On Cortex-M3+ the hardware expects an EXC_RETURN value in LR immediately
    below the exception frame in the callee-saved register block.
    Grouping it here eliminates all raw-index arithmetic from InitStack.

    Member order is low-to-high address, matching downward stack growth:
    EXC_RETURN (lower) sits one word below exc (higher), exactly where
    OnTaskStart's LDMIA expects it.
*/
struct TaskFrame
{
#if STK_CORTEX_M_MANAGE_LR
    Word               EXC_RETURN; //!< Exception return value (LR), loaded by LDMIA in OnTaskStart.
#endif
    hw::ExceptionFrame exc;        //!< ARMv7-M hardware exception frame.
};

// Local functions of the driver:
// ----------------------------------------------------------------------------
namespace drv {
// ----------------------------------------------------------------------------

void OnTaskRun(ITask *runnable);
void OnTaskExit();
void OnSchedulerSleep();
void OnSchedulerSleepOverride();
void OnSchedulerExit();
#if STK_SEGGER_SYSVIEW
void SendSysDesc()
{
    SEGGER_SYSVIEW_SendSysDesc(STK_PACKAGE_NAME);
}
#endif

// ----------------------------------------------------------------------------
} // namespace drv
// ----------------------------------------------------------------------------

// Local static variables:
STK_MPU_KERNEL_BSS_SECTION
#if STK_CORE_FREQ_UNIFIED
uint32_t s_StkSystemCoreClock[1U] = {};
#else
uint32_t s_StkSystemCoreClock[STK_ARCH_CPU_COUNT] = {};
#endif

/*! \brief   Cached spin-lock timeout budget expressed in retry-loop iteration count.
    \details Derived from STK_SPINLOCK_TIMEOUT_US and the active core clock frequency by
             HW_InitSpinlockTimeout(), which must be called once per core during
             Context::Initialize() before any spinlock is used in anger. Initialized to
             a conservative fallback value (0xFFFFFFF) so that spinlock acquisition attempts
             occurring prior to core initialization maintain a bounded, non-zero timeout limit.
    \see     HW_InitSpinlockTimeout, STK_SPINLOCK_TIMEOUT_US, STK_SPINLOCK_MIN_CYCLES_PER_ITER
*/
STK_MPU_KERNEL_DATA_SECTION
uint32_t s_StkSpinlockTimeoutIters = 0xFFFFFFFU;

#if STK_SYSVIEW_TIMESTAMP_SYSTICK
/*! \brief SysTick cycles of the elapsed ticks (the timestamp base of SystemView), advanced by the SysTick handler.
    \see   SEGGER_SYSVIEW_X_GetTimestamp
*/
STK_MPU_KERNEL_BSS_SECTION
volatile uint32_t s_StkSysViewCycles = 0U;
#endif

#if (STK_ARCH_CPU_COUNT > 1U)
//! Global lock to synchronize critical sections of multiple cores.
STK_MPU_KERNEL_BSS_SECTION
volatile bool s_StkCortexmCsuLock = false;
#endif

/*! \brief     Start scheduler.
    \note      Triggered via SVC. This will transition CPU to SVC Handler.
*/
__stk_forceinline void HW_StartScheduler()
{
    __asm volatile("SVC %0"
        : /* output: none */
        : "I"(SVC_START_SCHEDULING)
        : "memory" /* protect against compiler reordering */
    );
}

/*! \brief     Force a context switch (unprivileged callers only).
    \details   Issues \c SVC_FORCE_SWITCH with the task id in r0 (the handler passes it to the kernel through
               IEventHandler::OnForceContextSwitch(), which decides whether PendSV must be pended). It is issued
               inside of a critical section: SVCall is not masked by BASEPRI, and the handler does not enter a
               critical section of its own.
    \param[in] id: Id of the task which asks for the switch (e.g. one which went to sleep).
*/
__stk_forceinline void HW_ForceContextSwitch(TId id)
{
    __asm volatile(
        "MOV r0, %0     \n"     /* move id parameter into r0 */
        "SVC %1         \n"     /* trigger SVC interrupt */
        : /* output: none */
        : "r" (id.Value),
          "I" (SVC_FORCE_SWITCH) /* 'r' uses any general register, mapped to r0 in assembly */
        : "r0", "memory"        /* r0 is clobbered with id, protect against compiler reordering */
    );
}

/*! \brief     Enter critical section (unprivileged callers only).
    \details   Issues \c SVC_ENTER_CRITICAL, transferring control to the SVC handler.
               The handler elevates privilege, masks all configurable-priority
               interrupts, manages nesting tracking, and acquires the global
               hardware spinlock safely within Handler mode.
    \note      Unprivileged thread mode only. In handler mode or privileged thread
               mode, use the privileged API directly to avoid SVC exception overhead.
    \see       HW_UnprivExitCriticalSection, StkSVCHandlerMain
*/
__stk_forceinline void HW_UnprivEnterCriticalSection()
{
    __asm volatile("SVC %0"
        : /* output: none */
        : "I"(SVC_ENTER_CRITICAL)
        : "memory" /* protect against compiler reordering */
    );
}

/*! \brief     Exit critical section (unprivileged callers only).
    \details   Issues \c SVC_EXIT_CRITICAL, transferring control to the SVC handler.
               The handler decrements the nesting counter in Handler mode. If nesting
               reaches zero, the global hardware spinlock is released and the original
               \c BASEPRI is restored, re-enabling interrupts.
    \note      Unprivileged thread mode only. Must be paired with a preceding
               \c HW_UnprivEnterCriticalSection() call on the same thread context.
    \see       HW_UnprivEnterCriticalSection, StkSVCHandlerMain
*/
__stk_forceinline void HW_UnprivExitCriticalSection()
{
    __asm volatile("SVC %0"
        : /* output: none */
        : "I"(SVC_EXIT_CRITICAL)
        : "memory" /* protect against compiler reordering */
    );
}

/*! \brief     Disable CPU interrupts.
*/
__stk_forceinline void HW_DisableInterrupts()
{
#if (defined(__clang__) && defined(__ARMCOMPILER_VERSION)) || defined(__ICCARM__)
    __asm volatile(STK_ASM_DISABLE_INTERRUPTS ::: "memory");
#else
    __disable_irq();
#endif
}

/*! \brief     Enable CPU interrupts.
*/
__stk_forceinline void HW_EnableInterrupts()
{
#if (defined(__clang__) && defined(__ARMCOMPILER_VERSION)) || defined(__ICCARM__)
    __asm volatile(STK_ASM_ENABLE_INTERRUPTS ::: "memory");
#else
    __enable_irq();
#endif
}

/*! \brief     Check if interrupts are disabled.
    \return    true if interrupts are disabled (PRIMASK bit 0 is set).
*/
__stk_attr_unused
__stk_forceinline bool HW_InterruptsDisabled()
{
#if (defined(__clang__) && defined(__ARMCOMPILER_VERSION)) || defined(__ICCARM__)
    Word primask;
    __asm volatile("MRS %0, primask" : "=r"(primask));
    return ((primask & 1U) != 0U);
#else
    return ((__get_PRIMASK() & 1U) != 0U);
#endif
}

/*! \brief     Enter critical section.
    \return    Session value which has to be supplied to HW_ExitCriticalSection().
*/
__stk_forceinline uint32_t HW_CriticalSectionStart()
{
    const uint32_t ses = __get_PRIMASK();
    HW_DisableInterrupts();

    return ses;
}

/*! \brief     Exit critical section.
    \param[in] ses: Session value obtained by HW_CriticalSectionStart().
*/
__stk_forceinline void HW_CriticalSectionEnd(uint32_t ses)
{
#if (STK_ARCH_CPU_COUNT > 1U)
    // ensure all memory work is finished before re-enabling
    __DSB();
    __set_PRIMASK(ses);
    // synchronization point: any pending interrupt can be serviced immediately at this boundary
    __ISB();
#else
    // single core: a store of this core is seen by an ISR of this core in program order, and a pending exception
    // is taken by the core right after PRIMASK is cleared, so DSB and ISB (pipeline stalls) are not needed,
    // __set_PRIMASK() is also a compiler barrier
    __set_PRIMASK(ses);
#endif
}

/*! \class  ScopedHwIrqLock
    \brief  RAII wrapper over HW_CriticalSectionStart()/HW_CriticalSectionEnd(): masks interrupts (PRIMASK)
            for the lifetime of the object and restores the previous PRIMASK on scope exit (any path).
    \note   Privileged code only (PRIMASK writes are ignored in unprivileged thread mode). It is NOT
            hw::CriticalSection: no nesting counter, no multi-core spin-lock, no SVC path for unprivileged callers.
    \warning Never construct ScopedPrivilegeBoost while this lock is held: SVC can not activate with PRIMASK == 1
            (HardFault). Boost first, lock second (destruction order then drops the lock before privileges).
    \warning Do not use where the section must not be closed by a destructor (scheduler start/stop paths).
    \note   Force-inlined: generates the same code as the explicit Start/End pair.
*/
class ScopedHwIrqLock
{
public:
    __stk_forceinline ScopedHwIrqLock() : m_ses(HW_CriticalSectionStart())
    {}

    __stk_forceinline ~ScopedHwIrqLock()
    {
        HW_CriticalSectionEnd(m_ses);
    }

    ScopedHwIrqLock(const ScopedHwIrqLock &) = delete;
    ScopedHwIrqLock &operator=(const ScopedHwIrqLock &) = delete;

private:
    const uint32_t m_ses;
};

/*! \typedef ScopedDriverLock
    \brief   Lock for the driver's own sections that touch kernel/task state which another core can
             modify concurrently through a sync object (Wake() of a task owned by this core's kernel).
    \note    Single-core: ScopedHwIrqLock (local PRIMASK only, no overhead).
             Multi-core: hw::CriticalSection::ScopedLock, which adds the global cross-core spin-lock that the
             sync primitives hold while calling Wake(), otherwise the tick / forced switch of this core can
             interleave with the remote Wake() and lose or corrupt the task's state flags.
    \note    Privileged code and handler mode only (hw::CriticalSection::Enter() auto-detects the context).
             Never use it inside of HW_SpinLock*() themselves: use ScopedHwIrqLock there.
*/
#if (STK_ARCH_CPU_COUNT > 1U)
typedef hw::CriticalSection::ScopedLock ScopedDriverLock;
#else
typedef ScopedHwIrqLock ScopedDriverLock;
#endif

/*! \brief     Enter low-power/sleep mode.
*/
__stk_forceinline void HW_EnterSleepMode()
{
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk; // disable deep-sleep, go into a WAIT mode (sleep)
    __DSB();                            // ensure store takes effect (see ARM info)
    __WFI();
}

// IAR wrappers for: __atomic_test_and_set, __atomic_clear.
#ifdef __ICCARM__
    #define __ATOMIC_RELAXED __MEMORY_ORDER_RELAXED__
    #define __ATOMIC_CONSUME __MEMORY_ORDER_CONSUME__
    #define __ATOMIC_ACQUIRE __MEMORY_ORDER_ACQUIRE__
    #define __ATOMIC_RELEASE __MEMORY_ORDER_RELEASE__
    #define __ATOMIC_ACQ_REL __MEMORY_ORDER_ACQ_REL__
    #define __ATOMIC_SEQ_CST __MEMORY_ORDER_SEQ_CST__

    __stk_forceinline bool __atomic_test_and_set(volatile bool *ptr, int memorder)
    {
    #ifdef __ICCARM__
      STK_STATIC_ASSERT(sizeof(std::__iar_atomic_flag) == sizeof(bool));
    #endif

        return std::__iar_atomic_flag_test_and_set(ptr, memorder);
    }

    __stk_forceinline void __atomic_clear(volatile bool *ptr, int memorder)
    {
    #ifdef __ICCARM__
      STK_STATIC_ASSERT(sizeof(std::__iar_atomic_flag) == sizeof(bool));
    #endif

        std::__iar_atomic_flag_clear(ptr, memorder);
    }
#endif

#ifdef CONTROL_nPRIV_Msk
/*! \brief     Attempt to acquire a spin-lock without blocking (ARMv7-M / ARMv8-M Mainline: needs LDREX/STREX).
    \details   Uses a GCC built-in atomic test-and-set with acquire memory ordering,
               mapping to an LDREX/STREX sequence on ARMv7-M. If the lock byte was
               already set the operation fails immediately without modifying state.
    \param[in] slock: Spin-lock state variable. Must be \c false (released) initially.
    \retval    true  Lock was free and has been acquired by the caller.
    \retval    false Lock was already held, caller must retry or back off.
    \note      ISR-safe. May be called from both thread and handler mode.
    \note      Pairs with HW_SpinLockUnlock(). Never call HW_SpinLockUnlock() without
               a preceding successful HW_SpinLockTryLock() or HW_SpinLockLock().
    \see       HW_SpinLockLock, HW_SpinLockUnlock
*/
__stk_forceinline bool HW_SpinLockTryLock(volatile bool &slock)
{
    return !__atomic_test_and_set(&slock, __ATOMIC_ACQUIRE);
}

/*! \brief     Release a spin-lock (ARMv7-M / ARMv8-M Mainline).
    \details   Issues a \c dmb ishst barrier to flush all store-buffer writes (including
               scheduler metadata modified under the lock) to the point-of-coherency
               before clearing the lock byte with a GCC atomic clear at release ordering.
               This ensures that any core or bus master that subsequently acquires the
               lock observes all writes made while the lock was held.
    \param[in] slock: Spin-lock state variable previously acquired by the caller.
    \warning   Caller must own the lock. Releasing an unowned lock is an unrecoverable
               error and triggers STK_KERNEL_PANIC(KERNEL_PANIC_SPINLOCK_DEADLOCK).
    \note      ISR-safe.
    \see       HW_SpinLockTryLock, HW_SpinLockLock
*/
__stk_forceinline void HW_SpinLockUnlock(volatile bool &slock)
{
    if (slock == false)
    {
        STK_KERNEL_PANIC(KERNEL_PANIC_SPINLOCK_DEADLOCK); // release attempt of unowned lock
    }

    // ensure all data writes (like scheduling metadata) are flushed before the lock is released:
    // __atomic_clear with __ATOMIC_RELEASE provides the required store-release barrier,
    // the explicit dmb ishst is retained for toolchains that do not lower __ATOMIC_RELEASE
    // to a full DMB on ARMv7-M (e.g. older GCC versions with -mcpu=cortex-m4)
#ifndef __ICCARM__
    __asm volatile("dmb ishst" ::: "memory");
#endif

    __atomic_clear(&slock, __ATOMIC_RELEASE);
}
#elif defined(RP2040_H) || defined(RP2350_H)
// Raspberry RP2040 dual-core M0+ implementation, using Hardware Spinlock 0 (SIO base 0xd0000000 + offset)
#define STK_SIO_SPINLOCK SIO->SPINLOCK31

/*! \brief     Attempt to acquire a spin-lock without blocking (RP2040 dual-core M0+).
    \details   Reads SIO hardware STK_SIO_SPINLOCK. On RP2040 the SIO spinlock register
               returns a non-zero value exactly once per acquisition attempt, a zero
               return means another core holds it. On success the software \a lock flag
               is set to \c true and a full DMB is issued to order all subsequent
               memory accesses behind the acquire point.
    \param[in] slock: Software spin-lock state variable. Reflects lock ownership for
               the local core, the hardware SIO spinlock arbitrates between cores.
    \retval    true  Hardware spinlock was free and has been acquired by the caller.
    \retval    false Hardware spinlock was already held by the other core.
    \note      ISR-safe.
    \note      Uses SIO STK_SIO_SPINLOCK. Do not use STK_SIO_SPINLOCK anywhere else
               in the application.
    \see       HW_SpinLockLock, HW_SpinLockUnlock
*/
__stk_forceinline bool HW_SpinLockTryLock(volatile bool &slock)
{
    bool success = (STK_SIO_SPINLOCK == 0 ? false : ((slock) = true, true));
    __stk_dmb();

    return success;
}

/*! \brief     Release a spin-lock (RP2040 dual-core M0+).
    \details   Issues a DMB to drain pending stores, clears the software \a lock flag,
               then writes any value to SIO STK_SIO_SPINLOCK to release the hardware spinlock.
               The hardware register must be written last: once released, the other core
               may immediately acquire and begin modifying shared state, so all local
               writes must be complete and visible before that point.
    \param[in] slock: Software spin-lock state variable previously acquired by the caller.
    \warning   Caller must own the lock. Releasing an unowned lock is an unrecoverable
               error and triggers STK_KERNEL_PANIC(KERNEL_PANIC_SPINLOCK_DEADLOCK).
               Only the software \a lock flag is verified at runtime, the hardware SIO
               spinlock state is not independently checked. Both layers must be consistent:
               a bug that sets \a lock without acquiring STK_SIO_SPINLOCK, or acquires
               STK_SIO_SPINLOCK without setting \a lock, will bypass this guard silently.
    \note      ISR-safe.
    \see       HW_SpinLockTryLock, HW_SpinLockLock
*/
__stk_forceinline void HW_SpinLockUnlock(volatile bool &slock)
{
    if (!slock)
        STK_KERNEL_PANIC(KERNEL_PANIC_SPINLOCK_DEADLOCK); // release attempt of unowned lock

    __stk_dmb();
    (slock) = false;
    STK_SIO_SPINLOCK = 1; // writing any value releases the hardware lock
}

#undef STK_SIO_SPINLOCK
#else // !RP2040_H
// Standard single-core Cortex-M0 implementation:

/*! \brief     Attempt to acquire a spin-lock without blocking (Cortex-M0, single-core).
    \details   On Cortex-M0/M0+ there is no LDREX/STREX, so atomicity is achieved by
               raising a critical section (PRIMASK) around the test-and-set. If the lock
               is already held the critical section is released immediately and the
               function returns false with no side-effects. On success a DMB is issued
               before releasing the critical section to ensure the lock acquisition is
               visible to any bus master before the caller proceeds.
    \param[in] slock: Spin-lock state variable. Must be \c false (released) initially.
    \retval    true  Lock was free and has been acquired by the caller.
    \retval    false Lock was already held, caller must retry or back off.
    \note      ISR-safe, but temporarily disables interrupts during the test-and-set.
    \see       HW_SpinLockLock, HW_SpinLockUnlock
*/
__stk_forceinline bool HW_SpinLockTryLock(volatile bool &slock)
{
    const ScopedHwIrqLock cs_;

    if (slock)
    {
        return false;
    }

    slock = true;
    __stk_dmb(); // ordered before the destructor re-enables interrupts

    return true;
}

/*! \brief     Release a spin-lock (Cortex-M0, single-core).
    \details   Issues a DMB to ensure all writes made while the lock was held are
               visible to the bus before clearing the lock flag. No critical section is
               needed for the store itself since a single-byte write on Cortex-M0 is
               inherently atomic with respect to the local core.
    \param[in] slock: Spin-lock state variable previously acquired by the caller.
    \warning   Caller must own the lock. Releasing an unowned lock is an unrecoverable
               error and triggers STK_KERNEL_PANIC(KERNEL_PANIC_SPINLOCK_DEADLOCK).
    \note      ISR-safe.
    \see       HW_SpinLockTryLock, HW_SpinLockLock
*/
__stk_forceinline void HW_SpinLockUnlock(volatile bool &slock)
{
    if (!slock)
        STK_KERNEL_PANIC(KERNEL_PANIC_SPINLOCK_DEADLOCK); // release attempt of unowned lock

    __stk_dmb();
    slock = false;
}
#endif // CONTROL_nPRIV_Msk

/*! \brief     Acquire a spin-lock, blocking until it becomes available.
    \details   Calls HW_SpinLockTryLock() in a tight retry loop. On each failed attempt
               \c __stk_relax_cpu() (typically a \c NOP or \c YIELD hint) is executed to
               reduce bus contention before the next try. The retry budget is
               \c s_StkSpinlockTimeoutIters iterations, derived from
               \c STK_SPINLOCK_TIMEOUT_US and the real core clock by
               HW_InitSpinlockTimeout() (see there): if the lock has not been acquired by
               the time the counter expires, the kernel invariant has been violated (the
               lock owner exited without releasing) and STK_KERNEL_PANIC() is called with
               \c KERNEL_PANIC_SPINLOCK_DEADLOCK.
    \param[in] slock: Spin-lock state variable. Must be \c false (released) initially.
    \note      ISR-safe. The timeout represents a roughly constant wall-clock duration
               (STK_SPINLOCK_TIMEOUT_US) rather than a fixed iteration count, so it no
               longer needs re-tuning when optimization level, LTO, or core clock speed
               change.
    \warning   Must not be called while already holding the same \a lock - the M0 fallback
               implementation uses a critical section internally and will deadlock.
    \see       HW_SpinLockTryLock, HW_SpinLockUnlock, HW_InitSpinlockTimeout
*/
__stk_forceinline void HW_SpinLockLock(volatile bool &slock)
{
    uint32_t timeout_itrs = s_StkSpinlockTimeoutIters;
    while (!HW_SpinLockTryLock(slock))
    {
        if (--timeout_itrs == 0U)
        {
            // invariant violated: the lock owner exited without releasing
            STK_KERNEL_PANIC(KERNEL_PANIC_SPINLOCK_DEADLOCK);
        }
        __stk_relax_cpu();
    }
}

/*! \brief  Get current exception (not 0 if inside ISR).
    \note   On ARM Cortex-M, reading IPSR from unprivileged mode silently returns 0.
    \return Exception number (Handler Mode) or 0 (Thread Mode).
*/
__stk_forceinline Word HW_GetCurrentException()
{
    return __get_IPSR();
}

/*! \brief  Check if caller is in Handler Mode (IPSR != 0), i.e. inside ISR.
*/
__stk_forceinline bool HW_IsHandlerMode()
{
    return (HW_GetCurrentException() != 0U);
}

/*! \brief  Check if caller context is Privileged (nPRIV == 0).
    \note   ARM Cortex-M0 is always Privileged, M0 does not support privileges.
*/
__stk_forceinline bool HW_IsPrivilegedContext()
{
#ifdef CONTROL_nPRIV_Msk
    return ((__get_CONTROL() & CONTROL_nPRIV_Msk) == 0U);
#else
    return true;
#endif
}

/*! \brief  Get SP of the calling process.
    \return SP register value.
*/
__stk_forceinline Word HW_GetCallerSP()
{
    // use SP (R13) directly: __get_PSP() returns 0 in unprivileged thread mode
    Word sp;
    __asm volatile("MOV %0, SP" : "=r" (sp));
    return sp;
}

/*! \brief Schedule context switch via the PendSV interrupt.
*/
__stk_forceinline void HW_ScheduleContextSwitch()
{
    SCB->ICSR = SCB_ICSR_PENDSVSET_Msk;
}

/*! \brief Clear FPU state.
*/
__stk_forceinline void HW_ClearFpuState()
{
#if STK_CORTEX_M_FPU
    __set_CONTROL(__get_CONTROL() & ~CONTROL_FPCA_Msk);
#endif
}

/*! \brief   Enable full hardware Floating Point Unit (FPU) access across privilege modes and TrustZone domains.
    \details Configures Coprocessor Access Control Registers (CPACR, NSACR) to grant full Secure and Non-Secure
             access to CP10 and CP11 coprocessors. Enables automatic and lazy FP state preservation (`ASPEN`,
             `LSPEN`) in FPCCR (and FPCCR_NS under TrustZone) to reduce context-switch overhead, and
             permits Unprivileged (User mode) access to FPU registers and FPSCR.
    \note    `TS` (Treat-as-Secure) and `LSPENS` are intentionally not configured here.
    \see     STK_CORTEX_M_FPU, _STK_CORTEX_M_TRUSTZONE
*/
void HW_EnableFullFpuAccess()
{
#if defined(STK_CORTEX_M_FPU) && (STK_CORTEX_M_FPU != 0)

    // Compile-time constant bitmasks
    constexpr uint32_t SCB_CPACR_CP10_FULL_ACCESS = (3UL << 20U); // enable CP10
    constexpr uint32_t SCB_CPACR_CP11_FULL_ACCESS = (3UL << 22U); // enable CP11

    /* -------------------------------------------------------------------------- */
    /* 1. ARMv7-M & ARMv8-M Base: Grant Privileged & Unprivileged Access          */
    /* -------------------------------------------------------------------------- */
    uint32_t cpacr_val = SCB->CPACR;
    cpacr_val |= (SCB_CPACR_CP10_FULL_ACCESS | SCB_CPACR_CP11_FULL_ACCESS);
    SCB->CPACR = cpacr_val;

#if defined(_STK_CORTEX_M_TRUSTZONE)
    constexpr uint32_t SCB_NSACR_CP10_ACCESS = (1UL << 10U); // allow Non-Secure access to CP10
    constexpr uint32_t SCB_NSACR_CP11_ACCESS = (1UL << 11U); // allow Non-Secure access to CP11

    /* -------------------------------------------------------------------------- */
    /* 2. ARMv8-M TrustZone (Secure State Configuration)                          */
    /* -------------------------------------------------------------------------- */

    // grant Non-Secure access to CP10 and CP11
    uint32_t nsacr_val = SCB->NSACR;
    nsacr_val |= (SCB_NSACR_CP10_ACCESS | SCB_NSACR_CP11_ACCESS);
    SCB->NSACR = nsacr_val;

    // grant Full Access in Non-Secure State
    uint32_t ns_cpacr_val = SCB_NS->CPACR;
    ns_cpacr_val |= (SCB_CPACR_CP10_FULL_ACCESS | SCB_CPACR_CP11_FULL_ACCESS);
    SCB_NS->CPACR = ns_cpacr_val;

    // configure Lazy Stacking for Secure & Non-Secure states
    uint32_t fpccr_val = FPU->FPCCR;
    fpccr_val |= (static_cast<uint32_t>(FPU_FPCCR_ASPEN_Msk) | static_cast<uint32_t>(FPU_FPCCR_LSPEN_Msk));
    FPU->FPCCR = fpccr_val;

    uint32_t ns_fpccr_val = FPU_NS->FPCCR;
    ns_fpccr_val |= (static_cast<uint32_t>(FPU_FPCCR_ASPEN_Msk) | static_cast<uint32_t>(FPU_FPCCR_LSPEN_Msk));
    FPU_NS->FPCCR = ns_fpccr_val;

#else
    /* -------------------------------------------------------------------------- */
    /* 3. Non-TrustZone / ARMv7-M FPU Control                                     */
    /* -------------------------------------------------------------------------- */
    uint32_t fpccr_val = FPU->FPCCR;
    fpccr_val |= (static_cast<uint32_t>(FPU_FPCCR_ASPEN_Msk) | static_cast<uint32_t>(FPU_FPCCR_LSPEN_Msk));
    FPU->FPCCR = fpccr_val;
#endif

    // ensure barriers complete FPU configuration before execution proceeds
    __DSB();
    __ISB();

#endif /* defined(STK_CORTEX_M_FPU) && (STK_CORTEX_M_FPU != 0) */
}

/*! \brief  Get core clock frequency.
    \return Frequency in Hz.
*/
__stk_forceinline uint32_t HW_CoreClockFrequency()
{
#if STK_CORE_FREQ_UNIFIED
    return s_StkSystemCoreClock[0];
#else
    return s_StkSystemCoreClock[STK_ARCH_GET_CPU_ID()];
#endif
}

/*! \brief Clear pending switch by PendSV exception.
*/
__stk_forceinline void HW_ClearPendingSwitch()
{
    SCB->ICSR = SCB_ICSR_PENDSVCLR_Msk;
}

/*! \brief Start SysTick timer peripheral.
*/
__stk_forceinline void HW_SysTickStart(uint32_t period_ticks)
{
    const Ticks period_ticks_64 = static_cast<Ticks>(period_ticks);

#if STK_SYSVIEW_TIMESTAMP_SYSTICK
    // SysTick may already run (STM32 HAL): keep the timeline of SystemView continuous, the restart cuts the period
    if ((SysTick->CTRL & SysTick_CTRL_ENABLE_Msk) != 0U)
    {
        s_StkSysViewCycles = s_StkSysViewCycles + (SysTick->LOAD - SysTick->VAL);
    }
#endif

    const uint32_t result = SysTick_Config(static_cast<uint32_t>(ConvertTimeUsToClockCycles(HW_CoreClockFrequency(), period_ticks_64)));
    STK_ASSERT(result == 0U);
    STK_UNUSED(result);

    // QEMU workaround (Launchpad Bug #1872237):
    // SysTick_Config() writes VAL=0 before setting ENABLE=1. On QEMU,
    // systick_reload() silently discards VAL writes while ENABLE=0, leaving
    // the internal tick accumulator stale from the previous period;
    // writing VAL=0 here, after ENABLE=1 is already set, forces a correct reload.
    // This is a no-op on real Cortex-M hardware (spec: ARMv7-M ARM B3.3.1)
    SysTick->VAL = 0U;
}

/*! \brief Stop SysTick timer peripheral.
*/
__stk_forceinline void HW_SysTickStop()
{
    SysTick->CTRL = 0U;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
}

/*! \brief  Pause SysTick timer peripheral.
*/
__stk_attr_unused /* can be unused due to configuration */
__stk_forceinline void HW_SysTickDisable()
{
    SysTick->CTRL &= ~SysTick_CTRL_ENABLE_Msk;
}

/*! \brief  Get SysTick current value.
    \return Value of SysTick->VAL register.
*/
__stk_forceinline uint32_t HW_SysTickValue()
{
    return SysTick->VAL;
}

/*! \brief  Get SysTick value after it was disabled.
    \return Value of SysTick->VAL register.
*/
__stk_attr_unused /* can be unused due to configuration */
__stk_forceinline uint32_t HW_SysTickValueAfterDisable()
{
    // is required for QEMU which then resets SysTick->VAL and thus we can't
    // calculate elapsed time correctly
    __DSB();

    // check for a QEMU case and discard elapsed result
    uint32_t ticks = HW_SysTickValue();
    if (ticks == 0U)
    {
        ticks = SysTick->LOAD;
    }

    return ticks;
}

/*! \brief     Get number of elapsed ticks of the current period of SysTick timer peripheral.
    \param[in] ticks: a value of SysTick->VAL register (counts down from SysTick->LOAD).
    \return    Elapsed cycles: SysTick->LOAD - \a ticks.
*/
__stk_attr_unused /* can be unused due to configuration */
__stk_forceinline uint32_t HW_SysTickElapsed(uint32_t ticks)
{
    return SysTick->LOAD - ticks;
}

/*! \brief Rearm SysTick timer peripheral with new period.
    \note  SysTick peripheral becomes enabled.
*/
__stk_attr_unused /* can be unused due to configuration */
__stk_forceinline void HW_SysTickRearm(uint32_t ticks)
{
    SysTick->LOAD  = ticks - 1U;
    SysTick->VAL   = 0U;
    SysTick->CTRL |= SysTick_CTRL_ENABLE_Msk;
}

/*! \brief Enable DWT Cycle Counter (CYCCNT).
*/
__stk_forceinline void HW_DWTEnableCounter()
{
    // enable Trace and Debug blocks (DWT, ITM, ETM, TPIU)
#if defined(CoreDebug)
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
#elif defined(DCB)
    DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
#endif
    __DSB();

    // LAR (Lock Access Register) is mandatory for Cortex-M7 to allow register writes,
    // it is typically not implemented or deprecated on M0, M3, M4, and M33
#if (__CORTEX_M == 7U)
    DWT->LAR = 0xC5ACCE55; // unlock DWT unit using standard CoreSight magic key
    __DSB();
#endif

#if defined(DWT)
    // do not interfere with already enabled and running counter
    if ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) != DWT_CTRL_CYCCNTENA_Msk)
    {
        DWT->CYCCNT = 0U;                     // reset counter value to zero
        DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk; // start counter
    }
#endif
}

/*! \brief   Get current DWT Counter (CYCCNT) value.
    \return  Counter value.
    \warning Counter value is prone to periodic wrapping (32 bit).
*/
__stk_forceinline uint32_t HW_DWTGetCounter()
{
#if defined(DWT)
    return DWT->CYCCNT;
#else
    return 0U;
#endif
}

/*! \brief     Recompute the spin-lock timeout from the current core clock.
    \details   Converts the STK_SPINLOCK_TIMEOUT_US real-time budget into a retry-loop
               iteration count using the conservative (underestimated)
               STK_SPINLOCK_MIN_CYCLES_PER_ITER cost-per-iteration, so the resulting
               timeout means the same real-world duration regardless of optimization
               level, LTO, or core clock configuration. Called once per core from
               Context::Initialize(); safe to call redundantly from multiple cores since
               it is idempotent for a given clock frequency.
    \note      Clamped against a zero/unconfigured clock and against overflow, so a
               misconfigured clock tree cannot produce an immediate false-positive
               KERNEL_PANIC_SPINLOCK_DEADLOCK on the very first lock attempt.
*/
void HW_InitSpinlockTimeout()
{
    const Cycles cycles_budget = ConvertTimeUsToClockCycles(HW_CoreClockFrequency(), STK_SPINLOCK_TIMEOUT_US);
    const Cycles iters = cycles_budget / STK_SPINLOCK_MIN_CYCLES_PER_ITER;

    // floor guards against a zero/not-yet-configured clock; ceiling guards against overflow
    // when narrowing to uint32_t
    s_StkSpinlockTimeoutIters = static_cast<uint32_t>(
        stk::Min(stk::Max(iters, static_cast<Cycles>(0x1000U)), static_cast<Cycles>(0xFFFFFFFFU)));
}

// ----------------------------------------------------------------------------
namespace drv {
// ----------------------------------------------------------------------------

/*! SaveJmp/RestoreJmp ----------------------------------------------------------

    ARM Cortex-M callee-saved registers per the AAPCS ABI:
      r4-r11, sp (r13), lr (r14)

    Both functions are naked so the compiler emits no prologue/epilogue:
      - SaveJmp captures the *caller's* SP and LR before any frame adjustment.
      - RestoreJmp reloads everything and jumps directly to the saved LR, making
        SaveJmp's caller see a non-zero return value (val) as if SaveJmp returned
        a second time.

    Cortex-M0/M0+/M1 (Thumb-1 only):
      STR/LDR with r8-r11/sp/lr cannot be encoded in 16-bit Thumb-1.
      High registers are moved into r1/r2 first, then stored via r0 base.
      SP and LR are also moved into low registers before store/load.

    If FPU is present (STK_CORTEX_M_FPU != 0), FPSCR is also saved/restored
    to preserve the caller's rounding mode and exception flags across the jump.
    The callee-saved VFP data registers (d8-d15 / s16-s31) are NOT saved here -
    the ABI already guarantees they survive any normal call boundary.

    r0 = &f  (first argument)
    r1 = val (second argument, RestoreJmp only)
*/

/*! \struct JmpFrame
    \brief  Callee-saved CPU register snapshot used by SaveJmp() and RestoreJmp().
    \note   Layout matches the AAPCS callee-saved register set: r4-r11, sp, lr.
            If an FPU is present, FPSCR is appended to preserve the caller's
            floating-point rounding mode and exception flags across the jump.
            VFP data registers (d8-d15 / s16-s31) are intentionally excluded -
            the ABI guarantees they survive any normal call boundary.
    \see    SaveJmp, RestoreJmp
*/
struct JmpFrame
{
    Word R4, R5, R6, R7, R8, R9, R10, R11; //!< Callee-saved general-purpose registers.
    Word SP;      //!< Stack pointer of the SaveJmp call site (r13).
    Word LR;      //!< Return address of the SaveJmp call site (r14).
#if STK_CORTEX_M_FPU
    Word FPSCR;   //!< Floating-point status and control register (rounding mode + exception flags).
#endif
#if STK_CORTEX_M_PAC
    Word PAC_R12; //!< PAC signature for the LR register.
#endif
};

/*! \brief     Save callee-saved CPU registers into a JmpFrame.
    \param[in] f: Frame to save the register snapshot into.
    \return    0 when called directly; RestoreJmp() makes this function appear
               to return \a val a second time at the original call site.
    \note      Naked function - the compiler emits no prologue or epilogue,
               ensuring the snapshot reflects the *caller's* true register state.
    \note      MISRA deviation: [STK-DEV-003] Rule 7-5-1, 7-5-2, 6-6-4
               (__attribute__((naked))). Required to capture the caller's true
               SP and return address before any compiler-generated frame
               adjustment. A non-naked wrapper would snapshot the wrapper's
               own frame, producing a broken call chain on RestoreJmp().
    \note      Pair with RestoreJmp().
    \see       RestoreJmp
*/
__stk_attr_naked
int32_t SaveJmp(JmpFrame &/*f*/)
{
    __asm volatile(
    STK_ASM_SYNTAX_UNIFIED

#if (__CORTEX_M >= 3U)
    // Cortex-M3/M4/M7: STMIA stores r4-r11 at r0+0 .. r0+28
    "STMIA r0,  {r4-r11}            \n" // store r4-r11 at offsets 0-28, no writeback
    "STR   SP,  [r0, #32]           \n" // SP at offset 32
    "STR   LR,  [r0, #36]           \n" // LR at offset 36
#else
    // Cortex-M0/M0+/M1: Thumb-1 only
    "STR  r4,  [r0, #0]             \n"
    "STR  r5,  [r0, #4]             \n"
    "STR  r6,  [r0, #8]             \n"
    "STR  r7,  [r0, #12]            \n"
    "MOV  r1,  r8                   \n"
    "STR  r1,  [r0, #16]            \n"
    "MOV  r1,  r9                   \n"
    "STR  r1,  [r0, #20]            \n"
    "MOV  r1,  r10                  \n"
    "STR  r1,  [r0, #24]            \n"
    "MOV  r1,  r11                  \n"
    "STR  r1,  [r0, #28]            \n"
    "MOV  r1,  SP                   \n"
    "STR  r1,  [r0, #32]            \n"
    "MOV  r1,  LR                   \n"
    "STR  r1,  [r0, #36]            \n"
#endif // (__CORTEX_M >= 3U)

#if STK_CORTEX_M_FPU
    "VMRS r1,  FPSCR                \n"
    "STR  r1,  [r0, #40]            \n"
#endif

#if STK_CORTEX_M_PAC
    "PAC   r12, LR, SP              \n" // sign LR using SP as modifier -> R12
    #if STK_CORTEX_M_FPU
    "STR  r12, [r0, #44]            \n" // offset 44 if FPU is present
    #else
    "STR  r12, [r0, #40]            \n" // offset 40 if FPU is absent
    #endif
#endif

    "MOVS r0,  #0                   \n"
    "BX   LR                        \n");

#ifdef __ICCARM__
#pragma diag_suppress=Pe940
    // return value (0) is set in r0 by the asm above ("MOVS r0, #0") per AAPCS;
    // IAR cannot see this through the naked asm, suppress the warning.
    return 0;
#pragma diag_default=Pe940
#endif
}

/*! \brief     Restore callee-saved CPU registers from a JmpFrame and jump back
               to the SaveJmp() call site.
    \param[in] f: Frame previously populated by SaveJmp().
    \param[in] val: Value that SaveJmp() will appear to return at the restored
               call site. Should be non-zero to distinguish a restore from
               an original save (note: this driver passes 0 and tells the two returns apart by
               Context::m_exiting instead).
    \note      Naked noreturn function - execution transfers directly to the
               saved LR; this function never returns to its own caller.
    \note      MISRA deviation: [STK-DEV-003] Rule 7-5-1, 7-5-2, 6-6-4
               (__attribute__((naked))). Required to restore SP and branch to
               the saved return address without any compiler-generated epilogue
               that would corrupt the restored stack state.
    \note      Pair with SaveJmp().
    \warning   Undefined behavior if \a f was not previously initialized by
               a matching SaveJmp() call on the same stack.
    \see       SaveJmp
*/
__stk_attr_naked
void RestoreJmp(JmpFrame &/*f*/, int32_t /*val*/)
{
    __asm volatile(
    STK_ASM_SYNTAX_UNIFIED

#if (__CORTEX_M >= 3U)
    // Cortex-M3/M4/M7: LDMIA loads r4-r11 from offsets 0-28
    "LDR   sp,  [r0, #32]           \n" // restore SP

#if STK_CORTEX_M_FPU
    "LDR   r2,  [r0, #40]           \n" // load saved FPSCR
    "VMSR  FPSCR, r2                \n" // restore rounding mode + flags
#endif

#if STK_CORTEX_M_PAC
    #if STK_CORTEX_M_FPU
    "LDR   r12, [r0, #44]           \n" // load saved PAC signature into R12
    #else
    "LDR   r12, [r0, #40]           \n"
    #endif
#endif

    "LDR   r2,  [r0, #36]           \n" // load saved LR into r2

    #if STK_CORTEX_M_PAC
    "MOV   LR,  r2                  \n" // move to LR for authentication
    "AUT   r12, LR, SP              \n" // authenticate LR using current SP and R12
    "MOV   r2,  LR                  \n" // move validated address back to r2
    #endif

    "LDMIA r0,  {r4-r11}            \n" // restore r4-r11, no writeback
    "MOV   r0,  r1                  \n" // return val
    "BX    r2                       \n"
#else
    // Cortex-M0/M0+/M1: Thumb-1 only
    "LDR  r2,  [r0, #36]            \n"
    "MOV  LR,  r2                   \n"
    "LDR  r2,  [r0, #32]            \n"
    "MOV  SP,  r2                   \n"
    "LDR  r2,  [r0, #28]            \n"
    "MOV  r11, r2                   \n"
    "LDR  r2,  [r0, #24]            \n"
    "MOV  r10, r2                   \n"
    "LDR  r2,  [r0, #20]            \n"
    "MOV  r9,  r2                   \n"
    "LDR  r2,  [r0, #16]            \n"
    "MOV  r8,  r2                   \n"
    "LDR  r4,  [r0, #0]             \n"
    "LDR  r5,  [r0, #4]             \n"
    "LDR  r6,  [r0, #8]             \n"
    "LDR  r7,  [r0, #12]            \n"
    "MOV  r0,  r1                   \n"  // return val
    "BX   LR                        \n"
#endif // (__CORTEX_M >= 3U)
    );
}

// ----------------------------------------------------------------------------
} // namespace drv
// ----------------------------------------------------------------------------

// ############################################################################
#if STK_MPU
// ############################################################################

/*! \class ScopedPrivilegeBoost
    \brief RAII utility to temporarily elevate thread mode execution to privileged status.

    This struct uses an RAII (Resource Acquisition Is Initialization) pattern to boost
    execution privileges on construction via a Supervisor Call (SVC) and drop them back
    to unprivileged status upon destruction.

    \note    **CRITICAL HARDWARE CONSTRAINT:**
             This object **MUST NOT** be instantiated within critical sections where interrupts are
             globally masked via PRIMASK (e.g., \a __disable_irq()). Because \a SVC is a
             configurable-priority exception, executing it while \a PRIMASK == 1 will prevent the
             exception from activating, causing the processor to immediately escalate to a **HardFault**.
             If a critical section is required, utilize \a BASEPRI masking instead, ensuring the
             \a SVCall priority remains unmasked.

    \warning Do not allocate this object on a heap that requires unprivileged access. It is
             designed strictly for local stack allocation within a specific block scope.
*/
struct ScopedPrivilegeBoost
{
    /*! \brief Constructs the boost object and elevates current thread privileges.

        Triggers a synchronous \a SVC exception SVC_BOOST_PRIV. SVC_BOOST_PRIV handler
        clears the \a CONTROL_nPRIV_Msk bit in the CONTROL register.
    */
    explicit ScopedPrivilegeBoost();

    /*! \brief Destructs the boost object, restoring unprivileged thread execution.

        __set_CONTROL flushes the instruction pipeline immediately after updating
        the \a CONTROL register to guarantee that all subsequent instructions are
        fetched and executed under the restricted unprivileged context.
    */
    ~ScopedPrivilegeBoost()
    {
        // drop privileges and flush pipeline (__set_CONTROL also issues __ISB)
        __set_CONTROL(__get_CONTROL() | CONTROL_nPRIV_Msk);
    }
};

/*! \brief Definition of the privilege boost constructor inside the secure shared code region.

    This constructor triggers the synchronous \a SVC exception to acquire privileged status.

    \note   **MPU & CONTROL FLOW INTEGRITY (CFI) ENFORCEMENT:**
            - This method is explicitly mapped within \a STK_MPU_SHARED_CODE_SECTION, which is
              configured as **Read-Only (RO)** for non-privileged tasks to prevent tampering or
              code injection.
            - \a SVC handler enforces CFI by validating that stacked Program Counter (\a frame->PC)
              originates strictly from within this secure address window.
            - Because the Cortex-M hardware automatically stacks the \a PC register of the *next*
              sequential instruction following the \a SVC instruction, this function's trailing
              execution context is securely bound within the shared code boundaries to eliminate
              boundary-skipping attacks.
*/
STK_MPU_SHARED_CODE_SECTION
ScopedPrivilegeBoost::ScopedPrivilegeBoost()
{
    // boost privilege via SVC SVC_BOOST_PRIV handler
    __asm volatile(
        "SVC %0 \n"
        : /* no outputs */
        : "I"(SVC_BOOST_PRIV)
        : "memory"
    );
}

// ----------------------------------------------------------------------------
namespace hw_int {
namespace pmsa {
// ----------------------------------------------------------------------------

/*! \brief     Compute MPU register values for a region without touching hardware.
    \details   Translates a portable, byte-address/byte-size cfg descriptor into the raw
               reg.addr / reg.attr pair written to MPU->RBAR and MPU->RASR (ARMv7-M/PMSAv7)
               or MPU->RBAR and MPU->RLAR (ARMv8-M/PMSAv8) via ApplyRegion(). Pure computation
               only, safe to call with MPU enabled/disabled from any context.
    \param[out] reg: Destination region descriptor to populate (overwritten).
    \param[in] cfg: Region configuration to encode.
    \param[in] region_idx: Target hardware MPU region index. Consumed only on ARMv7-M/PMSAv7
               where it is baked into reg.addr (legacy RBAR REGION field) to allow burst STMIA
               writes. On ARMv8-M/PMSAv8, selection happens via MPU->RNR in ApplyRegion(), so
               region_idx is unused.
    \note      ARMv8-M/PMSAv8: cfg.addr and cfg.size must be 32-byte aligned; cfg.size must be
               non-zero. Violations trigger STK_ASSERT.
    \note      ARMv7-M/PMSAv7: cfg.size must be a power of two; cfg.addr must be aligned to
               cfg.size. Violations trigger STK_ASSERT. Setting cfg.size == 0 generates a
               disabled region descriptor (RASR_DISABLED_REGION) for unused task slots.
    \warning   reg layout (addr/attr) is driver-internal; do not reorder or reinterpret
               independently of ApplyRegion().
    \see       ApplyRegion, ConfigureStatic
*/
void ConfigureRegion(MpuRegion &reg, const struct MpuRegionConfig &cfg, uint32_t region_idx);

/*! \brief     Configure and apply a full table of static (non-task) MPU regions.
    \details   Disables MPU, writes cfg_list[i] to hardware region index i for i in [0, cfg_count),
               disables remaining static slots in [cfg_count, STK_CORTEX_M_MPU_TASK_REGION_IDX)
               to clear stale entries, then re-enables MPU with control_flags (e.g.,
               MPU_CTRL_PRIVDEFENA_Msk). Intended for boot-time setup of global regions.
    \param[in] cfg_list: Array of region configurations (cfg_list[i] maps to region i).
    \param[in] cfg_count: Number of entries in cfg_list. Must be <= STK_CORTEX_M_MPU_TASK_REGION_IDX.
    \param[in] control_flags: MPU_CTRL bits to set on enable (e.g., PRIVDEFENA_Msk).
    \param[in] non_secure: (ARMv8-M TrustZone) Target Non-Secure MPU alias when true.
    \see       ConfigureRegion, ApplyRegion, Enable
*/
void ConfigureStatic(const MpuRegionConfig cfg_list[], size_t cfg_count, uint32_t control_flags,
    bool non_secure);

/*! \brief     Configure per-task MPU region shadow table consumed during context switches.
    \details   Writes cfg_list[i] into task_mpu.region[i] (hardware region
               STK_CORTEX_M_MPU_TASK_REGION_IDX + i) for i in [0, cfg_count), then fills
               remaining slots in [cfg_count, TaskMpu::NUM_REGIONS) with disabled-region
               descriptors. Pure shadow-table computation; live registers are updated
               during context switches via STK_ASM_BLOCK_MPU_STACK_GUARD.
    \param[in] task_mpu: Target TaskMpu instance reference.
    \param[in] cfg_list: Array of region configurations (cfg_list[i] maps to region[i]).
    \param[in] cfg_count: Number of entries in cfg_list. Must be <= TaskMpu::NUM_REGIONS.
    \param[in] overrider: Event overrider interface pointer.
    \param[in] non_secure: (ARMv8-M TrustZone) Target MPU_NS alias when true; ignored on ARMv7-M.
*/
#if STK_MPU_STACK_GUARD
void ConfigureDynamic(TaskMpu &task_mpu, const struct MpuRegionConfig cfg_list[], const size_t cfg_count,
    IPlatform::IEventOverrider *overrider, bool non_secure);
#endif // STK_MPU_STACK_GUARD

/*! \brief     Write a computed region descriptor to a live MPU region slot.
    \details   Sets MPU->RNR = index, then writes reg.addr to MPU->RBAR and reg.attr to
               MPU->RASR (ARMv7-M) or MPU->RLAR (ARMv8-M).
    \param[in] reg: Region descriptor populated by ConfigureRegion().
    \param[in] index: Target hardware MPU region index (written to MPU->RNR). On ARMv7-M,
               this must match region_idx passed to ConfigureRegion() due to address encoding.
    \param[in] non_secure: (ARMv8-M TrustZone) Target MPU_NS alias when true; ignored on ARMv7-M.
    \warning   Does not manage barriers or enable/disable state. Callers should bracket batch
               writes with Enable(false, ...) and Enable(true, ...).
    \see       ConfigureRegion, Enable, ConfigureStatic
*/
void ApplyRegion(const MpuRegion &reg, uint32_t index, bool non_secure);

/*! \brief     Disable a single MPU region slot.
    \param[in] index: Region index to disable (written to MPU->RNR).
    \param[in] non_secure: (ARMv8-M TrustZone) Target Non-Secure MPU alias when true.
    \note      Writes RASR_DISABLED_REGION / RLAR_DISABLED_REGION at index. Slot remains
               available for future ApplyRegion() calls.
    \see       ApplyRegion, ConfigureStatic
*/
void DisableRegion(uint32_t index, bool non_secure);

/*! \brief     Enable or disable the MPU and MemManage fault reporting globally.
    \details   On enable: writes control_flags | MPU_CTRL_ENABLE_Msk to MPU->CTRL and sets
               SCB->SHCSR.MEMFAULTENA. On disable: clears SHCSR.MEMFAULTENA before clearing
               MPU_CTRL_ENABLE_Msk. Emits DMB before and DSB+ISB after pipeline sync.
    \param[in] enable: True to enable MPU, false to disable.
    \param[in] control_flags: Extra bits OR'd into MPU->CTRL on enable (e.g., MPU_CTRL_PRIVDEFENA_Msk).
    \param[in] non_secure: (ARMv8-M TrustZone) Target MPU_NS / SCB_NS aliases when true; ignored on ARMv7-M.
    \note      Typically used to bracket ApplyRegion() batches: Enable(false) before, Enable(true) after.
    \see       ApplyRegion, DisableRegion, ConfigureStatic
*/
void Enable(bool enable, uint32_t control_flags, bool non_secure);

// ############################################################################
#if STK_ARCH_ARMV8_M
// ############################################################################

/*! \var     MAIR0_PMSAV8_INIT.
    \brief   ARM MAIR0 memory profile attribute map:
             Attr0 [7:0]   = 0x00 (Device-nGnRnE)
             Attr1 [15:8]  = 0x04 (Device-nGnRE / Normal Non-Cacheable)
             Attr2 [23:16] = 0x44 (Normal Write-Through Cacheable)
             Attr3 [31:24] = 0xFF (Normal Write-Back Cacheable)
*/
constexpr uint32_t MAIR0_PMSAV8_INIT = 0xFF440400U;

/*! \var     MAIR1_PMSAV8_INIT.
    \brief   MPU MAIR1 register configuration: Reserved/Unused by EMpuType indices.
    \see     EMpuType
*/
constexpr uint32_t MAIR1_PMSAV8_INIT = 0x00000000U;

/*! \var     RLAR_ENABLE_FLAG
    \brief   MPU Region Limit Address Register enable bit mask (Bit 0).
             Writing 1 enables the region in hardware; writing 0 disables region matching.
*/
constexpr Word RLAR_ENABLE_FLAG = (1U << 0U);

/*! \fn      RBAR_DISABLED_REGION
    \brief   Generates a safe non-zero base address word for disabled/inactive MPU regions.
    \details Returns SCB->VTOR (Vector Table Base / RAM Base) rather than 0x00000000.
             This prevents hardware execution overlap hazards and transient IACCVIOL hard faults
             during burst multi-register store operations (STMIA) on ARMv8-M (PMSAv8) platforms.
    \param   region_idx: Index of the target MPU region (reserved for API parity).
    \return  Word containing the safe memory base address for disabled slots.
*/
__stk_forceinline Word RBAR_DISABLED_REGION(uint32_t region_idx)
{
    STK_UNUSED(region_idx);
    return SCB->VTOR;
}

/*! \var     RLAR_DISABLED_REGION
    \brief   Default Limit Address Register state for disabled regions.
    \details Clears the EN bit (Bit 0) and limit address to 0, ensuring the PMSAv8
             hardware engine ignores this region during memory access evaluation.
*/
constexpr Word RLAR_DISABLED_REGION = 0U;

// ############################################################################
#else // !STK_ARCH_ARMV8_M
// ############################################################################

/*! \var     RASR_ENABLE_FLAG
    \brief   MPU Region Attribute and Size Register enable bit mask (Bit 0).
             Writing 1 enables the region in hardware; writing 0 disables the region completely.
*/
constexpr Word RASR_ENABLE_FLAG = (1U << 0U);

/*! \fn      RBAR_DISABLED_REGION
    \brief   Generates the default Base Address Register word for an inactive ARMv7-M MPU region slot.
    \details Sets `VALID` (Bit 4) and writes `region_idx` into bits [3:0]. This allows direct
             register assignment or burst writing to target the region number explicitly without
             requiring a separate write to `MPU->RNR`.
    \param   region_idx: Index of the target MPU region (0 to 15).
    \return  Word formatted as `(VALID=1 | region_idx)` with base address zeroed out.
*/
constexpr Word RBAR_DISABLED_REGION(uint32_t region_idx) { return (1U << 4U) | (region_idx & 0xFU); }

/*! \var     RASR_DISABLED_REGION
    \brief   Default Attribute and Size Register state for disabled ARMv7-M regions.
    \details Writing 0 clears the `ENABLE` bit (Bit 0) along with size and access fields,
             causing the PMSAv7 hardware to bypass region checking for this slot.
*/
constexpr Word RASR_DISABLED_REGION = 0U;

// ############################################################################
#endif // STK_ARCH_ARMV8_M
// ############################################################################

// ----------------------------------------------------------------------------
} // namespace pmsa
} // namespace hw_int
// ----------------------------------------------------------------------------

/*! \brief   Default inactive/disabled MPU region configuration instance.
    \details Represents an unmapped region descriptor (address 0, size 0, no access permissions,
             strongly-ordered memory type) used to clear or reset unused hardware MPU slots.
    \see     MpuRegionConfig, STK_MPU
*/
constexpr MpuRegionConfig s_StkDisabledMpuRegion =
{
    .addr        = 0U,                             //!< Base memory address (0).
    .size        = 0U,                             //!< Region size in bytes (0).
    .access_perm = hw::mpu::ACCESS_NONE,           //!< Disallow all read/write accesses.
    .mem_type    = hw::mpu::TYPE_STRONGLY_ORDERED, //!< Strongly-ordered memory attribute.
    .share       = hw::mpu::SHARE_NON,             //!< Non-shareable domain attribute.
    .exec        = hw::mpu::EXEC_ALLOWED           //!< Instruction execution permission attribute.
};

// ############################################################################
#endif // STK_MPU
// ############################################################################

/*! \struct  Context
    \brief   Internal context of the platform driver (one instance per core, see s_StkPlatformContext).
    \details Holds the state of the driver: stack pointers shared with the kernel (via PlatformContext), the
             tickless idle bookkeeping, the nesting state of critical sections of unprivileged tasks, the event
             overriders and the saved context of the exit point.
*/
struct Context final : public PlatformContext
{
    typedef IPlatform::IEventOverrider eovrd_t;

    constexpr Context() : PlatformContext(), m_exit_buf(), m_overrider(nullptr),
    #if STK_CORTEX_M_TRUSTZONE_FRAME
        m_overrider_ns(nullptr),
    #endif
    #if STK_TICKLESS_IDLE
        m_sleep_ticks(0), m_resume_ticks(0), m_sleep_error(0U),
    #endif
        m_csu(0U), m_csu_nesting(0U), m_started(false), m_exiting(false)
    {}

    /*! \brief     Initialize the context and validate the layout assumptions of the assembly code.
        \param[in] handler: Kernel event handler (tick, switch and exit requests).
        \param[in] service: Kernel service instance.
        \param[in] exit_trap: Stack of the exit trap, the context which is switched to when scheduling ends.
        \param[in] resolution_us: Tick resolution (microseconds).
    */
    void Initialize(IPlatform::IEventHandler *handler, IKernelService *service, Stack *exit_trap,
        uint32_t resolution_us)
    {
        InitializeBase(handler, service, exit_trap, resolution_us);

        STK_STATIC_ASSERT_DESC_N(SP, offsetof(Stack, SP) == 0U,
            "expect Stack::SP member at offset of 0 (first member)");
    #if STK_MPU
        STK_STATIC_ASSERT_DESC_N(mpu,
            (STK_MPU_TASK_REGIONS <= 4U)
                ? ((STK_CORTEX_M_MPU_TASK_REGION_IDX % 4U) <= (4U - STK_MPU_TASK_REGIONS))
                : ((STK_CORTEX_M_MPU_TASK_REGION_IDX % 4U) == 0U),
            "STK_CORTEX_M_MPU_TASK_REGION_IDX is not aligned correctly for the RNR-relative "
            "alias burst write at the configured STK_MPU_TASK_REGIONS width");
        STK_STATIC_ASSERT_DESC_N(mpu_task_regions,
            (STK_MPU_TASK_REGIONS == 2U) || (STK_MPU_TASK_REGIONS == 4U) || (STK_MPU_TASK_REGIONS == 6U) ||
            (STK_MPU_TASK_REGIONS == 8U) || (STK_MPU_TASK_REGIONS == 12U) || (STK_MPU_TASK_REGIONS == 16U),
            "STK_MPU_TASK_REGIONS must be defined as 2, 4, 6, 8, 12 or 16");
        #ifdef _STK_CORTEX_M_TRUSTZONE
        STK_STATIC_ASSERT_DESC_N(mpu_ns,
            (STK_MPU_TASK_REGIONS_NS <= 4U)
                ? ((STK_CORTEX_M_MPU_TASK_REGION_IDX_NS % 4U) <= (4U - STK_MPU_TASK_REGIONS_NS))
                : ((STK_CORTEX_M_MPU_TASK_REGION_IDX_NS % 4U) == 0U),
            "STK_CORTEX_M_MPU_TASK_REGION_IDX_NS is not aligned correctly for the RNR-relative "
            "alias burst write at the configured STK_MPU_TASK_REGIONS_NS width");
        STK_STATIC_ASSERT_DESC_N(mpu_task_regions_ns,
            (STK_MPU_TASK_REGIONS_NS == 2U) || (STK_MPU_TASK_REGIONS_NS == 4U) || (STK_MPU_TASK_REGIONS_NS == 6U) ||
            (STK_MPU_TASK_REGIONS_NS == 8U) || (STK_MPU_TASK_REGIONS_NS == 12U) || (STK_MPU_TASK_REGIONS_NS == 16U),
            "STK_MPU_TASK_REGIONS_NS must be defined as 2, 4, 6, 8, 12 or 16");
        #endif
        // make sure linker declares __stk_mpu_shared_xxx regions correctly, i.e. code and data
        // sections must contain data
        STK_ASSERT(hw::PtrToWord(__stk_mpu_shared_code_end) - hw::PtrToWord(__stk_mpu_shared_code_start) > 0U);
        STK_ASSERT(hw::PtrToWord(__stk_mpu_shared_data_end) - hw::PtrToWord(__stk_mpu_shared_data_start) > 0U);
    #endif

        m_csu            = 0U;
        m_csu_nesting    = 0U;
        m_started        = false;
        m_exiting        = false;
    #if STK_TICKLESS_IDLE
        m_sleep_ticks    = 0;
        m_sleep_error    = 0U;
    #endif

        // initialize system clock if user-side code has not yet done it
        if (s_StkSystemCoreClock[0] == 0U)
        {
            for (uint8_t i = 0U; i < STK_STATIC_ARRAY_SIZE(s_StkSystemCoreClock); ++i)
            {
                s_StkSystemCoreClock[i] = SystemCoreClock;
            }
        }

        HW_InitSpinlockTimeout();

        // SystemView reads CYCCNT directly for its timestamps
    #if (__CORTEX_M > 1) && (STK_TICKLESS_USE_ARM_DWT || (STK_SEGGER_SYSVIEW && !STK_SYSVIEW_TIMESTAMP_SYSTICK))
        HW_DWTEnableCounter();
    #endif

    #if STK_SEGGER_SYSVIEW
        SEGGER_SYSVIEW_Init(
            HW_CoreClockFrequency(),
            HW_CoreClockFrequency(),
            nullptr,
            drv::SendSysDesc);
    #endif
    }

    /*! \brief         Notify the kernel about a tick, pend PendSV if it requests a context switch.
        \param[in,out] ticks: (tickless idle only) in: ticks of the elapsed period, out: ticks until the next
                       interrupt which the kernel wants.
    */
#if STK_TICKLESS_IDLE
    __stk_forceinline void OnTick(Timeout &ticks)
#else
    __stk_forceinline void OnTick()
#endif
    {
        if (m_handler->OnTick(m_stack_idle, m_stack_active
        #if STK_TICKLESS_IDLE
            , ticks
        #endif
        ))
        {
            HW_ScheduleContextSwitch();
        }
    }

    /*! \brief Process the tick: notify the kernel and (tickless idle) re-arm SysTick if the period changed.
        \note  Runs in the SysTick handler, also available to the application through PlatformArmCortexM::ProcessTick().
    */
    __stk_forceinline void ProcessTick()
    {
    #if (STK_ARCH_CPU_COUNT > 1U)
        // multi-core: serialize with Wake() issued by another core on tasks of this kernel (see ScopedDriverLock),
        // restores the interrupt state of the ISR on scope exit
        const ScopedDriverLock cs_;
    #else
        HW_DisableInterrupts();
    #endif

    #if STK_TICKLESS_IDLE
        Timeout ticks = m_sleep_ticks;

        OnTick(ticks);

        // re-arm SysTick only if tick period changed
        if (ticks != m_sleep_ticks)
        {
            m_sleep_ticks = ReloadTickPeriod(ticks);
        }
    #else
        OnTick();
    #endif // STK_TICKLESS_IDLE

    #if (STK_ARCH_CPU_COUNT <= 1U)
        HW_EnableInterrupts();
    #endif
    }

#if STK_EXTERNAL_TICK && STK_TICKLESS_IDLE
    //! Tick from the application's clock: no hardware timer is touched, the next deadline is returned.
    __stk_forceinline Timeout ProcessExternalTick(Timeout elapsed_ticks)
    {
    #if (STK_ARCH_CPU_COUNT > 1U)
        const ScopedDriverLock cs_;
    #else
        const ScopedHwIrqLock cs_;
    #endif

        Timeout ticks = elapsed_ticks + m_resume_ticks;
        m_resume_ticks = 0;

        OnTick(ticks);
        m_sleep_ticks = ticks; // used by IEventOverrider::OnSleep() and Suspend()

        return ticks;
    }
#endif

    //! Forward a request of a task to switch away (e.g. a task which went to sleep) to the kernel.
    __stk_forceinline void OnForceContextSwitch(TId id)
    {
        if (m_handler->OnForceContextSwitch(id, m_stack_idle, m_stack_active))
        {
            HW_ScheduleContextSwitch();
        }
    }

    /*! \brief     Track entering of a critical section (nesting counter, state to restore, multi-core lock).
        \param[in] current_ses: Interrupt state of the code which enters the section (PRIMASK for privileged,
                   BASEPRI for unprivileged callers). The state of the outermost entry is the one which is restored.
        \note      Interrupts are already masked at this point. Multi-core: the outermost entry also takes the global lock.
    */
    __stk_forceinline void OnEnterCriticalSection(uint32_t current_ses)
    {
        if (m_csu_nesting == 0U)
        {
        #if (STK_ARCH_CPU_COUNT > 1U)
            // ONLY attempt the global spinlock if we aren't already nested;
            // it provides inter-core exclusion only and is redundant on a single core
            HW_SpinLockLock(s_StkCortexmCsuLock);
        #endif

            // store the hardware interrupt state to restore later
            m_csu = current_ses;
        }

        // increase nesting count within a limit
        if (++m_csu_nesting > STK_CS_NESTINGS_MAX)
        {
            // invariant violated: exceeded max allowed number of recursions
            STK_KERNEL_PANIC(KERNEL_PANIC_CS_NESTING_OVERFLOW);
        }
    }

    /*! \brief      Track exiting of a critical section.
        \param[out] restore_ses: Interrupt state to restore, valid only if the function returns 'true'.
        \return    'true' if the outermost section was left (the global lock is released) and the interrupt
                    state has to be restored by the caller.
    */
    __stk_forceinline bool OnExitCriticalSection(uint32_t &restore_ses)
    {
        bool released = false;

        if (m_csu_nesting == 0U)
        {
            // invariant violated: unbalanced Exit, uint8_t would wrap to 255 and the lock would never release
            STK_KERNEL_PANIC(KERNEL_PANIC_CS_NESTING_OVERFLOW);
        }
        --m_csu_nesting;

        if (m_csu_nesting == 0U)
        {
            // capture the state before releasing lock
            restore_ses = m_csu;

        #if (STK_ARCH_CPU_COUNT > 1U)
            // release global lock
            HW_SpinLockUnlock(s_StkCortexmCsuLock);
        #endif

            released = true;
        }

        return released;
    }

    //! Enter a critical section (privileged callers and handlers): mask PRIMASK, then track nesting.
    __stk_forceinline void EnterCriticalSection()
    {
        const uint32_t current_ses = HW_CriticalSectionStart();

        OnEnterCriticalSection(current_ses);
    }

    //! Exit a critical section (privileged callers and handlers), PRIMASK is restored on the outermost exit.
    __stk_forceinline void ExitCriticalSection()
    {
        uint32_t restore_ses;
        if (OnExitCriticalSection(restore_ses))
        {
            HW_CriticalSectionEnd(restore_ses);
        }
    }

    /*! \brief     Start SysTick: the first interrupt is due after one tick period.
        \param[in] elapsed_ticks: (tickless idle only) ticks which are considered elapsed when the interrupt fires.
        \note      Interrupts must be disabled: SysTick can not fire until they are enabled again.
        \note      Does nothing with STK_EXTERNAL_TICK=1: SysTick is not started nor configured, the application
                   drives ticks through IPlatform::ProcessTick() from an interrupt of its own, which must have the
                   lowest priority (STK_CORTEX_M_ISR_PRIORITY_LOWEST) like PendSV.
    */
    void StartTickTimer(Timeout elapsed_ticks)
    {
    #if STK_EXTERNAL_TICK
    #if STK_TICKLESS_IDLE
        // the application arms its timer for this many ticks, nothing is pending from a previous session
        m_sleep_ticks  = elapsed_ticks;
        m_resume_ticks = 0;
    #else
        STK_UNUSED(elapsed_ticks);
    #endif
    #else
        #if STK_TICKLESS_IDLE
        // reset sleep ticks if kernel was restarted
        m_sleep_ticks = elapsed_ticks;
        #else
        STK_UNUSED(elapsed_ticks);
        #endif

        // start SysTick timer (it is yet can't fire an interrupt due to HW_DisableInterrupts)
        HW_SysTickStart(m_tick_resolution);

        // note: Always after SysTick_Config because it may change SysTick priority
        NVIC_SetPriority(SysTick_IRQn, STK_CORTEX_M_ISR_PRIORITY_LOWEST);
    #endif
    }

#if STK_TLS && !STK_INLINE_TLS
    Word GetTls()
    {
        const ScopedHwIrqLock cs_;

        STK_ASSERT(m_stack_active != nullptr);

        return m_stack_active->tls;
    }

    void SetTls(Word tp)
    {
        const ScopedHwIrqLock cs_;

        STK_ASSERT(m_stack_active != nullptr);

        m_stack_active->tls = tp;
    }
#endif // STK_TLS && !STK_INLINE_TLS

    //! Sleep trap body when the application overrides sleeping (IEventOverrider::OnSleep()).
    void OnSleepOverride()
    {
    #if STK_TICKLESS_IDLE
        const Timeout sleep_ticks = m_sleep_ticks;
    #else
        const Timeout sleep_ticks = 1;
    #endif

        if (!m_overrider->OnSleep(sleep_ticks))
        {
            HW_EnterSleepMode();
        }
    }

    //! Tick resolution expressed in CPU clock cycles (0 if the core clock is not configured).
    uint32_t GetTickResolutionInClockCycles()
    {
        const Ticks resolution_ticks = static_cast<Ticks>(m_tick_resolution);
        return static_cast<uint32_t>(ConvertTimeUsToClockCycles(HW_CoreClockFrequency(), resolution_ticks));
    }

#if STK_MPU
    /*! \brief     Apply the global MPU configuration of one overrider (IEventOverrider::OnConfigureMpu).
        \param[in] overrider: Overrider of the side which is configured, may be null (nothing is done).
        \param[in] non_secure: 'true' to program MPU_NS (TrustZone Non-Secure side), 'false' for the MPU.
        \note      Privileged code only, interrupts disabled.
    */
    void ConfigureMpuInstance(eovrd_t *overrider, bool non_secure)
    {
        // configure Secure binary side if TrustZone enabled, or just standard
        if (overrider != nullptr)
        {
            const MpuConfig *const cfg = overrider->OnConfigureMpu();

            // OnConfigureMpu() may legitimately return nullptr (no custom global config supplied),
            // treat that the same as MPU_CFG_NONE below.
            if (cfg != nullptr)
            {
            #if STK_CORTEX_M_TRUSTZONE_FRAME
                // MPU_CFG_NONSECURE_MPU selects which hardware MPU instance a config targets
                // (absent = Secure, set = Non-Secure). It must agree with the instance this call
                // is actually configuring (see ConfigureMpu() below), catching a config wired to
                // the wrong overrider (e.g. Secure flags returned from the Non-Secure overrider).
                STK_ASSERT(non_secure == ((cfg->mode & hw::mpu::MPU_CFG_NONSECURE_MPU) != 0U));
            #endif

                if ((cfg->mode & hw::mpu::MPU_CFG_CLEAR_ON_INIT) != 0U)
                {
                    // wipe every hardware region slot (static block + per-task block) so no stale
                    // configuration left behind by a previous run/bootloader survives the static
                    // table applied by ConfigureStatic() below.
                    for (uint32_t index = 0U; index < STK_CORTEX_M_MPU_REGIONS_MAX; ++index)
                    {
                        hw_int::pmsa::DisableRegion(index, non_secure);
                    }
                }

                uint32_t control_flags = 0U;

                if ((cfg->mode & hw::mpu::MPU_CFG_PRIVILEGED_BG_MEM) != 0U)
                {
                    control_flags |= MPU_CTRL_PRIVDEFENA_Msk;
                }

                if ((cfg->mode & hw::mpu::MPU_CFG_IN_FAULTS) != 0U)
                {
                    control_flags |= MPU_CTRL_HFNMIENA_Msk;
                }

                hw_int::pmsa::ConfigureStatic(cfg->regions.GetPtr(), cfg->regions.GetSize(), control_flags, non_secure);
            }
            else
            {
                hw_int::pmsa::Enable(false, 0, non_secure);
            }
        }
    }
#endif // STK_MPU

#if STK_MPU
    //! Apply the global MPU configuration of the application: Secure (or the only) MPU, then MPU_NS if TrustZone is used.
    void ConfigureMpu()
    {
        // configure Secure binary side if TrustZone enabled, or just standard
        ConfigureMpuInstance(m_overrider, false);

    #if STK_CORTEX_M_TRUSTZONE_FRAME
        // configure MPU_NS for Non-Secure binary side
        ConfigureMpuInstance(m_overrider_ns, true);
    #endif
    }
#endif // STK_MPU

    //! Get id of the running task (TID_NONE if unknown), used for fault reporting.
    TId GetCurrentTId() const
    {
	#if STK_STACK_NEEDS_TASK_ID
	    const TId tid = (m_stack_active != nullptr ? m_stack_active->tid : TID_NONE);
	#else
	    const TId tid = TID_NONE;
	#endif

        return tid;
    }

    // defined below (see the documentation at definitions)
    void Start();
    void OnStart();
    void OnStop();
#if STK_TICKLESS_IDLE
    Timeout ReloadTickPeriod(Timeout ticks_requested);
    Timeout Suspend();
    void Resume(Timeout elapsed_ticks);
#endif

    drv::JmpFrame m_exit_buf;       //!< saved context of the exit point
    eovrd_t      *m_overrider;      //!< platform events overrider
#if STK_CORTEX_M_TRUSTZONE_FRAME
    eovrd_t      *m_overrider_ns;   //!< platform events overrider (TrustZone, Non-Secure)
#endif
#if STK_TICKLESS_IDLE
    Timeout       m_sleep_ticks;    //!< sleep ticks of the current session
    Timeout       m_resume_ticks;   //!< STK_EXTERNAL_TICK: ticks of a suspension, not yet given to the kernel
    uint32_t      m_sleep_error;    //!< sleep error which is accounted in the next sleep
#endif
    uint32_t      m_csu;            //!< user critical session
    uint8_t       m_csu_nesting;    //!< depth of user critical session nesting
    volatile bool m_started;        //!< 'true' when in started state
    bool          m_exiting;        //!< 'true' when is exiting the scheduling process
};

/*! \var s_StkPlatformContext
    \brief Shared static context instance.
*/
STK_MPU_KERNEL_DATA_SECTION
Context s_StkPlatformContext[STK_ARCH_CPU_COUNT];

// ****************************************************************************
} // namespace {
// ****************************************************************************

__stk_attr_noinline  // keep out of inlining to preserve stack frame
__stk_attr_noreturn  // never returns - a trap
void STK_PANIC_HANDLER_DEFAULT(EKernelPanicId id)
{
    g_StkLastPanicId = id;

    // disable all maskable interrupts: this prevents scheduler from running again and corrupting state further
    HW_DisableInterrupts();

    // spin forever: with a watchdog active this produces a clean reset, without a watchdog,
    // a debugger can attach and inspect 'id'
    for (;;)
    {
        __stk_relax_cpu();
    }
}

#if !STK_TICKLESS_IDLE
void PlatformArmCortexM::ProcessTick()
{
#ifndef STK_SYSTICK_HANDLER
    GetContext().ProcessTick();
#else
    STK_ASSERT(false); // break in a debug build
#endif
}
#endif // !STK_TICKLESS_IDLE

#if STK_TICKLESS_IDLE
Timeout PlatformArmCortexM::ProcessTick(Timeout elapsed_ticks)
{
#if STK_EXTERNAL_TICK
    STK_ASSERT(GetContext().m_started);
    return GetContext().ProcessExternalTick(elapsed_ticks);
#else
    STK_UNUSED(elapsed_ticks);
    STK_ASSERT(false); // the driver owns the tick
    return 1;
#endif
}
#endif // STK_TICKLESS_IDLE

#if STK_TICKLESS_IDLE
/*! \brief     Re-arm SysTick for a new number of ticks, accounting for the time which already elapsed.
    \details   SysTick has a 24-bit LOAD register, so the request is clamped to what fits. The timer is paused, the
               cycles which passed since the last tick interrupt and the overhead (error) of the previous reload are
               subtracted from the new period, and the timer is restarted. With DWT (STK_TICKLESS_USE_ARM_DWT, ARMv7-M+)
               the cycles which the reload itself consumes are measured and carried over to the next reload
               (m_sleep_error), otherwise a systematic error of about 80 cycles per reload remains.
    \param[in] ticks_requested: Ticks until the next interrupt which the kernel wants.
    \return    Ticks actually armed (clamped), NO_WAIT if the core clock is not configured.
    \note      Must be called with interrupts disabled (tick ISR or Suspend()/Resume() path).
*/
Timeout Context::ReloadTickPeriod(Timeout ticks_requested)
{
    Timeout clamped_ticks;

    const uint32_t SYSTICK_MAX_LOAD = 0x00FFFFFFU; // SysTick LOAD register is 24-bit
    const uint32_t tick_resolution = GetTickResolutionInClockCycles();
    if (tick_resolution != 0U)
    {
        // guard against uint32_t overflow in the reload calculation
        STK_ASSERT((static_cast<uint64_t>(ticks_requested) * tick_resolution) <= UINT32_MAX);

        // clamp ticks_requested so that cpu_ticks_requested fits into 24-bit SysTick LOAD register
        // without clamping large sleep tick counts silently truncate LOAD, causing the timer to fire far too early
        // breaking the timing
        const uint32_t max_ticks = SYSTICK_MAX_LOAD / tick_resolution;
        if (ticks_requested > static_cast<Timeout>(max_ticks))
        {
            clamped_ticks = static_cast<Timeout>(max_ticks);
        }
        else
        {
            clamped_ticks = ticks_requested;
        }

        // start counting how many CPU cycles further instructions take until SysTick timer is enabled again;
        // without DWT we will have tick error of around 80 cycles depending on CPU model and compiler optimization
    #if (__CORTEX_M > 1) && STK_TICKLESS_USE_ARM_DWT
        const uint32_t error = HW_DWTGetCounter();
        __stk_compiler_barrier(); // prevent reordering, we measure all cycles of instructions below this point
    #endif

        // pause SysTick
        HW_SysTickDisable();

        // get already elapsed CPU cycles since SysTick ISR invocation up to SysTick timer stop (see above)
        // to account for them for a new period value
        const uint32_t elapsed_till_stop = HW_SysTickElapsed(HW_SysTickValueAfterDisable());

        // OnTick() should not consume more than next period
        STK_ASSERT(static_cast<Timeout>(elapsed_till_stop / tick_resolution) <= clamped_ticks);

        const uint32_t cpu_ticks_requested = static_cast<uint32_t>(clamped_ticks) * tick_resolution;

        // subtract number of cycles elapsed till SysTick stop + error from previous round
        uint32_t new_load = cpu_ticks_requested - elapsed_till_stop - m_sleep_error;

        // clamp: rearm overhead must never push new_load into underflow
        if (new_load > cpu_ticks_requested)
        {
            new_load = cpu_ticks_requested;
        }

        // reload with elapsed ticks accounted
        HW_SysTickRearm(new_load);

    #if (__CORTEX_M > 1) && STK_TICKLESS_USE_ARM_DWT
        // calculate error: subtract cycles consumed by the rearm sequence itself in the next round
        m_sleep_error = HW_DWTGetCounter() - error;
    #endif
    }
    else
    {
        STK_ASSERT(false);
        clamped_ticks = NO_WAIT;
    }

    // return actual clamped ticks armed
    return clamped_ticks;
}
#endif // STK_TICKLESS_IDLE

/*! \brief   SysTick exception: the kernel tick.
    \details Advances the kernel through Context::ProcessTick(), which may pend PendSV for a context switch. With
             STM32 HAL (HAL_MODULE_ENABLED) the HAL time base is advanced here as well, because the HAL depends on
             SysTick for its delays; in tickless mode by the whole slept period.
*/
#ifdef STK_SYSTICK_HANDLER
extern "C" void STK_SYSTICK_HANDLER()
{
    // the elapsed period must be accounted before the first timestamp of the handler is taken
#if STK_SYSVIEW_TIMESTAMP_SYSTICK
    s_StkSysViewCycles = s_StkSysViewCycles + (SysTick->LOAD + 1U);
#endif

    // start tracing
#if STK_SEGGER_SYSVIEW
    SEGGER_SYSVIEW_RecordEnterISR();
#endif

    Context &ctx = GetContext();

#ifdef HAL_MODULE_ENABLED // STM32 HAL
    // make sure STM32 HAL gets timing information as it depends on SysTick in delaying procedures
    #if STK_TICKLESS_IDLE
    const uint32_t sleep_ticks = static_cast<uint32_t>(ctx.m_sleep_ticks);
    uwTick += (sleep_ticks * ctx.m_tick_resolution);
    #else
    HAL_IncTick();
    #endif

    // STM32 HAL starts SysTick on its initialization that will cause a crash on NULL,
    // therefore use additional check if HAL_MODULE_ENABLED is defined
    if (ctx.m_started)
    {
#else
    {
        // make sure SysTick is enabled by the Kernel::Start(), disable its start anywhere else
        STK_ASSERT(ctx.m_started);
        STK_ASSERT(ctx.m_handler != nullptr);
#endif
        ctx.ProcessTick();
    }

    // stop tracing & send packets to host
#if STK_SEGGER_SYSVIEW
    SEGGER_SYSVIEW_RecordExitISR();
#endif
}
#endif // STK_SYSTICK_HANDLER

/*! \def     STK_SYSVIEW_CALL
    \brief   Call a C function (SysView hook) from the middle of a naked handler.
    \details Preserves everything the AAPCS lets the callee clobber and which the handler may hold live at
             the call: r0-r3, r12 and LR (EXC_RETURN). r4-r11 (including the r7/r11 frame pointers) are
             callee-saved by the AAPCS and therefore not saved here. The frame is 6 words (24 bytes), so
             the 8-byte stack alignment required at a call boundary is preserved.
    \note    Thumb-1 (Cortex-M0/M0+, no STK_CORTEX_M_MANAGE_LR) cannot PUSH r12 and cannot POP into LR,
             both are moved through r0/r1 which are already saved by then.
*/
#if STK_SEGGER_SYSVIEW
    #if STK_CORTEX_M_MANAGE_LR
        #define STK_SYSVIEW_CALL(func)\
            "PUSH       {r0-r3, r12, LR}           \n"\
            "BL         " #func "                  \n"\
            "POP        {r0-r3, r12, LR}           \n"
    #else
        #define STK_SYSVIEW_CALL(func)\
            "PUSH       {r0-r3}                    \n"\
            "MOV        r0, r12                    \n"\
            "MOV        r1, LR                     \n"\
            "PUSH       {r0, r1}                   \n"\
            "BL         " #func "                  \n"\
            "POP        {r0, r1}                   \n"\
            "MOV        r12, r0                    \n"\
            "MOV        LR, r1                     \n"\
            "POP        {r0-r3}                    \n"
    #endif
#endif

#if STK_SEGGER_SYSVIEW
extern "C" __stk_attr_used void StkSystemView_OnContextSwitch(void)
{
    Context &ctx = GetContext();

    // exit from PendSV
    SEGGER_SYSVIEW_RecordExitISR();

    if (ctx.m_stack_idle->tid != SYS_TASK_ID_SLEEP)
    {
        // previous task went idle
        SEGGER_SYSVIEW_OnTaskStopReady(ctx.m_stack_idle->tid.Value, TRACE_EVENT_SWITCH);
    }

    if (ctx.m_stack_active->tid != SYS_TASK_ID_SLEEP)
    {
        // current task resumed execution
        SEGGER_SYSVIEW_OnTaskStartExec(ctx.m_stack_active->tid.Value);
    }
}
#endif

/*! \def     STK_ASM_BLOCK_MPU_STACK_GUARD
    \brief   Set MPU region(s) for a task.
    \note    Must follow the CONTROL register restore (see PrivilegeFrame).
    \note    Burst-copy width depends on \a STK_MPU_TASK_REGIONS: 4 regions transfer
             8 continuous words (region.addr/attr pairs) via r4-r11, 2 regions transfer
             4 continuous words via r4-r7. Either way this writes MPU->RBAR plus the
             RNR-relative alias registers (RBAR_A1[, A2, A3]) starting at
             STK_CORTEX_M_MPU_TASK_REGION_IDX.
    \note    More than 4 regions (6, 8, 12 or 16) cannot fit in a single RBAR-alias burst (hardware
             aliases wrap within a 4-region block), so the write is split into consecutive
             4-region blocks: each block issues an 8-word burst (r4-r11) covering regions
             [IDX+4*N, IDX+4*N+3] (the final block of a 6-region configuration is a shorter
             4-word burst covering just [IDX+4, IDX+5]). Before each block after the first,
             MPU->RNR is advanced to IDX+4*N to select it. Once all blocks are written, RNR is
             restored to STK_CORTEX_M_MPU_TASK_REGION_IDX so the invariant that RNR is parked at
             the task-region base holds for the next context switch's leading alias burst.
    \note    STK_ASM_BLOCK_MPU_S_STACK_GUARD programs the (Secure, or the only) MPU and is
             always defined, sized/indexed by STK_MPU_TASK_REGIONS and
             STK_CORTEX_M_MPU_TASK_REGION_IDX. STK_ASM_BLOCK_MPU_NS_STACK_GUARD programs MPU_NS
             and is only defined when STK_CORTEX_M_TRUSTZONE_FRAME is set; it is sized/indexed
             independently by STK_MPU_TASK_REGIONS_NS and STK_CORTEX_M_MPU_TASK_REGION_IDX_NS
             (own mpu_ns_rnr_idx[4|8|12] operands), so the two MPUs' region counts and base
             indices may differ freely. Both expect r1 to already hold Stack* (see
             STK_ASM_BLOCK_MPU_STACK_GUARD, which sets r1 and then stitches the two together)
             and both clobber r0, r4-r11, r12.
    \warning Logic depends on MpuInfo layout.
*/
#if (STK_MPU_TASK_REGIONS == 2U)
#define STK_ASM_BLOCK_MPU_S_STACK_GUARD\
    "LDR   r0, =%c[mpu_start_of]      \n" /* r0 = &MPU->RBAR */\
    "ADD   r12, r1, %[mpu_reg_of]    \n" /* point to mpu.region[0] */\
    "LDMIA r12, {r4-r7}              \n" /* burst load 4 words */\
    "STMIA r0, {r4-r7}               \n" /* write MPU RBAR..RLAR_A1 (r0 remains anchored) */
#elif (STK_MPU_TASK_REGIONS == 4U)
#define STK_ASM_BLOCK_MPU_S_STACK_GUARD\
    "LDR   r0, =%c[mpu_start_of]      \n" /* r0 = &MPU->RBAR */\
    "ADD   r12, r1, %[mpu_reg_of]    \n" /* point to mpu.region[0] */\
    "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
    "STMIA r0, {r4-r11}              \n" /* write MPU RBAR..RLAR_A3 (r0 remains anchored) */
#elif (STK_MPU_TASK_REGIONS == 6U)
#define STK_ASM_BLOCK_MPU_S_STACK_GUARD\
    "LDR   r0, =%c[mpu_start_of]      \n" /* r0 = &MPU->RBAR */\
    \
    /* Block 1 (Regions 0-3 / 8 words) */\
    "ADD   r12, r1, %[mpu_reg_of]    \n" /* point to mpu.region[0] */\
    "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
    "STMIA r0, {r4-r11}              \n" /* write MPU RBAR..RLAR_A3 */\
    \
    /* Block 2 (Regions 4-5 / 4 words) */\
    "LDR   r12, =%c[mpu_rnr_idx4]     \n" /* r12 = IDX + 4 */\
    "STR   r12, [r0, #-4]            \n" /* MPU->RNR = IDX + 4 (RNR is RBAR - 4) */\
    "ADD   r12, r1, %[mpu_reg4_of]   \n" /* point to mpu.region[4] */\
    "LDMIA r12, {r4-r7}              \n" /* burst load 4 words */\
    "STMIA r0, {r4-r7}               \n" /* write MPU RBAR..RLAR_A1 */\
    \
    /* Restore RNR */\
    "LDR   r12, =%c[mpu_rnr_idx]      \n" /* r12 = IDX */\
    "STR   r12, [r0, #-4]            \n" /* restore MPU->RNR */
#elif (STK_MPU_TASK_REGIONS == 8U)
#define STK_ASM_BLOCK_MPU_S_STACK_GUARD\
    "LDR   r0, =%c[mpu_start_of]      \n" /* r0 = &MPU->RBAR */\
    \
    /* Block 1 (Regions 0-3 / 8 words) */\
    "ADD   r12, r1, %[mpu_reg_of]    \n" /* point to mpu.region[0] */\
    "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
    "STMIA r0, {r4-r11}              \n" /* write MPU RBAR..RLAR_A3 */\
    \
    /* Block 2 (Regions 4-7 / 8 words) */\
    "LDR   r12, =%c[mpu_rnr_idx4]     \n" /* r12 = IDX + 4 */\
    "STR   r12, [r0, #-4]            \n" /* MPU->RNR = IDX + 4 (RNR is RBAR - 4) */\
    "ADD   r12, r1, %[mpu_reg4_of]   \n" /* point to mpu.region[4] */\
    "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
    "STMIA r0, {r4-r11}              \n" /* write MPU RBAR..RLAR_A3 */\
    \
    /* Restore RNR */\
    "LDR   r12, =%c[mpu_rnr_idx]      \n" /* r12 = IDX */\
    "STR   r12, [r0, #-4]            \n" /* restore MPU->RNR */
#elif (STK_MPU_TASK_REGIONS == 12U)
#define STK_ASM_BLOCK_MPU_S_STACK_GUARD\
    "LDR   r0, =%c[mpu_start_of]      \n" /* r0 = &MPU->RBAR */\
    \
    /* Block 1 (Regions 0-3 / 8 words) */\
    "ADD   r12, r1, %[mpu_reg_of]    \n" /* point to mpu.region[0] */\
    "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
    "STMIA r0, {r4-r11}              \n" /* write MPU RBAR..RLAR_A3 */\
    \
    /* Block 2 (Regions 4-7 / 8 words) */\
    "LDR   r12, =%c[mpu_rnr_idx4]     \n" /* r12 = IDX + 4 */\
    "STR   r12, [r0, #-4]            \n" /* MPU->RNR = IDX + 4 (RNR is RBAR - 4) */\
    "ADD   r12, r1, %[mpu_reg4_of]   \n" /* point to mpu.region[4] */\
    "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
    "STMIA r0, {r4-r11}              \n" /* write MPU RBAR..RLAR_A3 */\
    \
    /* Block 3 (Regions 8-11 / 8 words) */\
    "LDR   r12, =%c[mpu_rnr_idx8]     \n" /* r12 = IDX + 8 */\
    "STR   r12, [r0, #-4]            \n" /* MPU->RNR = IDX + 8 */\
    "ADD   r12, r1, %[mpu_reg8_of]   \n" /* point to mpu.region[8] */\
    "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
    "STMIA r0, {r4-r11}              \n" /* write MPU RBAR..RLAR_A3 */\
    \
    /* Restore RNR */\
    "LDR   r12, =%c[mpu_rnr_idx]      \n" /* r12 = IDX */\
    "STR   r12, [r0, #-4]            \n" /* restore MPU->RNR */
#elif (STK_MPU_TASK_REGIONS == 16U)
#define STK_ASM_BLOCK_MPU_S_STACK_GUARD\
    "LDR   r0, =%c[mpu_start_of]      \n" /* r0 = &MPU->RBAR */\
    \
    /* Block 1 (Regions 0-3 / 8 words) */\
    "ADD   r12, r1, %[mpu_reg_of]    \n" /* point to mpu.region[0] */\
    "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
    "STMIA r0, {r4-r11}              \n" /* write MPU RBAR..RLAR_A3 */\
    \
    /* Block 2 (Regions 4-7 / 8 words) */\
    "LDR   r12, =%c[mpu_rnr_idx4]     \n" /* r12 = IDX + 4 */\
    "STR   r12, [r0, #-4]            \n" /* MPU->RNR = IDX + 4 (RNR is RBAR - 4) */\
    "ADD   r12, r1, %[mpu_reg4_of]   \n" /* point to mpu.region[4] */\
    "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
    "STMIA r0, {r4-r11}              \n" /* write MPU RBAR..RLAR_A3 */\
    \
    /* Block 3 (Regions 8-11 / 8 words) */\
    "LDR   r12, =%c[mpu_rnr_idx8]     \n" /* r12 = IDX + 8 */\
    "STR   r12, [r0, #-4]            \n" /* MPU->RNR = IDX + 8 */\
    "ADD   r12, r1, %[mpu_reg8_of]   \n" /* point to mpu.region[8] */\
    "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
    "STMIA r0, {r4-r11}              \n" /* write MPU RBAR..RLAR_A3 */\
    \
    /* Block 4 (Regions 12-15 / 8 words) */\
    "LDR   r12, =%c[mpu_rnr_idx12]    \n" /* r12 = IDX + 12 */\
    "STR   r12, [r0, #-4]            \n" /* MPU->RNR = IDX + 12 */\
    "ADD   r12, r1, %[mpu_reg12_of]  \n" /* point to mpu.region[12] */\
    "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
    "STMIA r0, {r4-r11}              \n" /* write MPU RBAR..RLAR_A3 */\
    \
    /* Restore RNR */\
    "LDR   r12, =%c[mpu_rnr_idx]      \n" /* r12 = IDX */\
    "STR   r12, [r0, #-4]            \n" /* restore MPU->RNR */
#else
    #error "Unsupported region count, allowed - 2, 4, 6, 8, 12, 16!"
#endif

#if STK_CORTEX_M_TRUSTZONE_FRAME
    #if (STK_MPU_TASK_REGIONS_NS == 2U)
    #define STK_ASM_BLOCK_MPU_NS_STACK_GUARD\
        \
        /* Non-Secure Dual MPU (2 regions / 4 words) */\
        "LDR   r0, =%c[mpu_ns_start_of]   \n" /* r0 = &MPU_NS->RBAR */\
        "ADD   r12, r1, %[mpu_ns_reg_of] \n" /* point to mpu_ns.region[0] */\
        "LDMIA r12, {r4-r7}              \n" /* burst load 4 words */\
        "STMIA r0, {r4-r7}               \n" /* write MPU_NS RBAR..RLAR_A1 */
    #elif (STK_MPU_TASK_REGIONS_NS == 4U)
    #define STK_ASM_BLOCK_MPU_NS_STACK_GUARD\
        \
        /* Non-Secure Dual MPU (4 regions / 8 words) */\
        "LDR   r0, =%c[mpu_ns_start_of]   \n" /* r0 = &MPU_NS->RBAR */\
        "ADD   r12, r1, %[mpu_ns_reg_of] \n" /* point to mpu_ns.region[0] */\
        "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
        "STMIA r0, {r4-r11}              \n" /* write MPU_NS RBAR..RLAR_A3 */
    #elif (STK_MPU_TASK_REGIONS_NS == 6U)
    #define STK_ASM_BLOCK_MPU_NS_STACK_GUARD\
        \
        /* Non-Secure Dual MPU (6 regions) */\
        "LDR   r0, =%c[mpu_ns_start_of]   \n" /* r0 = &MPU_NS->RBAR */\
        \
        /* NS Block 1 (Regions 0-3 / 8 words) */\
        "ADD   r12, r1, %[mpu_ns_reg_of] \n" /* point to mpu_ns.region[0] */\
        "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
        "STMIA r0, {r4-r11}              \n" /* write MPU_NS RBAR..RLAR_A3 */\
        \
        /* NS Block 2 (Regions 4-5 / 4 words) */\
        "LDR   r12, =%c[mpu_ns_rnr_idx4]     \n" /* r12 = IDX + 4 */\
        "STR   r12, [r0, #-4]            \n" /* MPU_NS->RNR = IDX + 4 */\
        "ADD   r12, r1, %[mpu_ns_reg4_of]\n" /* point to mpu_ns.region[4] */\
        "LDMIA r12, {r4-r7}              \n" /* burst load 4 words */\
        "STMIA r0, {r4-r7}               \n" /* write MPU_NS RBAR..RLAR_A1 */\
        \
        /* Restore NS RNR */\
        "LDR   r12, =%c[mpu_ns_rnr_idx]      \n" /* r12 = IDX */\
        "STR   r12, [r0, #-4]            \n" /* restore MPU_NS->RNR */
    #elif (STK_MPU_TASK_REGIONS_NS == 8U)
    #define STK_ASM_BLOCK_MPU_NS_STACK_GUARD\
        \
        /* Non-Secure Dual MPU (8 regions) */\
        "LDR   r0, =%c[mpu_ns_start_of]   \n" /* r0 = &MPU_NS->RBAR */\
        \
        /* NS Block 1 (Regions 0-3 / 8 words) */\
        "ADD   r12, r1, %[mpu_ns_reg_of] \n" /* point to mpu_ns.region[0] */\
        "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
        "STMIA r0, {r4-r11}              \n" /* write MPU_NS RBAR..RLAR_A3 */\
        \
        /* NS Block 2 (Regions 4-7 / 8 words) */\
        "LDR   r12, =%c[mpu_ns_rnr_idx4]     \n" /* r12 = IDX + 4 */\
        "STR   r12, [r0, #-4]            \n" /* MPU_NS->RNR = IDX + 4 */\
        "ADD   r12, r1, %[mpu_ns_reg4_of]\n" /* point to mpu_ns.region[4] */\
        "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
        "STMIA r0, {r4-r11}              \n" /* write MPU_NS RBAR..RLAR_A3 */\
        \
        /* Restore NS RNR */\
        "LDR   r12, =%c[mpu_ns_rnr_idx]      \n" /* r12 = IDX */\
        "STR   r12, [r0, #-4]            \n" /* restore MPU_NS->RNR */
    #elif (STK_MPU_TASK_REGIONS_NS == 12U)
    #define STK_ASM_BLOCK_MPU_NS_STACK_GUARD\
        \
        /* Non-Secure Dual MPU (12 regions / 3 blocks) */\
        "LDR   r0, =%c[mpu_ns_start_of]   \n" /* r0 = &MPU_NS->RBAR */\
        \
        /* NS Block 1 (Regions 0-3 / 8 words) */\
        "ADD   r12, r1, %[mpu_ns_reg_of] \n" /* point to mpu_ns.region[0] */\
        "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
        "STMIA r0, {r4-r11}              \n" /* write MPU_NS RBAR..RLAR_A3 */\
        \
        /* NS Block 2 (Regions 4-7 / 8 words) */\
        "LDR   r12, =%c[mpu_ns_rnr_idx4]     \n" /* r12 = IDX + 4 */\
        "STR   r12, [r0, #-4]            \n" /* MPU_NS->RNR = IDX + 4 */\
        "ADD   r12, r1, %[mpu_ns_reg4_of]\n" /* point to mpu_ns.region[4] */\
        "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
        "STMIA r0, {r4-r11}              \n" /* write MPU_NS RBAR..RLAR_A3 */\
        \
        /* NS Block 3 (Regions 8-11 / 8 words) */\
        "LDR   r12, =%c[mpu_ns_rnr_idx8]     \n" /* r12 = IDX + 8 */\
        "STR   r12, [r0, #-4]            \n" /* MPU_NS->RNR = IDX + 8 */\
        "ADD   r12, r1, %[mpu_ns_reg8_of]\n" /* point to mpu_ns.region[8] */\
        "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
        "STMIA r0, {r4-r11}              \n" /* write MPU_NS RBAR..RLAR_A3 */\
        \
        /* Restore NS RNR */\
        "LDR   r12, =%c[mpu_ns_rnr_idx]      \n" /* r12 = IDX */\
        "STR   r12, [r0, #-4]            \n" /* restore MPU_NS->RNR */
    #elif (STK_MPU_TASK_REGIONS_NS == 16U)
    #define STK_ASM_BLOCK_MPU_NS_STACK_GUARD\
        \
        /* Non-Secure Dual MPU (16 regions / 4 blocks) */\
        "LDR   r0, =%c[mpu_ns_start_of]   \n" /* r0 = &MPU_NS->RBAR */\
        \
        /* NS Block 1 (Regions 0-3 / 8 words) */\
        "ADD   r12, r1, %[mpu_ns_reg_of] \n" /* point to mpu_ns.region[0] */\
        "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
        "STMIA r0, {r4-r11}              \n" /* write MPU_NS RBAR..RLAR_A3 */\
        \
        /* NS Block 2 (Regions 4-7 / 8 words) */\
        "LDR   r12, =%c[mpu_ns_rnr_idx4]     \n" /* r12 = IDX + 4 */\
        "STR   r12, [r0, #-4]            \n" /* MPU_NS->RNR = IDX + 4 */\
        "ADD   r12, r1, %[mpu_ns_reg4_of]\n" /* point to mpu_ns.region[4] */\
        "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
        "STMIA r0, {r4-r11}              \n" /* write MPU_NS RBAR..RLAR_A3 */\
        \
        /* NS Block 3 (Regions 8-11 / 8 words) */\
        "LDR   r12, =%c[mpu_ns_rnr_idx8]     \n" /* r12 = IDX + 8 */\
        "STR   r12, [r0, #-4]            \n" /* MPU_NS->RNR = IDX + 8 */\
        "ADD   r12, r1, %[mpu_ns_reg8_of]\n" /* point to mpu_ns.region[8] */\
        "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
        "STMIA r0, {r4-r11}              \n" /* write MPU_NS RBAR..RLAR_A3 */\
        \
        /* NS Block 4 (Regions 12-15 / 8 words) */\
        "LDR   r12, =%c[mpu_ns_rnr_idx12]    \n" /* r12 = IDX + 12 */\
        "STR   r12, [r0, #-4]            \n" /* MPU_NS->RNR = IDX + 12 */\
        "ADD   r12, r1, %[mpu_ns_reg12_of]\n" /* point to mpu_ns.region[12] */\
        "LDMIA r12, {r4-r11}             \n" /* burst load 8 words */\
        "STMIA r0, {r4-r11}              \n" /* write MPU_NS RBAR..RLAR_A3 */\
        \
        /* Restore NS RNR */\
        "LDR   r12, =%c[mpu_ns_rnr_idx]      \n" /* r12 = IDX */\
        "STR   r12, [r0, #-4]            \n" /* restore MPU_NS->RNR */
    #else
        #error "Unsupported region count, allowed - 2, 4, 6, 8, 12, 16!"
    #endif
#endif

#if STK_CORTEX_M_TRUSTZONE_FRAME
    #define STK_ASM_BLOCK_MPU_STACK_GUARD\
        "MOV   r1, " STK_ASM_REG_ST_ACTIVE "          \n" /* r1 = Stack* */\
        STK_ASM_BLOCK_MPU_S_STACK_GUARD\
        STK_ASM_BLOCK_MPU_NS_STACK_GUARD
#else
    #define STK_ASM_BLOCK_MPU_STACK_GUARD\
        "MOV   r1, " STK_ASM_REG_ST_ACTIVE "          \n" /* r1 = Stack* */\
        STK_ASM_BLOCK_MPU_S_STACK_GUARD
#endif

#if STK_ASM_NAKED_NO_LOCALS
/*! \brief   Returns pointers to the Idle and Active stacks of the calling core.
    \details Called (BL) from the naked STK_PENDSV_HANDLER and OnTaskStart on compilers which do not
             allow C statements inside of naked functions (see STK_ASM_NAKED_NO_LOCALS). Follows AAPCS:
             the 64-bit result is returned in r0 (low word = Idle Stack*) and r1 (high word = Active Stack*);
             only r0-r3, r12 and LR are clobbered, r4-r11 are preserved.
    \note    Unmangled name, referenced from asm; __stk_attr_used prevents LTO from discarding it.
*/
extern "C" __stk_attr_used __stk_attr_noinline uint64_t StkCortexmGetStacks()
{
    const Context &ctx = GetContext();

    return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(ctx.m_stack_idle)) |
          (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(ctx.m_stack_active)) << 32);
}
#endif

/*! \brief   PendSV exception: performs the context switch (lowest priority, runs when no other exception is active).
    \details Sequence:
              1. Mask interrupts, get the Idle (outgoing) and Active (incoming) stacks: r3 = Idle, r2 = Active.
              2. Save the outgoing context on its PSP: FPU s16-s31 (if the FPU context is active), r4-r11 and LR,
                 TrustZoneFrame, PrivilegeFrame (CONTROL). The hardware part of the frame was stacked on exception entry.
              3. Store the new top of stack to Idle->SP.
              4. Load the per-task MPU regions of the incoming task (STK_MPU_STACK_GUARD).
              5. Restore the incoming context in the reverse order from Active->SP, then PSP, and return with BX LR
                 (EXC_RETURN): the CPU unstacks the hardware frame and resumes the task.
    \note    Keep in sync with OnTaskStart(), which restores a context without saving one.
    \note    Stack layout: see the file overview, TaskFrame, TrustZoneFrame and PrivilegeFrame.
    \note    MISRA deviation: [STK-DEV-003] Rule 7-5-1, 7-5-2, 6-6-4 (__attribute__((naked))).
*/
extern "C" __stk_attr_naked void STK_PENDSV_HANDLER()
{
#if STK_ASM_NAKED_NO_LOCALS
    // note: no C statements are allowed in the naked function, see STK_ASM_NAKED_NO_LOCALS
#elif (STK_ARCH_CPU_COUNT > 1U)
    // optimize register utilization and prevent compiler from using r4-r11
    // registers before they are saved. Use r12 IPC scratch register for that
    // and calculate offset for p_ctx only once; instruct assembler to use
    // r3, r2 for holding pointers to Idle and Active stacks
    #ifdef __ICCARM__
    register Context *p_ctx       = &GetContext();
    register Stack   *p_st_idle   = p_ctx->m_stack_idle;
    register Stack   *p_st_active = p_ctx->m_stack_active;
    #else
    register Context *p_ctx       __asm("r12") = &GetContext();
    register Stack   *p_st_idle   __asm("r3")  = p_ctx->m_stack_idle;
    register Stack   *p_st_active __asm("r2")  = p_ctx->m_stack_active;
    #endif
#else
    #ifdef __ICCARM__
    register Stack *p_st_idle   = GetContext().m_stack_idle;
    register Stack *p_st_active = GetContext().m_stack_active;
    #else
    register Stack *p_st_idle   __asm("r3") = GetContext().m_stack_idle;
    register Stack *p_st_active __asm("r2") = GetContext().m_stack_active;
    #endif
#endif

    __asm volatile(
    STK_ASM_SYNTAX_UNIFIED

    STK_ASM_DISABLE_INTERRUPTS " \n"

#if STK_ASM_NAKED_NO_LOCALS
    // fetch Idle/Active stack pointers: r3 = Idle, r2 = Active;
    // LR holds EXC_RETURN and must survive the call (push 2 words to keep SP 8-byte aligned);
    // r0-r3 and r12 are scratch at this point (stacked by the hardware on exception entry)
    "PUSH       {r0, LR}         \n"
    "BL         StkCortexmGetStacks \n"
    "MOV        r3, r0           \n" /* Idle   */
    "MOV        r2, r1           \n" /* Active */
    "POP        {r0, r1}         \n"
    "MOV        LR, r1           \n" /* note: POP {LR} is not available in Thumb-1 (M0/M0+) */
#endif

    // start tracing
#if STK_SEGGER_SYSVIEW
    STK_SYSVIEW_CALL(StkSystemView_RecordEnterISR)
#endif

    // save the Secure PSP unconditionally; it is the spine of the entire context
    // frame regardless of whether the task was interrupted inside Secure or
    // Non-Secure code; PSP_NS, CONTROL_NS, and both PSPLIMs are embedded inside
    // the frame (in TrustZoneFrame) so the restore path never needs to branch on
    // EXC_RETURN; the CPU's own EXC_RETURN S-bit in the restored LR selects the
    // correct return world on "BX LR"
    "MRS        r0, PSP          \n"

#if STK_CORTEX_M_FPU
    // Save FP registers.
    "TST        LR, #16          \n" /* test LR for 0xffffffe_, e.g. Thread mode with FP data */

    "IT         EQ               \n" /* if result is positive */
    "VMOVEQ.F32 s0, s0           \n" /* force hardware lazy state preservation */

    "IT         EQ               \n" /* if result is positive */
    "VSTMDBEQ   r0!, {s16-s31}   \n" /* store 16 SP registers */
#endif

    // save registers of inactive task's CPU context:

#if STK_CORTEX_M_MANAGE_LR
    // save r4-r11 and LR
    // note: for Cortex-M3 and higher save LR to keep correct Thread state of the
    // task when it is restored
    "STMDB      r0!, {r4-r11, LR}\n"
#else
    // note: STMIA is limited to r0-r7 range, therefore save via stack memory
    "SUBS       r0, r0, #16      \n" /* decrement for r4-r7 */
    "STMIA      r0!, {r4-r7}     \n"
    "MOV        r4, r8           \n"
    "MOV        r5, r9           \n"
    "MOV        r6, r10          \n"
    "MOV        r7, r11          \n"
    "SUBS       r0, r0, #32      \n" /* decrement for r8-r11 and pointer reset */
    "STMIA      r0!, {r4-r7}     \n"
    "SUBS       r0, r0, #16      \n" /* final pointer adjustment */
#endif

    // ARMv8-M TrustZone: save PSPLIM (Secure), PSPLIM_NS, PSP_NS, and CONTROL_NS
    // into the Secure stack frame below the callee-saved registers, matching
    // TrustZoneFrame layout; PSP_NS captures the task's Non-Secure stack mid-execution
    // (may be inside an NS call that was interrupted); CONTROL_NS preserves NS
    // privilege / stack-select
#if STK_CORTEX_M_TRUSTZONE_FRAME
    // push PSPLIM, PSPLIM_NS  (equivalent to STMDB r0!, {PSPLIM, PSPLIM_NS})
    "MRS        r12, PSPLIM_NS   \n"
    "STR        r12, [r0, #-4]!  \n"
    "MRS        r12, PSPLIM      \n"
    "STR        r12, [r0, #-4]!  \n"

    // push PSP_NS, CONTROL_NS  (equivalent to STMDB r0!, {PSP_NS, CONTROL_NS})
    "MRS        r12, CONTROL_NS  \n"
    "STR        r12, [r0, #-4]!  \n"
    "MRS        r12, PSP_NS      \n"
    "STR        r12, [r0, #-4]!  \n"
#endif

    // save the outgoing task's live CONTROL register (nPRIV, SPSEL, FPCA, SFPA)
    // so that any privilege boost still in effect (SVC_BOOST_PRIV) is preserved verbatim
#if STK_CORTEX_M_PRIVILEGE_FRAME
    "MRS        r12, CONTROL     \n"
    "STR        r12, [r0, #-4]!  \n"
#endif

    // store in GetContext().m_stack_idle
    "STR        r0, [" STK_ASM_REG_ST_IDLE "] \n" /* store the first member (Stack::SP) from r0 */

    // Set per-task MPU guard.
#if STK_MPU_STACK_GUARD
    STK_ASM_BLOCK_MPU_STACK_GUARD
#endif

    // load stack of the active task from GetContext().m_stack_active
    // note: keep in sync with OnTaskStart
    "LDR        r0, [" STK_ASM_REG_ST_ACTIVE "]\n" /* load the first member of Stack (Stack::SP) into r0 */

    // restore the incoming task's live CONTROL register exactly as it was
    // captured when that task was last switched out (or as initialized by
    // InitStack for a brand-new task); this is the lowest-addressed word of the
    // saved frame (pushed last), so it is popped first, before TrustZoneFrame
#if STK_CORTEX_M_PRIVILEGE_FRAME
    "LDR        r12, [r0], %[access_mode_of] \n"
    "MSR        CONTROL, r12     \n" /* note: on EXC_RETURN platform flushes instruction cache, therefore we omit explicit ISB */
#endif

    // ARMv8-M TrustZone: restore TrustZoneFrame fields in reverse push order.
    // Pop order: PSP_NS + CONTROL_NS first (pushed last), then PSPLIM + PSPLIM_NS.
    // After this, r0 points to the callee-saved register region.
    // PSP_S is restored unconditionally after general-register pop.
    // CONTROL_NS restores NS privilege/stack-select; PSP_NS restores the task's
    // Non-Secure stack to exactly where it was when the task was interrupted.
    // EXC_RETURN in LR (restored by LDMIA below) carries the S-bit that tells
    // the CPU which world to return to on "BX LR" - no explicit branch needed.
#if STK_CORTEX_M_TRUSTZONE_FRAME
    "LDR        r12, [r0], #4    \n" /* PSP_NS */
    "MSR        PSP_NS, r12      \n"
    "LDR        r12, [r0], #4    \n" /* CONTROL_NS */
    "MSR        CONTROL_NS, r12  \n"

    "LDR        r12, [r0], #4    \n" /* PSPLIM */
    "MSR        PSPLIM, r12      \n"
    "LDR        r12, [r0], #4    \n" /* PSPLIM_NS */
    "MSR        PSPLIM_NS, r12   \n"
#endif

    // restore registers of active task's CPU context:

#if STK_CORTEX_M_MANAGE_LR
    // restore r4-r11 and LR
    "LDMIA      r0!, {r4-r11, LR}\n"
#else
    // note: LDMIA is limited to r0-r7 range, therefore load via stack memory
    "LDMIA      r0!, {r4-r7}     \n"
    "MOV        r8, r4           \n"
    "MOV        r9, r5           \n"
    "MOV        r10, r6          \n"
    "MOV        r11, r7          \n"
    "LDMIA      r0!, {r4-r7}     \n"
#endif

#if STK_CORTEX_M_FPU
    // restore FP registers
    "TST        LR, #16          \n" /* test LR for 0xffffffe_, e.g. Thread mode with FP data */
    "IT         EQ               \n" /* if result is positive */
    "VLDMIAEQ   r0!, {s16-s31}   \n" /* restore FP registers */
#endif

    // Restore PSP.
    "MSR        PSP, r0          \n"

    // stop tracing
#if STK_SEGGER_SYSVIEW
    STK_SYSVIEW_CALL(StkSystemView_OnContextSwitch)
#endif

    STK_ASM_ENABLE_INTERRUPTS "  \n"

    STK_ASM_EXIT_FROM_HANDLER "  \n"

    : /* output: none */
    : [access_mode_of]  "i" (offsetof(Stack, access_mode))
    #if STK_ASM_NAKED_NO_LOCALS
    // no operands: r3/r2 are loaded inside of the asm
    #elif defined(__ICCARM__)
    , [st_idle]         "r3" (p_st_idle)
    , [st_active]       "r2" (p_st_active)
    #else
    , [st_idle]         "r" (p_st_idle)
    , [st_active]       "r" (p_st_active)
    #endif
#if STK_MPU_STACK_GUARD
    , [mpu_start_of]    "i" (&MPU->RBAR)
    , [mpu_reg_of]      "i" (offsetof(Stack, mpu.region[0].addr))
    #if (STK_MPU_TASK_REGIONS > 4U)
    , [mpu_rnr_idx]     "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX)
    , [mpu_reg4_of]     "i" (offsetof(Stack, mpu.region[4].addr))
    , [mpu_rnr_idx4]    "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX + 4U)
    #endif
    #if (STK_MPU_TASK_REGIONS > 8U)
    , [mpu_reg8_of]     "i" (offsetof(Stack, mpu.region[8].addr))
    , [mpu_rnr_idx8]    "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX + 8U)
    #endif
    #if (STK_MPU_TASK_REGIONS > 12U)
    , [mpu_reg12_of]    "i" (offsetof(Stack, mpu.region[12].addr))
    , [mpu_rnr_idx12]   "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX + 12U)
    #endif
    #if STK_CORTEX_M_TRUSTZONE_FRAME
    , [mpu_ns_start_of] "i" (&MPU_NS->RBAR)
    , [mpu_ns_reg_of]   "i" (offsetof(Stack, mpu_ns.region[0].addr))
      #if (STK_MPU_TASK_REGIONS_NS > 4U)
    , [mpu_ns_rnr_idx]   "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX_NS)
    , [mpu_ns_reg4_of]   "i" (offsetof(Stack, mpu_ns.region[4].addr))
    , [mpu_ns_rnr_idx4]  "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX_NS + 4U)
      #endif
      #if (STK_MPU_TASK_REGIONS_NS > 8U)
    , [mpu_ns_reg8_of]   "i" (offsetof(Stack, mpu_ns.region[8].addr))
    , [mpu_ns_rnr_idx8]  "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX_NS + 8U)
      #endif
      #if (STK_MPU_TASK_REGIONS_NS > 12U)
    , [mpu_ns_reg12_of]  "i" (offsetof(Stack, mpu_ns.region[12].addr))
    , [mpu_ns_rnr_idx12] "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX_NS + 12U)
      #endif
    #endif
#endif
    : "r0" /* used as a scratchpad throughout */
#if STK_MPU_STACK_GUARD
    , "r1"
#endif
    , "memory"
#if (STK_CORTEX_M_TRUSTZONE_FRAME || STK_MPU_STACK_GUARD || STK_CORTEX_M_PRIVILEGE_FRAME)
    , "r12"
#endif
#if STK_CORTEX_M_FPU
    , "cc"
#endif
    );
}

// ****************************************************************************
namespace { // file-local block (private)
// ****************************************************************************

/*! \brief   Load the context of the active task without saving the current one, and run it.
    \details Used to start the first task (from the SVC handler) and to switch to the exit trap on stop: the
             counterpart of STK_PENDSV_HANDLER without the save half. It never returns.
    \note    HW_DisableInterrupts() must be called prior calling this function.
    \note    Keep in sync with STK_PENDSV_HANDLER.
*/
__stk_attr_naked void OnTaskStart()
{
    // note: HW_DisableInterrupts() must be called prior calling this function

#if STK_ASM_NAKED_NO_LOCALS
    // note: no C statements are allowed in the naked function, see STK_ASM_NAKED_NO_LOCALS
#elif (STK_ARCH_CPU_COUNT > 1U)
    // optimize register utilization and prevent compiler from using r4-r11
    // registers before they are saved. Use r12 IPC scratch register for that
    // and calculate offset for p_ctx only once; instruct assembler to use
    // r2 for holding pointer to the Active stack
    #ifdef __ICCARM__
    register Context *p_ctx       = &GetContext();
    register Stack   *p_st_active = p_ctx->m_stack_active;
    #else
    register Context *p_ctx       __asm("r12") = &GetContext();
    register Stack   *p_st_active __asm("r2")  = p_ctx->m_stack_active;
    #endif
#else
    #ifdef __ICCARM__
    register Stack *p_st_active = GetContext().m_stack_active;
    #else
    register Stack *p_st_active __asm("r2") = GetContext().m_stack_active;
    #endif
#endif

    __asm volatile(
    STK_ASM_SYNTAX_UNIFIED

#if STK_ASM_NAKED_NO_LOCALS
    // fetch Active stack pointer into r2; LR is not preserved: it is reloaded below
    // (LDMIA / EXC_RETURN) and this function never returns to its caller
    "BL         StkCortexmGetStacks \n"
    "MOV        r2, r1              \n"
#endif

    // set per-task MPU guard
#if STK_MPU_STACK_GUARD
    STK_ASM_BLOCK_MPU_STACK_GUARD
#endif

    // load stack of the active task from GetContext().m_stack_active
    // note: keep in sync with STK_PENDSV_HANDLER
    "LDR        r0, [" STK_ASM_REG_ST_ACTIVE "]\n" /* load the first member of Stack (Stack::SP) into r0 */

    // restore this task's CONTROL register as initialized by InitStack (see
    // PrivilegeFrame); lowest-addressed word of the saved frame, popped first
#if STK_CORTEX_M_PRIVILEGE_FRAME
    "LDR        r12, [r0], %[access_mode_of] \n"
    "MSR        CONTROL, r12     \n" /* note: on EXC_RETURN platform flushes instruction cache, therefore we omit explicit ISB */
#endif

    // ARMv8-M TrustZone: restore TrustZoneFrame fields in reverse push order (see STK_PENDSV_HANDLER);
    // pop order: PSP_NS + CONTROL_NS first, then PSPLIM + PSPLIM_NS
#if STK_CORTEX_M_TRUSTZONE_FRAME
    "LDR        r12, [r0], #4    \n" /* PSP_NS */
    "MSR        PSP_NS, r12      \n"
    "LDR        r12, [r0], #4    \n" /* CONTROL_NS */
    "MSR        CONTROL_NS, r12  \n"

    "LDR        r12, [r0], #4    \n" /* PSPLIM */
    "MSR        PSPLIM, r12      \n"
    "LDR        r12, [r0], #4    \n" /* PSPLIM_NS */
    "MSR        PSPLIM_NS, r12   \n"
#endif

    // restore registers of active task's CPU context:

#if STK_CORTEX_M_MANAGE_LR
    // restore r4-r11 and LR
    "LDMIA      r0!, {r4-r11, LR}\n"
#else
    // note: LDMIA is limited to r0-r7 range, therefore load via stack memory
    "LDMIA      r0!, {r4-r7}     \n"
    "MOV        r8, r4           \n"
    "MOV        r9, r5           \n"
    "MOV        r10, r6          \n"
    "MOV        r11, r7          \n"
    "LDMIA      r0!, {r4-r7}     \n"
#endif

#if STK_CORTEX_M_FPU
    // restore FP registers
    "TST        LR, #16          \n" /* test LR for 0xffffffe_, e.g. Thread mode with FP data */
    "IT         EQ               \n" /* if result is positive */
    "VLDMIAEQ   r0!, {s16-s31}   \n" /* restore FP registers */
#endif

    // restore PSP
    "MSR        PSP, r0          \n"

#if !STK_CORTEX_M_MANAGE_LR
    // M0: set LR to Thread mode, use PSP state and stack
    "LDR        r0, =%c[exc_ret]  \n"
    "MOV        LR, r0           \n"
#endif

    STK_ASM_ENABLE_INTERRUPTS "  \n"

    STK_ASM_EXIT_FROM_HANDLER "  \n"

    : /* output: none */
    : [access_mode_of]  "i" (offsetof(Stack, access_mode))
    #if STK_ASM_NAKED_NO_LOCALS
    // no operands: r2 is loaded inside of the asm
    #elif defined(__ICCARM__)
    , [st_active]       "r2" (p_st_active)
    #else
    , [st_active]       "r" (p_st_active)
    #endif
#if !STK_CORTEX_M_MANAGE_LR
    , [exc_ret]         "i" (STK_CORTEX_M_EXC_RETURN_THREAD_PSP)
#endif
#if STK_MPU_STACK_GUARD
    , [mpu_start_of]    "i" (&MPU->RBAR)
    , [mpu_reg_of]      "i" (offsetof(Stack, mpu.region[0].addr))
    #if (STK_MPU_TASK_REGIONS > 4U)
    , [mpu_rnr_idx]     "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX)
    , [mpu_reg4_of]     "i" (offsetof(Stack, mpu.region[4].addr))
    , [mpu_rnr_idx4]    "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX + 4U)
    #endif
    #if (STK_MPU_TASK_REGIONS > 8U)
    , [mpu_reg8_of]     "i" (offsetof(Stack, mpu.region[8].addr))
    , [mpu_rnr_idx8]    "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX + 8U)
    #endif
    #if (STK_MPU_TASK_REGIONS > 12U)
    , [mpu_reg12_of]    "i" (offsetof(Stack, mpu.region[12].addr))
    , [mpu_rnr_idx12]   "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX + 12U)
    #endif
    #if STK_CORTEX_M_TRUSTZONE_FRAME
    , [mpu_ns_start_of] "i" (&MPU_NS->RBAR)
    , [mpu_ns_reg_of]   "i" (offsetof(Stack, mpu_ns.region[0].addr))
      #if (STK_MPU_TASK_REGIONS_NS > 4U)
    , [mpu_ns_rnr_idx]   "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX_NS)
    , [mpu_ns_reg4_of]   "i" (offsetof(Stack, mpu_ns.region[4].addr))
    , [mpu_ns_rnr_idx4]  "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX_NS + 4U)
      #endif
      #if (STK_MPU_TASK_REGIONS_NS > 8U)
    , [mpu_ns_reg8_of]   "i" (offsetof(Stack, mpu_ns.region[8].addr))
    , [mpu_ns_rnr_idx8]  "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX_NS + 8U)
      #endif
      #if (STK_MPU_TASK_REGIONS_NS > 12U)
    , [mpu_ns_reg12_of]  "i" (offsetof(Stack, mpu_ns.region[12].addr))
    , [mpu_ns_rnr_idx12] "i" (STK_CORTEX_M_MPU_TASK_REGION_IDX_NS + 12U)
      #endif
    #endif
#endif
    : "r0" /* used as a scratchpad throughout */
#if STK_MPU_STACK_GUARD
    , "r1"
#endif
    , "memory"
#if (STK_CORTEX_M_TRUSTZONE_FRAME || STK_MPU_STACK_GUARD || STK_CORTEX_M_PRIVILEGE_FRAME)
     , "r12"
#endif
#if STK_CORTEX_M_FPU
     , "cc"
#endif
    );
}

// ****************************************************************************
} // namespace {
// ****************************************************************************

/*! \brief   Start scheduling: runs in the caller's context (thread mode, MSP).
    \details Saves the exit point (SaveJmp) and starts the scheduler through SVC. Returns here, through
             RestoreJmp() from the exit trap, when scheduling ends, and notifies the kernel (OnStop).
*/
void Context::Start()
{
    m_exiting = false;

    // enable FPU before SaveJmp as it references FPU with VMRS
    HW_EnableFullFpuAccess();

    // save jump location of the Exit trap
    STK_UNUSED(drv::SaveJmp(m_exit_buf));
    if (m_exiting)
    {
        // notify kernel about a full stop
        m_handler->OnStop();
    }
    else
    {
        HW_StartScheduler();
    }
}

/*! \brief   Prepare scheduling: runs in the SVC handler (SVC_START_SCHEDULING) with interrupts disabled.
    \details Gets the first active stack from the kernel, configures the MPU, sets the priorities of PendSV and
             SVCall and starts the SysTick timer. The first task is started by the caller (OnTaskStart()).
*/
void Context::OnStart()
{
    // interrupts must be disabled at this point
    STK_ASSERT(HW_InterruptsDisabled());

    // clear FPU usage status if FPU was used before kernel start
    HW_ClearFpuState();

    // get the first active stack from the kernel
    m_handler->OnStart(m_stack_active);

    // configure MPU
#if STK_MPU
    ConfigureMpu();
#endif

    // set lowest priority for PendSV (SysTick priority is set in StartTickTimer)
    NVIC_SetPriority(PendSV_IRQn, STK_CORTEX_M_ISR_PRIORITY_LOWEST);
    // set SVCall to STK_CORTEX_M_SVCALL_ISR_PRIORITY: it is the one level which STK_CORTEX_M_BASEPRI_CS leaves
    // unmasked, therefore unprivileged critical sections (SVC_ENTER/EXIT_CRITICAL) can always be unwound
#ifdef CONTROL_nPRIV_Msk
    NVIC_SetPriority(SVCall_IRQn, STK_CORTEX_M_SVCALL_ISR_PRIORITY);
#endif

    m_started = true;

    // start recording task execution start
#if STK_SEGGER_SYSVIEW
    SEGGER_SYSVIEW_OnTaskStartExec(m_stack_active->tid.Value);
#endif

    // start with initially 1 elapsed tick (after timer expires), should be the last
    // in OnStart to provide full time window to the first starting task
    StartTickTimer(1);
}

#if STK_TICKLESS_IDLE
/*! \brief   Suspend the tick for tickless idle: stop SysTick and account for the elapsed time.
    \details Puts the running task to sleep through OnTick() with zero ticks (a switch to the sleep trap follows
             when interrupts are enabled) and returns how long the core can sleep.
    \return  Ticks to sleep (the remainder of the current sleep period), NO_WAIT if the core clock is not configured.
    \see     Resume()
*/
Timeout Context::Suspend()
{
#if STK_EXTERNAL_TICK
    HW_DisableInterrupts();

    const Timeout sleep_ticks = m_sleep_ticks; // partial progress is known to the application only

    HW_ClearPendingSwitch();
    m_handler->OnSuspend(true);

    Timeout no_sleep = 0;
    OnTick(no_sleep);

    HW_EnableInterrupts();
#else
    Timeout sleep_ticks;

    const uint32_t tick_resolution = GetTickResolutionInClockCycles();
    if (tick_resolution != 0U)
    {
        HW_DisableInterrupts();

        // pause SysTick in order to read elapsed value
        HW_SysTickDisable();

        // get already elapsed CPU cycles since SysTick ISR invocation up to SysTick timer stop (see above)
        // to account for them for a new period value
        const uint32_t elapsed = HW_SysTickElapsed(HW_SysTickValueAfterDisable());

        // stop SysTick timer
        HW_SysTickStop();

        // clear pending PendSV exception
        HW_ClearPendingSwitch();

        // notify core about suspension (it will also yield currently active task forcibly)
        m_handler->OnSuspend(true);

        // update tasks and out currently active task (if any) into a sleep, it will cause a switch
        // to a sleep trap after HW_EnableInterrupts, otherwise not
        Timeout no_sleep = 0;
        OnTick(no_sleep);

        // get already elapsed ticks since the OnTick and a call to Suspend(), we shall account for this
        // period and return only the remainder
        const uint32_t elapsed_ticks = elapsed / tick_resolution;
        sleep_ticks = Max(m_sleep_ticks - static_cast<Timeout>(elapsed_ticks), static_cast<Timeout>(0));

        HW_EnableInterrupts();
    }
    else
    {
        STK_ASSERT(false);
        sleep_ticks = NO_WAIT;
    }

#endif // STK_EXTERNAL_TICK

    return sleep_ticks;
}
#endif // STK_TICKLESS_IDLE

#if STK_TICKLESS_IDLE
/*! \brief     Resume the tick after tickless idle: restart SysTick with the elapsed time accounted.
    \param[in] elapsed_ticks: Ticks which passed while the tick was suspended.
    \see       Suspend()
*/
void Context::Resume(Timeout elapsed_ticks)
{
    HW_DisableInterrupts();

    // notify core
    m_handler->OnSuspend(false);

#if STK_EXTERNAL_TICK
    // credited by the next ProcessTick(), the application restarts its timer for 1 tick
    StartTickTimer(1);
    m_resume_ticks = elapsed_ticks;
#else
    // start with initially elapsed ticks (OnTick will fire with elapsed_ticks + 1)
    StartTickTimer(elapsed_ticks + 1);
#endif

    HW_EnableInterrupts();
}
#endif // STK_TICKLESS_IDLE

/*! \brief     Serve a Supervisor Call (see STK_SVC_HANDLER, which passes the stacked exception frame).
    \details   The command number is the immediate of the SVC instruction located before the stacked PC, see
               ESvcCommandId. Arguments and results travel in the stacked r0.
    \param[in] svc_args: Hardware exception frame of the caller (on its MSP or PSP), see hw::ExceptionFrame.
    \note      __stk_attr_used is required for Link-Time Optimization (-flto): the function is referenced from asm only.
    \note      SVC_ENTER_CRITICAL masks with BASEPRI (not PRIMASK), so SVCall stays reachable for SVC_EXIT_CRITICAL.
*/
extern "C" __stk_attr_used void StkSVCHandlerMain(Word *svc_args)
{
    // start tracing
#if STK_SEGGER_SYSVIEW
    SEGGER_SYSVIEW_RecordEnterISR();
#endif

    // Word is typedef uintptr_t (stk_common.h) - the only integer type the Standard
    // blesses for lossless pointer round-trips (MISRA C++ 5-2-8, CERT INT36-C)
    STK_STATIC_ASSERT_DESC_N(PTR, sizeof(Word) == sizeof(void *),
        "Word must be uintptr_t width for safe pointer round-trip via exc_frame->PC");

    // NMI and HardFault (fixed negative priorities) are unaffected by BASEPRI: SVCall (priority
    // STK_CORTEX_M_SVCALL_ISR_PRIORITY, set by OnStart()) stays above the BASEPRI threshold, remains
    // reachable and SVC_EXIT_CRITICAL can always unwind
    STK_STATIC_ASSERT_DESC_N(NVIC, (__NVIC_PRIO_BITS >= 1U) && (__NVIC_PRIO_BITS <= 8U),
        "NVIC priority bit width out of range");
#ifdef CONTROL_nPRIV_Msk
    STK_STATIC_ASSERT_DESC_N(SVC_PRIO, (STK_CORTEX_M_SVCALL_ISR_PRIORITY + 1U) < (1U << __NVIC_PRIO_BITS),
        "SVCall priority leaves no lower level to mask: BASEPRI would be 0 (masking disabled)");
#endif

    // 'volatile': R0 is written back to stacked memory, compiler must not eliminate the store
    volatile hw::ExceptionFrame *const exc_frame = reinterpret_cast<volatile hw::ExceptionFrame *>(svc_args);

    // details: https://developer.arm.com/documentation/ka004005/latest
    // Thumb SVC encoding: [15:8] = 0xDF, [7:0] = imm8
    // opcode lives two bytes (one Thumb halfword) before the stacked PC:
    const uint8_t       *const insn_ptr = hw::WordToPtr<const uint8_t>(exc_frame->PC - 2U);
    const ESvcCommandId  command        = static_cast<ESvcCommandId>(*insn_ptr);

    switch (command)
    {
    case SVC_START_SCHEDULING: {
        Context &ctx = GetContext();

        // disallow duplicate attempt
        STK_ASSERT(!ctx.m_started);
        if (!ctx.m_started)
        {
            // make sure interrupts do not interfere, OnStart expects interrupts disabled
            HW_DisableInterrupts();

            ctx.OnStart();

            // start first task
            OnTaskStart();
        }
        break; }

#if STK_MPU
    case SVC_BOOST_PRIV: {
        // limit access to Privilege escalation to STK_MPU_SHARED_CODE_SECTION functions only
        // which are read-only and immutable
        if ((exc_frame->PC >= hw::PtrToWord(__stk_mpu_shared_code_start)) &&
            (exc_frame->PC <= hw::PtrToWord(__stk_mpu_shared_code_end)))
        {
            __set_CONTROL(__get_CONTROL() & ~CONTROL_nPRIV_Msk);
        }
        else
        {
            STK_KERNEL_PANIC(KERNEL_PANIC_NS_ACCESS);
        }
        break; }
#endif // STK_MPU

#ifdef CONTROL_nPRIV_Msk
    case SVC_FORCE_SWITCH: {
        Context &ctx = GetContext();

        STK_ASSERT(ctx.m_started);

        // the caller holds the critical section (BASEPRI and, on multi-core, the global lock): no ScopedDriverLock
        // here, a nested PRIMASK section would not restore PRIMASK while the outer one is still held
        ctx.OnForceContextSwitch(TId(exc_frame->R0));
        break; }

    case SVC_ENTER_CRITICAL: {
        const uint32_t saved_basepri = __get_BASEPRI();
        __set_BASEPRI(STK_CORTEX_M_BASEPRI_CS); // mask all ISRs with priority lower than SVCall
        __DSB(); // BASEPRI write visible to bus before SVC return
        __ISB(); // pipeline flush: mask in effect at first caller instruction

        GetContext().OnEnterCriticalSection(saved_basepri);
        break; }

    case SVC_EXIT_CRITICAL: {
        uint32_t saved_basepri;
        if (GetContext().OnExitCriticalSection(saved_basepri))
        {
            __DSB();                      // drain pending stores before widening interrupt window
            __set_BASEPRI(saved_basepri); // restore saved BASEPRI
            __ISB();                      // pending interrupts at restored priority may fire now
        }
        break; }
#endif // CONTROL_nPRIV_Msk

    default: {
        // any SVC number not in ESvcCommandId is a defect, panic unconditionally
        STK_KERNEL_PANIC(KERNEL_PANIC_UNKNOWN_SVC);
        break; }
    }

    // stop tracing
#if STK_SEGGER_SYSVIEW
    SEGGER_SYSVIEW_RecordExitISR();
#endif
}

/*! \brief SVCall exception entry: loads the pointer to the stacked exception frame of the caller (MSP or PSP,
           STK_ASM_EXTRACT_STACK_POINTER_TO_R0) into r0 and branches to StkSVCHandlerMain().
    \note  details: "How to Write an SVC Function", https://developer.arm.com/documentation/ka004005/latest
    \note  MISRA deviation: [STK-DEV-003] Rule 7-5-1, 7-5-2, 6-6-4 (__attribute__((naked))).
*/
extern "C" __stk_attr_naked void STK_SVC_HANDLER()
{
    __asm volatile(
    STK_ASM_SYNTAX_UNIFIED
    STK_ASM_GLOBAL_SYMBOL(StkSVCHandlerMain)
    STK_ASM_ALIGN_2 // ensure the entry point is aligned

    STK_ASM_EXTRACT_STACK_POINTER_TO_R0

    // even on Cortex-M3+, a long jump is safer when using LTO, we load address
    // into register to allow far jump (>2KB)
    "LDR    r1, =StkSVCHandlerMain \n"
    "BX     r1                     \n"

    STK_ASM_ALIGN_2 // ensure literal pool is aligned
    STK_ASM_POOL    // ensure literal pool is reachable
    );
}

#if (STK_USE_MEMMANAGE_HANDLER && defined(STK_MEMMANAGE_HANDLER)) ||\
    (STK_USE_HARDFAULT_HANDLER && defined(STK_HARDFAULT_HANDLER))
/*! \brief     Common body of the MemManage and HardFault handlers.
    \details   Fills FaultContext and reports the fault through IEventOverrider::OnException(). If it is not
               handled: break in the debugger, then reset the device (the Cortex-R driver panics instead).
    \param[in] stacked_regs: Hardware exception frame of the faulting code.
    \param[in] exc_id: EHwException identifier of the exception.
*/
extern "C" __stk_attr_used
void StkExceptionHandlerMain(const Word *stacked_regs, Word exc_id)
{
    Word exc_return;
    __asm volatile ("MOV %0, LR" : "=r" (exc_return) :: "memory"); // EXC_RETURN, if not already clobbered

    bool handled = false;
    Context &ctx = GetContext();

    if (ctx.m_overrider != nullptr)
    {
        static FaultContext fault_ctx;
        fault_ctx.Fill(stacked_regs, exc_return);

        handled = ctx.m_overrider->OnException(static_cast<EHwException>(exc_id), ctx.GetCurrentTId(),
            &fault_ctx);
    }

    if (!handled)
    {
        // default handler of memory management exception:

        // 1. break in Debugger
        __stk_debug_break();

        // 2. restart device
        NVIC_SystemReset();
    }
}
#endif // STK_USE_MEMMANAGE_HANDLER || STK_USE_HARDFAULT_HANDLER

#if STK_USE_MEMMANAGE_HANDLER && defined(STK_MEMMANAGE_HANDLER)
extern "C" __stk_attr_naked void STK_MEMMANAGE_HANDLER()
{
    __asm volatile(
    STK_ASM_SYNTAX_UNIFIED
    STK_ASM_GLOBAL_SYMBOL(StkExceptionHandlerMain)
    STK_ASM_ALIGN_2

    STK_ASM_EXTRACT_STACK_POINTER_TO_R0

    "MOVS   r1, %0                       \n"
    "LDR    r2, =StkExceptionHandlerMain \n"
    "BX     r2                           \n"

    STK_ASM_ALIGN_2
    STK_ASM_POOL
    :  /* no output */
    : "i" (HW_EXCEPT_MEMACCESS)
    :  /* no clobber */
    );
}
#endif // STK_USE_MEMMANAGE_HANDLER && defined(STK_MEMMANAGE_HANDLER)

#if STK_USE_HARDFAULT_HANDLER && defined(STK_HARDFAULT_HANDLER)
extern "C" __stk_attr_naked void STK_HARDFAULT_HANDLER()
{
    __asm volatile(
    STK_ASM_SYNTAX_UNIFIED
    STK_ASM_GLOBAL_SYMBOL(StkExceptionHandlerMain)
    STK_ASM_ALIGN_2

    STK_ASM_EXTRACT_STACK_POINTER_TO_R0

    "MOVS   r1, %0                       \n"
    "LDR    r2, =StkExceptionHandlerMain \n"
    "BX     r2                           \n"

    STK_ASM_ALIGN_2
    STK_ASM_POOL
    :  /* no output */
    : "i" (HW_EXCEPT_FATAL)
    :  /* no clobber */
    );
}
#endif // STK_USE_HARDFAULT_HANDLER && defined(STK_HARDFAULT_HANDLER)

/*! \brief     Entry point of a user task: runs the task body.
    \param[in] runnable: The task, passed in r0 by the initial frame (see InitStack).
*/
STK_MPU_SHARED_CODE_SECTION
void drv::OnTaskRun(ITask *runnable)
{
    STK_ASSERT(runnable != nullptr);
    runnable->Run();
}

/*! \brief   Exit trap of a user task: the return address of ITask::Run() (initial LR of the task).
    \details Notifies the kernel that the task has finished, then idles until the task is removed from the
             schedule. Privileged tasks mask interrupts directly, unprivileged tasks can not (PRIMASK writes are
             ignored) and elevate themselves (STK_MPU) or use the critical section service instead.
*/
STK_MPU_SHARED_CODE_SECTION
void drv::OnTaskExit()
{
    const Context &ctx = GetContext();

    if (HW_IsPrivilegedContext())
    {
        {
            // scoped: the section must end before the idle loop below (which never returns)
            const ScopedDriverLock cs_;

            ctx.m_handler->OnTaskExit(ctx.m_stack_active);
        }

        for (;;)
        {
            // enter standby mode until time slot expires
            HW_EnterSleepMode();
        }
    }
    else
    {
        // unprivileged task: PRIMASK writes are ignored and kernel data is not accessible
        {
        #if STK_MPU
            // elevate first (SVC can not activate with PRIMASK == 1), then mask interrupts, destruction
            // order restores PRIMASK first and drops privileges last
            const ScopedPrivilegeBoost pb;
            const ScopedHwIrqLock cs_;
        #else
            // no boost without STK_MPU: use the unprivileged critical section service (SVC, BASEPRI masking)
            const hw::CriticalSection::ScopedLock cs_;
        #endif

            ctx.m_handler->OnTaskExit(ctx.m_stack_active);
        }

        for (;;)
        {
            // can only busy-wait when non-Privileged
            __stk_relax_cpu();
        }
    }
}

//! Sleep trap: the body of the idle task which the kernel runs when no task is ready, waits for interrupts.
STK_MPU_KERNEL_CODE_SECTION
void drv::OnSchedulerSleep()
{
    // if hit here, increase the size of STK_SLEEP_TRAP_STACK_SIZE
    STK_STATIC_ASSERT(STK_SLEEP_TRAP_STACK_SIZE >= STK_STACK_SIZE_MIN);

    for (;;)
    {
        // record Idle state
    #if STK_SEGGER_SYSVIEW
        SEGGER_SYSVIEW_OnIdle();
    #endif

        HW_EnterSleepMode();
    }
}

//! Sleep trap which lets the application control sleeping through IEventOverrider::OnSleep().
STK_MPU_KERNEL_CODE_SECTION
void drv::OnSchedulerSleepOverride()
{
    // if hit here, increase the size of STK_SLEEP_TRAP_STACK_SIZE
    STK_STATIC_ASSERT(STK_SLEEP_TRAP_STACK_SIZE >= STK_STACK_SIZE_MIN);

    for (;;)
    {
        // record Idle state
    #if STK_SEGGER_SYSVIEW
        SEGGER_SYSVIEW_OnIdle();
    #endif

        GetContext().OnSleepOverride();
    }
}

/*! \brief Exit trap: the context which the kernel switches to when scheduling ends.
    \note  Switches back to MSP and returns into Context::Start() through RestoreJmp() with m_exiting already set.
*/
STK_MPU_KERNEL_CODE_SECTION
void drv::OnSchedulerExit()
{
    __set_CONTROL(0U); // switch to MSP
    __set_PSP(0U);     // clear PSP (for a clean register state)

    // jump back to SaveJmp's return site with m_exiting already set to true
    drv::RestoreJmp(GetContext().m_exit_buf, 0);
}

//! Initialize the driver, see IPlatform::Initialize() and Context::Initialize().
void PlatformArmCortexM::Initialize(IEventHandler *event_handler, IKernelService *service, uint32_t resolution_us,
    Stack *exit_trap)
{
    GetContext().Initialize(event_handler, service, exit_trap, resolution_us);
}

//! Start scheduling, returns when it ends, see IPlatform::Start() and Context::Start().
void PlatformArmCortexM::Start()
{
    GetContext().Start();
}

// ****************************************************************************
namespace { // file-local block (private)
// ****************************************************************************

// ############################################################################
#if STK_MPU_STACK_GUARD
// ############################################################################

void ConfigureTaskMpu(IPlatform::IEventOverrider *overrider, Stack *stack, IStackMemory *stack_memory,
    ITask *user_task, bool non_secure)
{
#if !STK_CORTEX_M_TRUSTZONE_FRAME
    STK_UNUSED(non_secure);
#endif

    MpuRegionConfig task_mpu_cfg[TaskMpu::NUM_REGIONS];
    size_t cfg_count = 0U;

    // merge in up to (TaskMpu::NUM_REGIONS - 1) application-defined regions
    // (task-relative slots [+0..+NUM_REGIONS-2)]; user_task is null for the internal
    // sleep/exit trap stacks, which never carry application-defined regions
    if (user_task != nullptr)
    {
        // note: if task does not provide MPU regions the stack guard is not applied either
        //       this approach avoids stack guard for Privileged tasks with MPU=MPU_CFG_PRIVILEGED_BG_MEM
        const MpuRegionList *const regions = user_task->GetMpuRegions();
        if (regions != nullptr)
        {
            // Prepare the stack guard bounds for the overlap check
            const MpuRegionConfig stack_guard_cfg =
            {
                .addr        = hw::PtrToWord(stack_memory->GetStack()),
                .size        = stack_memory->GetStackSize() * sizeof(Word),
                .access_perm = hw::mpu::EMpuAccess::ACCESS_FULL,
                .mem_type    = hw::mpu::EMpuType::TYPE_NORMAL_CACHEABLE,
                .share       = hw::mpu::EMpuShare::SHARE_NON,
                .exec        = hw::mpu::EMpuExec::EXEC_NEVER
            };

            const hw_int::pmsa::RegionBounds bounds_s = hw_int::pmsa::GetRegionBounds(stack_guard_cfg);

            size_t regions_count = regions->GetSize();
            bool stack_guard_canceled = false;

            for (size_t i = 0U; i < regions_count; ++i)
            {
                const hw_int::pmsa::RegionBounds bounds_i = hw_int::pmsa::GetRegionBounds((*regions)[i]);

                // cancel stack region in favour of memory coverage by task's instance
                if (hw_int::pmsa::IsOverlapping(bounds_s, bounds_i))
                {
                    stack_guard_canceled = true;
                    break;
                }
            }

            // Reserve 1 slot for the stack guard at the end unless canceled
            const size_t max_user_regions = stack_guard_canceled ? TaskMpu::NUM_REGIONS : (TaskMpu::NUM_REGIONS - 1U);

            STK_ASSERT(regions_count <= max_user_regions);
            if (regions_count > max_user_regions)
            {
                regions_count = max_user_regions; // defensively clamp in release builds
            }

            // Populate initial slots with user-defined regions
            for (size_t i = 0U; i < regions_count; ++i)
            {
                task_mpu_cfg[cfg_count++] = (*regions)[i];
            }

            // Append stack guard as the final slot if not canceled by an overlap
            if (!stack_guard_canceled)
            {
                task_mpu_cfg[cfg_count++] = stack_guard_cfg;
            }
        }
    }

#if STK_CORTEX_M_TRUSTZONE_FRAME
    TaskMpu &task_mpu = (non_secure ? stack->mpu_ns : stack->mpu);
#else
    TaskMpu &task_mpu = stack->mpu;
#endif

    // any slots beyond cfg_count are left disabled by ConfigureDynamic() itself
    hw_int::pmsa::ConfigureDynamic(task_mpu, task_mpu_cfg, cfg_count, overrider, non_secure);
}

// ############################################################################
#endif // STK_MPU_STACK_GUARD
// ############################################################################

// ############################################################################
#if STK_CORTEX_M_TRUSTZONE_FRAME
// ############################################################################


void ConfigureTaskTrustZone(Stack *stack, IStackMemory *stack_memory, ITask *user_task, bool non_secure)
{
    // write TrustZoneFrame immediately above stack->SP (below the r4-r11 region);
    // frame layout in memory (low -> high address, matching STMDB push order in PendSV):
    //   [SP+0]  PSP_NS     (pushed last by 2nd STMDB, popped first by 1st LDMIA)
    //   [SP+4]  CONTROL_NS
    //   [SP+8]  PSPLIM     (pushed first by 1st STMDB, popped last by 2nd LDMIA)
    //   [SP+12] PSPLIM_NS
    // TrustZoneFrame sits one word above Stack::SP when PrivilegeFrame is present,
    // since PrivilegeFrame::CONTROL occupies the lowest word of the saved region
    TrustZoneFrame *const tz_frame = hw::WordToPtr<TrustZoneFrame>(stack->SP + (STK_CORTEX_M_PRIV_REGISTER_COUNT * sizeof(Word)));
    tz_frame->PSP_NS     = 0U;
    tz_frame->CONTROL_NS = hw_int::reg::CONTROL::DEFAULT_INIT;
    tz_frame->PSPLIM     = 0U; // unlimited for Secure task
    tz_frame->PSPLIM_NS  = 0U; // unlimited for Secure task

    if (non_secure)
    {
        // instance points to non-secure stack memory, secure memory is obtained by GetSecureStackMemory
        IStackMemory *ns_stack_memory = user_task;

        // initialize stack memory
        const Word ns_stack_top = Context::InitStackMemory(ns_stack_memory);

        // NS thread Privilege status
        tz_frame->CONTROL_NS = (((stack->access_mode & ACCESS_PRIVILEGED) != 0U) ?
            hw_int::reg::CONTROL::SetPrivileged(tz_frame->CONTROL_NS) :
            hw_int::reg::CONTROL::SetNonPrivileged(tz_frame->CONTROL_NS));

        // NS thread is using PSP_NS
        tz_frame->CONTROL_NS = hw_int::reg::CONTROL::SetSPSelectionToPSP(tz_frame->CONTROL_NS);

        // for a fresh NS task, PSP_NS starts at the top of its NS stack
        // (the hardware exception frame was placed there by the caller)
        tz_frame->PSP_NS = ns_stack_top;

        // bottom of NS stack
        tz_frame->PSPLIM_NS = hw::PtrToWord(ns_stack_memory->GetStack());

        // bottom of S stack
        tz_frame->PSPLIM = hw::PtrToWord(stack_memory->GetStack());
    }
    else
    {
        stack->access_mode |= ACCESS_SECURE;

        // bottom of S stack
        tz_frame->PSPLIM = hw::PtrToWord(stack_memory->GetStack());
    }
}

// ############################################################################
#endif // STK_CORTEX_M_TRUSTZONE_FRAME
// ############################################################################

// ****************************************************************************
} // namespace {
// ****************************************************************************

void PlatformArmCortexM::InitStack(EStackType stack_type, Stack *stack, IStackMemory *stack_memory, ITask *user_task)
{
    STK_STATIC_ASSERT_DESC_N(hw::ExceptionFrame, (sizeof(hw::ExceptionFrame) == (8U * sizeof(Word))),
        "ExceptionFrame layout must match the ARMv7-M hardware exception frame exactly");
    STK_ASSERT(stack_memory->GetStackSize() > STK_CORTEX_M_TOTAL_REGISTER_COUNT);

    const Context &ctx = GetContext();

#ifdef _STK_CORTEX_M_TRUSTZONE
    bool is_non_secure_task = false;

    // Replace stack_memory of Non-Secure task with a Secure memory which is required for launching the task
    // and Secure operations via NSC veneer.
    if ((user_task != nullptr) && (user_task->GetSecureStackMemory() != nullptr))
    {
        stack_memory       = user_task->GetSecureStackMemory();
        is_non_secure_task = true;

        STK_ASSERT(stack_memory->GetStackSize() > STK_CORTEX_M_TOTAL_REGISTER_COUNT);
    }
#endif

    // initialize stack memory
    const Word stack_top = Context::InitStackMemory(stack_memory);

    // initialize Stack Pointer (SP)
    stack->SP = stack_top - (STK_CORTEX_M_TOTAL_REGISTER_COUNT * sizeof(Word));

    // place the initial task frame flush against the top of the stack:
    // TaskFrame::exc (ExceptionFrame) occupies the top 8 words, TaskFrame::EXC_RETURN
    // (when present) sits immediately below it, and TrustZoneFrame (when present) sits
    // below that
    TaskFrame *const task_frame = hw::WordToPtr<TaskFrame>(stack_top - sizeof(TaskFrame));

    // initialize registers for the user task's first start
    switch (stack_type)
    {
    case STACK_USER_TASK: {
        task_frame->exc.PC = hw::PtrToWord(&drv::OnTaskRun);
        task_frame->exc.LR = hw::PtrToWord(&drv::OnTaskExit);
        task_frame->exc.R0 = hw::PtrToWord(user_task);
        break; }

    case STACK_SLEEP_TRAP: {
        task_frame->exc.PC = hw::PtrToWord(ctx.m_overrider != nullptr ? &drv::OnSchedulerSleepOverride : &drv::OnSchedulerSleep);
        task_frame->exc.LR = STK_STACK_MEMORY_FILLER; // should not attempt to exit
        task_frame->exc.R0 = 0U;
        break; }

    case STACK_EXIT_TRAP: {
        task_frame->exc.PC = hw::PtrToWord(&drv::OnSchedulerExit);
        task_frame->exc.LR = STK_STACK_MEMORY_FILLER; // should not attempt to exit
        task_frame->exc.R0 = 0U;
        break; }

    default: {
        STK_KERNEL_PANIC(KERNEL_PANIC_BAD_STACK_TYPE);
        break; }
    }

    // ensure the Program Counter is properly aligned to halfword boundaries
    // by clearing the Thumb state tracking bit from the physical target address
    task_frame->exc.PC = hw_int::reg::PC::ClearThumbBit(task_frame->exc.PC);

    // initialize the Execution Program Status Register (EPSR) with the T-bit enabled,
    // which is required for all ARM Cortex-M processors to execute instructions
    task_frame->exc.xPSR = hw_int::reg::XPSR::SetThumbExecution(hw_int::reg::XPSR::DEFAULT_INIT);

#if STK_CORTEX_M_MANAGE_LR
    // set the EXC_RETURN value to target Thread Mode using the Process Stack Pointer (PSP)
    // Note for TrustZone configurations: Execution will return to the Non-Secure state
    // via a Secure-side trampoline, which invokes the task's entry/ITask::Run function
    // using a dedicated Non-Secure function call (__BXNS / Non-Secure callable boundary)
    task_frame->EXC_RETURN = STK_CORTEX_M_EXC_RETURN_THREAD_PSP;
#endif // STK_CORTEX_M_MANAGE_LR

#if STK_CORTEX_M_PRIVILEGE_FRAME
    // initial CONTROL for this task's first start: nPRIV reflects the task's
    // static access_mode. SPSEL is fixed up by hardware from EXC_RETURN on the
    // first exception return; FPCA/SFPA start clear. This word sits at the very
    // bottom of the saved frame (== stack->SP) and is popped first by
    // OnTaskStart/STK_PENDSV_HANDLER (see PrivilegeFrame)
    {
        PrivilegeFrame *const priv_frame = hw::WordToPtr<PrivilegeFrame>(stack->SP);

        priv_frame->CONTROL = (((stack->access_mode & ACCESS_PRIVILEGED) != 0U) ?
            hw_int::reg::CONTROL::SetPrivileged(hw_int::reg::CONTROL::DEFAULT_INIT) :
            hw_int::reg::CONTROL::SetNonPrivileged(hw_int::reg::CONTROL::DEFAULT_INIT));
    }
#endif

    // configure per-task TrustZone hardware frames and boundaries
#if STK_CORTEX_M_TRUSTZONE_FRAME
    ConfigureTaskTrustZone(stack, stack_memory, user_task, is_non_secure_task);
#endif

    // configure per-task MPU
#if STK_MPU_STACK_GUARD
    ConfigureTaskMpu(ctx.m_overrider, stack, stack_memory, user_task, false);
    #if STK_CORTEX_M_TRUSTZONE_FRAME
    if (is_non_secure_task)
    {
        ConfigureTaskMpu(ctx.m_overrider_ns, stack, user_task, user_task, true);
    }
    #endif
#endif
}

// ----------------------------------------------------------------------------
// ARMv8-M TrustZone Non-Secure callable (NSC) gateway veneers.
// ----------------------------------------------------------------------------

// ############################################################################
#ifdef _STK_CORTEX_M_TRUSTZONE
// ############################################################################

/*! \brief   Build cmse_check_pointed_object() flags for validating a Non-Secure caller's pointer.
    \details Requires the object to be in Non-Secure memory and writable by the caller. The access
             is validated with the caller's own privilege level, so that an unprivileged Non-Secure
             caller cannot use a gateway to reach memory it has no permission to access itself:
             - Handler Mode (IPSR != 0) is always privileged;
             - Thread Mode is unprivileged when CONTROL_NS.nPRIV is set.
    \note    Evaluated at gateway entry, where IPSR and CONTROL_NS still describe the Non-Secure caller.
*/
__stk_forceinline int NSC_GetCallerAccessFlags()
{
    int flags = (CMSE_NONSECURE | CMSE_MPU_READWRITE);

    if ((HW_GetCurrentException() == 0U) && ((__TZ_get_CONTROL_NS() & CONTROL_nPRIV_Msk) != 0U))
    {
        flags |= CMSE_MPU_UNPRIV;
    }

    return flags;
}

/*! \brief  NSC gateway: hw::CriticalSection::Enter.
*/
STK_TZ_NSC_GATEWAY
CriticalSectionSessionValue NSC_stk_hw_CriticalSection_Enter(const CriticalSectionSessionValue ses)
{
    return static_cast<CriticalSectionSessionValue>(hw::CriticalSection::Enter(static_cast<hw::CriticalSection::Session>(ses)));
}

/*! \brief  NSC gateway: hw::CriticalSection::Exit.
*/
STK_TZ_NSC_GATEWAY
void NSC_stk_hw_CriticalSection_Exit(const CriticalSectionSessionValue ses)
{
    hw::CriticalSection::Exit(static_cast<hw::CriticalSection::Session>(ses));
}

/*! \brief  NSC gateway: hw::SpinLock::Lock.
*/
STK_TZ_NSC_GATEWAY
void NSC_stk_hw_SpinLock_Lock(hw::SpinLock *sl)
{
    if ((sl != nullptr) && (cmse_check_pointed_object(sl, NSC_GetCallerAccessFlags()) != nullptr))
    {
        sl->Lock();
    }
}

/*! \brief  NSC gateway: hw::SpinLock::Unlock.
*/
STK_TZ_NSC_GATEWAY
void NSC_stk_hw_SpinLock_Unlock(hw::SpinLock *sl)
{
    if ((sl != nullptr) && (cmse_check_pointed_object(sl, NSC_GetCallerAccessFlags()) != nullptr))
    {
        sl->Unlock();
    }
}

/*! \brief  NSC gateway: hw::SpinLock::TryLock.
*/
STK_TZ_NSC_GATEWAY
bool NSC_stk_hw_SpinLock_TryLock(hw::SpinLock *sl)
{
    bool locked;

    if ((sl != nullptr) && (cmse_check_pointed_object(sl, NSC_GetCallerAccessFlags()) != nullptr))
    {
        locked = sl->TryLock();
    }
    else
    {
        locked = false;
    }

    return locked;
}

/*! \brief  NSC gateway: hw::HiResClock::HiResClock (initialize a Non-Secure instance).
    \note   The instance must reside in Non-Secure memory writable by the caller.
*/
STK_TZ_NSC_GATEWAY
void NSC_stk_hw_HiResClock_Init(hw::HiResClock *clk)
{
    if ((clk != nullptr) && (cmse_check_pointed_object(clk, NSC_GetCallerAccessFlags()) != nullptr))
    {
        (*clk) = hw::HiResClock();
    }
}

/*! \brief  NSC gateway: hw::HiResClock::GetFrequency.
    \note   Frequency does not depend on instance state.
*/
STK_TZ_NSC_GATEWAY
uint32_t NSC_stk_hw_HiResClock_GetFrequency()
{
    return HW_CoreClockFrequency();
}

/*! \brief  NSC gateway: hw::HiResClock::GetCycles.
    \note   The instance must reside in Non-Secure memory writable by the caller and must have been
            initialized with NSC_stk_hw_HiResClock_Init().
*/
STK_TZ_NSC_GATEWAY
stk::Cycles NSC_stk_hw_HiResClock_GetCycles(hw::HiResClock *clk)
{
    stk::Cycles cycles = 0U;

    if ((clk != nullptr) && (cmse_check_pointed_object(clk, NSC_GetCallerAccessFlags()) != nullptr))
    {
        cycles = clk->GetCycles();
    }

    return cycles;
}

/*! \brief  NSC gateway: hw::IsInsideISR.
*/
STK_TZ_NSC_GATEWAY
bool NSC_stk_hw_IsInsideISR()
{
    return hw::IsInsideISR();
}

/*! \brief  NSC gateway: for handling inside exception only (debugging).
    \note   Returns the raw value of the id (\c TId::ValueType, a single register wide integer) and
            not \c TId: only plain integers must be used in the signature of a Secure entry function,
            the Non-Secure side wraps the value back with TId(value).
*/
STK_TZ_NSC_GATEWAY
TId::ValueType NSC_stk_debug_GetCurrentTId()
{
    return GetContext().GetCurrentTId().Value;
}

// ############################################################################
#endif // _STK_CORTEX_M_TRUSTZONE
// ############################################################################

/*! \brief Stop scheduling: stops SysTick, discards a pending PendSV and marks the context as exiting.
    \note  After it the caller switches to the exit trap (see PlatformArmCortexM::Stop()), which returns into
           Context::Start() with m_exiting set.
*/
void Context::OnStop()
{
#if STK_SEGGER_SYSVIEW
    SEGGER_SYSVIEW_Stop();
#endif

    // stop SysTick timer (with STK_EXTERNAL_TICK=1 it is not ours: it can be the tick source of the application)
#if !STK_EXTERNAL_TICK
    HW_SysTickStop();
#endif

    // clear pending PendSV exception
    HW_ClearPendingSwitch();

    m_started = false;
    m_exiting = true;

    // make sure all assignments are set and executed
    __DSB();
    __ISB();
}

//! Stop scheduling: switches to the exit trap which returns into Start(), see IPlatform::Stop().
void PlatformArmCortexM::Stop()
{
    GetContext().OnStop();

    // load context of the Exit trap
    HW_DisableInterrupts();
    OnTaskStart();
}

//! Get tick resolution (microseconds), see IPlatform::GetTickResolution().
uint32_t PlatformArmCortexM::GetTickResolution() const
{
    return GetContext().m_tick_resolution;
}

//! Pend a context switch on behalf of the running task, see IPlatform::ForceContextSwitch().
void PlatformArmCortexM::ForceContextSwitch(TId id)
{
    // inside of hw::CriticalSection already, only PendSV gets pended: unprivileged tasks (without STK_MPU they
    // are not boosted for a kernel call) can not write SCB and do it through SVC
    if (HW_IsPrivilegedContext())
    {
        GetContext().OnForceContextSwitch(id);
    }
    else
    {
        HW_ForceContextSwitch(id);
    }
}

//! Report a HardFault to the overrider (IEventOverrider::OnHardFault()), panic if it is not handled.
void PlatformArmCortexM::ProcessHardFault()
{
    bool is_handled = false;
    const Context &ctx = GetContext();

    if (ctx.m_overrider != nullptr)
    {
        is_handled = ctx.m_overrider->OnHardFault();
    }

    if (!is_handled)
    {
        STK_KERNEL_PANIC(KERNEL_PANIC_HRT_HARD_FAULT);
    }
}

//! Set the platform events overrider (\a non_secure selects the Non-Secure side with TrustZone), only before Start().
void PlatformArmCortexM::SetEventOverrider(IEventOverrider *overrider, bool non_secure)
{
    Context &ctx = GetContext();

    STK_ASSERT(!ctx.m_started);

#if STK_CORTEX_M_TRUSTZONE_FRAME
    if (non_secure)
    {
        ctx.m_overrider_ns = overrider;
    }
    else
#else
        STK_UNUSED(non_secure);
#endif
    {
        ctx.m_overrider = overrider;
    }
}

//! Suspend the tick for tickless idle, see Context::Suspend(). Returns 0 if tickless idle is disabled.
Timeout PlatformArmCortexM::Suspend()
{
#if STK_TICKLESS_IDLE
    return GetContext().Suspend();
#else
    return 0;
#endif
}

//! Resume the tick after tickless idle, see Context::Resume().
void PlatformArmCortexM::Resume(Timeout elapsed_ticks)
{
#if STK_TICKLESS_IDLE
    GetContext().Resume(elapsed_ticks);
#else
    STK_UNUSED(elapsed_ticks);
#endif
}

/*! \brief   Set the CPU core clock frequency (Hz) of a core, or of all cores for core_id == 0xFF.
    \details Needed when the clock is changed at run time: it defines the tick period and the spin-lock timeout.
*/
void PlatformArmCortexM::SetCpuFrequency(uint8_t core_id, uint32_t frequency)
{
    const hw::CriticalSection::ScopedLock cs_;

    if (core_id == 0xFFU)
    {
        for (uint8_t i = 0U; i < STK_STATIC_ARRAY_SIZE(s_StkSystemCoreClock); ++i)
        {
            s_StkSystemCoreClock[i] = frequency;
        }
    }
    else
    {
        STK_ASSERT(core_id < STK_STATIC_ARRAY_SIZE(s_StkSystemCoreClock));

        if (core_id < STK_STATIC_ARRAY_SIZE(s_StkSystemCoreClock))
        {
            s_StkSystemCoreClock[core_id] = frequency;
        }
    }
}

// ############################################################################
#if STK_MPU
// ############################################################################

// ****************************************************************************
namespace { // file-local block (private)
// ****************************************************************************

/*! \class KernelServiceSvcProxy
    \brief Proxy wrapper providing unprivileged tasks secure access to privileged kernel services.

    This class implements the \a stk::IKernelService interface, acting as a bridge across the
    MPU boundary. It resides within a dedicated shared data section and utilizes \a ScopedPrivilegeBoost
    internally to elevate execution rights before forwarding system requests to the underlying
    privileged kernel instance.

    \note **HARDWARE ISOLATION:**
          This proxy allows user-space tasks to invoke kernel APIs safely. The privilege elevation
          occurs only for the duration of the targeted kernel service execution.
*/
class KernelServiceSvcProxy final : public stk::IKernelService
{
public:
    /*! \brief Default constructor.
    */
    explicit constexpr KernelServiceSvcProxy() : IKernelService()
    {}

    /*! \brief Destructor.
        \note  MISRA deviation: [STK-DEV-005] Rule 10-3-2.
    */
    STK_VIRT_DTOR ~KernelServiceSvcProxy() = default;

    stk::TId GetTid() const override;
    stk::Ticks GetTicks() const override;
    uint32_t GetTickResolution() const override;
    void Delay(stk::Timeout ticks) override;
    bool Sleep(stk::Timeout ticks) override;
    bool SleepUntil(stk::Ticks timestamp) override;
    void SleepCancel(stk::TId task_id) override;
    void SwitchToNext() override;
    stk::EWaitResult Wait(stk::ISyncObject *sobj, stk::CriticalSectionSession cs_ses, stk::Timeout timeout) override;
    stk::TId Wake(stk::ISyncObject *sobj, bool all) override;
    EWaitResult WaitEventFlags(ISyncObject *sobj, CriticalSectionSession cs_ses, Timeout timeout, EventFlagsType flags,
        uint32_t options) override;
    void WakeSatisfied(ISyncObject *sobj, EventFlagsType flags_word) override;
    void WakeDeleted(ISyncObject *sobj) override;
    stk::Timeout Suspend() override;
    void Resume(stk::Timeout elapsed_ticks) override;
    stk::Weight GetWeight(stk::TId tid) const override;
    stk::IWaitObject *SelectWaiter(stk::IWaitObject::ListHeadType &wlist, stk::EWaitOrder order) override;
    bool InheritWeight(stk::TId tid, stk::TId donor_tid) override;
    bool InheritWeight(stk::TId tid, const stk::ISyncObject *sobj) override;
    void RestoreWeight(stk::TId tid, stk::ISyncObject *sobj) override;
    stk::Weight SetWeight(stk::TId tid, stk::Weight weight) override;
    stk::Timeout SetTimeSlice(stk::TId tid, stk::Timeout ticks) override;
    void ExitTask() override;
    ELockResult LockScheduler() override;
    ELockResult UnlockScheduler() override;
    ELockResult RestoreSchedulerLock(bool locked) override;
};

/*! \var s_KernelServiceSvcProxy
    \brief Shared static proxy instance exposed to unprivileged context calls.
*/
STK_MPU_SHARED_DATA_SECTION
KernelServiceSvcProxy s_StkKernelServiceUnprivProxy;

// ****************************************************************************
} // namespace {
// ****************************************************************************

STK_MPU_SHARED_CODE_SECTION
stk::TId KernelServiceSvcProxy::GetTid() const
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->GetTid();
}

STK_MPU_SHARED_CODE_SECTION
stk::Ticks KernelServiceSvcProxy::GetTicks() const
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->GetTicks();
}

STK_MPU_SHARED_CODE_SECTION
uint32_t KernelServiceSvcProxy::GetTickResolution() const
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_tick_resolution;
}

STK_MPU_SHARED_CODE_SECTION
void KernelServiceSvcProxy::Delay(stk::Timeout ticks)
{
    const ScopedPrivilegeBoost pb;
    GetContext().m_service->Delay(ticks);
}

STK_MPU_SHARED_CODE_SECTION
bool KernelServiceSvcProxy::Sleep(stk::Timeout ticks)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->Sleep(ticks);
}

STK_MPU_SHARED_CODE_SECTION
bool KernelServiceSvcProxy::SleepUntil(stk::Ticks timestamp)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->SleepUntil(timestamp);
}

STK_MPU_SHARED_CODE_SECTION
void KernelServiceSvcProxy::SleepCancel(stk::TId task_id)
{
    const ScopedPrivilegeBoost pb;
    GetContext().m_service->SleepCancel(task_id);
}

STK_MPU_SHARED_CODE_SECTION
void KernelServiceSvcProxy::SwitchToNext()
{
    const ScopedPrivilegeBoost pb;
    GetContext().m_service->SwitchToNext();
}

STK_MPU_SHARED_CODE_SECTION
void KernelServiceSvcProxy::ExitTask()
{
    const ScopedPrivilegeBoost pb;
    GetContext().m_service->ExitTask();
}

STK_MPU_SHARED_CODE_SECTION
ELockResult KernelServiceSvcProxy::LockScheduler()
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->LockScheduler();
}

STK_MPU_SHARED_CODE_SECTION
ELockResult KernelServiceSvcProxy::UnlockScheduler()
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->UnlockScheduler();
}

STK_MPU_SHARED_CODE_SECTION
ELockResult KernelServiceSvcProxy::RestoreSchedulerLock(bool locked)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->RestoreSchedulerLock(locked);
}

STK_MPU_SHARED_CODE_SECTION
stk::EWaitResult KernelServiceSvcProxy::Wait(stk::ISyncObject *sobj, stk::CriticalSectionSession cs_ses, stk::Timeout timeout)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->Wait(sobj, cs_ses, timeout);
}

STK_MPU_SHARED_CODE_SECTION
stk::TId KernelServiceSvcProxy::Wake(stk::ISyncObject *sobj, bool all)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->Wake(sobj, all);
}

STK_MPU_SHARED_CODE_SECTION
EWaitResult KernelServiceSvcProxy::WaitEventFlags(ISyncObject *sobj, CriticalSectionSession cs_ses, Timeout timeout,
    EventFlagsType flags, uint32_t options)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->WaitEventFlags(sobj, cs_ses, timeout, flags, options);
}

STK_MPU_SHARED_CODE_SECTION
void KernelServiceSvcProxy::WakeSatisfied(ISyncObject *sobj, EventFlagsType flags_word)
{
    const ScopedPrivilegeBoost pb;
    GetContext().m_service->WakeSatisfied(sobj, flags_word);
}

STK_MPU_SHARED_CODE_SECTION
void KernelServiceSvcProxy::WakeDeleted(stk::ISyncObject *sobj)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->WakeDeleted(sobj);
}

STK_MPU_SHARED_CODE_SECTION
stk::Timeout KernelServiceSvcProxy::Suspend()
{
    return 0; // not allowed for non-privileged process
}

STK_MPU_SHARED_CODE_SECTION
void KernelServiceSvcProxy::Resume(stk::Timeout elapsed_ticks)
{
    // not allowed for non-privileged process
    STK_UNUSED(elapsed_ticks);
}

STK_MPU_SHARED_CODE_SECTION
stk::Weight KernelServiceSvcProxy::GetWeight(stk::TId tid) const
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->GetWeight(tid);
}

STK_MPU_SHARED_CODE_SECTION
stk::IWaitObject *KernelServiceSvcProxy::SelectWaiter(stk::IWaitObject::ListHeadType &wlist, stk::EWaitOrder order)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->SelectWaiter(wlist, order);
}

STK_MPU_SHARED_CODE_SECTION
bool KernelServiceSvcProxy::InheritWeight(stk::TId tid, stk::TId donor_tid)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->InheritWeight(tid, donor_tid);
}

STK_MPU_SHARED_CODE_SECTION
bool KernelServiceSvcProxy::InheritWeight(stk::TId tid, const stk::ISyncObject *sobj)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->InheritWeight(tid, sobj);
}

STK_MPU_SHARED_CODE_SECTION
void KernelServiceSvcProxy::RestoreWeight(stk::TId tid, stk::ISyncObject *sobj)
{
    const ScopedPrivilegeBoost pb;
    GetContext().m_service->RestoreWeight(tid, sobj);
}

STK_MPU_SHARED_CODE_SECTION
stk::Weight KernelServiceSvcProxy::SetWeight(stk::TId tid, stk::Weight weight)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->SetWeight(tid, weight);
}

STK_MPU_SHARED_CODE_SECTION
stk::Timeout KernelServiceSvcProxy::SetTimeSlice(stk::TId tid, stk::Timeout ticks)
{
    const ScopedPrivilegeBoost pb;
    return GetContext().m_service->SetTimeSlice(tid, ticks);
}

// ############################################################################
#endif // STK_MPU
// ############################################################################

/*! \brief Get the kernel service: directly for privileged code and handlers, through the SVC proxy for
           unprivileged tasks (STK_MPU).
*/
IKernelService *IKernelService::GetInstance()
{
    IKernelService *service;

#if STK_MPU
    const bool is_priv_ctx = HW_IsPrivilegedContext();
    const bool is_handler  = HW_IsHandlerMode();

    if (is_priv_ctx || is_handler)
    {
        service = GetContext().m_service;
    }
    else
    {
        service = &s_StkKernelServiceUnprivProxy;
    }
#else
    service = GetContext().m_service;
#endif

    return service;
}

/*! \brief   Enter a critical section: auto-detects the context.
    \details Privileged code and handlers mask PRIMASK directly (Context::EnterCriticalSection()); unprivileged
             code (or a session which was marked unprivileged) enters through SVC_ENTER_CRITICAL, which masks
             with BASEPRI.
    \return  Session flag which Exit() uses to pick the matching path.
*/
STK_MPU_SHARED_CODE_SECTION
stk::hw::CriticalSection::Session stk::hw::CriticalSection::Enter(const CriticalSection::Session ses)
{
    stk::hw::CriticalSection::Session ret;

    const bool is_priv_ses = (ses != Session::SESSION_NPRIV);
    const bool is_priv_ctx = HW_IsPrivilegedContext();
    const bool is_handler  = HW_IsHandlerMode();

    if (is_priv_ses && (is_priv_ctx || is_handler))
    {
        GetContext().EnterCriticalSection();
        ret = Session::SESSION_NONE;
    }
    else
    {
        HW_UnprivEnterCriticalSection();
        ret = Session::SESSION_NPRIV;
    }

    return ret;
}

//! Exit a critical section entered by Enter(), the session flag selects the privileged or the SVC path.
STK_MPU_SHARED_CODE_SECTION
void stk::hw::CriticalSection::Exit(const CriticalSection::Session ses)
{
    if (ses != Session::SESSION_NPRIV)
    {
        GetContext().ExitCriticalSection();
    }
    else
    {
        HW_UnprivExitCriticalSection();
    }
}

STK_MPU_SHARED_CODE_SECTION
void stk::hw::SpinLock::Lock()
{
    HW_SpinLockLock(m_lock);
}

STK_MPU_SHARED_CODE_SECTION
void stk::hw::SpinLock::Unlock()
{
    HW_SpinLockUnlock(m_lock);
}

STK_MPU_SHARED_CODE_SECTION
bool stk::hw::SpinLock::TryLock()
{
    return HW_SpinLockTryLock(m_lock);
}

STK_MPU_SHARED_CODE_SECTION
stk::hw::CallerContext stk::hw::GetCallerContext()
{
    return CallerContext
    {
        .SP  = HW_GetCallerSP(),
        .EXC = HW_GetCurrentException()
    };
}

STK_MPU_SHARED_CODE_SECTION
bool stk::hw::IsInsideISR()
{
    return HW_IsHandlerMode();
}

STK_MPU_SHARED_CODE_SECTION
bool stk::hw::IsPrivilegedContext()
{
    return HW_IsPrivilegedContext();
}

/*! \brief High resolution clock: DWT cycle counter (CYCCNT) on Cortex-M3+, SysTick based on Cortex-M0/M0+/M23.
    \note  The DWT counter is started in the constructor.
*/
STK_MPU_KERNEL_CODE_SECTION
stk::hw::HiResClock::HiResClock() : stk::hw::detail::HiResClockState()
{
#if (__CORTEX_M >= 3U) && (__CORTEX_M != 23U)
    HW_DWTEnableCounter();
    m_prev = HW_DWTGetCounter();
#endif
}

/*! \brief    Get the number of elapsed CPU cycles as a monotonic 64-bit value.
    \details  DWT variant: accumulates the delta of the 32-bit counter. SysTick variant: elapsed ticks plus the
              position in the current period; the pending-SysTick flag is sampled around the counter read to
              detect a wrap between the reads.
    \warning  The 32-bit DWT counter must be sampled at least once per wrap period (2^32 cycles).
    \note     SysTick variant with STK_EXTERNAL_TICK=1: SysTick is owned by the application and must run with the
              period of the tick resolution, otherwise the value is meaningless.
*/
STK_MPU_KERNEL_CODE_SECTION
Cycles stk::hw::HiResClock::GetCycles()
{
#if (__CORTEX_M >= 3U) && (__CORTEX_M != 23U)
    // high resolution clock for Cortex-M3+ using DWT peripheral
    const uint32_t current = HW_DWTGetCounter();

    // unsigned subtraction handles the wrap-around perfectly
    const uint32_t delta = current - m_prev;
    m_acc += delta;

    m_prev = current;

    return m_acc;
#else
    // high resolution clock for Cortex-M0, stateless
    const Ticks resolution_ticks = static_cast<Ticks>(GetContext().m_tick_resolution);
    const Cycles tick_cycles     = ConvertTimeUsToClockCycles(HW_CoreClockFrequency(), resolution_ticks);

    // tick counter cannot advance while the critical section is held (SysTick ISR is deferred)
    Cycles cycles = ConvertTimeUsToClockCycles(HW_CoreClockFrequency(), (stk::GetTicks() * resolution_ticks));

    bool     wrapped = ((SCB->ICSR & SCB_ICSR_PENDSTSET_Msk) != 0U);
    uint32_t val     = HW_SysTickValue();
    if (!wrapped && ((SCB->ICSR & SCB_ICSR_PENDSTSET_Msk) != 0U))
    {
        // counter wrapped between the two reads: re-sample the post-wrap value
        wrapped = true;
        val     = HW_SysTickValue();
    }
    if (wrapped)
    {
        cycles += tick_cycles; // the tick whose ISR is still pending
    }

    const uint32_t load  = SysTick->LOAD;
    const uint32_t delta = load - val;

    const Cycles delta_cycles = static_cast<Cycles>(delta);

    // total elapsed cycles
    return cycles + delta_cycles;
#endif
}

#if STK_SYSVIEW_TIMESTAMP_SYSTICK
#if defined(__ICCARM__)
    #define STK_SYSVIEW_WEAK __weak
#else
    #define STK_SYSVIEW_WEAK __attribute__((weak))
#endif

/*! \brief   Timestamp of SystemView events on cores without DWT CYCCNT: SysTick cycles (the rate of the core clock).
    \details Elapsed ticks (advanced by the SysTick handler, before its first event is recorded) plus the cycles of
             the current period. A tick which has wrapped but whose handler has not run yet is added from PENDSTSET.
    \note    Weak, the application may define its own. The period is not corrected for tickless idle (STK_TICKLESS_IDLE),
             where the timestamps are approximate while the core sleeps.
*/
extern "C" STK_SYSVIEW_WEAK __stk_attr_used uint32_t SEGGER_SYSVIEW_X_GetTimestamp(void)
{
    uint32_t cycles  = s_StkSysViewCycles;
    bool     wrapped = ((SCB->ICSR & SCB_ICSR_PENDSTSET_Msk) != 0U); // before VAL: the flag must not be newer than it
    uint32_t val     = SysTick->VAL;

    if (!wrapped && ((SCB->ICSR & SCB_ICSR_PENDSTSET_Msk) != 0U))
    {
        // counter wrapped between the reads: sample again after the wrap
        wrapped = true;
        val     = SysTick->VAL;
    }

    const uint32_t load = SysTick->LOAD;

    if (wrapped)
    {
        cycles += (load + 1U);
    }

    return cycles + (load - val);
}
#endif // STK_SYSVIEW_TIMESTAMP_SYSTICK

STK_MPU_KERNEL_CODE_SECTION
uint32_t stk::hw::HiResClock::GetFrequency() const
{
    const uint32_t freq = HW_CoreClockFrequency();
    STK_ASSERT(freq != 0U);
    return freq;
}

#if STK_TLS && !STK_INLINE_TLS
Word stk::hw::GetTls()
{
    return GetContext().GetTls();
}

void stk::hw::SetTls(Word tp)
{
    GetContext().SetTls(tp);
}
#endif // STK_TLS && !STK_INLINE_TLS

// ----------------------------------------------------------------------------
// MPU management API
// ----------------------------------------------------------------------------

// ############################################################################
#if STK_MPU
// ############################################################################

void hw_int::pmsa::ConfigureRegion(MpuRegion &reg, const struct MpuRegionConfig &cfg, uint32_t region_idx)
{
#if STK_ARCH_ARMV8_M
    if ((cfg.size != 0U) && (cfg.access_perm != hw::mpu::EMpuAccess::ACCESS_NONE))
    {
        // hardware rules: both Base and Limit addresses must be 32-byte aligned.
        STK_ASSERT((cfg.addr & 31U) == 0U);
        STK_ASSERT((cfg.size & 31U) == 0U);

        // calculate RBAR: Base address | Shareability [4:3] | AP permissions [2:1] | Execution state [0]
        reg.addr = (cfg.addr & ~31U) |
            static_cast<uint32_t>(cfg.share) |
            static_cast<uint32_t>(cfg.access_perm) |
            static_cast<uint32_t>(cfg.exec);

        // calculate RLAR: Final 32-byte chunk base address | MAIR allocation index [3:1] | Enable Flag [0]
        // find the absolute last byte address within the protected region
        const uint32_t end_byte_addr = cfg.addr + cfg.size - 1U;
        // clear the bottom 5 bits to isolate the base of the final 32-byte window
        const uint32_t limit_addr = end_byte_addr & ~31U;
        reg.attr = limit_addr | (static_cast<uint32_t>(cfg.mem_type) << 1U) | RLAR_ENABLE_FLAG;
    }
    else
    {
        // disabled region
        reg.addr = RBAR_DISABLED_REGION(region_idx);
        reg.attr = RLAR_DISABLED_REGION;
    }
#else
    // legacy ARMv7-M Attribute layout
    if ((cfg.size != 0U) && (cfg.access_perm != hw::mpu::EMpuAccess::ACCESS_NONE))
    {
        // hardware rules: must be a strict power-of-two size, naturally aligned
        STK_ASSERT((cfg.size & (cfg.size - 1U)) == 0U);
        STK_ASSERT((cfg.addr & (cfg.size - 1U)) == 0U);

        // active ARMv7-M Base layout: masked completely by its structural size constraint
        reg.addr = (cfg.addr & ~(cfg.size - 1U)) | (1U << 4U) | (region_idx & 0xFU);

        // active Region
        const uint32_t size_field = static_cast<uint32_t>(31U - CountLeadingZeros(cfg.size)) - 1U;

        // defensive masking: Protect bits [26:24] against sentinel values or dirty enum extensions
        const uint32_t ap_bits = static_cast<uint32_t>(cfg.access_perm) & 0x07000000U;

        const uint32_t attr = (ap_bits |
            static_cast<uint32_t>(cfg.share) |
            static_cast<uint32_t>(cfg.mem_type) |
            static_cast<uint32_t>(cfg.exec));

        reg.attr = attr | (size_field << 1U) | RASR_ENABLE_FLAG;
    }
    else
    {
        // disabled region: clear out base address entirely to prevent false matches,
        // point to the target hardware index slot and strip the RASR enable flag
        reg.addr = RBAR_DISABLED_REGION(region_idx);
        reg.attr = RASR_DISABLED_REGION;
    }
#endif
}

// ****************************************************************************
namespace { // file-local block (private)
// ****************************************************************************

//! Select MPU instance: MPU_NS alias is only available when building the Secure side of ARMv8-M TrustZone.
__stk_forceinline MPU_Type *GetMpu(bool non_secure)
{
#if STK_ARCH_ARMV8_M && STK_TZ_SECURE
    return non_secure ? MPU_NS : MPU;
#else
    STK_UNUSED(non_secure); // no Secure/Non-Secure MPU alias
    return MPU;
#endif
}

//! Select SCB instance: SCB_NS alias is only available when building the Secure side of ARMv8-M TrustZone.
__stk_forceinline SCB_Type *GetScb(bool non_secure)
{
#if STK_ARCH_ARMV8_M && STK_TZ_SECURE
    return non_secure ? SCB_NS : SCB;
#else
    STK_UNUSED(non_secure); // no Secure/Non-Secure SCB alias
    return SCB;
#endif
}

// ****************************************************************************
} // namespace {
// ****************************************************************************

void hw_int::pmsa::ApplyRegion(const MpuRegion &reg, uint32_t index, bool non_secure)
{
    MPU_Type *const MPU_ptr = GetMpu(non_secure);

    MPU_ptr->RNR = index;
    __DSB();
    __ISB();

    MPU_ptr->RBAR = reg.addr;
#if STK_ARCH_ARMV8_M
    MPU_ptr->RLAR = reg.attr;
#else
    MPU_ptr->RASR = reg.attr;
#endif
}

void hw_int::pmsa::Enable(bool enable, uint32_t control_flags, bool non_secure)
{
    __stk_dmb();

    MPU_Type *const MPU_ptr = GetMpu(non_secure);
    SCB_Type *const SCB_ptr = GetScb(non_secure);

    if (enable)
    {
    #ifdef SCB_SHCSR_MEMFAULTENA_Msk
        SCB_ptr->SHCSR |= SCB_SHCSR_MEMFAULTENA_Msk;
    #endif
        MPU_ptr->CTRL = control_flags | MPU_CTRL_ENABLE_Msk;
    }
    else
    {
    #ifdef SCB_SHCSR_MEMFAULTENA_Msk
        SCB_ptr->SHCSR &= ~SCB_SHCSR_MEMFAULTENA_Msk;
    #endif
        MPU_ptr->CTRL &= ~MPU_CTRL_ENABLE_Msk;
    }

    __DSB();
    __ISB();
}

void hw_int::pmsa::DisableRegion(uint32_t index, bool non_secure)
{
    MPU_Type *const MPU_ptr = GetMpu(non_secure);

    MPU_ptr->RNR = index;

#if STK_ARCH_ARMV8_M
    MPU_ptr->RLAR = RLAR_DISABLED_REGION;
#else
    MPU_ptr->RASR = RASR_DISABLED_REGION;
#endif
}

void hw_int::pmsa::ConfigureStatic(const MpuRegionConfig cfg_list[], size_t cfg_count, uint32_t control_flags,
    bool non_secure)
{
    STK_ASSERT((cfg_list != nullptr) || (cfg_count == 0U));

    const size_t region_idx = (non_secure ? STK_CORTEX_M_MPU_TASK_REGION_IDX_NS : STK_CORTEX_M_MPU_TASK_REGION_IDX);
    STK_ASSERT((cfg_count <= region_idx) || (region_idx == 0U));

    // validate static table configuration against internal overlaps before writing hardware
    ValidateNoOverlaps(nullptr, 0U, cfg_list, cfg_count);

    Enable(false, 0U, non_secure);

    // cfg_list[i] always targets hardware region i: static regions occupy a fixed,
    // contiguous block starting at region 0, so the index is derived from array
    // position rather than being supplied by the caller
    size_t index = 0U;
    for (; index < cfg_count; ++index)
    {
        const MpuRegionConfig &cfg = cfg_list[index];

        MpuRegion reg;
        ConfigureRegion(reg, cfg, static_cast<uint32_t>(index));
        ApplyRegion(reg, static_cast<uint32_t>(index), non_secure);
    }

    // disable every remaining static-region slot so a shorter table than a previous
    // call can never leave stale configuration active in hardware; callers no longer
    // need to supply placeholder/empty entries just to occupy unused regions
    for (; index < region_idx; ++index)
    {
        MpuRegion reg;
        ConfigureRegion(reg, s_StkDisabledMpuRegion, static_cast<uint32_t>(index));
        ApplyRegion(reg, static_cast<uint32_t>(index), non_secure);
    }

    // configure memory attributes and point to the start of the per-task region beginning
    // note: ARMv7-M does not require RNR to be set as region index is embedded into RBAR,
    // though we do it for a consistency with ARMv8-M here
    {
        MPU_Type *const MPU_ptr = GetMpu(non_secure);

    #if STK_ARCH_ARMV8_M
        // configure memory attributes
        MPU_ptr->MAIR0 = MAIR0_PMSAV8_INIT;
        MPU_ptr->MAIR1 = MAIR1_PMSAV8_INIT;
    #endif

        // point to the start of the per-task config area
        MPU_ptr->RNR = region_idx;
    }

    Enable(true, control_flags, non_secure);
}

#if STK_MPU_STACK_GUARD
void hw_int::pmsa::ConfigureDynamic(TaskMpu &task_mpu, const struct MpuRegionConfig cfg_list[],
    const size_t cfg_count, IPlatform::IEventOverrider *overrider, bool non_secure)
{
    STK_ASSERT((cfg_list != nullptr) || (cfg_count == 0U));

    const size_t region_idx = (non_secure ? STK_CORTEX_M_MPU_TASK_REGION_IDX_NS : STK_CORTEX_M_MPU_TASK_REGION_IDX);
    const size_t task_mpu_regions = (non_secure ? TaskMpuNs::NUM_REGIONS : TaskMpu::NUM_REGIONS);
    STK_ASSERT(cfg_count <= task_mpu_regions);

    const size_t clamped_count = Min(cfg_count, task_mpu_regions);

    // retrieve static regions directly via overrider getter
    MpuRegionList static_regions(nullptr, 0);
    if (overrider != nullptr)
    {
        const MpuConfig *const cfg = overrider->OnConfigureMpu();
        if (cfg != nullptr)
        {
            static_regions = cfg->regions;
        }
    }

    // validate task region list internal consistency
    ValidateNoOverlaps(static_regions.GetPtr(), static_regions.GetSize(), cfg_list, clamped_count);

    // cfg_list[i] always targets task-relative slot i (hardware region region_idx + i): the index
    // is derived from array position rather than being supplied by the caller
    size_t task_idx = 0U;
    for (; task_idx < clamped_count; ++task_idx)
    {
        ConfigureRegion(task_mpu.region[task_idx], cfg_list[task_idx],
            static_cast<uint32_t>(region_idx + task_idx));
    }

    // fill any remaining task slots with a disabled-region descriptor so callers no
    // longer need to supply placeholder/empty entries just to occupy unused slots;
    // this only updates the in-memory shadow table, it takes effect in hardware on
    // the next context switch into this task, via STK_ASM_BLOCK_MPU_STACK_GUARD
    for (; task_idx < task_mpu_regions; ++task_idx)
    {
        ConfigureRegion(task_mpu.region[task_idx], s_StkDisabledMpuRegion,
            static_cast<uint32_t>(region_idx + task_idx));
    }
}
#endif // STK_MPU_STACK_GUARD

// ############################################################################
#endif // STK_MPU
// ############################################################################

// ++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
#endif // !defined(_STK_CORTEX_M_TRUSTZONE_NON_SECURE)
// ++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++

// ############################################################################
#if STK_MPU
// ############################################################################

// ****************************************************************************
namespace { // file-local block (private)
// ****************************************************************************

// ----------------------------------------------------------------------------
namespace mpu {
// ----------------------------------------------------------------------------

void FaultContext_FillMpu(FaultContext::Mpu &mpu_ctx, MPU_Type *mpu_inst)
{
    mpu_ctx.CTRL = mpu_inst->CTRL;
#if STK_ARCH_ARMV8_M
    mpu_ctx.MAIR0 = mpu_inst->MAIR0;
    mpu_ctx.MAIR1 = mpu_inst->MAIR1;
#endif

    const Word saved_rnr = mpu_inst->RNR;
    for (size_t i = 0U; i < STK_STATIC_ARRAY_SIZE(mpu_ctx.regions); ++i)
    {
        mpu_inst->RNR = static_cast<Word>(i);
        __DSB();
        __ISB();
        mpu_ctx.regions[i].RNR  = static_cast<Word>(i);
        mpu_ctx.regions[i].RBAR = mpu_inst->RBAR;
    #if STK_ARCH_ARMV8_M
        mpu_ctx.regions[i].ATTR = mpu_inst->RLAR;
    #else
        mpu_ctx.regions[i].ATTR = mpu_inst->RASR;
    #endif
    }
    mpu_inst->RNR = saved_rnr;
}

// ----------------------------------------------------------------------------
} // namespace mpu
// ----------------------------------------------------------------------------

// ****************************************************************************
} // namespace {
// ****************************************************************************

// ############################################################################
#endif // STK_MPU
// ############################################################################

/*! \brief     Fill the fault snapshot which is passed to IEventOverrider::OnException().
    \param[in] stacked_regs: Hardware exception frame of the faulting code.
    \param[in] exc_return: EXC_RETURN value of the exception.
    \details   Copies the stacked registers, CONTROL, the fault status registers (CFSR, HFSR, AFSR, MMFAR/BFAR with
               their validity flags; none of them exist on ARMv6-M) and, with STK_MPU, a snapshot of the MPU.
*/
void FaultContext::Fill(const Word *stacked_regs, Word exc_return)
{
    this->frame.R0    = stacked_regs[0];
    this->frame.R1    = stacked_regs[1];
    this->frame.R2    = stacked_regs[2];
    this->frame.R3    = stacked_regs[3];
    this->frame.R12   = stacked_regs[4];
    this->frame.LR    = stacked_regs[5];
    this->frame.PC    = stacked_regs[6];
    this->frame.xPSR  = stacked_regs[7];

    this->EXC_RETURN  = exc_return;
    this->CONTROL     = __get_CONTROL();

#if STK_ARCH_ARMV6_M
    // ARMv6-M (Cortex-M0/M0+) does not have CFSR, HFSR, AFSR, MMFAR, or BFAR.
    this->CFSR        = 0U;
    this->HFSR        = 0U;
    this->AFSR        = 0U;
    this->mmfar_valid = false;
    this->bfar_valid  = false;
    this->MMFAR       = 0U;
    this->BFAR        = 0U;
#else
    // ARMv7-M / ARMv8-M
    this->CFSR        = SCB->CFSR;
    this->HFSR        = SCB->HFSR;
    this->AFSR        = SCB->AFSR;
    this->mmfar_valid = ((this->CFSR & SCB_CFSR_MMARVALID_Msk) != 0U);
    this->bfar_valid  = ((this->CFSR & SCB_CFSR_BFARVALID_Msk) != 0U);
    this->MMFAR       = (this->mmfar_valid ? SCB->MMFAR : 0U);
    this->BFAR        = (this->bfar_valid ? SCB->BFAR : 0U);
#endif // STK_ARCH_ARMV6_M

#if STK_MPU
    mpu::FaultContext_FillMpu(this->mpu, MPU);
    #if STK_ARCH_ARMV8_M && STK_TZ_SECURE
    mpu::FaultContext_FillMpu(this->mpu_ns, MPU_NS);
    #endif
#endif // STK_MPU
}

#endif // _STK_ARCH_ARM_CORTEX_M
