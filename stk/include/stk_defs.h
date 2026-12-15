/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STK_DEFS_H_
#define STK_DEFS_H_

#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <type_traits>
#if defined(_MSC_VER)
    #include <intrin.h>
#endif
#if !defined(_STK_ASSERT_REDIRECT) && (defined(DEBUG) || defined(_DEBUG))
    #include <cassert>
#endif
#ifdef __ICCARM__
    #include <intrinsics.h>
    #if (__IAR_SYSTEMS_ICC__ < 8)
        #error "Only IAR EWARM 8.0 and higher is supported by STK."
    #endif
#endif

/*! \file  stk_defs.h
    \brief Compiler and platform low-level definitions for STK.
    \note  Includes stk_config.h first so user-level configuration macros (e.g.
           STK_TICKLESS_IDLE, STK_SEGGER_SYSVIEW) are visible to all definitions below.
           Refer to stk_config.h and project examples for configuration details.
*/

#include "stk_config.h"
#include "stk_version.h"

/*! \def   STK_SEGGER_SYSVIEW
    \brief Enables the SEGGER SystemView trace back-end when set to 1 in stk_config.h. Default: 0 (disabled).
    \note  Defaulted here so that every \c #if test of this macro is well-defined (MISRA C++ Rule 16-0-7).
*/
#ifndef STK_SEGGER_SYSVIEW
    #define STK_SEGGER_SYSVIEW (0U)
#endif

/*! \def   STK_TICKLESS_IDLE
    \brief Enables tickless (dynamic-tick) low-power operation during idle periods.
    \note  Set to 1 in stk_config.h to activate. Default: 0 (disabled).
    \note  When enabled, the tick timer is suppressed while all tasks are sleeping
           and re-armed for the nearest wakeup deadline, reducing idle power consumption.
    \note  Requires the Kernel template to be instantiated with the KERNEL_TICKLESS flag.
           KERNEL_TICKLESS is incompatible with KERNEL_HRT.
    \note  The platform driver must support tickless operation (i.e. implement the
           variable-advance OnTick overload). Not all platform back-ends support this.
    \see   KERNEL_TICKLESS, STK_TICKLESS_USE_ARM_DWT, STK_TICKLESS_TICKS_MAX
*/
#ifndef STK_TICKLESS_IDLE
    #define STK_TICKLESS_IDLE (0U)
#endif

/*! \def   STK_EXTERNAL_TICK
    \brief Disables the built-in tick ISR so ticks are driven externally.
    \note  Set to 1 in stk_config.h to activate. Default: 0 (disabled).
    \note  When enabled, the default tick interrupt handler is not generated or
           registered, and application or external code must drive ticks directly
           by calling IPlatform::ProcessTick() from a custom timer or test harness.
    \note  Mutually exclusive with a custom tick handler macro; defining both
           triggers a compile-time error.
    \see   STK_SYSTICK_HANDLER, IPlatform::ProcessTick
*/
#ifndef STK_EXTERNAL_TICK
    #define STK_EXTERNAL_TICK (0U)
#endif

/*! \def   STK_STRICT_COMPLIANCY
    \brief Allow the use of workarounds to make binary smaller and faster.
    \note  Applied workarounds will break safety-critical rules (MISRA, etc).
*/
#ifndef STK_STRICT_COMPLIANCY
    #define STK_STRICT_COMPLIANCY (0U)
#endif

/*! \def   STK_TICKLESS_USE_ARM_DWT
    \brief Use DWT timer of ARM Cortex-M for a precise tick calculation.
    \note  DWT is available on Cortex-M3 and higher only (__CORTEX_M >= 3).
           It has no effect on Cortex-M0/M0+.
    \note  STK_TICKLESS_USE_ARM_DWT has no effect on RISC-V targets.
           RISC-V tickless uses the CLINT mtime absolute timestamp for drift-free
           timer rearm and does not require rearm-error compensation.
*/
#ifndef STK_TICKLESS_USE_ARM_DWT
    #define STK_TICKLESS_USE_ARM_DWT (1U)
#endif

/*! \def   STK_TICKLESS_TICKS_MAX
    \brief Maximum number of kernel ticks the hardware timer may be suppressed in one
           tickless idle interval when STK_TICKLESS_IDLE=1. Default: 1000.
    \note  Must not exceed 100000. Values above this limit cause a compile-time error
           because the internal tick-request calculation uses a uint32_t accumulator
           that would overflow at higher values.
    \note  Increase to allow longer uninterrupted sleep intervals; decrease to improve
           wakeup responsiveness at the cost of more frequent timer interrupts.
    \see   STK_TICKLESS_IDLE, KERNEL_TICKLESS
*/
#ifndef STK_TICKLESS_TICKS_MAX
    #define STK_TICKLESS_TICKS_MAX (1000)
#endif
#if STK_TICKLESS_TICKS_MAX > 100000
    #error "STK_TICKLESS_TICKS_MAX is too large: cpu_ticks_requested may overflow uint32_t."
#endif

/*! \def   STK_TLS
    \brief Enable per-task thread-local storage (TLS).
    \note  When set to 1, the kernel saves and restores a per-task TLS pointer on
           every context switch, accessible via stk::hw::GetTlsPtr/SetTlsPtr.
           Storage (memory or CPU register) is selected by STK_TLS_PREFER_REGISTER.
    \note  Default: 0 (disabled).
    \see   STK_TLS_PREFER_REGISTER, stk::hw::GetTlsPtr, stk::hw::SetTlsPtr
*/
#ifndef STK_TLS
    #define STK_TLS (0U)
#endif

/*! \def   STK_TLS_PREFER_REGISTER
    \brief Store the per-task TLS pointer in a dedicated CPU register instead of
           the stk::Stack::tls member, enabling single-instruction TLS access.
    \note  **ARM Cortex-M:** uses r9 (ARM EABI "platform register", AAPCS 5.2.2).
           Every translation unit that contains task code \e must be compiled with
           \c -ffixed-r9. Without it the compiler may allocate r9 as an ordinary
           callee-saved register, silently overwriting the TLS pointer after a
           context switch. See stk_arch_arm-cortex-m.h for the full explanation.
    \note  **RISC-V:** uses the \c tp (x4) register, which is reserved for TLS by
           the RISC-V psABI. STK_TLS_PREFER_REGISTER is set to 1 on RISC-V;
           no additional compiler flags are needed. Can be overridden to 0 safely.
    \note  When set to 1 the stk::Stack has no \c tls member, saving one \c Word of RAM per task.
    \note  Default: 0 on all architectures except RISC-V, where it is 1. Leave at 0 if
           \c -ffixed-r9 cannot be applied to all task translation units (e.g. pre-built
           third-party libraries); the memory-based fallback costs one extra load/store per TLS access.
    \warning Cortex-M only: \c -ffixed-r9 must be applied to \e every translation
           unit in the binary that contains task code, including inlined functions
           and any library code those tasks call. A single TU compiled without
           the flag is sufficient to cause intermittent, hard-to-reproduce TLS
           corruption.
    \warning STK_TLS_PREFER_REGISTER=0 is not supported in non-Privileged context.
    \see   STK_TLS, stk::hw::GetTlsPtr, stk::hw::SetTlsPtr
*/
#ifndef STK_TLS_PREFER_REGISTER
    #ifdef _STK_ARCH_RISC_V
        #define STK_TLS_PREFER_REGISTER (1U)
    #else
        #define STK_TLS_PREFER_REGISTER (0U)
    #endif
#endif

/*! \def   STK_MPU
    \brief If 1, enable MPU support.
*/
#ifndef STK_MPU
    #define STK_MPU (0U)
#endif

/*! \def   STK_MPU_STACK_GUARD
    \brief If 1, reprogram one MPU region to the active task's own stack on every switch.
*/
#ifndef STK_MPU_STACK_GUARD
    #define STK_MPU_STACK_GUARD (0U)
#endif

/*! \def   STK_MPU_TASK_REGIONS
    \brief Number of hardware MPU region slots reserved per task (\c stk::TaskMpu::NUM_REGIONS).
    \details Slot 0 is always the automatic per-task stack guard; the remaining slots
           (\c STK_MPU_TASK_REGIONS - 1) are available to the application via
           \c ITask::GetMpuRegions(). Only consumed when \c STK_MPU_STACK_GUARD is enabled.
    \note  Supported values: 2, 4, 6, 8, 12, or 16. A smaller value frees up MPU regions for
           static/global use (see \c STK_CORTEX_M_MPU_TASK_REGION_IDX) and shrinks the
           per-task \c TaskMpu footprint and context-switch burst-copy, at the cost of
           fewer application-defined per-task regions.
    \note  Default: 2.
    \see   STK_MPU_STACK_GUARD, stk::TaskMpu, ITask::GetMpuRegions
*/
#ifndef STK_MPU_TASK_REGIONS
    #define STK_MPU_TASK_REGIONS (2U)
#endif
#ifndef STK_MPU_TASK_REGIONS_NS
    #define STK_MPU_TASK_REGIONS_NS (STK_MPU_TASK_REGIONS)
#endif
#if STK_MPU_STACK_GUARD && \
    (STK_MPU_TASK_REGIONS != 2U) && (STK_MPU_TASK_REGIONS != 4U) && \
    (STK_MPU_TASK_REGIONS != 6U) && (STK_MPU_TASK_REGIONS != 8U) && \
    (STK_MPU_TASK_REGIONS != 12U) && (STK_MPU_TASK_REGIONS != 16U)
    #error "STK_MPU_TASK_REGIONS must be defined as 2, 4, 6, 8, 12, or 16"
#endif
#if STK_MPU_STACK_GUARD && \
    (STK_MPU_TASK_REGIONS_NS != 2U) && (STK_MPU_TASK_REGIONS_NS != 4U) && \
    (STK_MPU_TASK_REGIONS_NS != 6U) && (STK_MPU_TASK_REGIONS_NS != 8U) && \
    (STK_MPU_TASK_REGIONS_NS != 12U) && (STK_MPU_TASK_REGIONS_NS != 16U)
    #error "STK_MPU_TASK_REGIONS_NS must be defined as 2, 4, 6, 8, 12, or 16"
#endif

/*! \def   STK_TZ_SECURE
    \brief ARM TrustZone: Defines Secure (1) build.
*/
#ifndef STK_TZ_SECURE
    #if defined(__ARM_FEATURE_CMSE) && (__ARM_FEATURE_CMSE == 3)
        #define STK_TZ_SECURE (1)
    #else
        #define STK_TZ_SECURE (0)
    #endif
#endif

/*! \def   STK_TZ_NON_SECURE
    \brief ARM TrustZone: Defines Non-Secure (1) build.
*/
#ifndef STK_TZ_NON_SECURE
    #if defined(__ARM_FEATURE_CMSE) && (__ARM_FEATURE_CMSE == 1)
        #define STK_TZ_NON_SECURE (1)
    #else
        #define STK_TZ_NON_SECURE (0)
    #endif
#endif

// ARM TrustZone Non-Secure binary configuration validation.
#ifdef _STK_CORTEX_M_TRUSTZONE_NON_SECURE
#if !STK_TZ_NON_SECURE
    #error "Do not use -cmse compiler flag for Non-Secure binary compilation!"
#endif
#endif

// Task MPU is supported only when MPU is enabled globally.
#if STK_MPU_STACK_GUARD && !STK_MPU
    #error "Enable MPU support (STK_MPU=1) to use per-task MPU feature (STK_MPU_STACK_GUARD=1)!"
#endif

/*! \def   STK_CORE_FREQ_UNIFIED
    \brief Set to (1) if all cores of CPU have the same frequency, set (0) otherwise.
*/
#ifndef STK_CORE_FREQ_UNIFIED
    #define STK_CORE_FREQ_UNIFIED (1U)
#endif

/*! \def   STK_STACK_NEEDS_TASK_ID
    \brief When defined as 1, the Stack descriptor (stk::Stack) carries a \c tid field
           used by the SEGGER SystemView trace back-end to identify tasks during context switches.
    \note  Automatically defined to 1 (guarded by \c #ifndef, so a prior manual definition is
           respected) whenever STK_SEGGER_SYSVIEW \e or STK_MPU_STACK_GUARD is enabled. Do not
           rely on defining this macro manually; enable STK_SEGGER_SYSVIEW or STK_MPU_STACK_GUARD
           instead.
    \see   STK_SEGGER_SYSVIEW, STK_MPU_STACK_GUARD, stk::Stack
*/
#if STK_SEGGER_SYSVIEW || STK_MPU_STACK_GUARD
	#ifndef STK_STACK_NEEDS_TASK_ID
		#define STK_STACK_NEEDS_TASK_ID (1U)
	#endif
#endif

/*! \def   STK_SYNC_DEBUG_NAMES
    \brief Enable debug names for synchronization primitives (mutexes, events, etc.) for debugging and tracing purposes.
    \note  When set to 1, synchronization objects gain a string name field (see ITraceable::SetTraceName)
           that is visible in SEGGER SystemView and other trace tools.
    \note  Automatically set to 1 when STK_SEGGER_SYSVIEW is enabled. Can be manually defined in stk_config.h to override the default.
    \note  Default: 0 (disabled) unless STK_SEGGER_SYSVIEW is active.
*/
#if !defined(STK_SYNC_DEBUG_NAMES) && STK_SEGGER_SYSVIEW
    #define STK_SYNC_DEBUG_NAMES (1U)
#elif !defined(STK_SYNC_DEBUG_NAMES)
    #define STK_SYNC_DEBUG_NAMES (0U)
#endif

/*! \def   STK_EVENT_FLAGS_TYPE
    \brief Unsigned integer type of the event flags mask kept by the kernel in the wait object of a task blocked
           on stk::sync::EventFlagsT (see stk::EventFlagsType).
    \note  Lets EventFlagsT::Set() wake only the waiters whose condition is met. An EventFlagsT<T> wait whose
           flags mask does not fit this type (e.g. bits 32-62 of EventFlagsT<uint64_t> with the default uint32_t)
           still works, but such a waiter is woken by every Set() to re-evaluate its condition.
    \note  Define as \c uint64_t to get the selective wake-up for all 63 flags of EventFlagsT<uint64_t>,
           at the cost of 4 more bytes of RAM per task slot in KERNEL_SYNC mode.
    \note  Default: \c uint32_t.
*/
#ifndef STK_EVENT_FLAGS_TYPE
    #define STK_EVENT_FLAGS_TYPE uint32_t
#endif

/*! \def   STK_STACK_GUARD
    \brief If 1, kernel will check stack health on every context switch.
*/
#ifndef STK_STACK_GUARD
    #define STK_STACK_GUARD (1U)
#endif

/*! \def   STK_VIRT_DTOR
    \brief Expands to nothing if STK_STRICT_COMPLIANCY=0 (non-virtual destructors, smaller objects),
           to \c virtual if STK_STRICT_COMPLIANCY=1 (strict-rule compliant).
*/
#if !STK_STRICT_COMPLIANCY
    #define STK_VIRT_DTOR
#else
    #define STK_VIRT_DTOR virtual
#endif

/*! \def   __stk_forceinline
    \brief Forces compiler to always inline the decorated function, regardless of optimisation level.
    \note  Used on latency-critical paths (ISR handlers, scheduler hot paths) where a function call
           overhead would be unacceptable or would unpredictably affect real-time timing.
    \note  On compilers not listed below the attribute expands to nothing (inlining becomes a hint only).
*/
#if defined(__GNUC__) || defined(__ICCARM__)
    #define __stk_forceinline __attribute__((always_inline)) inline
#elif defined(_MSC_VER)
    #define __stk_forceinline __forceinline
#else
    #define __stk_forceinline inline
#endif

/*! \def       __stk_aligned
    \brief     Specifies minimum alignment in bytes for the decorated variable or struct member (data instance prefix).
    \param[in] x: Required alignment in bytes. Must be a power of two.
    \note      On compilers not listed below the attribute expands to nothing and alignment is not enforced.
               Verify alignment-sensitive data on new toolchains.
*/
#if defined(__GNUC__) || defined(__ICCARM__)
    #define __stk_aligned(x) __attribute__((aligned(x)))
#elif defined(_MSC_VER)
    #define __stk_aligned(x) __declspec(align(x))
#else
    #error "__stk_aligned(x) is not implemented for this compiler. Add a definition to stk_defs.h."
#endif

/*! \def   __stk_weak
    \brief Marks a function or variable as weak, allowing it to be overridden by the user.
    \note  On compilers not listed below the attribute expands to nothing.
           If not supported, multiple definition errors may occur during linking.
*/
#if defined(__GNUC__) || defined(__clang__) || defined(__ICCARM__) || defined(__CC_ARM) || defined(__ARMCC_VERSION)
    #define __stk_weak __attribute__((weak))
#else
    #define __stk_weak
#endif

/*! \def   __stk_attr_naked
    \brief Suppresses compiler-generated function prologue and epilogue (function prefix).
    \note  The decorated function must consist of inline assembly only. C statements that rely
           on a stack frame (local variables, non-trivial expressions, function calls) produce
           undefined behaviour. Used for context-switch stubs and ISR entry points where the
           register save/restore sequence must be precisely hand-written.
*/
#if defined(__GNUC__) || defined(__ICCARM__)
    #define __stk_attr_naked __attribute__((naked))
#else
    #define __stk_attr_naked
#endif

/*! \def   __stk_attr_noreturn
    \brief Declares that function never returns to its caller (function prefix).
    \note  Enables compiler to omit return-path code and dead-store warnings after the call site.
    \warning Applying this attribute to a function that does return produces undefined behaviour.
*/
#if defined(__GNUC__) || defined(__ICCARM__)
    #define __stk_attr_noreturn __attribute__((__noreturn__))
#else
    #define __stk_attr_noreturn
#endif

/*! \def   __stk_attr_unused
    \brief Suppresses compiler warnings about an unused type, variable, or function (declaration prefix).
    \note  Does not prevent the linker from discarding the symbol. Use __stk_attr_used when the symbol
           must be retained regardless of whether it appears to be referenced.
*/
#if defined(__GNUC__) || defined(__ICCARM__)
    #define __stk_attr_unused __attribute__((unused))
#else
    #define __stk_attr_unused
#endif

/*! \def   __stk_attr_used
    \brief Marks a symbol as used, preventing the linker from discarding it even if no references are visible (declaration prefix).
    \note  Commonly applied to ISR vector table entries, trap stubs, and objects placed in special
           linker sections that are referenced only from assembly or linker scripts.
*/
#if defined(__GNUC__) || defined(__ICCARM__)
    #define __stk_attr_used __attribute__((used))
#else
    #define __stk_attr_used
#endif

/*! \def   __stk_attr_noinline
    \brief Prevents compiler from inlining the decorated function (function prefix).
    \note  Used where inlining would obscure stack-depth analysis, produce unpredictable code size,
           or make profiling and tracing results misleading.
*/
#if defined(__GNUC__) || defined(__ICCARM__)
    #define __stk_attr_noinline __attribute__((noinline))
#else
    #define __stk_attr_noinline
#endif

/*! \def   __stk_attr_cold
    \brief Marks a rarely executed function (function prefix): the compiler optimizes it for size and does not
           inline its callees into it as aggressively.
*/
#if defined(__GNUC__) && !defined(__ICCARM__)
    #define __stk_attr_cold __attribute__((cold))
#else
    #define __stk_attr_cold
#endif

/*! \def   __stk_attr_deprecated
    \brief Marks a function, class, variable, or typedef as deprecated (declaration prefix).
    \note  The compiler will emit a warning at every call site or use of the decorated symbol,
           prompting callers to migrate to the replacement API.
*/
#if defined(__GNUC__) || defined(__ICCARM__)
    #define __stk_attr_deprecated __attribute__((deprecated))
#elif defined(_MSC_VER)
    #define __stk_attr_deprecated __declspec(deprecated)
#else
    #define __stk_attr_deprecated
#endif

/*! \def       __stk_attr_deprecated_type
    \brief     Marks a type alias (typedef or alias template) as deprecated and attaches a migration message (declarator suffix).
    \param[in] MSG: String literal shown in the compiler warning, normally the replacement name.
    \note      Unlike __stk_attr_deprecated (declaration prefix) this macro is placed \e after the declared name,
               before \c = or \c ;. That is the one position accepted for both \c typedef and \c using by every
               supported compiler:
               \code
               typedef sched::SwitchStrategyEDF SwitchStrategyEDF __stk_attr_deprecated_type("Use stk::sched::SwitchStrategyEDF");
               template <bool B> using Foo __stk_attr_deprecated_type("Use stk::sched::Foo") = sched::Foo<B>;
               \endcode
    \note      GCC/Clang/IAR expand to \c __attribute__((deprecated(MSG))) (works in C++11 mode), MSVC to the
               standard \c [[deprecated(MSG)]]. On other compilers the macro expands to nothing.
    \note      Clang does not diagnose uses of a deprecated \e alias \e template (compiler limitation, any attribute
               spelling); deprecated typedefs are diagnosed normally by all compilers.
*/
#if defined(__GNUC__) || defined(__ICCARM__)
    #define __stk_attr_deprecated_type(MSG) __attribute__((deprecated(MSG)))
#elif defined(_MSC_VER)
    #define __stk_attr_deprecated_type(MSG) [[deprecated(MSG)]]
#else
    #define __stk_attr_deprecated_type(MSG)
#endif

/*! \brief Emits a full (sequentially-consistent) memory barrier (in-code statement).
    \note  Prevents both the compiler and the CPU from reordering memory accesses across this point.
           Used to enforce visibility ordering between cores or between a task and an ISR without
           entering a critical section.
*/
#if defined(__GNUC__) || defined(__clang__)
    static __stk_forceinline void __stk_full_memfence() { __sync_synchronize(); }
#elif defined(__ICCARM__)
    static __stk_forceinline void __stk_full_memfence() { __DMB(); }
#elif defined(_MSC_VER)
    static __stk_forceinline void __stk_full_memfence()
    {
    #if defined(_M_ARM64) || defined(_M_ARM64EC)
        __dmb(_ARM64_BARRIER_SY);
    #elif defined(_M_AMD64) || defined(_M_IX86)
        _mm_mfence();
    #else
        volatile long barrier = 0L;
        _InterlockedOr(&barrier, 0L);
    #endif
    }
#else
    #error "__stk_full_memfence() is not implemented for this compiler. Add a definition to stk_defs.h."
#endif

/*! \brief Compiler-only barrier: prevents instruction reordering by the compiler,
           emits no hardware instruction and costs zero cycles.
    \note  Use to pin a memory access to its intended position in the instruction
           stream without any bus or cache side-effects.
    \note  On MSVC _ReadWriteBarrier() is the equivalent: a compiler fence with
           no hardware instruction emitted, deprecated in favour of volatile but
           still the correct lightweight barrier for this purpose.
*/
#if defined(__GNUC__) || defined(__clang__) || defined(__ICCARM__)
    static __stk_forceinline void __stk_compiler_barrier() { __asm volatile("" ::: "memory"); }
#elif defined(_MSC_VER)
    static __stk_forceinline void __stk_compiler_barrier() { _ReadWriteBarrier(); }
#else
    #error "__stk_compiler_barrier() is not implemented for this compiler. Add a definition to stk_defs.h."
#endif

/*! \brief Emits a CPU pipeline-relaxation hint for use inside hot busy-wait (spin) loops (in-code statement).
    \note  Reduces power consumption and memory-bus contention while spinning by signalling to the CPU
           that the current thread is in a spin-wait. Platform-specific expansions:
           - x86/x64 (GCC/Clang/MSVC): the \c PAUSE instruction via \c __builtin_ia32_pause() or \c _mm_pause().
           - RISC-V with Zihintpause (GCC/Clang): the \c PAUSE hint via \c __builtin_riscv_pause().
           - RISC-V without Zihintpause (GCC/Clang): falls back to a \c nop compiler barrier
             (compiler-reordering fence only, no CPU-level memory fence).
           - ARM Cortex-M (GCC/Clang/IAR): the \c YIELD instruction via inline asm; valid Thumb on all M0-M33 variants.
           - ARM Cortex-M (MSVC): the \c YIELD instruction via \c __yield().
           - Other/unknown GCC/Clang targets: falls back to an empty inline-asm compiler barrier
             (compiler-reordering fence only, no CPU-level memory fence).
           - Other/unknown MSVC targets: falls back to \c __stk_full_memfence() (a true CPU memory fence).
    \note  Can be redefined externally (e.g. in test harnesses) to intercept control inside kernel
           waiting loops without modifying kernel source.
*/
#ifndef __stk_relax_cpu
#if defined(__GNUC__) || defined(__clang__)
    #if defined(__i386__) || defined(__x86_64__)
    static __stk_forceinline void __stk_relax_cpu() { __builtin_ia32_pause(); }
    #elif defined(__riscv)
        #ifdef __riscv_zihintpause
            static __stk_forceinline void __stk_relax_cpu() { __builtin_riscv_pause(); }
        #else
            static __stk_forceinline void __stk_relax_cpu() { __asm volatile("nop" ::: "memory"); }
        #endif
    #elif defined(__ARM_ARCH) || defined(_STK_ARCH_ARM_CORTEX_M)
            static __stk_forceinline void __stk_relax_cpu() { __asm volatile("yield" ::: "memory"); }
    #else
            static __stk_forceinline void __stk_relax_cpu() { __asm volatile("" ::: "memory"); }
    #endif
#elif defined(__ICCARM__)
    static __stk_forceinline void __stk_relax_cpu() { __asm volatile("YIELD"); }
#elif defined(_MSC_VER)
    #if defined(_M_IX86) || defined(_M_X64)
        static __stk_forceinline void __stk_relax_cpu() { _mm_pause(); }
    #elif defined(_M_ARM) || defined(_M_ARM64)
        static __stk_forceinline void __stk_relax_cpu() { __yield(); }
    #else
        static __stk_forceinline void __stk_relax_cpu() { __stk_full_memfence(); }
    #endif
#else
    #error "__stk_relax_cpu() is not implemented for this compiler. Add a definition to stk_defs.h."
#endif
#endif

/*! \def   __stk_debug_break
    \brief Triggers a hardware breakpoint, halting execution in an attached debugger (in-code statement).
    \note  Behaviour by build and architecture:
           - Release build (neither \c DEBUG nor \c _DEBUG defined): always expands to nothing,
             regardless of architecture.
           - Debug build with a recognised architecture (\c _STK_ARCH_ARM_CORTEX_M,
             \c _STK_ARCH_RISC_V, or \c _STK_ARCH_X86_WIN32): emits the appropriate
             breakpoint instruction (\c bkpt, \c ebreak, or \c __debugbreak / \c int $3).
           - Debug build with no recognised architecture: the macro is left \b undefined.
             Any usage site will produce a compiler error. Add a definition for your
             architecture in stk_defs.h or define it to nothing in stk_config.h to suppress.
    \note  Used in assertion handlers and fault paths to halt the system at the exact failure point
           rather than continuing into undefined state.
*/
#if defined(DEBUG) || defined(_DEBUG)
    #if defined(_STK_ARCH_ARM_CORTEX_M)
        static __stk_forceinline void __stk_debug_break() { __asm volatile("bkpt 0"); }
    #elif defined(_STK_ARCH_RISC_V)
        static __stk_forceinline void __stk_debug_break() { __asm volatile("ebreak"); }
    #elif defined(_STK_ARCH_X86_WIN32)
        #ifdef _MSC_VER
            static __stk_forceinline void __stk_debug_break() { __debugbreak(); }
        #else
            static __stk_forceinline void __stk_debug_break() { __asm volatile("int $3"); }
        #endif
    #else
        static __stk_forceinline void __stk_debug_break() {}
    #endif
#else
    static __stk_forceinline void __stk_debug_break() {}
#endif

/*! \def   __stk_constexpr_cpp17
    \brief constexpr definition for C++17 and above.
    \note  Can be used as 'if __stk_constexpr_cpp17 (x) {}' with C++11 without a warning.
*/
#if (__cplusplus >= 201703L) || (defined(_MSVC_LANG) && (_MSVC_LANG >= 201703L))
    #define __stk_constexpr_cpp17 constexpr
#else
    #define __stk_constexpr_cpp17
#endif

    /*! \def   STK_ASSERT
        \brief Runtime assertion. Halts execution if the expression \a e evaluates to false.
        \note  Behaviour depends on build configuration:
               - If \c _STK_ASSERT_REDIRECT is defined: always redirects to the custom handler
                 \c STK_ASSERT_HANDLER (regardless of debug/release build type). Signature:
                 \code void STK_ASSERT_HANDLER(const char *expr, const char *file, int32_t line); \endcode
                 Use this on embedded targets where the standard assert handler is unavailable,
                 or where a custom fault logger or LED indicator is preferred.
               - Else if \c DEBUG or \c _DEBUG is defined (debug build): maps to the standard
                 \c assert() macro from \c <cassert>, which halts execution on failure.
               - Else (release build): expands to nothing. The expression \a e is completely
                 elided, including any side effects. Do not rely on side effects inside STK_ASSERT.
        \warning In release builds without \c _STK_ASSERT_REDIRECT, all assertions are silently
                 removed. Safety-critical applications (ISO 26262, IEC 61508) should define
                 \c _STK_ASSERT_REDIRECT to retain fault detection in all build configurations.
    */
#if defined(_STK_ASSERT_REDIRECT) || defined(DEBUG) || defined(_DEBUG)
    extern "C" void STK_ASSERT_HANDLER(const char *expr, const char *file, int32_t line);
    namespace stk { namespace detail {
        // accept only boolean expressions (a single template: no overload set mixing templates and non-templates)
        template <typename T> constexpr bool assert_cond(T cond) noexcept
        {
            static_assert(std::is_same<T, bool>::value, "STK_ASSERT: expression must be of type bool");
            return cond;
        }
    } }
#endif
#ifdef _STK_ASSERT_REDIRECT
    #define STK_ASSERT(e) \
        (::stk::detail::assert_cond(e) \
            ? static_cast<void>(0) \
            : STK_ASSERT_HANDLER(#e, __FILE__, static_cast<int32_t>(__LINE__)))
#else
    #if defined(DEBUG) || defined(_DEBUG)
        #define STK_ASSERT(e) assert(::stk::detail::assert_cond(e))
    #else
        #define STK_ASSERT(e) static_cast<void>(0)
    #endif
#endif

/*! \def   STK_STATIC_ASSERT_DESC_N
    \brief Compile-time assertion with a name tag and a custom error description.
    \note  \a NAME is a documentation tag only: it is not used in the expansion (a \c static_assert
           declares no symbol), so repeating a name in the same scope is harmless.
    \note  \a DESC is a string literal shown in the compiler diagnostic. Prefer this over
           STK_STATIC_ASSERT_N when the expression alone would not be self-explanatory.
*/
#define STK_STATIC_ASSERT_DESC_N(NAME, X, DESC) static_assert((X), DESC)

/*! \def   STK_STATIC_ASSERT_DESC
    \brief Compile-time assertion with a custom error description. Produces a compilation error if \a X is false.
*/
#define STK_STATIC_ASSERT_DESC(X, DESC) STK_STATIC_ASSERT_DESC_N(N, X, DESC)

/*! \def   STK_STATIC_ASSERT_N
    \brief Compile-time assertion with a name tag (documentation only, see STK_STATIC_ASSERT_DESC_N).
    \note  The compiler diagnostic message is the stringified form of expression \a X.
           Use STK_STATIC_ASSERT_DESC_N when you need a more descriptive error message.
*/
#define STK_STATIC_ASSERT_N(NAME, X) STK_STATIC_ASSERT_DESC_N(N, (X), #X)

/*! \def   STK_STATIC_ASSERT
    \brief Compile-time assertion. Produces a compilation error if \a X is false.
*/
#define STK_STATIC_ASSERT(X) STK_STATIC_ASSERT_DESC_N(N, (X), #X)

/*! \def   STK_STACK_MEMORY_FILLER
    \brief Sentinel value written to the entire stack region at initialization (stack watermark pattern).
    \note  Used to detect stack overflow and to measure peak stack usage at run-time: any stack word
           that still contains this value was never written by the task.
    \note  Defaults to \c 0xDEADBEEF on 32-bit targets and \c 0xDEADBEEFDEADBEEF on 64-bit targets.
           Can be overridden by defining STK_STACK_MEMORY_FILLER before including this header or in stk_config.h.
*/
#ifndef STK_STACK_MEMORY_FILLER
    #define STK_STACK_MEMORY_FILLER (static_cast<stk::Word>((sizeof(stk::Word) <= 4U) ? 0xDEADBEEFU : 0xDEADBEEFDEADBEEFULL))
#endif

/*! \def   STK_STACK_MEMORY_ALIGN
    \brief Stack memory alignment.
*/
#ifndef STK_STACK_MEMORY_ALIGN
    #if defined(__riscv) || defined(__aarch64__) // AArch64: SP must be 16 bytes aligned
        #define STK_STACK_MEMORY_ALIGN (16U)
    #elif defined(__i386__) || defined(__x86_64__) || defined(_M_IX86) || defined(_M_X64)
        #define STK_STACK_MEMORY_ALIGN (8U)
    #else // ARM, others
        #define STK_STACK_MEMORY_ALIGN (4U)
    #endif
#endif

/*! \def   STK_CS_NESTINGS_MAX
    \brief Maximum allowable recursion depth for critical section entry (default: 16).
    \note  Establishes a hard deterministic bound for nested calls to Context::EnterCriticalSection()
           and Context::UnprivEnterCriticalSection(). This limit is mandatory for safety-critical
           certification (e.g., ISO 26262, IEC 61508) to prevent unbounded stack usage
           and identify logic deadlocks.
    \note  Exceeding this value at runtime shall trigger a Kernel Panic with the code
           KERNEL_PANIC_CS_NESTING_OVERFLOW to transition the system into a Safe State.
           Can be overridden in stk_config.h based on Worst-Case Stack Usage (WCSU) analysis.
*/
#ifndef STK_CS_NESTINGS_MAX
    #define STK_CS_NESTINGS_MAX (16U)
#endif

/*! \def   STK_ARCH_CPU_COUNT
    \brief Number of physical CPU cores available to the scheduler (default: 1).
    \note  Sizes the per-CPU platform context array. Set to the actual core count for SMP targets.
           Can be defined in the architecture header or stk_config.h.
*/
#ifndef STK_ARCH_CPU_COUNT
    #define STK_ARCH_CPU_COUNT (1U)
#endif

/*! \brief Memory fence for data which is published to other tasks through a lock word (mutex owner, etc.).
    \note  Single core: a compiler barrier only. Tasks and ISRs of one core observe each other's stores in program
           order, the CPU can not reorder them against its own later loads, so a hardware barrier (DMB, a pipeline
           stall) would cost cycles without adding anything. Multi-core: full hardware fence.
*/
#if (STK_ARCH_CPU_COUNT > 1U)
    static __stk_forceinline void __stk_lock_memfence() { __stk_full_memfence(); }
#else
    static __stk_forceinline void __stk_lock_memfence() { __stk_compiler_barrier(); }
#endif

/*! \def   STK_STACK_SIZE_MIN
    \brief Minimum stack size in elements of \c Word, shared by all stack allocation lower-bound checks.
    \see   StackMemoryWrapper, STK_SLEEP_TRAP_STACK_SIZE
    \note  This is the smallest stack that can correctly save and restore all CPU registers during
           a context switch or service trap. The required size depends on the number of registers
           the architecture mandates saving and specific platform alignment requirements.
    \note  Default values by architecture:
           - ARM Cortex-M and RISC-V RV32E (reduced 16-register file): 32 elements.
           - Standard RISC-V (RV32I / RV64I) without FPU: 256 elements
             (larger register file; smaller sizes may cause memory corruption on RP2350).
           - Standard RISC-V with FPU: 512 elements + (__riscv_flen * 2)
             (dedicated FP registers significantly expand the required frame size).
           - ARM Cortex-R and Cortex-A with FPU: 128 elements (all FPU registers are part of the task context).
    \note  Can be overridden to any larger value in stk_config.h if your application's
           interrupt nesting or stack frame size requires it.
*/
#ifndef STK_STACK_SIZE_MIN
    #ifdef __riscv
        #if defined(__riscv_flen) && (__riscv_flen != 0)
            // 32 FP registers * (__riscv_flen / 8) bytes / sizeof(Word) + 4 words margin (fcsr/alignment)
            #define STK_FP_STACK_WORDS (((32U * (__riscv_flen / 8U)) + sizeof(Word) - 1U) / sizeof(Word) + 4U)
        #else
            #define STK_FP_STACK_WORDS (0U)
        #endif
        #if defined(__riscv_32e) && (__riscv_32e == 1)
            // RISC-V RV32E (Embedded): 16-register file
            #define STK_STACK_SIZE_MIN (64U + STK_FP_STACK_WORDS)
        #else
            // Standard RISC-V (RV32I/RV64I): 32-register file
            #define STK_STACK_SIZE_MIN (256U + STK_FP_STACK_WORDS)
        #endif
    #elif defined(_STK_ARCH_ARM_CORTEX_R) || defined(_STK_ARCH_ARM_CORTEX_A)
        #if defined(__ARM_FP) || defined(__ARM_NEON)
            // ARM Cortex-R / Cortex-A with FPU/NEON
            #define STK_STACK_SIZE_MIN 256U
        #else
            // ARM Cortex-R / Cortex-A without FPU
            #define STK_STACK_SIZE_MIN 128U
        #endif
    #else
        // ARM Cortex-M and other architectures
        #if defined(__ARM_FP)
            // ARM Cortex-M with FPU (e.g., M4F/M7/M33/M55)
            #define STK_STACK_SIZE_MIN 96U
        #else
            // ARM Cortex-M without FPU and other targets
            #define STK_STACK_SIZE_MIN 64U
        #endif
    #endif
#endif

/*! \def   STK_SLEEP_TRAP_STACK_SIZE
    \brief Stack size for the sleep trap in elements of \c Word (default: STK_STACK_SIZE_MIN).
    \see   Kernel::SleepTrapStackMemory
    \note  If IEventOverrider::OnSleep() is overridden with a non-trivial implementation (e.g.
           calling platform-specific low-power APIs that use the stack), increase this value
           to accommodate the additional stack frame depth required by that implementation.
           Can be defined in stk_config.h.
*/
#ifndef STK_SLEEP_TRAP_STACK_SIZE
    #define STK_SLEEP_TRAP_STACK_SIZE (STK_STACK_SIZE_MIN)
#endif

/*! \def   STK_ENDIAN_IDX_HI
    \brief Array index of the high 32-bit word when a 64-bit value is viewed as \c uint32_t[2].
    \note  Big-endian: 0 (high word first). Little-endian: 1 (high word second).
    \see   STK_ENDIAN_IDX_LO, hw::ReadVolatile64, hw::WriteVolatile64
*/
/*! \def   STK_ENDIAN_IDX_LO
    \brief Array index of the low 32-bit word when a 64-bit value is viewed as \c uint32_t[2].
    \note  Big-endian: 1 (low word second). Little-endian: 0 (low word first).
    \see   STK_ENDIAN_IDX_HI, hw::ReadVolatile64, hw::WriteVolatile64
*/
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
    #define STK_ENDIAN_IDX_HI (0U) // big-endian: high word at index 0
    #define STK_ENDIAN_IDX_LO (1U) // big-endian: low word at index 1
#else
    #define STK_ENDIAN_IDX_HI (1U) // little-endian (default): high word at index 1
    #define STK_ENDIAN_IDX_LO (0U) // little-endian (default): low word at index 0
#endif

/*! \def       STK_NONCOPYABLE_CLASS
    \brief     Deletes (\c = delete) the copy constructor and copy assignment operator of a class.
    \param[in] TYPE: The name of the class to be made non-copyable.
    \note      Place it inside the class body, typically in the \c private or \c protected section.
*/
#define STK_NONCOPYABLE_CLASS(TYPE)\
    TYPE(const TYPE &) = delete;\
    TYPE &operator=(const TYPE &) = delete;

/*! \def       STK_UNUSED
    \brief     Explicitly marks a variable as unused to suppress compiler warnings.
*/
#define STK_UNUSED(X) static_cast<void>((X))

/*! \def       STK_LIKELY
    \brief     Provides a compiler hint that the given expression is highly likely to evaluate to true.
    \param     x The expression to evaluate.
*/
/*! \def       STK_UNLIKELY
    \brief     Provides a compiler hint that the given expression is highly unlikely to evaluate to true
               (typically used for error handling).
    \param     x The expression to evaluate.
*/
#if __cplusplus >= 202002L
    #define STK_LIKELY(x)   ([&]() { if (!!(x)) [[likely]] { return true; } else { return false; } }())
    #define STK_UNLIKELY(x) ([&]() { if (!!(x)) { return true; } else [[unlikely]] { return false; } }())
#elif defined(__GNUC__) || defined(__clang__)
    #define STK_LIKELY(x)   __builtin_expect(!!(x), 1)
    #define STK_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
    #define STK_LIKELY(x)   (x)
    #define STK_UNLIKELY(x) (x)
#endif

/*! \def       STK_STATIC_ARRAY_SIZE
    \brief     Get size of the static array.
    \param[in] ARRAY: Array (not a pointer to it).
    \warning   Must be applied to an array whose size is known at the point of use, not to a pointer or a decayed parameter.
*/
#define STK_STATIC_ARRAY_SIZE(ARRAY) static_cast<size_t>(sizeof(ARRAY) / sizeof((ARRAY)[0]))

// ----------------------------------------------------------------------------
namespace stk {
// ----------------------------------------------------------------------------

/*! \brief Compile-time minimum of two values.
    \note  Arguments are evaluated exactly once, safe for any expression type.
*/
template <typename T>
constexpr __stk_forceinline T Min(T a, T b) noexcept { return ((a < b) ? a : b); }

/*! \brief Compile-time maximum of two values.
    \note  Arguments are evaluated exactly once, safe for any expression type.
*/
template <typename T>
constexpr __stk_forceinline T Max(T a, T b) noexcept { return ((a > b) ? a : b); }

/*! \brief Aligns a value towards the next larger size multiple.
    \note  Arguments are evaluated exactly once, safe for any expression type.
*/
template <typename T>
constexpr __stk_forceinline T Align(T v, T align) noexcept
{
    return ((v + align - static_cast<T>(1U)) / align) * align;
}

/*! \brief Checks if a value is a power of two.
    \note  Arguments are evaluated exactly once.
*/
template <typename T>
constexpr __stk_forceinline bool IsPow2(T v) noexcept
{
    static_assert(std::is_unsigned<T>::value, "IsPow2: bitwise operations require an unsigned type");
    return (v > static_cast<T>(0)) && ((v & (v - static_cast<T>(1U))) == static_cast<T>(0));
}

/*! \brief Fast compile-time alignment for power-of-two boundaries.
    \note  Arguments are evaluated exactly once. The 'align' parameter MUST be a power of two.
*/
template <typename T>
constexpr __stk_forceinline T AlignPow2(T v, T align) noexcept
{
    static_assert(std::is_unsigned<T>::value, "AlignPow2: bitwise operations require an unsigned type");
    return (v + align - static_cast<T>(1U)) & ~(align - static_cast<T>(1U));
}

/*! \brief     Count leading zeros.
    \param[in] value: Value must be non 0.
    \warning   Undefined behavior if \a value is 0 (the caller must guarantee it is not).
*/
__stk_forceinline uint32_t CountLeadingZeros(const uint32_t value) noexcept
{
    uint32_t ret_val;

#if defined(__GNUC__) || defined(__clang__)
    ret_val = static_cast<uint32_t>(__builtin_clz(value));
#elif defined(__ICCARM__)
    ret_val = static_cast<uint32_t>(__CLZ(value));
#else
    uint32_t temp_val = value;
    uint32_t count = 0U;

    // note: binary search requires temp_val > 0 to resolve to a max of 31 leading zeros safely
    if (temp_val <= 0x0000FFFFU) { count += 16U; temp_val = temp_val << 16U; } else { }
    if (temp_val <= 0x00FFFFFFU) { count += 8U;  temp_val = temp_val << 8U;  } else { }
    if (temp_val <= 0x0FFFFFFFU) { count += 4U;  temp_val = temp_val << 4U;  } else { }
    if (temp_val <= 0x3FFFFFFFU) { count += 2U;  temp_val = temp_val << 2U;  } else { }
    if (temp_val <= 0x7FFFFFFFU) { count += 1U; } else { }

    ret_val = count;
#endif

    return ret_val;
}

/*! \struct ArraySize
    \brief  Selects a static array element count at compile time based on a mode flag.
    \note   On GCC/Clang: evaluates to ONTRUE if (MODE & FLAG) is non-zero, otherwise ONFALSE.
            On MSVC/IAR: always evaluates to the maximum of ONTRUE and ONFALSE because these
            compilers do not support zero-sized arrays.

    \tparam MODE    Bitmask of active kernel modes (e.g., EKernelMode flags).
    \tparam FLAG    The specific mode bit to test.
    \tparam ONTRUE  Array count to use when FLAG is active.
    \tparam ONFALSE Array count to use when FLAG is inactive (may be 0 on GCC/Clang).
*/
template <size_t MODE, size_t FLAG, size_t ONTRUE, size_t ONFALSE>
struct ArraySize
{
#if defined(_MSC_VER) || defined(__ICCARM__)
    // MSVC and IAR builds may over-allocate when the flag is not set to avoid compile errors.
    static constexpr size_t Value = ((ONTRUE > ONFALSE) ? ONTRUE : ONFALSE);
#else
    // GCC and Clang support zero-sized array extensions natively.
    static constexpr size_t Value = (((MODE & FLAG) != 0U) ? ONTRUE : ONFALSE);
#endif
};

/*! \brief     A wrapper for a built-in memcpy, redefine to your own if required.
    \note      Can be overridden by defining _STK_CUSTOM_MEMCPY in system configuration.
*/
#ifndef _STK_CUSTOM_MEMCPY
inline void MemCpy(void *const dest, const void *const src, size_t size);
#endif

/*! \brief     A wrapper for a built-in memset, redefine to your own if required.
    \note      Can be overridden by defining _STK_CUSTOM_MEMSET in system configuration.
*/
#ifndef _STK_CUSTOM_MEMSET
inline void MemSet(void *const dest, uint8_t value, size_t size);
#endif

/*! \namespace stk::detail
    \brief     Internal utility namespace containing data structure helpers (linked lists, etc.)
               used by the kernel implementation. Not part of the public user API.
*/
namespace detail {}

/*! \namespace stk::sched
    \brief     Task-switching strategies (stk::sched::SwitchStrategy*) and their helpers (priority bitmaps,
               schedulability analysis). Shortcuts in namespace stk are deprecated, see __stk_attr_deprecated_type.
*/
namespace sched {}

// ----------------------------------------------------------------------------
} // namespace stk
// ----------------------------------------------------------------------------

#endif /* STK_DEFS_H_ */
