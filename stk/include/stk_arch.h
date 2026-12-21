/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STK_ARCH_H_
#define STK_ARCH_H_

#include "stk_defs.h"
#include "stk_common.h"

/*! \file  stk_arch.h
    \brief Hardware Abstraction Layer (HAL) declarations for the \c stk::hw namespace.

    Selects and includes the correct architecture back-end header based on the active
    architecture macro (_STK_ARCH_ARM_CORTEX_M, _STK_ARCH_ARM_CORTEX_R, _STK_ARCH_ARM_CORTEX_A,
    _STK_ARCH_RISC_V, _STK_ARCH_X86_WIN32),
    then declares the portable \c stk::hw interface that the rest of the kernel uses:
     - Thread-local storage (TLS) read/write: GetTls, SetTls, GetTlsPtr, SetTlsPtr.
     - ISR context detection: IsInsideISR.
     - Preemption control: CriticalSection (nestable, single-core) and SpinLock (SMP).
     - Lock-free 64-bit volatile I/O: ReadVolatile64, WriteVolatile64.
     - High-resolution clock for precise interval measurements: HiResClock.
*/

// Architecture back-end selection.
// Exactly one of the following macros must be defined by the build system (e.g. via -D compiler flag):
//   _STK_ARCH_ARM_CORTEX_M  - ARM Cortex-M (M0/M0+/M3/M4/M7/M33/M55).
//   _STK_ARCH_ARM_CORTEX_R  - ARM Cortex-R, AArch32 (R52, R5).
//   _STK_ARCH_ARM_CORTEX_A  - ARM Cortex-A, AArch32 (ARMv7-A: A7, A8, A9, A15 and ARMv8-A in AArch32 state).
//   _STK_ARCH_RISC_V        - RISC-V (RV32I/RV32E/RV64, with optional FPU).
//   _STK_ARCH_X86_WIN32     - x86/x64 on Windows (simulation/test use only).
//
// Defining more than one is not supported and will result in multiple conflicting definitions.
// _STK_ARCH_DEFINED is set by whichever back-end is included; it can be tested by downstream
// headers or build checks to verify that a valid architecture was selected.
#ifdef _STK_ARCH_ARM_CORTEX_M
    #include "arch/arm/cortex-m/stk_arch_arm-cortex-m.h"
    #define _STK_ARCH_DEFINED
#endif
#ifdef _STK_ARCH_ARM_CORTEX_R
    #include "arch/arm/cortex-r/stk_arch_arm-cortex-r.h"
    #define _STK_ARCH_DEFINED
#endif
#ifdef _STK_ARCH_ARM_CORTEX_A
    #include "arch/arm/cortex-a/stk_arch_arm-cortex-a.h"
    #define _STK_ARCH_DEFINED
#endif
#ifdef _STK_ARCH_RISC_V
    #include "arch/risc-v/stk_arch_risc-v.h"
    #define _STK_ARCH_DEFINED
#endif
#ifdef _STK_ARCH_X86_WIN32
    #include "arch/x86/win32/stk_arch_x86-win32.h"
    #define _STK_ARCH_DEFINED
#endif

// A back-end which implements GetTls/SetTls as inline functions defines STK_INLINE_TLS as 1. Defaulted to 0
// so that the #if tests of this macro are well-defined (MISRA C++ Rule 16-0-7).
#ifndef STK_INLINE_TLS
    #define STK_INLINE_TLS (0U)
#endif

#ifndef STK_PANIC_HANDLER
    /*! \brief Default panic handler: disable interrupts, record the id,
               and spin in a tight loop - a defined, detectable safe state.
        \note  On a system with a watchdog enabled this will trigger a watchdog
               reset after the watchdog period, which is the desired behaviour.
        \note  Replace with a platform-specific handler (e.g. one that writes a
               fault log to non-volatile memory and calls NVIC_SystemReset()) by
               defining STK_PANIC_HANDLER in stk_config.h.
    */
    extern void STK_PANIC_HANDLER_DEFAULT(stk::EKernelPanicId id);
    #define STK_PANIC_HANDLER(id) STK_PANIC_HANDLER_DEFAULT(id)
#endif

// =============================================================================
#if STK_MPU
// =============================================================================

/*! \def   STK_MPU_SHARED_DATA_SECTION
    \brief Attribute macro to place global or static variables into the shared MPU data memory section.

    Any variables tagged with this macro are placed in the \a .stk_mpu_shared_data region.
    According to the recommended MPU configuration, this specialized region grants full read and
    write access (\a ACCESS_FULL) to both privileged and unprivileged user tasks, while explicitly
    blocking code execution (\a EXEC_NEVER).
*/
#define STK_MPU_SHARED_DATA_SECTION __attribute__((section(".stk_mpu_shared_data")))

/*! \def   STK_MPU_SHARED_CODE_SECTION
    \brief Attribute macro to place functions into the shared MPU executable code section.

    Any functions tagged with this macro are placed in the \a .stk_mpu_shared_code region.
    According to the recommended MPU configuration, this specialized region allows execution
    privileges (\a EXEC_ALLOWED) and read-only access for privileged and unprivileged user tasks
    (\a ACCESS_PRIV_RO_USER_RO) to facilitate secure system entry points.
*/
#define STK_MPU_SHARED_CODE_SECTION __attribute__((section(".stk_mpu_shared_code")))

/*! \def   STK_MPU_SHARED_BSS_SECTION
    \brief Attribute macro to place zero-initialized global or static variables into the shared
           MPU data memory section without consuming flash storage.

    Any variables tagged with this macro are placed in the \a .stk_mpu_shared_bss region, a
    zero-initialized subrange nested inside the same \a .stk_mpu_shared_data MPU region. As such,
    it carries the same access permissions as \ref STK_MPU_SHARED_DATA_SECTION - full read and
    write access (\a ACCESS_FULL) to both privileged and unprivileged user tasks, with code
    execution explicitly blocked (\a EXEC_NEVER).

    Unlike \ref STK_MPU_SHARED_DATA_SECTION, variables placed here must not have a non-zero
    initializer: the linker stores no image for this region, and startup code zero-fills it at
    boot instead of copying it from flash. Prefer this macro over \ref STK_MPU_SHARED_DATA_SECTION
    for large or scratch shared buffers to avoid wasting flash space on a stored image of zeros.
*/
#define STK_MPU_SHARED_BSS_SECTION __attribute__((section(".stk_mpu_shared_bss")))

/*! \def   STK_MPU_KERNEL_DATA_SECTION
    \brief Attribute macro to place global or static variables into the privileged-only kernel
           data memory section.
    \note  Optional (do not declare in a linker script) if MPU is configured
           with \ref hw::mpu::MPU_CFG_PRIVILEGED_BG_MEM.

    Any variables tagged with this macro are placed in the \a .stk_mpu_kernel_data region.
    Unlike \ref STK_MPU_SHARED_DATA_SECTION, this region is intended to be mapped
    \a ACCESS_PRIV_RW_USER_NO - read/write for privileged code only, no access at all for
    unprivileged tasks - and \a EXEC_NEVER. Use for scheduler internals (e.g.
    \c s_StkPlatformContext) or application data that must stay unreachable by unprivileged
    tasks even when the MPU is enabled without \ref hw::mpu::MPU_CFG_PRIVILEGED_BG_MEM.
    \see   STK_MPU_KERNEL_BSS_SECTION, STK_MPU_KERNEL_CODE_SECTION
*/
#define STK_MPU_KERNEL_DATA_SECTION __attribute__((section(".stk_mpu_kernel_data")))

/*! \def   STK_MPU_KERNEL_CODE_SECTION
    \brief Attribute macro to place functions into the privileged-only kernel executable code
           section.
    \note  Optional (do not declare in a linker script) if MPU is configured
           with \ref hw::mpu::MPU_CFG_PRIVILEGED_BG_MEM.

    Any functions tagged with this macro are placed in the \a .stk_mpu_kernel_code region.
    Unlike \ref STK_MPU_SHARED_CODE_SECTION, this region is intended to be mapped
    \a ACCESS_PRIV_RO_USER_NO - execution and read allowed for privileged code only, no access
    at all for unprivileged tasks. Use for kernel entry points that must never be reachable
    from unprivileged thread mode.
    \see   STK_MPU_KERNEL_DATA_SECTION, STK_MPU_KERNEL_BSS_SECTION
*/
#define STK_MPU_KERNEL_CODE_SECTION __attribute__((section(".stk_mpu_kernel_code")))

/*! \def   STK_MPU_KERNEL_BSS_SECTION
    \brief Attribute macro to place zero-initialized global or static variables into the
           privileged-only kernel data memory section without consuming flash storage.
    \note  Optional (do not declare in a linker script) if MPU is configured
           with \ref hw::mpu::MPU_CFG_PRIVILEGED_BG_MEM.

    Any variables tagged with this macro are placed in the \a .stk_mpu_kernel_bss region, a
    zero-initialized subrange nested inside the same \a .stk_mpu_kernel_data MPU region. As
    such, it carries the same access permissions as \ref STK_MPU_KERNEL_DATA_SECTION -
    privileged-only read/write (\a ACCESS_PRIV_RW_USER_NO), with code execution explicitly
    blocked (\a EXEC_NEVER).

    Unlike \ref STK_MPU_KERNEL_DATA_SECTION, variables placed here must not have a non-zero
    initializer: the linker stores no image for this region, and startup code zero-fills it at
    boot instead of copying it from flash. Prefer this macro over \ref STK_MPU_KERNEL_DATA_SECTION
    for large or scratch privileged-only buffers to avoid wasting flash space on a stored image
    of zeros.
    \see   STK_MPU_KERNEL_DATA_SECTION
*/
#define STK_MPU_KERNEL_BSS_SECTION __attribute__((section(".stk_mpu_kernel_bss")))

#else

#define STK_MPU_SHARED_DATA_SECTION
#define STK_MPU_SHARED_CODE_SECTION
#define STK_MPU_SHARED_BSS_SECTION
#define STK_MPU_KERNEL_DATA_SECTION
#define STK_MPU_KERNEL_CODE_SECTION
#define STK_MPU_KERNEL_BSS_SECTION

// =============================================================================
#endif // STK_MPU
// =============================================================================

namespace stk {

/*! \brief Called when the kernel detects an unrecoverable internal fault.
    \note  Unlike STK_ASSERT (which checks preconditions) this macro is reached only
           when a runtime invariant has been irreversibly violated - the kernel
           cannot continue operating correctly from this point.
    \note  Default behaviour:
             - In debug builds:   triggers a hardware breakpoint so a debugger can
                                  inspect state, then falls through to the safe-state handler.
             - In all builds:     calls STK_PANIC_HANDLER(id) which must not return.
    \note  Override STK_PANIC_HANDLER by defining it before including this header
           or in stk_config.h. The handler receives a numeric id (EKernelPanicId)
           and must never return. A minimal safe default is provided below.
    \param[in] id: EKernelPanicId value identifying the fault.
*/
__stk_forceinline void STK_KERNEL_PANIC(stk::EKernelPanicId id)
{
#ifndef _STK_ARCH_RISC_V
    __stk_debug_break();   // debug aid
#endif
    STK_PANIC_HANDLER(id); // must not return
}

/*! \namespace stk::hw
    \brief     Hardware Abstraction Layer (HAL) for architecture-specific operations.

    This namespace contains low-level functions that interface directly with the
    CPU registers and hardware state. Implementations live in the architecture
    back-end headers included above and are typically written in assembly or using
    compiler intrinsics for maximum performance and minimum latency.

    \see IsInsideISR, GetTlsPtr, SetTlsPtr, CriticalSection, SpinLock,
         ReadVolatile64, WriteVolatile64, HiResClock
*/
namespace hw {

/*! \brief     Cast a pointer to a CPU register-width integer.
    \tparam    T: The type of the object pointed to.
    \param[in] ptr: The pointer to be converted.
    \return    The numeric value of the pointer as a Word.
    \note      This operation is used to store pointers within task context structures
               or stack frames where raw register values are required.
    \note      MISRA deviation: [STK-DEV-001] Rule 5-2-7 (reinterpret_cast). This is a
               mechanical necessity for low-level kernel operations where the hardware
               requires integral values for address registers.
    \see       WordToPtr
*/
template <typename T>
static __stk_forceinline Word PtrToWord(T *const ptr) noexcept
{
    STK_STATIC_ASSERT(sizeof(Word) == sizeof(T *));
    return reinterpret_cast<Word>(ptr);
}

/*! \brief     Cast a CPU register-width integer back to a pointer.
    \tparam    T: The type of the object the resulting pointer will address.
    \param[in] value: The register-width integer (Word) to be converted.
    \return    A pointer of type T* addressing the memory location specified by the value.
    \note      This is the inverse of PtrToWord and is primarily used when restoring
               a task's context from a saved stack frame.
    \note      MISRA deviation: [STK-DEV-001] Rule 5-2-7 (reinterpret_cast).
               Required for restoring pointer types from numeric CPU context structures.
    \see       PtrToWord
*/
template <typename T>
static __stk_forceinline T *WordToPtr(Word value) noexcept
{
    STK_STATIC_ASSERT(sizeof(Word) == sizeof(T *));
    return reinterpret_cast<T *>(value);
}

/*! \struct CallerContext
    \brief  Snapshot of the caller's hardware execution context captured by GetCallerContext().
*/
struct CallerContext
{
    Word SP;  //!< Caller stack pointer value.
    Word EXC; //!< Active exception number/identifier (\c 0 if in thread context).
};

/*! \brief  Capture the caller's stack pointer and active exception state.
    \return A \c CallerContext structure containing the caller's stack pointer (\c SP)
            and active exception identifier (\c EXC).
    \note   ISR-safe: may be called from both thread/task and exception/ISR contexts.
    \see    CallerContext, IsInsideISR, IsPrivilegedContext
*/
CallerContext GetCallerContext();

/*! \brief     Check whether the CPU is currently executing inside a hardware interrupt service routine (ISR).
    \return    \c true if called from an ISR context; \c false if called from a normal task/thread context.
    \note      Used as a guard in all ISR-unsafe kernel functions (Sleep, Delay, Yield, GetTid, etc.)
               to catch accidental calls from interrupt context that would deadlock the scheduler.
    \note      ISR-safe itself: may be called from any context.
*/
bool IsInsideISR();

/*! \brief     Check if caller context is Privileged.
    \return    \c true if Privileged; \c false otherwise.
    \note      ISR-safe itself: may be called from any context.
*/
bool IsPrivilegedContext();

// Some architectures (e.g. RISC-V with the 'tp' register) can implement TLS access as a
// single inline instruction. When the back-end header defines STK_INLINE_TLS,
// GetTls and SetTls are provided as inline functions there and the declarations below
// are suppressed to avoid duplicate definitions.
#if STK_TLS && !STK_INLINE_TLS

/*! \brief     Read raw thread-pointer (TP) register used as per-task TLS storage.
    \return    Current TP register value as a \c Word.
    \note      Architecture-specific. On ARM Cortex-M the kernel stores the TLS pointer
               in a dedicated register or memory location; on RISC-V it is the \c tp register.
    \note      Use GetTlsPtr<T>() for a type-safe wrapper that returns a typed pointer.
    \warning   ISR-unsafe in the sense that the TP register holds the \e current task's context;
               reading it from an ISR will return the interrupted task's TLS, not an ISR-specific one.
    \warning   For ARM Cortex-M arch you must compile all translation units with -ffixed-r9 compiler flag,
               see extended description in stk_arch_arm-cortex-m.h for GetTls/SetTls.
*/
Word GetTls();

/*! \brief     Write raw thread-pointer (TP) register used as per-task TLS storage.
    \param[in] tp: New TP value to store.
    \note      Called by the scheduler during every context switch to update the register
               to the incoming task's TLS pointer. Not intended for direct use in application code;
               use SetTlsPtr<T>() instead.
    \warning   For ARM Cortex-M arch you must compile all translation units with -ffixed-r9 compiler flag,
               see extended description in stk_arch_arm-cortex-m.h for GetTls/SetTls.
*/
void SetTls(Word tp);

#endif // STK_INLINE_TLS

#if STK_TLS
/*! \brief     Type-safe wrapper around GetTls() that casts the raw TP value to a typed pointer.
    \tparam    TTls: The type pointed to by the TLS register (typically the per-task kernel context struct).
    \return    Pointer to the current task's TLS object, or \c nullptr if TLS has not been set.
    \note      Equivalent to \c reinterpret_cast<TTls*>(GetTls()). Prefer this over calling
               GetTls() directly to avoid scattered reinterpret_casts throughout the codebase.
    \warning   For ARM Cortex-M arch you must compile all translation units with -ffixed-r9 compiler flag,
               see extended description in stk_arch_arm-cortex-m.h for GetTls/SetTls.
*/
template <class TTls>
__stk_forceinline TTls *GetTlsPtr()
{
    return hw::WordToPtr<TTls>(GetTls());
}

/*! \brief     Type-safe wrapper around SetTls() that stores a typed pointer as the raw TP value.
    \tparam    TTls: The type pointed to by the TLS register (typically the per-task kernel context struct).
    \param[in] tp: Pointer to the new task's TLS object.
    \note      Equivalent to \c SetTls(reinterpret_cast<Word>(tp)). Called by the scheduler
               during context switches to install the incoming task's TLS pointer.
    \warning   For ARM Cortex-M arch you must compile all translation units with -ffixed-r9 compiler flag,
               see extended description in stk_arch_arm-cortex-m.h for GetTls/SetTls.
*/
template <class TTls>
__stk_forceinline void SetTlsPtr(const TTls *tp)
{
    SetTls(hw::PtrToWord(tp));
}
#endif // STK_TLS

/*! \brief     Atomically read a 64-bit volatile value.
    \tparam    T: Must be exactly 8 bytes wide and at least 4-byte aligned (enforced by static assertions).
    \param[in] addr: Pointer to the volatile 64-bit memory location.
    \return    Consistent 64-bit snapshot of the value at \a addr.
    \note      On 64-bit architectures a single aligned load is inherently atomic, the value is
               read directly with no additional protocol.
    \note      On 32-bit architectures uses a lock-free hi-lo retry protocol compatible with
               WriteVolatile64: reads the high half, then the low half, then re-reads the high
               half. If the high half changed between the first and second read, a tick occurred
               between the two 32-bit loads and the pair is retried until a consistent snapshot
               is obtained. Requires that WriteVolatile64 writes hi before lo (which it does).
    \note      Requires a \b single writer that uses WriteVolatile64. Safe with multiple concurrent
               readers. Not C++ memory-model compliant, intended for bare-metal embedded use only.
    \note      MISRA deviation: [STK-DEV-002] Rule 5-2-7, 5-0-15. Required for lock-free 64-bit I/O
               on 32-bit architectures using a Hi-Lo retry protocol.
    \warning   Not safe for read-modify-write operations. Use only for polling a value written
               atomically by a single producer.
    \see       WriteVolatile64
*/
template <typename T>
__stk_forceinline T ReadVolatile64(volatile const T *addr)
{
    STK_STATIC_ASSERT_N(sz, sizeof(T) == 8U);  // only 64-bit types permitted
    STK_STATIC_ASSERT_N(al, alignof(T) >= 4U); // type must be at least 4-byte aligned
    STK_STATIC_ASSERT_N(ilo, ((STK_ENDIAN_IDX_LO >= 0U) && (STK_ENDIAN_IDX_LO <= 1U)));
    STK_STATIC_ASSERT_N(ihi, ((STK_ENDIAN_IDX_HI >= 0U) && (STK_ENDIAN_IDX_HI <= 1U)));

    if __stk_constexpr_cpp17 (sizeof(void *) == 8U) // 64-bit arch: aligned 64-bit load is inherently atomic
    {
        return (*addr);
    }
    else
    {
        // 32-bit arch: split the 64-bit address into two 32-bit halves;
        // writer always updates hi before lo (see WriteVolatile64), so if hi is
        // the same before and after reading lo, no write straddled the two reads.
    #if STK_STRICT_COMPLIANCY
        const Word p_base = hw::PtrToWord(addr);
        volatile const uint32_t *const plo = hw::WordToPtr<uint32_t>(p_base + (STK_ENDIAN_IDX_LO * sizeof(uint32_t)));
        volatile const uint32_t *const phi = hw::WordToPtr<uint32_t>(p_base + (STK_ENDIAN_IDX_HI * sizeof(uint32_t)));
    #else
        volatile const uint32_t *const p_base = reinterpret_cast<volatile const uint32_t *>(addr);
        volatile const uint32_t *const plo = &p_base[STK_ENDIAN_IDX_LO];
        volatile const uint32_t *const phi = &p_base[STK_ENDIAN_IDX_HI];
    #endif

        uint32_t hi, lo;
        do
        {
            hi = (*phi);
            __stk_full_memfence();

            lo = (*plo);
            __stk_full_memfence();
        }
        while (hi != (*phi)); // hi changed: a write occurred during the read; retry

        const uint64_t result = (static_cast<uint64_t>(hi) << 32U) | static_cast<uint64_t>(lo);

        return static_cast<T>(result);
    }
}

/*! \brief     Atomically write a 64-bit volatile value.
    \tparam    T: Must be exactly 8 bytes wide and at least 4-byte aligned (enforced by static assertions).
    \param[in] addr:  Pointer to the volatile 64-bit memory location.
    \param[in] value: Value to write.
    \note      On 64-bit architectures a single aligned store is inherently atomic.
    \note      On 32-bit architectures the value is split into two 32-bit half-writes.
               The high half is always written \b before the low half. This ordering is the
               contractual invariant that ReadVolatile64 depends on to detect a mid-write tear:
               if a reader observes a changed high half, it knows a write occurred and retries.
               Breaking this order (writing lo before hi) will corrupt concurrent reads.
    \note      A full memory fence is emitted between the two half-writes to prevent the CPU
               from reordering the stores.
    \note      ISR-safe: does not use a critical section.
    \note      MISRA deviation: [STK-DEV-002] Rule 5-2-7, 5-0-15. Required for lock-free 64-bit I/O
               on 32-bit architectures using a Hi-Lo retry protocol.
    \warning   Supports only a \b single writer at a time. Concurrent writers on the same address
               will corrupt the value. Not safe for read-modify-write operations (e.g. increment);
               the caller must ensure exclusive write access by other means.
    \warning   Not C++ memory-model compliant; intended for bare-metal embedded use only.
    \see       ReadVolatile64
*/
template <typename T>
__stk_forceinline void WriteVolatile64(volatile T *addr, T value)
{
    STK_STATIC_ASSERT_N(sz, sizeof(T) == 8U);  // only 64-bit types permitted
    STK_STATIC_ASSERT_N(al, alignof(T) >= 4U); // type must be at least 4-byte aligned
    STK_STATIC_ASSERT_N(ilo, ((STK_ENDIAN_IDX_LO >= 0U) && (STK_ENDIAN_IDX_LO <= 1U)));
    STK_STATIC_ASSERT_N(ihi, ((STK_ENDIAN_IDX_HI >= 0U) && (STK_ENDIAN_IDX_HI <= 1U)));

    if __stk_constexpr_cpp17 (sizeof(void *) == 8U) // 64-bit arch: aligned 64-bit store is inherently atomic
    {
        (*addr) = value;
    }
    else
    {
    #if STK_STRICT_COMPLIANCY
        const Word p_base = hw::PtrToWord(addr);
        volatile uint32_t *const plo = hw::WordToPtr<uint32_t>(p_base + (STK_ENDIAN_IDX_LO * sizeof(uint32_t)));
        volatile uint32_t *const phi = hw::WordToPtr<uint32_t>(p_base + (STK_ENDIAN_IDX_HI * sizeof(uint32_t)));
    #else
        volatile uint32_t *const p_base = reinterpret_cast<volatile uint32_t *>(addr);
        volatile uint32_t *const plo = &p_base[STK_ENDIAN_IDX_LO];
        volatile uint32_t *const phi = &p_base[STK_ENDIAN_IDX_HI];
    #endif

        // write hi first: ReadVolatile64 reads hi twice and retries if it changed,
        // so writing hi before lo ensures readers can detect a torn write.
        (*phi) = static_cast<uint32_t>(static_cast<uint64_t>(value) >> 32U);
        __stk_full_memfence();

        (*plo) = static_cast<uint32_t>(value);
    }
}

/*! \class CriticalSection
    \brief Nestable, SMP-safe critical section that combines local interrupt masking with a
           global cross-core spinlock.

    \note  \b Mechanism (two-layer protocol):
           -# Local interrupts are masked on the calling core (via PRIMASK / CPSID on Cortex-M,
              or equivalent on other architectures) to prevent re-entrant ISR access on this core.
           -# A global spinlock (\c s_StkCortexmCsuLock on the ARM Cortex-M back-end) is then
              acquired to block any other core from
              entering the same critical section concurrently.
           On Enter() the spinlock is only acquired at nesting depth 0 so that nested Enter()
           calls from the same core do not deadlock. On Exit(), the spinlock is released and
           interrupts are restored only when the outermost Exit() brings the nesting counter
           back to zero.
    \note  \b SMP support: safe across multiple cores. The global spinlock ensures that only one
           core at a time can hold the section, regardless of interrupt state on other cores.
           On RP2040, the global lock is a hardware SIO peripheral spinlock rather than a
           software atomic, providing the cross-core guarantee with no software polling overhead
           until contention occurs.
    \note  \b Unprivileged mode: on Cortex-M targets with TrustZone / privilege separation,
           Enter() and Exit() escalate via SVC when called from an unprivileged thread, so the
           mechanism works correctly in both privileged and unprivileged task contexts.
    \note  Keep critical sections as short as possible. Every cycle spent holding the section
           blocks all other cores and increases interrupt latency, which can cause missed
           deadlines in HRT mode.
    \see   SpinLock
*/
class CriticalSection
{
public:
    /*! \enum  ESessionFlags
        \brief Collection of session flags.
    */
    enum ESessionFlags : uint8_t
    {
        SESSION_FLAG_NONE  = 0U,        //!< None.
        SESSION_FLAG_NPRIV = (1U << 0), //!< Calling context is non-Privileged.
    };

    /*! \brief   Opaque session token returned by Enter() and consumed by Exit().
        \note    Encodes the privileged/unprivileged handling path taken by Enter(), so that
                 the matching Exit() can restore state correctly without re-detecting context.
    */
    typedef stk::CriticalSectionSession Session;

    /*! \brief   Default session value passed to Enter()/Exit() when the caller does not need
                 to force a specific handling path.
        \note    With this value, Enter() auto-detects whether the calling context is
                 privileged or unprivileged.
    */
    static constexpr Session DEFAULT_SESSION = SESSION_FLAG_NONE;

    /*! \class ScopedLock
        \brief RAII instance that enters the critical section on construction and exits it on destruction.
        \note  Guarantees Exit() is always called even if an early return or exception unwinds the scope.

        Usage example:
        \code
        {
            CriticalSection::ScopedLock guard;

            // shared resource access protected here
        } // CriticalSection::Exit() called automatically
        \endcode
    */
    class ScopedLock
    {
    public:
        /*! \brief Enter the critical section.
        */
        __stk_forceinline explicit ScopedLock() : m_ses(CriticalSection::Enter())
        {}

        /*! \brief Exit the critical section.
        */
        __stk_forceinline ~ScopedLock()
        {
            CriticalSection::Exit(m_ses);
        }

    private:
        STK_NONCOPYABLE_CLASS(ScopedLock);
        CriticalSection::Session m_ses;
    };

    /*! \brief   Enter a critical section.
        \note    Masks local interrupts on this core and, at nesting depth 0, acquires the global
                 cross-core spinlock. Subsequent nested Enter() calls on the same core increment
                 the nesting counter without re-acquiring the spinlock, so nesting is safe.
        \warning Every Enter() must be paired with exactly one Exit(). A missing Exit() leaves
                 local interrupts masked and the global spinlock held permanently, stalling all
                 other cores and the scheduler. Prefer ScopedLock to avoid mismatched pairs.
        \param[in] ses: DEFAULT_SESSION to auto-detect the calling context's privilege level,
                 or an explicit Session to force a specific handling path.
        \return  Opaque Session token to pass to the matching Exit() call. Encodes which handling
                 path was taken (see SESSION_FLAG_NPRIV) - not to be interpreted as a plain
                 privileged/unprivileged boolean.
    */
    static Session Enter(const Session ses = DEFAULT_SESSION);

    /*! \brief   Exit a critical section.
        \note    Decrements the nesting counter. When it reaches zero (outermost Exit()), releases
                 the global cross-core spinlock first and then restores local interrupt masking to
                 the state captured at the matching Enter().
        \warning Must only be called after a matching Enter(). Calling Exit() without a prior Enter()
                 produces undefined behavior (nesting counter underflow, caught by assertion in
                 debug builds).
        \param[in] ses: Session value returned by the matching Enter() call.
    */
    static void Exit(const Session ses = DEFAULT_SESSION);

private:
    STK_NONCOPYABLE_CLASS(CriticalSection);

    /*! \brief Protected constructor (instantiation is prohibited).
    */
    explicit CriticalSection()
    {}
};

/*! \class     SpinLock
    \brief     Atomic busy-wait lock used as the global cross-core synchronisation primitive
               inside CriticalSection.
    \note      Implemented using an atomic test-and-set (or hardware spinlock peripheral on RP2040)
               so that it is safe across multiple CPU cores. CriticalSection::Enter() acquires
               this lock (via \c s_StkCortexmCsuLock on the ARM Cortex-M back-end) after masking
               local interrupts, giving the combined
               interrupt-mask + cross-core guarantee described in CriticalSection.
    \note      SpinLock is exposed as a public API for use cases that need a bare cross-core lock
               without interrupt masking, for example protecting data shared only between two
               tasks on different cores where ISR access is not a concern.
    \note      Use only for very short, low-latency critical sections. Spinning wastes CPU cycles
               and can increase interrupt latency and power consumption.
    \note      Non-recursive: calling Lock() twice from the same thread/core without an intervening
               Unlock() will deadlock. The ARM implementation guards against this: Lock() times out
               after approximately \c STK_SPINLOCK_TIMEOUT_US (default 5 seconds) of wall-clock spin
               time, computed at runtime from the core clock speed, and raises
               \c STK_KERNEL_PANIC(KERNEL_PANIC_SPINLOCK_DEADLOCK) - in all build configurations,
               not just debug builds.
    \see       CriticalSection
*/
class SpinLock
{
public:
    /*! \class ScopedLock
        \brief RAII guard: locks the spin lock on construction and unlocks it on destruction.

        Usage example:
        \code
        {
            SpinLock::ScopedLock lock(my_spin_lock);

            // shared resource access protected here
        } // SpinLock::Unlock() called automatically
        \endcode
    */
    class ScopedLock
    {
    public:
        /*! \brief     Lock the spin lock.
            \param[in] sl: Spin lock to hold for the lifetime of this object.
        */
        explicit ScopedLock(SpinLock &sl) : m_sl(sl)
        {
            sl.Lock();
        }

        /*! \brief Unlock a spin lock instance.
        */
        ~ScopedLock()
        {
            m_sl.Unlock();
        }

    private:
        STK_NONCOPYABLE_CLASS(ScopedLock);
        SpinLock &m_sl;
    };

#ifdef _STK_ARCH_X86_WIN32
    static constexpr long UNLOCKED = 0;     //!< Lock is free and available for acquisition.
    static constexpr long LOCKED   = 1;     //!< Lock is held by a thread or core.
#else
    static constexpr bool UNLOCKED = false; //!< Lock is free and available for acquisition.
    static constexpr bool LOCKED   = true;  //!< Lock is held by a thread or core.
#endif

    /*! \brief Construct a SpinLock (unlocked by default).
    */
    explicit SpinLock() : m_lock(UNLOCKED)
    {}

    /*! \brief   Acquire SpinLock, blocking until it is available.
        \note    Busy-waits (spins) using __stk_relax_cpu() until the lock transitions to UNLOCKED
                 and this call wins the atomic acquisition.
        \warning Non-recursive. Calling Lock() a second time from the same thread/core while
                 already holding the lock will spin forever (deadlock).
        \warning Calling Lock() from an ISR while the interrupted task holds the same lock will
                 also deadlock. Prefer CriticalSection for ISR-to-task synchronization.
    */
    void Lock();

    /*! \brief   Release SpinLock, allowing another thread or core to acquire it.
        \note    The lock transitions immediately to UNLOCKED. If another core is spinning in Lock(),
                 it will acquire the lock on its next successful atomic attempt.
        \warning Must only be called by the thread or core that currently holds the lock (via Lock()
                 or a successful TryLock()). Calling Unlock() without a prior acquisition produces
                 undefined behavior.
    */
    void Unlock();

    /*! \brief  Attempt to acquire SpinLock in a single non-blocking attempt.
        \return \c true if the lock was acquired; \c false if it was already held by another thread/core.
        \note   Returns immediately regardless of lock state. On success the caller holds the lock
                and must call Unlock() when done. On failure the lock state is unchanged.
        \note   Useful in try-acquire / back-off patterns or when a fallback action is available
                if the resource is busy.
    */
    bool TryLock();

    /*! \brief  Sample current lock state.
        \return \c true if the lock is currently held; \c false if it is free.
        \note   The result is a snapshot only. On SMP systems another core may acquire or release
                the lock between this read and any subsequent action, so IsLocked() must not be
                used as a synchronization check. Use TryLock() or Lock() for safe acquisition.
    */
    bool IsLocked() const { return (m_lock == LOCKED); }

protected:
    STK_NONCOPYABLE_CLASS(SpinLock);

#ifdef _STK_ARCH_X86_WIN32
    volatile long m_lock;                   //!< Lock state. \c long required by Win32 Interlocked API (InterlockedCompareExchange).
#else
    volatile bool m_lock __stk_aligned(4U); //!< Lock state. 4-byte aligned to prevent cache word boundary crossing on 32-bit cores.
#endif
};

namespace detail {

/*! \struct HiResClockState
    \brief  Per-instance state of HiResClock (architecture-specific).
    \note   Empty where the clock is stateless (RISC-V, x86-Win32). On ARM Cortex-M it holds the 64-bit
            cycle accumulator and the last sampled value of the 32-bit hardware counter (DWT->CYCCNT,
            Cortex-M3+). Cortex-M0/M0+ derives cycles from SysTick and leaves these members unused.
*/
#if defined(_STK_ARCH_ARM_CORTEX_M) || defined(_STK_ARCH_ARM_CORTEX_R) || defined(_STK_ARCH_ARM_CORTEX_A)
struct HiResClockState
{
    Cycles   m_acc;  //!< Cycles accumulated since the instance was constructed.
    uint32_t m_prev; //!< Last sampled value of the 32-bit hardware cycle counter.
};
#else
struct HiResClockState
{};
#endif

} // namespace detail

/*! \class   HiResClock
    \brief   High-resolution clock for high-precision measurements.
    \note    Instance-based: every caller (task, ISR, ...) owns its own instance, so there is no shared
             driver state and no need for a critical section.
    \note    \b Time origin is architecture-specific. Only the ARM Cortex-M3+ implementation measures from
             the moment of construction of the instance. The other back-ends are stateless and count from
             a global origin, so the absolute value must not be relied upon, only the \b difference of two
             GetCycles()/GetTimeUs() readings is portable:
             - ARM Cortex-M3+: the moment of construction (DWT cycle counter, 64-bit accumulator).
             - ARM Cortex-M0/M0+: the kernel start (kernel tick count + SysTick), requires an initialized kernel.
             - RISC-V: the origin of the hardware counter, i.e. \c mtime (reference clock) or, if
               \c STK_SUBMICORSECOND_PRECISION_TIMER is enabled, \c mcycle (CPU clock).
             - x86-Win32: the first use of the clock (shared QueryPerformanceCounter origin).
    \note    The unit of the \c Cycles value is the unit of the underlying counter: CPU cycles on ARM, CPU
             cycles or \c mtime reference ticks on RISC-V (see above), QueryPerformanceCounter ticks on
             x86-Win32. Always convert with GetFrequency() or use GetTimeUs().
    \note    A single instance is not re-entrant: do not share one instance between tasks or between a
             task and an ISR, create one per context instead.
    \note    On ARM Cortex-M3+ (32-bit DWT counter) an instance must be polled at least once per 2^32
             CPU cycles, otherwise a counter wrap is missed. The constructor enables the DWT cycle counter
             if it is not already running (a running counter is not reset). Without a DWT peripheral
             (\c DWT is not defined by the device header) the counter reads as 0.
    \warning The supported contexts are privileged tasks and ISRs only, \c ACCESS_USER tasks must not use
             this class: on ARM Cortex-M cores with unprivileged mode their access faults. On RISC-V
             U-mode reads currently work without \c STK_MPU and with the default (\c mtime) timer, but this
             is not part of the contract. They fault with \c STK_SUBMICORSECOND_PRECISION_TIMER, and with
             \c STK_MPU unless a PMP region grants access to \c mtime.
    \warning Using hw::HiResClock directly requires a Privileged/Secure context. On TrustZone
             targets, Non-Secure callers must go through the NSC (Non-Secure
             Callable) gateway functions (\c NSC_stk_hw_HiResClock_Init, \c NSC_stk_hw_HiResClock_GetFrequency,
             \c NSC_stk_hw_HiResClock_GetCycles) provided by the ARM Cortex-M back-end instead
             of calling this class directly. \c NSC_stk_hw_HiResClock_Init and
             \c NSC_stk_hw_HiResClock_GetCycles operate on an instance located in Non-Secure memory (the
             pointer is validated against the caller's access rights); \c NSC_stk_hw_HiResClock_GetFrequency
             takes no instance, the frequency does not depend on instance state.
*/
class HiResClock : private detail::HiResClockState
{
public:
    /*! \brief  Construct a clock instance.
        \note   On ARM Cortex-M3+ the time origin is the moment of construction, on other back-ends it is
                a global origin, see the class description.
    */
    explicit HiResClock();

    /*! \brief  Get number of clock cycles elapsed since the time origin (see the class description).
        \note   ISR-safe (for an instance not used by any other context).
        \note   Use the difference of two readings for an interval; the absolute value is portable only on
                ARM Cortex-M3+.
        \return Counter cycles, convert to time using GetFrequency().
    */
    Cycles GetCycles();

    /*! \brief  Get clock frequency.
        \note   ISR-safe.
        \return Frequency in Hz of the counter behind GetCycles() (CPU clock on ARM; \c mtime reference clock
                or CPU clock on RISC-V; QueryPerformanceCounter frequency on x86-Win32).
    */
    uint32_t GetFrequency() const;

    /*! \brief  Get elapsed time in microseconds since the time origin (see the class description).
        \note   ISR-safe (for an instance not used by any other context).
        \note   Use the difference of two readings for an interval; the absolute value is portable only on
                ARM Cortex-M3+.
        \return Microseconds.
    */
    __stk_forceinline Ticks GetTimeUs()
    {
        Ticks ticks = 0LL;
        const uint32_t freq = GetFrequency();

        if (freq != 0U)
        {
            const Cycles cycles = GetCycles();
            const Cycles ticksu = (cycles * 1000000ULL) / static_cast<Cycles>(freq);

            ticks = static_cast<Ticks>(ticksu);
        }

        return ticks;
    }
};

} // namespace hw

/*! \brief  Get task identifier from ITask instance.
    \return TId derived from the bound ITask pointer address (unique per task instance).
    \see    GetUserTaskFromTid
*/
#ifndef _STK_CORTEX_M_TRUSTZONE_NON_SECURE
__stk_forceinline TId GetTidFromUserTask(const ITask *task) noexcept { return TId(hw::PtrToWord(task)); }
#else
TId GetTidFromUserTask(const ITask *task);
#endif

/*! \brief  Get task instance from its identifier.
    \return ITask instance.
    \see    GetTidFromUserTask
*/
__stk_forceinline ITask *GetUserTaskFromTid(TId task_id) noexcept { return hw::WordToPtr<ITask>(task_id.Value); }

//! Implementation of MemCpy.
#ifndef _STK_CUSTOM_MEMCPY
inline void MemCpy(void *const dest, const void *const src, size_t size)
{
    if ((dest != nullptr) && (src != nullptr) && (size != 0U))
    {
        const Word dest_addr = hw::PtrToWord(dest);
        const Word src_addr  = hw::PtrToWord(src);

        // fast path: check if destination, source, and size are all 4-byte aligned
        // then copy data in 4-byte chunks
        if (((dest_addr & 0x3U) == 0U) &&
            ((src_addr  & 0x3U) == 0U) &&
            ((size      & 0x3U) == 0U))
        {
            uint32_t *const       p_d32 = static_cast<uint32_t *>(dest);
            const uint32_t *const p_s32 = static_cast<const uint32_t *>(src);
            const size_t          words = (size >> 2U);

            STK_UNUSED(std::copy_n(p_s32, words, p_d32));
        }
        // slow path
        else
        {
            uint8_t *const       p_d = static_cast<uint8_t *>(dest);
            const uint8_t *const p_s = static_cast<const uint8_t *>(src);

            STK_UNUSED(std::copy_n(p_s, size, p_d));
        }
    }
}
#endif // _STK_CUSTOM_MEMCPY

//! Implementation of MemSet.
#ifndef _STK_CUSTOM_MEMSET
inline void MemSet(void *const dest, uint8_t value, size_t size)
{
    if ((dest != nullptr) && (size != 0U))
    {
        const Word dest_addr = hw::PtrToWord(dest);

        // fast path: destination and size are 4-byte aligned, fill in 4-byte chunks
        if (((dest_addr & 0x3U) == 0U) &&
            ((size      & 0x3U) == 0U))
        {
            uint32_t *const p_d32  = static_cast<uint32_t *>(dest);
            const uint32_t  word   = static_cast<uint32_t>(value) * 0x01010101U;
            const size_t    words  = (size >> 2U);

            STK_UNUSED(std::fill_n(p_d32, words, word));
        }
        // slow path
        else
        {
            uint8_t *const p_d = static_cast<uint8_t *>(dest);

            STK_UNUSED(std::fill_n(p_d, size, value));
        }
    }
}
#endif // _STK_CUSTOM_MEMSET

/*! \brief     Count leading zeros.
    \param[in] value: Value (unsigned integer).
*/
template <typename TMask>
__stk_forceinline uint32_t CountLeadingZeros(const TMask mask) noexcept
{
    static_assert(std::is_integral<TMask>::value && !std::is_signed<TMask>::value &&
                  !std::is_same<TMask, bool>::value && (sizeof(TMask) <= sizeof(uint64_t)),
        "CountLeadingZeros requires an unsigned integral type of at most 64 bits");

    STK_ASSERT(mask != static_cast<TMask>(0U));

#if defined(__GNUC__) || defined(__clang__)
    if __stk_constexpr_cpp17 (sizeof(TMask) <= sizeof(unsigned int))
    {
        // 8/16/32-bit: value is widened to unsigned int, so remove the extra high zero bits
        const uint32_t shift = static_cast<uint32_t>((sizeof(unsigned int) - sizeof(TMask)) * 8U);
        return static_cast<uint32_t>(__builtin_clz(static_cast<unsigned int>(mask))) - shift;
    }
    else if __stk_constexpr_cpp17 (sizeof(TMask) <= sizeof(unsigned long))
    {
        // no widening: TMask is as wide as unsigned long here
        return static_cast<uint32_t>(__builtin_clzl(static_cast<unsigned long>(mask)));
    }
    else
    {
        // no widening: TMask is 64-bit (guaranteed by the static_assert above)
        return static_cast<uint32_t>(__builtin_clzll(static_cast<unsigned long long>(mask)));
    }
#elif defined(__ICCARM__)
    if __stk_constexpr_cpp17 (sizeof(TMask) <= sizeof(uint32_t))
    {
        const uint32_t shift = static_cast<uint32_t>((sizeof(uint32_t) - sizeof(TMask)) * 8U);
        return static_cast<uint32_t>(__CLZ(static_cast<uint32_t>(mask))) - shift;
    }
    else
    {
        const uint64_t v64 = static_cast<uint64_t>(mask);
        const uint32_t hi  = static_cast<uint32_t>(v64 >> 32U);
        if (hi != 0U)
        {
            return static_cast<uint32_t>(__CLZ(hi));
        }
        return 32U + static_cast<uint32_t>(__CLZ(static_cast<uint32_t>(v64)));
    }
#elif defined(_MSC_VER)
    unsigned long index = 0UL;
    if __stk_constexpr_cpp17 (sizeof(TMask) <= sizeof(unsigned long))
    {
        _BitScanReverse(&index, static_cast<unsigned long>(mask));
        const uint32_t msb = static_cast<uint32_t>(index);
        return (static_cast<uint32_t>(sizeof(TMask) * 8U) - 1U) - msb;
    }
    #if defined(_M_X64) || defined(_M_ARM64)
    else
    {
        _BitScanReverse64(&index, static_cast<unsigned __int64>(mask));
        const uint32_t msb = static_cast<uint32_t>(index);
        return (static_cast<uint32_t>(sizeof(TMask) * 8U) - 1U) - msb;
    }
    #else
    else
    {
        const uint64_t v64 = static_cast<uint64_t>(mask);
        const uint32_t hi  = static_cast<uint32_t>(v64 >> 32U);
        if (hi != 0U)
        {
            _BitScanReverse(&index, static_cast<unsigned long>(hi));
            return 31U - static_cast<uint32_t>(index);
        }
        _BitScanReverse(&index, static_cast<unsigned long>(static_cast<uint32_t>(v64)));
        return 63U - static_cast<uint32_t>(index);
    }
    #endif
#else
    if __stk_constexpr_cpp17 (sizeof(TMask) <= sizeof(uint32_t))
    {
        const uint32_t shift = static_cast<uint32_t>((sizeof(uint32_t) - sizeof(TMask)) * 8U);
        uint32_t temp_val = static_cast<uint32_t>(mask);
        uint32_t count = 0U;

        // note: binary search requires temp_val > 0 to resolve to a max of 31 leading zeros safely
        if (temp_val <= 0x0000FFFFU) { count += 16U; temp_val <<= 16U; } else { }
        if (temp_val <= 0x00FFFFFFU) { count += 8U;  temp_val <<= 8U;  } else { }
        if (temp_val <= 0x0FFFFFFFU) { count += 4U;  temp_val <<= 4U;  } else { }
        if (temp_val <= 0x3FFFFFFFU) { count += 2U;  temp_val <<= 2U;  } else { }
        if (temp_val <= 0x7FFFFFFFU) { count += 1U; } else { }

        return count - shift;
    }
    else
    {
        // TMask is 64-bit here (guaranteed by the static_assert above)
        uint64_t temp_val = static_cast<uint64_t>(mask);
        uint32_t count = 0U;

        // note: binary search requires temp_val > 0 to resolve to a max of 63 leading zeros safely
        if (temp_val <= 0x00000000FFFFFFFFULL) { count += 32U; temp_val <<= 32U; } else { }
        if (temp_val <= 0x0000FFFFFFFFFFFFULL) { count += 16U; temp_val <<= 16U; } else { }
        if (temp_val <= 0x00FFFFFFFFFFFFFFULL) { count += 8U;  temp_val <<= 8U;  } else { }
        if (temp_val <= 0x0FFFFFFFFFFFFFFFULL) { count += 4U;  temp_val <<= 4U;  } else { }
        if (temp_val <= 0x3FFFFFFFFFFFFFFFULL) { count += 2U;  temp_val <<= 2U;  } else { }
        if (temp_val <= 0x7FFFFFFFFFFFFFFFULL) { count += 1U; } else { }

        return count;
    }
#endif
}

/*! \brief     Count trailing zeros.
    \param[in] mask: Value (unsigned integer), must not be 0.
*/
template <typename TMask>
__stk_forceinline uint8_t CountTrailingZeros(const TMask mask) noexcept
{
    static_assert(std::is_integral<TMask>::value && !std::is_signed<TMask>::value &&
        !std::is_same<TMask, bool>::value && (sizeof(TMask) <= sizeof(uint64_t)),
        "CountTrailingZeros requires an unsigned integral type of at most 64 bits");

    STK_ASSERT(mask != static_cast<TMask>(0U));

#if defined(__GNUC__) || defined(__clang__)
    // note: zero-extension to a wider builtin argument does not change the trailing zero count,
    //       so no width correction is needed (unlike CountLeadingZeros)
    if __stk_constexpr_cpp17 (sizeof(TMask) <= sizeof(unsigned int))
    {
        return static_cast<uint8_t>(__builtin_ctz(static_cast<unsigned int>(mask)));
    }
    else if __stk_constexpr_cpp17 (sizeof(TMask) <= sizeof(unsigned long))
    {
        return static_cast<uint8_t>(__builtin_ctzl(static_cast<unsigned long>(mask)));
    }
    else
    {
        return static_cast<uint8_t>(__builtin_ctzll(static_cast<unsigned long long>(mask)));
    }
#elif defined(_MSC_VER)
    unsigned long index = 0UL;
    if __stk_constexpr_cpp17 (sizeof(TMask) <= sizeof(unsigned long))
    {
        _BitScanForward(&index, static_cast<unsigned long>(mask));
        return static_cast<uint8_t>(index);
    }
    #if defined(_M_X64) || defined(_M_ARM64)
    else
    {
        _BitScanForward64(&index, static_cast<unsigned __int64>(mask));
        return static_cast<uint8_t>(index);
    }
    #else
    else
    {
        // 32-bit target: _BitScanForward64 is not available, split into two halves
        const uint64_t v64 = static_cast<uint64_t>(mask);
        const uint32_t lo  = static_cast<uint32_t>(v64);
        if (lo != 0U)
        {
            _BitScanForward(&index, static_cast<unsigned long>(lo));
            return static_cast<uint8_t>(index);
        }
        _BitScanForward(&index, static_cast<unsigned long>(static_cast<uint32_t>(v64 >> 32U)));
        return static_cast<uint8_t>(32U + static_cast<uint32_t>(index));
    }
    #endif
#else
    // Portable fallback: bounded binary search, mask != 0 guarantees termination
    if __stk_constexpr_cpp17 (sizeof(TMask) <= sizeof(uint32_t))
    {
        uint32_t temp_val = static_cast<uint32_t>(mask);
        uint32_t count = 0U;

        if ((temp_val & 0x0000FFFFU) == 0U) { count += 16U; temp_val >>= 16U; } else { }
        if ((temp_val & 0x000000FFU) == 0U) { count += 8U;  temp_val >>= 8U;  } else { }
        if ((temp_val & 0x0000000FU) == 0U) { count += 4U;  temp_val >>= 4U;  } else { }
        if ((temp_val & 0x00000003U) == 0U) { count += 2U;  temp_val >>= 2U;  } else { }
        if ((temp_val & 0x00000001U) == 0U) { count += 1U; } else { }

        return static_cast<uint8_t>(count);
    }
    else
    {
        // TMask is 64-bit here (guaranteed by the static_assert above)
        uint64_t temp_val = static_cast<uint64_t>(mask);
        uint32_t count = 0U;

        if ((temp_val & 0x00000000FFFFFFFFULL) == 0U) { count += 32U; temp_val >>= 32U; } else { }
        if ((temp_val & 0x000000000000FFFFULL) == 0U) { count += 16U; temp_val >>= 16U; } else { }
        if ((temp_val & 0x00000000000000FFULL) == 0U) { count += 8U;  temp_val >>= 8U;  } else { }
        if ((temp_val & 0x000000000000000FULL) == 0U) { count += 4U;  temp_val >>= 4U;  } else { }
        if ((temp_val & 0x0000000000000003ULL) == 0U) { count += 2U;  temp_val >>= 2U;  } else { }
        if ((temp_val & 0x0000000000000001ULL) == 0U) { count += 1U; } else { }

        return static_cast<uint8_t>(count);
    }
#endif
}

} // namespace stk

#endif /* STK_ARCH_H_ */
