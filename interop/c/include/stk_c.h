/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STK_C_H_
#define STK_C_H_

#ifdef __cplusplus
    #include <cstdint>
    #include <cstddef>
    #include <cstdbool>
    #include <cassert>
#else
    #include <stdint.h>
    #include <stddef.h>
    #include <stdbool.h>
    #include <assert.h>
#endif

#include <stk_config.h>

/*! \file     stk_c.h
    \brief    C language binding/interface for SuperTinyKernel RTOS.

    This header provides a pure C API to create, configure and run STK kernel
    from C code.

    \defgroup c_api STK C API
    \brief    Pure C interface for C++ API of SuperTinyKernel RTOS.
    @{
*/

// C++ API forward declarations for stk_*_get_instance().
#ifdef __cplusplus
namespace stk {
    class IKernel;
    class ITask;
    namespace hw {
        class HiResClock;
    }
    namespace sync {
        class Mutex;
        class FastMutex;
        class UnfairMutex;
        class UnfairFastMutex;
        class SpinLock;
        class ConditionVariable;
        template <typename T> class SemaphoreT;
        class Event;
		template <typename T> class EventFlagsT;
        class Pipe;
        class MessageQueue;
        class RWMutex;
        class Barrier;
    }
}
#endif // __cplusplus

#ifdef __cplusplus
extern "C" {
#endif

/*! \def       STK_C_VERSION
    \brief     Interface version.
*/
#define STK_C_VERSION 0x20261028

// =============================================================================
// Configuration macros (can be overridden before including this file)
// =============================================================================

/*! \def       STK_C_KERNEL_MAX_TASKS
    \brief     Maximum number of tasks per kernel instance (default: 4).
    \note      Increase this value if you need more tasks.
               Has direct impact on RAM and FLASH usage.
*/
#ifndef STK_C_KERNEL_MAX_TASKS
    #define STK_C_KERNEL_MAX_TASKS (4)
#endif

/*! \def       STK_C_CPU_COUNT
    \brief     Number of kernel instances / CPU cores supported (default: 1)
    \note      Each core usually gets its own independent kernel instance.
*/
#ifndef STK_C_CPU_COUNT
    #define STK_C_CPU_COUNT (1)
#endif

/*! \def       STK_C_KERNEL_TYPE_CPU_0
    \brief     Kernel type of core 0 (default: dynamic kernel, Fixed-Priority strategy with 32 priority levels,
               support for synchronization primitives enabled).
    \note      Used only if not defined by the user (stk_config.h, compiler flags or CMake
               STK_C_KERNEL_TYPE_CPU_0). See STK_C_KERNEL_TYPE_CPU_X below for other cores and types.
*/
#ifndef STK_C_KERNEL_TYPE_CPU_0
    #define STK_C_KERNEL_TYPE_CPU_0 Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, \
                                           STK_C_KERNEL_MAX_TASKS, \
                                           sched::SwitchStrategyFP32_NSY, \
                                           PlatformDefault>
#endif

/*! \def       STK_SYNC_DEBUG_NAMES
    \brief     Enable names for synchronization primitives for debugging/tracing purpose.
*/
#if !defined(STK_SYNC_DEBUG_NAMES) && STK_SEGGER_SYSVIEW
    #define STK_SYNC_DEBUG_NAMES (1)
#elif !defined(STK_SYNC_DEBUG_NAMES)
    #define STK_SYNC_DEBUG_NAMES (0)
#endif

/*! \def       STK_C_ASSERT
    \brief     Assertion macro used inside STK C bindings
*/
#define STK_C_ASSERT(e) assert(e)

/*! \def       STK_STATIC_CAST
    \brief     Convenience wrapper for static_cast and C-style cast.
    \param[in] type: Value type.
    \param[in] val: Value.
*/
#ifdef __cplusplus
    #define STK_STATIC_CAST(type, val) static_cast<type>(val)
#else
    #define STK_STATIC_CAST(type, val) ((type)(val))
#endif

/*! \def       STK_MIN
    \brief     Returns the minimum of two values.
    \details   Evaluates both arguments safely using parentheses to prevent precedence issues.
    \param[in] a: First value.
    \param[in] b: Second value.
*/
#define STK_MIN(a, b) (((a) < (b)) ? (a) : (b))

/*! \def       STK_MAX
    \brief     Returns the maximum of two values.
    \details   Evaluates both arguments safely using parentheses to prevent precedence issues.
    \param[in] a: First value.
    \param[in] b: Second value.
*/
#define STK_MAX(a, b) (((a) > (b)) ? (a) : (b))

/*! \def       STK_C_CEIL_DIV
    \brief     Performs integer ceiling division (rounds up to the nearest multiple).
    \details   Useful for calculating required word or block counts from byte sizes
               without truncation issues.
    \param[in] size: Numerator (e.g., total byte size).
    \param[in] unit: Denominator (e.g., alignment or word size).
*/
#define STK_C_CEIL_DIV(size, unit) (((size) + (unit) - 1U) / (unit))

/*! \def       STK_ROUND_UP
    \brief     Rounds up a value to the nearest multiple of another value.
    \details   Useful for aligning sizes, addresses, or counts to specific boundaries or alignments.
    \param[in] x: Value to round up.
    \param[in] a: Alignment or multiple to round up to.
*/
#define STK_ROUND_UP(x, a) ((((x) + (a) - 1U) / (a)) * (a))

// =============================================================================
// Types
// =============================================================================

/*! \brief     CPU register type.
*/
typedef uintptr_t stk_word_t;

/*! \brief     Task id.
*/
typedef stk_word_t stk_tid_t;

/*! \brief     Ticks value.
    \see       stk_ticks
*/
typedef int64_t stk_tick_t;

/*! \brief     Time value.
    \see       stk_time_now_ms
*/
typedef int64_t stk_time_t;

/*! \brief     Timeout value.
    \see       stk_sleep, stk_delay
*/
typedef int32_t stk_timeout_t;

/*! \brief     CPU cycles value.
    \see       stk_sys_timer_count, stk_hires_cycles
*/
typedef uint64_t stk_cycle_t;

/*! \brief     Task weight value.
*/
typedef int32_t stk_weight_t;

/*! \brief     Opaque handle to a kernel instance.
*/
typedef struct stk_kernel_t stk_kernel_t;

/*! \brief     Opaque handle to a task instance.
*/
typedef struct stk_task_t stk_task_t;

/*! \brief     Default tick period (1 ms).
*/
#define STK_PERIODICITY_DEFAULT (1000U) /*!< in microseconds */

/*! \brief     Task entry point function type
    \param[in] arg: User-supplied argument (may be NULL)
    \note      If \a KERNEL_STATIC, the function must never return.
               If \a KERNEL_DYNAMIC, it may return and then task will be considered as finished.
    \note      \a KERNEL_TICKLESS is compatible with both \a KERNEL_STATIC and \a KERNEL_DYNAMIC,
               but is incompatible with \a KERNEL_HRT (see kernel type definitions below).
*/
typedef void (*stk_task_entry_t)(void *arg);

/*! \brief     Outcome of a cancellable, timed kernel wait (see stk_cv_wait_ex(), stk_mutex_timed_lock_ex(), stk_sem_wait_ex(), ...).
    \note      It is a direct match for stk::EWaitResult.
    \note      Destroying a synchronization object (stk_*_destroy()) while tasks are blocked on it releases all of
               them with \c STK_WAIT_RESULT_DELETED. The void/bool lock and wait calls of such an object cannot
               report it: stk_mutex_lock(), stk_fastmutex_lock(), stk_unfairmutex_lock(), stk_unfairfastmutex_lock(),
               stk_rwmutex_read_lock() and stk_rwmutex_lock()
               end in a kernel panic, the bool variants return False. Use the \c *_ex() calls where an object may be
               destroyed under its waiters.
*/
typedef enum stk_wait_result_t {
    STK_WAIT_RESULT_FAIL     = -1, //!< The kernel returned an error without actually waiting.
    STK_WAIT_RESULT_SIGNAL   = 0,  //!< The wake was caused by a signal.
    STK_WAIT_RESULT_TIMEOUT  = 1,  //!< The wake was caused by a timeout expiry.
    STK_WAIT_RESULT_CANCELED = 2,  //!< The wait was cancelled by another task, independent of signal/timeout.
    STK_WAIT_RESULT_DELETED  = 3   //!< The synchronization object was destroyed while the task was waiting on it.
                                   //!< The handle is no longer valid and must not be used (no unlock, no retry).
} stk_wait_result_t;

/*! \brief     Result of stk_kernel_add_task() and stk_kernel_add_task_hrt().
    \note      It is a direct match for stk::EAddResult.
*/
typedef enum stk_add_result_t {
    STK_ADD_FAIL_INVALID   = -3, //!< Invalid call: task is NULL, kernel is not initialized, adding is not allowed in the current kernel mode/state (HRT kernel, or static kernel after stk_kernel_start()), or (HRT only) timing parameters are invalid or the call is made on a non-HRT kernel.
    STK_ADD_FAIL_DUPLICATE = -2, //!< The task (or its stack) is already added to the kernel. Application design failure.
    STK_ADD_FAIL_POOL_FULL = -1, //!< No free kernel slot left. In a dynamic kernel retry later, once a task has exited.
    STK_ADD_OK             = 0   //!< Task was added.
} stk_add_result_t;

/*! \brief     Result of stk_kernel_suspend_task().
    \note      It is a direct match for stk::ESuspendResult.
*/
typedef enum stk_suspend_result_t {
    STK_SUSPEND_FAIL     = -1, //!< Task is not bound to the kernel, or is exiting.
    STK_SUSPEND_DONE     = 0,  //!< Task was runnable and is suspended now.
    STK_SUSPEND_DEFERRED = 1,  //!< Task is sleeping/waiting: it will be suspended when the sleep/wait ends (wait result is preserved).
    STK_SUSPEND_ALREADY  = 2   //!< Task is already suspended or already has a deferred suspension pending.
} stk_suspend_result_t;

/*! \brief     Result of stk_kernel_resume_task().
    \note      It is a direct match for stk::EResumeResult.
*/
typedef enum stk_resume_result_t {
    STK_RESUME_FAIL          = -1, //!< Task is not bound to the kernel, or is exiting.
    STK_RESUME_NOT_SUSPENDED = 0,  //!< Task was not suspended by stk_kernel_suspend_task() (no-op).
    STK_RESUME_DONE          = 1,  //!< Suspended task has been resumed.
    STK_RESUME_LIFTED        = 2   //!< Deferred suspension was cancelled before it took effect.
} stk_resume_result_t;

/*! \brief     Policy used by a synchronization object to select which blocked task is served next.
    \note      It is a direct match for stk::EWaitOrder.
    \see       stk_get_default_wait_order()
*/
typedef enum stk_wait_order_t {
    STK_WAIT_ORDER_FIFO            = 0, //!< Arrival order: the task which started waiting first is served first.
    STK_WAIT_ORDER_PRIORITY        = 1, //!< Highest task weight (priority) is served first, arrival order among equals.
    STK_WAIT_ORDER_DEADLINE        = 2, //!< Least remaining HRT deadline (EDF) is served first. KERNEL_HRT only.
    STK_WAIT_ORDER_PRIORITY_PACKED = 3, //!< Highest priority (high 16 bits of a packed weight, threshold ignored) is served first.
    STK_WAIT_ORDER_PERIOD          = 4, //!< Shortest HRT periodicity (Rate-Monotonic rank) is served first. KERNEL_HRT only.
    STK_WAIT_ORDER_DEADLINE_FIXED  = 5, //!< Shortest configured HRT deadline (Deadline-Monotonic rank) is served first. KERNEL_HRT only.
    STK_WAIT_ORDER_AUTO            = 6  //!< Resolved at wake time to stk_get_default_wait_order().
} stk_wait_order_t;

/*! \brief     Scheduler lock state / result of stk_lock_scheduler() and related calls.
    \note      It is a direct match for stk::ELockResult.
*/
typedef enum stk_lock_result_t {
    STK_LOCK_FAIL_ISR     = -2, //!< Called from an ISR.
    STK_LOCK_FAIL         = -1, //!< Kernel is not running, is suspended, or is in KERNEL_HRT mode.
    STK_LOCK_WAS_UNLOCKED = 0,  //!< stk_lock_scheduler/stk_unlock_scheduler: previous state was unlocked. stk_restore_scheduler_lock: now unlocked.
    STK_LOCK_WAS_LOCKED   = 1   //!< stk_lock_scheduler/stk_unlock_scheduler: previous state was locked. stk_restore_scheduler_lock: now locked.
} stk_lock_result_t;

/*! \brief     Kernel-side state of a task, see stk_kernel_get_task_state().
    \note      It is a direct match for stk::ETaskState.
*/
typedef enum stk_task_state_t {
    STK_TASK_STATE_REMOVED   = 0, //!< The task is not bound to a kernel slot (never added, or already removed).
    STK_TASK_STATE_READY     = 1, //!< Runnable: running, or waiting for the CPU.
    STK_TASK_STATE_SLEEPING  = 2, //!< Sleeping via stk_sleep()/stk_sleep_until(), with a finite or an infinite timeout.
    STK_TASK_STATE_WAITING   = 3, //!< Blocked on a synchronization object. KERNEL_SYNC mode only.
    STK_TASK_STATE_SUSPENDED = 4, //!< Suspended by stk_kernel_suspend_task().
    STK_TASK_STATE_EXITING   = 5  //!< Entry function has returned, the slot is released on the next tick (KERNEL_DYNAMIC only).
} stk_task_state_t;

/*! \brief     Snapshot of the kernel-side state of a task, filled in by stk_kernel_get_task_state().
    \note      Mirrors stk::TaskStateInfo.
*/
typedef struct stk_task_state_info_t {
    stk_task_state_t state;    //!< Task state.
    const void      *wait_obj; //!< Object the task is blocked on for STK_TASK_STATE_WAITING, NULL otherwise.
                               //!< Identity only: the pointer is not guaranteed to stay valid after the call.
    stk_timeout_t    remaining;//!< Ticks left until the sleep/wait expires for STK_TASK_STATE_SLEEPING and
                               //!< STK_TASK_STATE_WAITING, STK_WAIT_INFINITE if unbounded or not applicable.
} stk_task_state_info_t;

/*! \brief     Infinite timeout constant.
*/
#define STK_WAIT_INFINITE (STK_STATIC_CAST(stk_timeout_t, INT32_MAX))

/*! \brief     No timeout constant.
*/
#define STK_NO_WAIT (STK_STATIC_CAST(stk_timeout_t, 0))

/*! \brief     Memory buffer alignment.
*/
#define STK_ALIGN_SIZE sizeof(stk_word_t)

/*! \brief     Alignment mask.
*/
#define STK_ALIGN_MASK (STK_ALIGN_SIZE - 1U)

/*! \def       STK_STACK_MEMORY_ALIGN
    \brief     Stack memory alignment.
*/
#ifndef STK_STACK_MEMORY_ALIGN
    #if defined(__riscv)
        #define STK_STACK_MEMORY_ALIGN (16U)
    #elif defined(__i386__) || defined(__x86_64__) || defined(_M_IX86) || defined(_M_X64)
        #define STK_STACK_MEMORY_ALIGN (8U)
    #else // ARM, others
        #define STK_STACK_MEMORY_ALIGN (4U)
    #endif
#endif

/*! \def       STK_DEFINE_STACK_POOL
    \brief     Allocates a statically bound, multi-dimensional stack pool for tasks.
    \param[in] name: Identifier name of the generated array.
    \param[in] max_tasks: Maximum number of tasks (rows in the array).
    \param[in] stack_size: Size of each individual stack in words (columns).
    \see       STK_GET_STACK_FROM_POOL
*/
#define STK_DEFINE_STACK_POOL(name, max_tasks, stack_size) \
    static stk_word_t name[max_tasks][stack_size] __stk_c_stack

/*! \def       STK_GET_STACK_FROM_POOL
    \brief     Retrieves the base stack pointer for a specific task ID from a stack pool.
    \param[in] name: Identifier name of the allocated stack pool.
    \param[in] task_id: Index of the task whose stack pointer is requested.
    \see       STK_DEFINE_STACK_POOL
*/
#define STK_GET_STACK_FROM_POOL(name, task_id) (name[task_id])

/*! \def       STK_CALC_ALIGNED_BLOCKS
    \brief     Calculates aligned block counts using nested rounding and ceiling division.
    \details   Rounds up a base size to a secondary type alignment, adds a variable count
               of additional units, rounds up to the maximum of word size or secondary type size,
               and converts to word blocks.
    \param[in] base:      Base size in bytes (e.g., STK_SEM_BASE_BYTES).
    \param[in] val_size:  Size of the secondary type in bytes (e.g., sizeof(stk_sem_val_t)).
    \param[in] count:     Number of secondary type units to add (e.g., 2U).
*/
#define STK_CALC_ALIGNED_BLOCKS(base, val_size, count) \
    STK_C_CEIL_DIV( \
        STK_ROUND_UP( \
            STK_ROUND_UP((base), (val_size)) + ((count) * (val_size)), \
            STK_MAX(sizeof(stk_word_t), (val_size)) \
        ), \
        sizeof(stk_word_t) \
    )

// =============================================================================
// Attributes
// =============================================================================

/*! \def       __stk_c_align
    \brief     Align to x bytes.
    \param[in] x: Alignment value.
    \see       __stk_c_stack, __stk_c_aligned
*/
#if defined(__GNUC__) || defined(__clang__) || defined(__ICCARM__)
    #define __stk_c_align(x) __attribute__((aligned(x)))
#else
    #define __stk_c_align(x)
#endif

/*! \def       __stk_c_stack
    \brief     Stack attribute (applies required alignment for a stack memory).
*/
#if defined(__GNUC__) || defined(__clang__) || defined(__ICCARM__)
    #define __stk_c_stack __stk_c_align(STK_STACK_MEMORY_ALIGN)
#else
    #define __stk_c_stack
#endif

/*! \def       __stk_c_aligned
    \brief     Memory buffer alignment attribute.
*/
#if defined(__GNUC__) || defined(__clang__) || defined(__ICCARM__)
    #define __stk_c_aligned __stk_c_align(STK_ALIGN_SIZE)
#else
    #define __stk_c_aligned
#endif

// =============================================================================
// Version
// =============================================================================

/*! \brief     Version information descriptor.
    \note      Layout-compatible with stk::VersionInfo (see stk_version.h).
    \see       stk_get_version()
*/
typedef struct stk_version_info_t
{
    uint8_t     major;     //!< Major version number.
    uint8_t     minor;     //!< Minor version number.
    uint8_t     patch;     //!< Patch version number.
    uint32_t    code;      //!< Packed version, STK_VERSION_CODE (0x00MMmmpp).
    uint32_t    revision;  //!< Build metadata: git commit count, 0 if unknown.
    const char *string;    //!< Version string: "xx.xx.xx" or "xx.xx.xx-rc1".
    const char *git_hash;  //!< Build metadata: short git hash, "<hash>-dirty" if modified, "unknown" if unavailable.
} stk_version_info_t;

/*! \brief     Get version information of the STK kernel this C binding was built with.
    \return    stk_version_info_t structure containing major, minor, patch, version string, packed code,
               revision and git hash.
    \note      ISR-safe (returns compile-time constants, no kernel call).
    \note      Compile-time checks can use the STK_VERSION_* macros from stk_version.h,
               e.g. \c #if STK_VERSION_AT_LEAST(1, 8, 0).
*/
stk_version_info_t stk_get_version(void);

// =============================================================================
// Kernel factory functions
// =============================================================================

/* Available kernel type definitions:

   Kernel mode flags (may be OR-combined, subject to the constraints listed below):
     KERNEL_STATIC   - fixed task list; tasks must never return from their entry function.
     KERNEL_DYNAMIC  - tasks may be added/removed at runtime and may return when done.
     KERNEL_HRT      - Hard Real-Time mode; must be combined with KERNEL_STATIC or KERNEL_DYNAMIC.
                       Tasks are scheduled periodically and have an execution deadline, the whole system
                       fails (hard fault) when a task misses its deadline.
     KERNEL_SYNC     - enables synchronization primitives (Mutex, Event, Semaphore, etc.).
     KERNEL_TICKLESS - tickless low-power idle; suppresses the SysTick when all tasks sleep.
                       Requires STK_TICKLESS_IDLE=1 in stk_config.h.
                       INCOMPATIBLE with KERNEL_HRT (HRT requires a continuous tick).
     KERNEL_TIMESLICE - time-slicing: the running task is rotated behind its same-priority peers when its
                       quantum (ITask::GetTimeSlice()) expires.
                       Requires a strategy with TIMESLICE_API = 1 (SwitchStrategyPT32_TS / PT64_TS),
                       all other strategies do not support it (TIMESLICE_API = 0).
                       INCOMPATIBLE with KERNEL_HRT.
     KERNEL_TELEMETRY - enables introspection functions for diagnostics / telemetry (see IKernel::GetTaskState).

   Task switching strategies (stk::sched), grouped by the kernel modes they are designed for.
   Every strategy below can be used in place of the strategy shown in the variant lines, within
   the constraints of its group:

     Non-HRT only (do NOT combine with KERNEL_HRT; STATIC/DYNAMIC, SYNC, TICKLESS allowed):
       SwitchStrategyRR,    SwitchStrategyRR_NSY    - Round-Robin (_NSY: Yield() keeps the task runnable)
       SwitchStrategySWRR,  SwitchStrategySWRR_NSY  - Smooth Weighted Round-Robin
       SwitchStrategyFP32,  SwitchStrategyFP32_NSY  - Fixed Priority, 32 levels (default of CPU_0)
       SwitchStrategyFP64,  SwitchStrategyFP64_NSY  - Fixed Priority, 64 levels
       SwitchStrategyPT32,  SwitchStrategyPT64      - Fixed Priority with Preemption-Threshold, 32/64 levels
       SwitchStrategyPT32_TS, SwitchStrategyPT64_TS - same, with time-slicing (requires KERNEL_TIMESLICE)

     HRT only (require KERNEL_HRT; never with KERNEL_TICKLESS):
       SwitchStrategyRM, SwitchStrategyDM, SwitchStrategyEDF
       (SwitchStrategyRR is also accepted in HRT mode, see the HRT variants below)

   FP64/PT64 use 64-bit bitmaps (two registers and a two-step scan on 32-bit MCUs), prefer the
   32-level strategies unless more than 32 priority levels are needed.

// Standard variants
Kernel<KERNEL_STATIC,  STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
Kernel<KERNEL_DYNAMIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
Kernel<KERNEL_STATIC,  STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategySWRR, PlatformDefault>
Kernel<KERNEL_DYNAMIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategySWRR, PlatformDefault>
Kernel<KERNEL_STATIC,  STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP32, PlatformDefault>
Kernel<KERNEL_DYNAMIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP32, PlatformDefault>
Kernel<KERNEL_STATIC,  STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyPT32, PlatformDefault>
Kernel<KERNEL_DYNAMIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyPT32, PlatformDefault>

// HRT variants (KERNEL_TICKLESS must NOT be combined with any of these)
Kernel<KERNEL_STATIC  | KERNEL_HRT, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_HRT, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_HRT, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRM, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_HRT, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRM, PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_HRT, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyDM, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_HRT, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyDM, PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_HRT, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyEDF, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_HRT, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyEDF, PlatformDefault>

// Standard variants with KERNEL_SYNC
Kernel<KERNEL_STATIC  | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR,   PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR,   PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategySWRR, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategySWRR, PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP32, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP32, PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyPT32, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyPT32, PlatformDefault>

// HRT variants with KERNEL_SYNC
Kernel<KERNEL_STATIC  | KERNEL_HRT | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR,  PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_HRT | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR,  PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_HRT | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRM,  PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_HRT | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRM,  PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_HRT | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyDM,  PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_HRT | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyDM,  PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_HRT | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyEDF, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_HRT | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyEDF, PlatformDefault>

// Tickless variants (low-power; KERNEL_TICKLESS requires STK_TICKLESS_IDLE=1 in stk_config.h)
Kernel<KERNEL_STATIC  | KERNEL_TICKLESS, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR,   PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_TICKLESS, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR,   PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_TICKLESS, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategySWRR, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_TICKLESS, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategySWRR, PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_TICKLESS, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP32, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_TICKLESS, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP32, PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_TICKLESS, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyPT32, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_TICKLESS, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyPT32, PlatformDefault>

// Tickless variants with KERNEL_SYNC
Kernel<KERNEL_STATIC  | KERNEL_TICKLESS | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR,   PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_TICKLESS | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR,   PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_TICKLESS | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategySWRR, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_TICKLESS | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategySWRR, PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_TICKLESS | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP32, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_TICKLESS | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP32, PlatformDefault>
Kernel<KERNEL_STATIC  | KERNEL_TICKLESS | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyPT32, PlatformDefault>
Kernel<KERNEL_DYNAMIC | KERNEL_TICKLESS | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyPT32, PlatformDefault>

// Further non-HRT strategies. <MODE> is any non-HRT combination of KERNEL_STATIC | KERNEL_DYNAMIC
// (exactly one), optionally with KERNEL_SYNC and/or KERNEL_TICKLESS, e.g. KERNEL_DYNAMIC | KERNEL_SYNC | KERNEL_TICKLESS
// (KERNEL_TICKLESS requires STK_TICKLESS_IDLE=1 in stk_config.h, it is not part of the default).
// The default kernel of core 0 is this form without KERNEL_TICKLESS, with sched::SwitchStrategyFP32_NSY:
Kernel<KERNEL_DYNAMIC | KERNEL_SYNC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP32_NSY, PlatformDefault>
Kernel<<MODE>, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR_NSY,   PlatformDefault>
Kernel<<MODE>, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategySWRR_NSY, PlatformDefault>
Kernel<<MODE>, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP32_NSY, PlatformDefault>
Kernel<<MODE>, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP64,     PlatformDefault>
Kernel<<MODE>, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyFP64_NSY, PlatformDefault>
Kernel<<MODE>, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyPT64,     PlatformDefault>

// Time-slicing variants (strategy and KERNEL_TIMESLICE go together, never with KERNEL_HRT)
Kernel<<MODE> | KERNEL_TIMESLICE, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyPT32_TS, PlatformDefault>
Kernel<<MODE> | KERNEL_TIMESLICE, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyPT64_TS, PlatformDefault>
*/

/*! \def       STK_C_KERNEL_TYPE_CPU_X
    \brief     Kernel type definition per CPU core.
    \note      STK_C_KERNEL_TYPE_CPU_X type will be assigned to X core.
    \note      Supported mode flags: KERNEL_STATIC, KERNEL_DYNAMIC, KERNEL_HRT, KERNEL_SYNC,
               KERNEL_TICKLESS, KERNEL_TIMESLICE, KERNEL_TELEMETRY. See the "Available kernel type
               definitions" block above for valid combinations. KERNEL_TICKLESS requires
               STK_TICKLESS_IDLE=1 in stk_config.h, KERNEL_TICKLESS and KERNEL_TIMESLICE must NOT be
               combined with KERNEL_HRT.

    \code
    // Example of kernel type definition for 8 cores.
    #define STK_C_KERNEL_TYPE_CPU_0 Kernel<KERNEL_STATIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
    #define STK_C_KERNEL_TYPE_CPU_1 Kernel<KERNEL_STATIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
    #define STK_C_KERNEL_TYPE_CPU_2 Kernel<KERNEL_STATIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
    #define STK_C_KERNEL_TYPE_CPU_3 Kernel<KERNEL_STATIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
    #define STK_C_KERNEL_TYPE_CPU_4 Kernel<KERNEL_STATIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
    #define STK_C_KERNEL_TYPE_CPU_5 Kernel<KERNEL_STATIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
    #define STK_C_KERNEL_TYPE_CPU_6 Kernel<KERNEL_STATIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
    #define STK_C_KERNEL_TYPE_CPU_7 Kernel<KERNEL_STATIC, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>

    // Tickless example - CPU enters low-power state when all tasks are sleeping:
    #define STK_C_KERNEL_TYPE_CPU_0 Kernel<KERNEL_STATIC | KERNEL_TICKLESS, STK_C_KERNEL_MAX_TASKS, sched::SwitchStrategyRR, PlatformDefault>
    \endcode
 */

/*! \brief     Create kernel.
    \note      At least \a STK_C_KERNEL_TYPE_CPU_0 must be defined with the type of the kernel.
               Place STK_C_KERNEL_TYPE_CPU_X defines inside the stk_config.h file which is per project.
               STK_C_KERNEL_TYPE_CPU_X type will be assigned to X core.
    \param[in] core_nr: CPU core number (starts with 0). Max: 7 (for 8 cores).
*/
stk_kernel_t *stk_kernel_create(uint8_t core_nr);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::IKernel object for a given core.
    \param[in] core_nr: Core id (0U = first core, ...). Must be < \a STK_C_CPU_COUNT.
    \return    Pointer to the \c stk::IKernel instance registered for \a core_nr.
               Never \c NULL.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
    \warning   \a core_nr must refer to a kernel already created via \c stk_kernel_create()
               and not yet destroyed via \c stk_kernel_destroy(), otherwise this triggers
               an assertion failure.
*/
extern "C" stk::IKernel *stk_kernel_get_instance(uint8_t core_nr);
#endif // __cplusplus

// =============================================================================
// Kernel control
// =============================================================================

/*! \brief     Initialize kernel with given tick period.
    \param[in] k:  Kernel handle.
    \param[in] tick_period_us: System tick period in microseconds (usually 100–10000).
    \note      Must be called exactly once before adding tasks or starting scheduler.
*/
void stk_kernel_init(stk_kernel_t *k, uint32_t tick_period_us);

/*! \brief     Add task to non-HRT kernel (static or dynamic).
    \param[in] k: Kernel handle.
    \param[in] tsk: Task handle created with one of stk_task_create_* functions.
    \return    See \a stk_add_result_t. The kernel is not changed if the result is not STK_ADD_OK.
    \note      For static kernels this must be done before stk_kernel_start().
    \note      Dynamic kernel: the task can be added after stk_kernel_start() as well, from a task or from an ISR.
               The task is added immediately inside a critical section (no yield, no wait) and is scheduled
               by the next tick. Restrictions for an ISR caller:
               - the whole operation (stack initialization, MPU setup) runs with interrupts masked, keep the
                 stack of such a task modest and call from a low-priority ISR;
               - on Cortex-M the ISR priority must be numerically above (less urgent than) the SVCall priority;
               - in a tickless kernel a task added from an ISR while all tasks are sleeping is first scheduled
                 when the already armed timer expires, not on the next tick.
    \warning   Dynamic kernel: a failure is only returned, never asserted, the caller must handle it
               (otherwise the task is silently not added). Other kernels: a failure asserts, and in a release
               build the task is not added.
    \warning   If the result is not STK_ADD_OK the task handle stays allocated: retry the call later
               (e.g. after STK_ADD_FAIL_POOL_FULL) or release it with stk_task_destroy().
    \see       stk_add_result_t
*/
stk_add_result_t stk_kernel_add_task(stk_kernel_t *k, stk_task_t *tsk);

/*! \brief     Add task with HRT timing parameters (HRT kernels only).
    \param[in] k: Kernel handle.
    \param[in] tsk: Task handle.
    \param[in] periodicity_ticks: Period in ticks.
    \param[in] deadline_ticks: Relative deadline in ticks.
    \param[in] start_delay_ticks: Initial offset / phase in ticks (>= 0). 0 means activate immediately.
    \return    See \a stk_add_result_t. The kernel is not changed if the result is not STK_ADD_OK.
               STK_ADD_FAIL_INVALID is returned for a NULL task, an uninitialized or already started kernel,
               invalid timing parameters, or a call on a non-HRT kernel.
    \note      Periodicity and deadline must be > 0 and < INT32_MAX, start delay must be >= 0.
    \note      Must be called after stk_kernel_init() and before stk_kernel_start().
    \warning   Tasks must be added before the scheduler is started (before stk_kernel_start()). Adding an HRT
               task after the start is not supported (not even from an ISR or in a dynamic kernel): the HRT
               schedule is built from the complete task set and is not recomputed at runtime.
    \warning   Error handling depends on the kernel mode: dynamic kernel - any failure is only returned, never
               asserted, the caller must check the result; static kernel - any failure asserts (application
               design failure), in a release build the failure is only returned and the task is not added.
    \warning   The task and stack collision check is always performed, also in a release build.
    \warning   If the result is not STK_ADD_OK the task handle stays allocated: release it with
               stk_task_destroy() if it is not going to be added again.
    \see       stk_add_result_t
*/
stk_add_result_t stk_kernel_add_task_hrt(stk_kernel_t *k,
                                         stk_task_t   *tsk,
                                         int32_t       periodicity_ticks,
                                         int32_t       deadline_ticks,
                                         int32_t       start_delay_ticks);

/*! \brief     Remove finished task from dynamic kernel.
    \param[in] k: Kernel handle.
    \param[in] tsk: Task that has already returned from its entry function.
    \note      Only valid in dynamic kernels. Task must have exited (returned from entry function).
*/
void stk_kernel_remove_task(stk_kernel_t *k, stk_task_t *tsk);

/*! \brief     Start the scheduler - never returns.
    \param[in] k: Kernel handle.
    \note      Transfers control to the scheduler and a first ready task. May return if all tasks are
               finished and kernel is dynamic.
*/
void stk_kernel_start(stk_kernel_t *k);

/*! \brief     Kernel state.
    \note      It is a direct match for IKernel::EState enum.
    \see       stk_kernel_get_state()
*/
typedef enum stk_kernel_state_t {
    STK_KERNEL_STATE_INACTIVE  = 0, //!< not ready, stk_kernel_init() must be called
    STK_KERNEL_STATE_READY     = 1, //!< ready to start, stk_kernel_start() must be called
    STK_KERNEL_STATE_RUNNING   = 2, //!< initialized and running, stk_kernel_start() was called successfully
    STK_KERNEL_STATE_SUSPENDED = 3  //!< scheduling suspended via stk_kernel_service_suspend() (tickless idle)
} stk_kernel_state_t;

/*! \brief     Get state of the scheduler.
    \param[in] k: Kernel handle.
    \return    State value, see \a stk_kernel_state_t.
*/
stk_kernel_state_t stk_kernel_get_state(const stk_kernel_t *k);

/*! \brief     Test whether currently configured task set is schedulable.
    \param[in] k: Kernel handle.
    \return    True if task set passes schedulability test, False otherwise.
    \note      Only meaningful for HRT RM/DM kernels.
*/
bool stk_kernel_is_schedulable(const stk_kernel_t *k);

/*! \brief     Check whether the scheduler is currently running (first task switch has occurred).
    \param[in] k: Kernel handle.
    \return    True if stk_kernel_start() has been called and the first context switch has occurred,
               False before stk_kernel_start() or after all tasks have exited.
*/
bool stk_kernel_is_started(const stk_kernel_t *k);

/*! \brief     Schedule removal of a running task from the kernel on the next tick.
    \param[in] k: Kernel handle.
    \param[in] task: Task to remove. Must be currently scheduled.
    \note      KERNEL_DYNAMIC only. The task is removed on the next scheduling tick and its
               OnExit() callback is invoked automatically.
    \note      To remove a task before stk_kernel_start(), use stk_kernel_remove_task() instead.
    \see       stk_kernel_remove_task
*/
void stk_kernel_schedule_task_removal(stk_kernel_t *k, stk_task_t *task);

/*! \brief     Suspend a task (prevent it from being scheduled).
    \param[in] k: Kernel handle.
    \param[in] task: Task to suspend.
    \return    See \a stk_suspend_result_t. A task that is sleeping or blocked on a synchronization
               object gets a deferred suspension (STK_SUSPEND_DEFERRED): its sleep/wait finishes
               normally (the wait result is preserved) and the task is then parked until
               stk_kernel_resume_task().
    \note      ISR-safe. From an ISR the interrupted task is switched out by the next tick, no
               forced context switch is requested.
    \note      When a task suspends itself (task context) the call returns after it has been resumed.
    \note      Do not hold a critical section when suspending the calling task - this will deadlock.
    \see       stk_kernel_resume_task, stk_suspend_result_t
*/
stk_suspend_result_t stk_kernel_suspend_task(stk_kernel_t *k, stk_task_t *task);

/*! \brief     Resume a task suspended by stk_kernel_suspend_task(), or lift its deferred suspension.
    \param[in] k: Kernel handle.
    \param[in] task: Task to resume.
    \return    See \a stk_resume_result_t.
    \note      ISR-safe.
    \note      A task blocked on a synchronization object (kernel wait) is not woken by this call,
               its wait is not a suspension.
    \see       stk_kernel_suspend_task, stk_resume_result_t
*/
stk_resume_result_t stk_kernel_resume_task(stk_kernel_t *k, stk_task_t *task);

/*! \brief      Get a snapshot of the kernel-side state of a task.
    \param[in]  k: Kernel handle.
    \param[in]  task: Task to query.
    \param[out] info: Receives the snapshot. Written only if the function returns true.
    \return     True if the query succeeded and \a info is valid (state is STK_TASK_STATE_REMOVED if the
                task is not bound to a kernel slot), False if the kernel is built without KERNEL_TELEMETRY.
    \note       A task suspended by stk_kernel_suspend_task() or blocked on a synchronization object is
                reported as STK_TASK_STATE_SUSPENDED / STK_TASK_STATE_WAITING, never as STK_TASK_STATE_SLEEPING.
    \note       The result is a snapshot, the task can change state immediately after the call.
    \note       KERNEL_TELEMETRY mode only.
    \warning    ISR-safe. Execution time is proportional to the number of task slots.
*/
bool stk_kernel_get_task_state(const stk_kernel_t *k, stk_task_t *task, stk_task_state_info_t *info);

/*! \brief     Cancel a task's in-progress wait or sleep, waking it early.
    \param[in] k: Kernel handle.
    \param[in] task: Task whose wait should be cancelled.
    \note      Applies to a task blocked on a synchronization object (KERNEL_SYNC mode) and to a task
               sleeping via stk_sleep()/stk_sleep_until(). No-op if the task is running or suspended.
    \note      The cancelled wait returns STK_WAIT_RESULT_CANCELED (resource NOT acquired/signalled, timeout
               not expired). Bool-returning wrappers collapse it into their failure result, use the *_ex
               variants to tell it apart from a timeout.
    \see       stk_sleep_cancel (same effect, addressed by task id and ISR-safe).
*/
void stk_kernel_cancel_task_wait(stk_kernel_t *k, stk_task_t *task);

/*! \brief     Suspend scheduling (tickless idle entry point).
    \param[in] k: Kernel handle.
    \return    Number of ticks available for the suspension period, determined by the
               nearest pending wake-up deadline across all sleeping tasks. The caller
               may program a hardware timer with this value to suppress SysTick wakeups.
    \note      ISR-safe. Pair every call with stk_kernel_resume().
    \note      Only meaningful when the kernel was created with KERNEL_TICKLESS mode.
    \see       stk_kernel_resume, STK_KERNEL_STATE_SUSPENDED
*/
stk_timeout_t stk_kernel_suspend(stk_kernel_t *k);

/*! \brief     Resume scheduling after a prior stk_kernel_suspend() call.
    \param[in] k: Kernel handle.
    \param[in] elapsed_ticks: Number of ticks that elapsed during the suspended period.
               The kernel uses this value to advance internal time counters and wake tasks
               whose sleep deadlines have expired.
    \note      ISR-safe.
    \see       stk_kernel_suspend
*/
void stk_kernel_resume(stk_kernel_t *k, stk_timeout_t elapsed_ticks);

/*! \brief     Notify the scheduler of the operating frequency of a CPU core.
    \param[in] k: Kernel handle.
    \param[in] core_id: Target CPU core id, or 0xFF to set the frequency for all cores.
    \param[in] frequency: CPU core frequency in Hz.
    \note      ISR-safe.
    \warning   Specifying an incorrect frequency degrades system timing accuracy. Always call this function
               whenever the core clock speed changes (e.g. after a PLL or clock-tree reconfiguration).
    \note      Equivalent to stk::IPlatform::SetCpuFrequency().
*/
void stk_kernel_set_cpu_frequency(stk_kernel_t *k, uint8_t core_id, uint32_t frequency);

/*! \brief     Enumerate all currently active tasks.
    \param[in]  k: Kernel handle.
    \param[out] tasks: Caller-allocated array of opaque task pointers.  Each element is a
                stk_task_t* that can be passed to other stk_task_* / stk_kernel_* functions.
    \param[in]  max_count: Capacity of the \a tasks array (number of elements).
    \return     Number of active tasks written into \a tasks (0 .. max_count).
    \note       ISR-safe.
*/
size_t stk_kernel_enumerate_tasks(stk_kernel_t *k, stk_task_t **tasks, size_t max_count);

#if !STK_TICKLESS_IDLE
/*! \brief     Manually deliver one scheduler tick to the kernel.
    \param[in] k: Kernel handle.
    \note      Use this when the platform driver's built-in SysTick handler is disabled
               (STK_SYSTICK_HANDLER = _STK_SYSTICK_HANDLER_DISABLE in stk_config.h) and
               the application provides its own tick source. Call from your custom tick ISR
               at the rate matching the tick period configured in stk_kernel_init().
    \note      ISR-safe.
*/
void stk_kernel_process_tick(stk_kernel_t *k);
#else
/*! \brief     Deliver the time which passed on the application's clock (tickless, STK_EXTERNAL_TICK=1).
    \param[in] k: Kernel handle.
    \param[in] elapsed_ticks: Whole ticks since the previous call. A periodic tick source passes 1.
    \return    Ticks after which the kernel needs the next call.
    \note      Call from an ISR only.
*/
stk_timeout_t stk_kernel_process_tick_elapsed(stk_kernel_t *k, stk_timeout_t elapsed_ticks);
#endif

/*! \brief     Trigger a kernel hard fault (safe-state handler).
    \param[in] k: Kernel handle.
    \note      Normally invoked automatically by the kernel when an HRT task misses its
               deadline. Exposed here for custom fault handlers or test harnesses that need
               to force a controlled system halt via the platform driver's fault path.
    \note      This call does not return.
*/
void stk_kernel_process_hard_fault(stk_kernel_t *k);

// =============================================================================
// Platform event overrider
// =============================================================================

/*! \struct    stk_event_overrider_t
    \brief     C-level callback table that mirrors \c stk::IPlatform::IEventOverrider.

    Fill in the function pointers you want to intercept, leave the others \c NULL
    (a NULL pointer causes the default platform driver behaviour to execute, identical
    to returning \c false from the C++ virtual method). The \a user_data pointer is
    forwarded to every callback so you can pass context without a global variable.

    Both callbacks follow the same return-value convention as the C++ interface:
      - return \c true  → event fully handled; the platform driver does nothing further.
      - return \c false → not handled; the platform driver applies its default behaviour.

    \note  The struct must remain valid from the \c stk_kernel_set_event_overrider() call
           until the kernel is destroyed.  Static or global storage is recommended.
    \note  Must be installed with \c stk_kernel_set_event_overrider() \b before
           \c stk_kernel_start().
    \see   stk_kernel_set_event_overrider()
*/
typedef struct stk_event_overrider_t
{
    /*! \brief     Called by the kernel when it is about to enter a sleep (idle) state.
        \param[in] sleep_ticks: Number of ticks the kernel intends to sleep.
        \param[in] user_data: The \a user_data pointer from this struct.
        \return    \c true if the sleep was handled by the application (kernel skips its
                   own sleep logic); \c false to let the platform driver handle it.
        \note      May be \c NULL — treated as always returning \c false.
    */
    bool (*on_sleep)(stk_timeout_t sleep_ticks, void *user_data);

    /*! \brief     Called by the kernel when a hard fault occurs (e.g. HRT deadline missed).
        \param[in] user_data: The \a user_data pointer from this struct.
        \return    \c true if handled; \c false to let the platform driver handle it
                   (which typically halts the system).
        \note      May be \c NULL — treated as always returning \c false.
    */
    bool (*on_hard_fault)(void *user_data);

    /*! \brief     Opaque pointer forwarded unchanged to every callback.
        \note      May be \c NULL if not needed.
    */
    void *user_data;
} stk_event_overrider_t;

/*! \brief     Install a platform event overrider on the kernel.
    \details   Forwards to \c IPlatform::SetEventOverrider() via an internal C++ bridge
               object.  Any previously installed overrider is replaced.
    \param[in] k: Kernel handle obtained from \c stk_kernel_create().
    \param[in] overrider: Pointer to a caller-owned \c stk_event_overrider_t.
               Pass \c NULL to remove a previously installed overrider.
               When non-NULL, the struct must remain valid for the entire lifetime of
               the kernel (static or global storage is recommended).
    \note      Must be called after \c stk_kernel_init() and \b before \c stk_kernel_start().
    \note      Not ISR-safe.
    \see       stk_event_overrider_t
*/
void stk_kernel_set_event_overrider(stk_kernel_t *k, stk_event_overrider_t *overrider);

// =============================================================================
// Tasks
// =============================================================================

/*! \brief     Create privileged-mode (kernel-mode) task.
    \param[in] entry: Task entry function.
    \param[in] arg: Argument passed to entry function.
    \param[in] stack: Pointer to stack buffer (array of stk_word_t).
    \param[in] stack_size: Number of elements (words) in the stack buffer.
    \return    Task handle (static storage in static kernels, heap in dynamic).
*/
stk_task_t *stk_task_create_privileged(stk_task_entry_t  entry,
                                       void             *arg,
                                       stk_word_t       *stack,
                                       uint32_t          stack_size);

/*! \brief     Create user-mode task.
    \param[in] entry: Task entry function.
    \param[in] arg: Argument passed to entry function.
    \param[in] stack: Pointer to stack buffer (array of stk_word_t).
    \param[in] stack_size: Number of elements (words) in the stack buffer.
    \return    Task handle.
*/
stk_task_t *stk_task_create_user(stk_task_entry_t  entry,
                                 void             *arg,
                                 stk_word_t       *stack,
                                 uint32_t          stack_size);

/*! \brief     Set task weight (used only by Smooth Weighted Round Robin).
    \param[in] tsk: Task handle.
    \param[in] weight: Positive weight value (recommended 1–16777215).
    \note      Must be called before adding task to kernel.
    \see       sched::SwitchStrategySmoothWeightedRoundRobin.
*/
void stk_task_set_weight(stk_task_t *tsk, stk_weight_t weight);

/*! \brief     Set task priority (used only by Fixed Priority scheduler).
    \param[in] tsk: Task handle.
    \param[in] priority: Priority level [0 = lowest … 31 = highest].
    \note      Must be called before adding task to kernel.
    \note      With a priority-based kernel strategy the priority also decides which blocked task a
               synchronization object serves first (highest priority first, see \c stk::EWaitOrder).
*/
void stk_task_set_priority(stk_task_t *tsk, uint8_t priority);

/*! \brief     Assign human-readable task name (for tracing/debugging).
    \param[in] tsk: Task handle.
    \param[in] tname: Null-terminated string (may be NULL).
*/
void stk_task_set_name(stk_task_t *tsk, const char *tname);

/*! \brief     Get human-readable task name previously set with stk_task_set_name().
    \param[in] tsk: Task handle.
    \return    Null-terminated name string, or NULL if not set.
    \note      ISR-safe (reads a stored pointer, no kernel call).
*/
const char *stk_task_get_name(const stk_task_t *tsk);

/*! \brief     Get the unique identifier of a task.
    \param[in] tsk: Task handle.
    \return    Task identifier (stk_tid_t). Equivalent to the value stk_tid() returns
               when called from within that task.
    \note      ISR-safe.
    \see       stk_tid
*/
stk_tid_t stk_task_get_id(const stk_task_t *tsk);

/*! \brief     Get the amount of stack space of a task which has never been used (stack high-water mark).
    \param[in] tsk: Task handle.
    \return    Number of stack words (\a stk_word_t elements, not bytes) of the task stack which are still
               untouched, computed via the stack watermark pattern. Returns 0 if the stack has been fully
               used or if the watermark has been overwritten.
    \note      Use it to size stacks: the smaller the value seen under the worst-case load, the closer the
               task is to a stack overflow.
    \note      Read-only scan of the stack memory, takes time proportional to the stack size and no kernel
               locks. For a task which is running or can be preempted the result is a snapshot which may be
               stale by the time it is used. ISR-safe.
    \warning   Applies to a stack which grows from the end of the array towards its beginning (index[0]
               is the stack bottom), as used by all supported architectures.
    \see       stk_task_create_privileged, stk_task_create_user
*/
size_t stk_task_get_stack_space(const stk_task_t *tsk);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::ITask object wrapped by a \c stk_task_t handle.
    \details   Gateway for mixed C/C++ code: lets C++ callers linked against the C API reach
               the real polymorphic task object (e.g. to pass it to a C++-only API) without
               duplicating task bookkeeping.
    \param[in] tsk: Task handle obtained via \c stk_task_create_privileged() or
               \c stk_task_create_user().
    \return    Pointer to the wrapped \c stk::ITask instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
    \warning   The returned pointer is only valid for the lifetime of \a tsk.
*/
extern "C" stk::ITask *stk_task_get_instance(stk_task_t *tsk);
#endif // __cplusplus

// =============================================================================
// Services available from inside tasks
// =============================================================================

/*! \brief     Returns current task/thread ID (the value set by stk_task_set_id).
    \return    Task identifier (0 if not set).
*/
stk_tid_t stk_tid(void);

/*! \brief     Returns number of ticks elapsed since kernel start.
    \return    Tick count (monotonically increasing).
*/
stk_tick_t stk_ticks(void);

/*! \brief     Returns how many microseconds correspond to one kernel tick.
    \return    Tick resolution in microseconds.
*/
uint32_t stk_tick_resolution(void);

/*! \brief     Get ticks from milliseconds using current kernel tick resolution.
    \param[in] msec: Milliseconds to convert.
    \return    Ticks.
    \note      Equivalent to stk::GetTicksFromMsec(msec).
               Requires the kernel to be initialized before calling
               (stk_tick_resolution() must return a valid non-zero value).
*/
stk_tick_t stk_ticks_from_ms(stk_time_t msec);

/*! \brief     Get ticks from milliseconds using current kernel tick resolution, clamped to
               the maximum value representable by \a stk_timeout_t (\a STK_WAIT_INFINITE).
    \param[in] ms: Milliseconds to convert.
    \return    Equivalent tick count, clamped to \a STK_WAIT_INFINITE if it would otherwise
               overflow.
    \note      Equivalent to stk::GetTicksFromMsClampedToTimeout(ms). Prefer this over
               stk_ticks_from_ms() when the result is passed directly as a \a timeout
               argument (e.g. to stk_mutex_timed_lock()), so a large millisecond value can
               never wrap into an unintended (or negative) timeout.
    \note      If tick rate is 1 kHz then 1 tick = 1 ms.
    \note      ISR-unsafe (internally calls stk_tick_resolution() which accesses the kernel service).
    \see       stk_ticks_from_ms, STK_WAIT_INFINITE
*/
stk_timeout_t stk_ticks_from_ms_clamped_to_timeout(stk_timeout_t ms);

/*! \brief     Get ticks from milliseconds using an explicit tick resolution.
    \param[in] msec: Milliseconds to convert.
    \param[in] resolution: Microseconds per tick (see stk_tick_resolution()).
    \return    Ticks.
    \note      Equivalent to stk::GetTicksFromMsec(msec, resolution).
               Use this overload when the resolution is already cached to avoid
               a repeated call to stk_tick_resolution().
*/
static inline stk_tick_t stk_ticks_from_ms_r(stk_time_t msec, uint32_t resolution)
{
    stk_time_t result = 0LL;

    if (resolution != 0U)
    {
        const stk_time_t total_scaled = msec * 1000LL;
        result = total_scaled / STK_STATIC_CAST(stk_time_t, resolution);
    }

    return STK_STATIC_CAST(stk_tick_t, result);
}

/*! \brief     Returns current time in milliseconds since kernel start.
    \return    Time in milliseconds.
*/
stk_time_t stk_time_now_ms(void);

/*! \brief     Convert ticks to milliseconds using an explicit tick resolution.
    \param[in] ticks: Tick count to convert.
    \param[in] resolution: Microseconds per tick (see stk_tick_resolution()).
    \return    Equivalent time in milliseconds.
    \note      ISR-safe (arithmetic only).
*/
static inline stk_time_t stk_ms_from_ticks_r(stk_tick_t ticks, uint32_t resolution)
{
    const stk_tick_t total_ticks = ticks * STK_STATIC_CAST(stk_tick_t, resolution);
    return STK_STATIC_CAST(stk_time_t, total_ticks / 1000LL);
}

/*! \brief     Convert ticks to milliseconds using the current kernel tick resolution.
    \param[in] ticks: Tick count to convert.
    \return    Equivalent time in milliseconds.
    \note      Requires the kernel to be initialized before calling.
*/
static inline stk_time_t stk_ms_from_ticks(stk_tick_t ticks)
{
    return stk_ms_from_ticks_r(ticks, stk_tick_resolution());
}

/*! \brief     Get system timer counter value.
    \return    64-bit counter value of the calling core (see hw::HiResClock). Useful for sub-tick timing
               measurements, use the difference of two readings.
    \note      ISR-safe. Privileged mode only (same contract as hw::HiResClock).
    \note      On multi-core targets readings taken on different cores must not be compared.
    \note      On Cortex-M3+ it must be called on a core at least once per 2^32 CPU cycles, otherwise the
               upper 32 bits miss a hardware counter wrap.
    \note      On Cortex-M0/M0+ the kernel must be initialized.
*/
stk_cycle_t stk_sys_timer_count(void);

/*! \brief     Get system timer frequency in Hz.
    \return    Timer frequency (Hz). Divide stk_sys_timer_count() differences by this value
               to obtain elapsed time in seconds.
    \note      ISR-safe. Privileged mode only.
*/
uint32_t stk_sys_timer_frequency(void);

// =============================================================================
// High-Resolution Clock (see hw::HiResClock)
// =============================================================================

/*! \brief     A memory size (multiples of stk_word_t) required for HiResClock instance.
    \note      The state of hw::HiResClock is at most one 64-bit cycle accumulator plus one 32-bit
               previous counter value (Cortex-M3+), padded to 8 bytes alignment: 16 bytes in total
               (other architectures need less). The formula yields 4 words on a 32-bit MCU and
               2 words on a 64-bit target. ConstructIn() verifies at compile time that the container
               is large and aligned enough for hw::HiResClock.
*/
#define STK_HIRES_CLOCK_IMPL_SIZE STK_C_CEIL_DIV( \
    STK_ROUND_UP((sizeof(uint64_t) + sizeof(uint32_t)), sizeof(uint64_t)), \
    sizeof(stk_word_t))

/*! \brief     Opaque memory container for a HiResClock instance.
    \note      Alignment guarantees compatibility with underlying C++ representation (64-bit
               cycle accumulator).
*/
typedef struct stk_hires_clock_mem_t {
    stk_word_t data[STK_HIRES_CLOCK_IMPL_SIZE] __stk_c_align(STK_MAX(sizeof(stk_word_t), sizeof(uint64_t)));
} stk_hires_clock_mem_t;

/*! \brief     Opaque handle to a HiResClock instance (see hw::HiResClock).
*/
typedef struct stk_hires_clock_t stk_hires_clock_t;

/*! \brief     Create a HiResClock (using provided memory).
    \details   Constructs a hw::HiResClock in-place inside \a membuf.
    \param[in] membuf: Pointer to static memory container.
    \return    HiResClock handle.
    \note      The time origin is architecture-specific: only on ARM Cortex-M3+ it is the moment of this
               call, other ports count from a global origin (kernel start, hardware counter origin or first
               use). Measure intervals as the difference of two readings, see hw::HiResClock.
    \note      An instance is NOT re-entrant: use one instance per execution context (task or ISR)
               that reads it.
    \note      Privileged mode only (same contract as hw::HiResClock).
*/
stk_hires_clock_t *stk_hires_clock_create(stk_hires_clock_mem_t *const membuf);

/*! \brief     Destroy a HiResClock.
    \param[in] clk: HiResClock handle.
*/
void stk_hires_clock_destroy(stk_hires_clock_t *clk);

/*! \brief     Get the cycle count of the clock counter (see stk_hires_clock_create() for the time origin).
    \param[in] clk: HiResClock handle.
    \return    64-bit counter value. Resolution is one counter tick: one CPU cycle on ARM, one CPU cycle or
               one \c mtime reference tick on RISC-V, one QueryPerformanceCounter tick on x86-Win32.
               Use the difference of two readings for an interval.
    \note      Use stk_hires_frequency() to convert to real time. On Cortex-M3+ the instance must
               be polled at least once per 2^32 cycles to keep the 32-bit hardware counter unwrapped.
    \note      ISR-safe (for an instance not used by any other context).
    \note      Privileged mode only (same contract as hw::HiResClock).
*/
stk_cycle_t stk_hires_cycles(stk_hires_clock_t *clk);

/*! \brief     Get clock frequency in Hz.
    \param[in] clk: HiResClock handle.
    \return    Clock frequency in Hz.
    \note      ISR-safe. Privileged mode only.
*/
uint32_t stk_hires_frequency(const stk_hires_clock_t *clk);

/*! \brief     Get elapsed time in microseconds (see stk_hires_clock_create() for the time origin).
    \param[in] clk: HiResClock handle.
    \return    Microseconds. Equivalent to stk_hires_cycles() * 1000000 / stk_hires_frequency().
    \note      ISR-safe (for an instance not used by any other context).
    \note      Privileged mode only (same contract as hw::HiResClock).
*/
stk_tick_t stk_hires_time_us(stk_hires_clock_t *clk);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::hw::HiResClock object wrapped by a \c stk_hires_clock_t handle.
    \param[in] clk: HiResClock handle obtained via \c stk_hires_clock_create().
    \return    Pointer to the wrapped \c stk::hw::HiResClock instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::hw::HiResClock *stk_hires_clock_get_instance(stk_hires_clock_t *clk);
#endif // __cplusplus

/*! \brief     Busy-wait delay (other tasks continue to run).
    \param[in] ticks: Ticks to delay.
*/
void stk_delay(stk_timeout_t ticks);

/*! \brief     Busy-wait delay (other tasks continue to run).
    \param[in] ms: Milliseconds to delay.
*/
void stk_delay_ms(stk_timeout_t ms);

/*! \brief     Put current task to sleep (non-HRT kernels only).
    \param[in] ticks: Ticks to sleep.
    \note      Unlike stk_delay_ms(), this function does not spin and allows the kernel to
               idle the CPU. When \a KERNEL_TICKLESS is active and all tasks are sleeping,
               the SysTick is suppressed and the CPU enters a low-power WFI state until the
               nearest wake-up deadline.
    \note      Unsupported in \a KERNEL_HRT mode; in HRT mode tasks sleep automatically
               according to their periodicity and workload, use stk_yield instead.
    \see       stk_sleep_ms, stk_sleep_until, stk_ticks
*/
void stk_sleep(stk_timeout_t ticks);

/*! \brief     Put current task to sleep (non-HRT kernels only).
    \param[in] ms: Milliseconds to sleep.
    \note      Unlike stk_delay_ms(), this function does not spin and allows the kernel to
               idle the CPU. When \a KERNEL_TICKLESS is active and all tasks are sleeping,
               the SysTick is suppressed and the CPU enters a low-power WFI state until the
               nearest wake-up deadline.
    \note      Unsupported in \a KERNEL_HRT mode; in HRT mode tasks sleep automatically
               according to their periodicity and workload, use stk_yield instead.
    \see       stk_sleep, stk_sleep_until, stk_ticks
*/
void stk_sleep_ms(stk_timeout_t ms);

/*! \brief     Put current task to sleep (non-HRT kernels only).
    \param[in] ts: Absolute time (timestamp), a deadline for a sleep period.
    \return    True if sleep succeeded, false otherwise.
    \note      Unlike stk_delay_ms(), this function does not spin and allows the kernel to
               idle the CPU. When \a KERNEL_TICKLESS is active and all tasks are sleeping,
               the SysTick is suppressed and the CPU enters a low-power WFI state until the
               nearest wake-up deadline.
    \note      Unsupported in \a KERNEL_HRT mode; in HRT mode tasks sleep automatically
               according to their periodicity and workload, use stk_yield instead.
    \see       stk_sleep, stk_sleep_ms, stk_ticks
*/
bool stk_sleep_until(stk_tick_t ts);

/*! \brief     Voluntarily give up CPU to another ready task (cooperative yield).
*/
void stk_yield(void);

/*! \brief     Terminate the calling task: schedule its removal and switch it out. Does not return.
    \note      Equivalent to returning from the task entry function (the kernel completes the removal on the
               next tick), but can be called from a nested call. Local objects are not unwound.
    \warning   Dynamic kernel only. ISR-unsafe.
*/
void stk_exit_task(void);

/*! \brief     Cancel the sleep of a task, waking it immediately.
    \param[in] tid: Identifier of the task to wake (obtained from stk_tid() or
               stk_task_get_id()).
    \note      No-op if the target task is not currently sleeping.
    \note      ISR-safe.
    \see       stk_sleep, stk_sleep_ms, stk_sleep_until
*/
void stk_sleep_cancel(stk_tid_t tid);

/*! \brief     Get the effective scheduling weight (priority) of a task at run-time.
    \param[in] tid: Task identifier (obtained from stk_tid() or stk_task_get_id()).
    \return    Inherited weight while the task is boosted by priority inheritance, otherwise its
               base weight. Default weight (1) for strategies without weight support.
    \note      Equivalent to stk::GetWeight(TId). Snapshot: may be stale by the time it is used.
    \see       stk_get_weight_self, stk_task_set_weight, stk_task_set_priority
*/
stk_weight_t stk_get_weight(stk_tid_t tid);

/*! \brief     Get the effective scheduling weight (priority) of the calling task.
    \return    See stk_get_weight().
    \note      Equivalent to stk::GetWeight().
    \warning   ISR-unsafe (resolves the calling task via stk_tid()).
*/
stk_weight_t stk_get_weight_self(void);

/*! \brief     Change the base scheduling weight (priority) of a task at run-time.
    \param[in] tid: Task identifier (obtained from stk_tid() or stk_task_get_id()).
    \param[in] weight: New base weight. Must be valid for the active strategy.
    \return    Previous base weight (pass it back to restore).
    \note      Equivalent to stk::SetWeight(TId, Weight). Requires a strategy with weight and priority
               inheritance support, asserts otherwise.
    \note      Intended for task context.
*/
stk_weight_t stk_set_weight(stk_tid_t tid, stk_weight_t weight);

/*! \brief     Change the base scheduling weight (priority) of the calling task at run-time.
    \param[in] weight: New base weight, see stk_set_weight().
    \return    Previous base weight.
    \warning   ISR-unsafe (resolves the calling task via stk_tid()).
*/
stk_weight_t stk_set_weight_self(stk_weight_t weight);

/*! \brief     Change the time-slice quantum of a task at run-time and reload its slice.
    \param[in] tid: Task identifier.
    \param[in] ticks: New quantum (ticks), 0 disables time-slicing for the task.
    \return    Previous quantum (pass it back to restore).
    \note      Equivalent to stk::SetTimeSlice(TId, Timeout). Requires KERNEL_TIMESLICE, asserts otherwise.
*/
stk_timeout_t stk_set_time_slice(stk_tid_t tid, stk_timeout_t ticks);

/*! \brief     Change the time-slice quantum of the calling task at run-time and reload its slice.
    \param[in] ticks: New quantum (ticks), see stk_set_time_slice().
    \return    Previous quantum.
    \warning   ISR-unsafe (resolves the calling task via stk_tid()).
*/
stk_timeout_t stk_set_time_slice_self(stk_timeout_t ticks);

/*! \brief     Disable task switching (equivalent of CMSIS-RTOS2 osKernelLock). Ticks, timeouts and ISRs keep running.
    \return    Previous lock state (STK_LOCK_WAS_UNLOCKED / STK_LOCK_WAS_LOCKED), or STK_LOCK_FAIL / STK_LOCK_FAIL_ISR.
    \note      Not nested: pass the result to stk_restore_scheduler_lock() to emulate nesting.
    \note      Task context only. Not available in KERNEL_HRT mode (STK_LOCK_FAIL).
    \warning   The lock holder must keep the CPU: no stk_sleep(), stk_sleep_until(), stk_yield(), blocking waits
               on synchronization objects or self-suspension while locked (asserts in debug builds). Only
               non-blocking use of synchronization primitives is valid (STK_NO_WAIT / try* variants).
               See stk::IKernelService::LockScheduler for the full list of restrictions.
    \see       stk_unlock_scheduler, stk_restore_scheduler_lock
*/
stk_lock_result_t stk_lock_scheduler(void);

/*! \brief     Enable task switching (equivalent of CMSIS-RTOS2 osKernelUnlock).
    \return    Previous lock state (STK_LOCK_WAS_UNLOCKED / STK_LOCK_WAS_LOCKED), or STK_LOCK_FAIL / STK_LOCK_FAIL_ISR.
    \note      A ready task is switched in on the next tick (not immediately).
    \note      Task context only. Not available in KERNEL_HRT mode (STK_LOCK_FAIL).
    \see       stk_lock_scheduler, stk_restore_scheduler_lock
*/
stk_lock_result_t stk_unlock_scheduler(void);

/*! \brief     Set the scheduler lock state (equivalent of CMSIS-RTOS2 osKernelRestoreLock).
    \param[in] locked: True to lock, False to unlock.
    \return    New lock state (STK_LOCK_WAS_LOCKED if now locked, STK_LOCK_WAS_UNLOCKED if now unlocked),
               or STK_LOCK_FAIL / STK_LOCK_FAIL_ISR.
    \note      Unlike stk_lock_scheduler() and stk_unlock_scheduler() it reports the NEW state.
    \note      Use with the value returned by stk_lock_scheduler() to emulate nesting:
               \code
               const stk_lock_result_t prev = stk_lock_scheduler();
               // ... touch shared state without being preempted ...
               stk_restore_scheduler_lock(prev == STK_LOCK_WAS_LOCKED);
               \endcode
    \note      Task context only. Not available in KERNEL_HRT mode (STK_LOCK_FAIL).
    \see       stk_lock_scheduler, stk_unlock_scheduler
*/
stk_lock_result_t stk_restore_scheduler_lock(bool locked);

// =============================================================================
// Dynamic cleanup
// =============================================================================

/*! \brief     Destroy dynamic kernel instance (only when not running).
    \param[in] k: Kernel handle.
    \note      Kernel must not be running (all tasks must have exited or been removed).
               Only valid for kernels created with dynamic factory functions.
*/
void stk_kernel_destroy(stk_kernel_t *k);

/*! \brief     Destroy dynamically created task object.
    \param[in] tsk: Task handle.
    \note      Only valid for tasks created with dynamic creation functions.
               Task must no longer be scheduled (must have exited or been removed).
*/
void stk_task_destroy(stk_task_t *tsk);

// =============================================================================
// Thread-Local Storage (TLS)
// =============================================================================

/*! \brief     Get thread-local pointer (platform-specific slot).
    \return    Pointer previously stored with stk_tls_set() (NULL if never set).

    Usage example:
    \code
    typedef struct {
        int task_counter;
        void *user_context;
    } my_task_local_t;

    // In task code:
    static my_task_local_t my_data = { .task_counter = 0 };
    STK_TLS_SET(&my_data);

    // Later in the same task:
    my_task_local_t *tls = STK_TLS_GET(my_task_local_t);
    tls->task_counter++;
    \endcode
*/
void *stk_tls_get(void);

/*! \brief     Set thread-local pointer.
    \param[in] ptr: Pointer value to store for the current task/thread.
*/
void stk_tls_set(void *ptr);

/*! \brief     Typed helper for getting TLS value.
    \note      Expands to ((type *)stk_tls_get())
*/
#define STK_TLS_GET_T(type) ((type *)stk_tls_get())

/*! \brief     Typed helper for setting TLS value.
    \note      Expands to stk_tls_set((void *)(ptr))
*/
#define STK_TLS_SET_T(ptr) stk_tls_set((void *)(ptr))

// =============================================================================
// Synchronization Primitives
// =============================================================================

// ----- Critical Section ------------------------------------------------------

/*! \brief     Session of Critical Section.
    \details   Opaque token returned by stk_critical_section_enter_ex() that carries the state which
               must be restored by the matching stk_critical_section_exit_ex() (e.g. the previous
               interrupt masking level, such as BASEPRI on ARM Cortex-M, and the privilege-level
               handling path that was selected on entry).
    \note      Do not modify or interpret the value, pass it unchanged to stk_critical_section_exit_ex().
*/
typedef uint8_t stk_cs_session_t;

/*! \brief     Default session value for stk_critical_section_enter_ex()/stk_critical_section_exit_ex(),
               letting the call auto-detect the calling context's privilege level.
*/
#define STK_DEFAULT_CS_SESSION (0U)

/*! \brief     Enter global critical section - disable context switches on current core.
    \details   Preferred API for entering a critical section. It works from both Privileged and User
               thread contexts: the returned session preserves the state of the entry, so that the
               matching stk_critical_section_exit_ex() can restore it correctly regardless of the
               privilege level the caller is running at.
    \note      Supports nesting (number of enter calls must match number of exit calls). Every call
               must be paired with stk_critical_section_exit_ex() using the session returned by that
               very call, and nested sections must be left in reverse (LIFO) order.
    \note      Keep the section as short as possible: context switches on the current core are
               disabled until the matching exit.
    \param[in] ses: STK_DEFAULT_CS_SESSION to auto-detect the calling context's privilege level,
               or an explicit session value to force a specific handling path.
    \return    Session value that must be supplied to the matching stk_critical_section_exit_ex().
    \see       stk_critical_section_exit_ex
*/
stk_cs_session_t stk_critical_section_enter_ex(stk_cs_session_t ses /*= STK_DEFAULT_CS_SESSION*/);

/*! \brief     Leave global critical section - re-enable context switches.
    \details   Restores the state captured by the matching stk_critical_section_enter_ex().
    \note      Must be called exactly once for each previous stk_critical_section_enter_ex(), with
               the session value returned by that call.
    \param[in] ses: Session value returned by the matching stk_critical_section_enter_ex() call.
    \see       stk_critical_section_enter_ex
*/
void stk_critical_section_exit_ex(stk_cs_session_t ses /*= STK_DEFAULT_CS_SESSION*/);

/*! \brief     Enter global critical section - disable context switches on current core.
    \warning   Can be used from a Privileged thread ONLY.
               When called from a User thread the section cannot be left properly: the matching
               stk_critical_section_exit() has no session to restore, and in User privilege it is not
               permitted to clear the interrupt masking (e.g. BASEPRI on ARM Cortex-M) that was set on
               entry. Use stk_critical_section_enter_ex() / stk_critical_section_exit_ex() in code that
               may run in a User thread (e.g. shared library or middleware code).
    \note      Misuse is caught by STK_ASSERT(IsPrivilegedContext()) when assertions are enabled; with
               assertions disabled the call is not checked and the behavior is undefined.
    \note      Supports nesting (number of enter calls must match number of exit calls).
    \see       stk_critical_section_enter_ex
*/
void stk_critical_section_enter();

/*! \brief     Leave global critical section - re-enable context switches.
    \warning   Can be used from a Privileged thread ONLY,
               see the warning of stk_critical_section_enter(). Use stk_critical_section_exit_ex()
               in code that may run in a User thread.
    \note      Must be called once for each previous stk_critical_section_enter().
    \see       stk_critical_section_exit_ex
*/
void stk_critical_section_exit();

// ----- Mutex -----------------------------------------------------------------

/*! \brief     A memory size (multiples of stk_word_t) required for Mutex instance.
    \note      The size of every synchronization object includes the wait order field of
               stk::SyncObjectBase. ConstructIn() verifies at compile time that a container is large enough.
*/
#define STK_MUTEX_IMPL_SIZE (11U + (STK_SYNC_DEBUG_NAMES ? 1U : 0U))

/*! \brief     Opaque memory container for a Mutex instance.
*/
typedef struct stk_mutex_mem_t {
    stk_word_t data[STK_MUTEX_IMPL_SIZE] __stk_c_aligned;
} stk_mutex_mem_t;

/*! \brief     Opaque handle to a Mutex instance.
*/
typedef struct stk_mutex_t stk_mutex_t;

/*! \brief     Create a Mutex (using provided memory).
    \param[in] membuf: Pointer to static memory container.
    \return    Mutex handle.
*/
stk_mutex_t *stk_mutex_create(stk_mutex_mem_t *const membuf);

/*! \brief     Create a Mutex with an explicit wait order (using provided memory).
    \details   Identical to stk_mutex_create(), except the policy used to select which blocked task receives
               ownership on unlock is given by \a order.
    \param[in] membuf: Pointer to static memory container.
    \param[in] order: Wait order, STK_WAIT_ORDER_FIFO (arrival order) or STK_WAIT_ORDER_PRIORITY (highest task
               weight first, arrival order among equals). stk_mutex_create() uses STK_SYNC_WAIT_ORDER_DEFAULT
               (STK_WAIT_ORDER_AUTO unless overridden). Can be changed later with stk_mutex_set_wait_order().
    \return    Mutex handle.
    \see       stk_mutex_create, stk_wait_order_t
*/
stk_mutex_t *stk_mutex_create_ex(stk_mutex_mem_t *const membuf, stk_wait_order_t order);

/*! \brief     Destroy a Mutex.
    \param[in] mtx: Mutex handle.
    \note      Tasks still waiting on it are released with \c STK_WAIT_RESULT_DELETED (see \c stk_wait_result_t).
*/
void stk_mutex_destroy(stk_mutex_t *mtx);

/*! \brief     Lock the mutex. Blocks until available.
    \param[in] mtx: Mutex handle.
*/
void stk_mutex_lock(stk_mutex_t *mtx);

/*! \brief     Try locking the mutex. Does not block if already locked.
    \param[in] mtx: Mutex handle.
    \return    True if locked successfully, False on timeout.
*/
bool stk_mutex_trylock(stk_mutex_t *mtx);

/*! \brief     Unlock the mutex.
    \param[in] mtx: Mutex handle.
    \note      Ownership is passed directly to the next waiter selected by the wait order (see \c stk::EWaitOrder):
               with the default order that is the highest-priority waiter if the kernel strategy is priority-based
               (e.g. Fixed-Priority, the default of core 0) and the longest-waiting one (FIFO) otherwise.
*/
void stk_mutex_unlock(stk_mutex_t *mtx);

/*! \brief     Get the owner of the mutex.
    \param[in] mtx: Mutex handle.
    \return    Task id of the owner, or 0 (no task) if the mutex is free.
    \note      ISR-safe.
*/
stk_tid_t stk_mutex_get_owner(const stk_mutex_t *mtx);

/*! \brief     Check whether the mutex is currently locked.
    \param[in] mtx: Mutex handle.
    \return    True if the mutex is owned by a task.
    \note      Snapshot only, may be stale immediately for a non-owner. ISR-safe.
*/
bool stk_mutex_is_locked(const stk_mutex_t *mtx);

/*! \brief     Get the current recursion depth of the mutex.
    \param[in] mtx: Mutex handle.
    \return    0 if the mutex is free, otherwise the number of nested lock calls made by the owner.
    \note      Reads the counter without a critical section: stable only for the owner, a snapshot that may
               be stale immediately for any other caller. ISR-safe.
*/
uint16_t stk_mutex_get_recursion_count(const stk_mutex_t *mtx);

/*! \brief     Try to lock the mutex with a timeout.
    \param[in] mtx: Mutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    True if locked successfully, False on timeout.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
*/
bool stk_mutex_timed_lock(stk_mutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Try to lock the mutex with a timeout, preserving the full outcome.
    \details   Identical to \c stk_mutex_timed_lock(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool.
    \param[in] mtx: Mutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      \c STK_WAIT_RESULT_SIGNAL means "lock acquired" (including the immediate and
               recursive paths). A busy mutex with \c STK_NO_WAIT is reported as \c STK_WAIT_RESULT_TIMEOUT.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_mutex_timed_lock_ex(stk_mutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Change the policy used by the Mutex to select which blocked task is served next.
    \param[in] mtx: Mutex handle.
    \param[in] order: Wait order, see \a stk_wait_order_t. Default is STK_WAIT_ORDER_AUTO.
    \note      Safe at any time: the wait list is never pre-sorted, the policy is applied at wake time.
    \see       stk_get_default_wait_order
*/
void stk_mutex_set_wait_order(stk_mutex_t *mtx, stk_wait_order_t order);

/*! \brief     Get the wait order configured for the Mutex.
    \param[in] mtx: Mutex handle.
    \return    Wait order as configured, which may be STK_WAIT_ORDER_AUTO (resolved when a waiter is selected).
*/
stk_wait_order_t stk_mutex_get_wait_order(const stk_mutex_t *mtx);

/*! \brief     Get id of the task which is served next, i.e. the one that would be woken (see stk_mutex_get_wait_order()).
    \param[in] mtx: Mutex handle.
    \return    Task id of the next waiter, or 0 (no task) if nobody is waiting.
    \note      Read-only introspection. The call runs inside a critical section, but the result is a
               snapshot and may be stale by the time the caller acts on it.
    \warning   Requires a running kernel if the wait order is STK_WAIT_ORDER_AUTO and more than one task is waiting.
*/
stk_tid_t stk_mutex_get_next_waiter(const stk_mutex_t *mtx);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::Mutex object wrapped by a \c stk_mutex_t handle.
    \param[in] mtx: Mutex handle obtained via \c stk_mutex_create().
    \return    Pointer to the wrapped \c stk::sync::Mutex instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::Mutex *stk_mutex_get_instance(stk_mutex_t *mtx);
#endif // __cplusplus

// ----- FastMutex -------------------------------------------------------------

/*! \brief     A memory size (multiples of stk_word_t) required for FastMutex instance.
*/
#define STK_FASTMUTEX_IMPL_SIZE (11U + (STK_SYNC_DEBUG_NAMES ? 1U : 0U))

/*! \brief     Opaque memory container for a FastMutex instance.
*/
typedef struct stk_fastmutex_mem_t {
    stk_word_t data[STK_FASTMUTEX_IMPL_SIZE] __stk_c_aligned;
} stk_fastmutex_mem_t;

/*! \brief     Opaque handle to a FastMutex instance.
    \note      Non-recursive (binary) mutex: a task that already owns it must not lock it again.
               Doing so is an unrecoverable contract violation: the kernel panics with
               KERNEL_PANIC_SYNC_DEADLOCK in all build configurations. Use stk_mutex_t if
               recursive locking is needed.
*/
typedef struct stk_fastmutex_t stk_fastmutex_t;

/*! \brief     Create a FastMutex (using provided memory).
    \param[in] membuf: Pointer to static memory container.
    \return    FastMutex handle.
*/
stk_fastmutex_t *stk_fastmutex_create(stk_fastmutex_mem_t *const membuf);

/*! \brief     Create a FastMutex with an explicit wait order (using provided memory).
    \details   Identical to stk_fastmutex_create(), except the policy used to select which blocked task receives
               ownership on unlock is given by \a order.
    \param[in] membuf: Pointer to static memory container.
    \param[in] order: Wait order, STK_WAIT_ORDER_FIFO (arrival order) or STK_WAIT_ORDER_PRIORITY (highest task
               weight first, arrival order among equals). stk_fastmutex_create() uses STK_SYNC_WAIT_ORDER_DEFAULT
               (STK_WAIT_ORDER_AUTO unless overridden). Can be changed later with stk_fastmutex_set_wait_order().
    \return    FastMutex handle.
    \see       stk_fastmutex_create, stk_wait_order_t
*/
stk_fastmutex_t *stk_fastmutex_create_ex(stk_fastmutex_mem_t *const membuf, stk_wait_order_t order);

/*! \brief     Destroy a FastMutex.
    \param[in] mtx: FastMutex handle.
    \note      Tasks still waiting on it are released with \c STK_WAIT_RESULT_DELETED (see \c stk_wait_result_t).
*/
void stk_fastmutex_destroy(stk_fastmutex_t *mtx);

/*! \brief     Lock the mutex. Blocks until available.
    \param[in] mtx: FastMutex handle.
    \warning   Must not be called by the task that already owns the mutex (kernel panic KERNEL_PANIC_SYNC_DEADLOCK).
*/
void stk_fastmutex_lock(stk_fastmutex_t *mtx);

/*! \brief     Try locking the mutex. Does not block if already locked.
    \param[in] mtx: FastMutex handle.
    \return    True if locked successfully, False if locked by another task.
    \warning   Panics (KERNEL_PANIC_SYNC_DEADLOCK) if the caller already owns the mutex.
*/
bool stk_fastmutex_trylock(stk_fastmutex_t *mtx);

/*! \brief     Unlock the mutex.
    \param[in] mtx: FastMutex handle.
    \note      Must be called by the owner. Ownership is passed directly to the next waiter selected by the wait order (see \c stk::EWaitOrder):
               the highest-priority waiter with a priority-based kernel strategy, the longest-waiting one (FIFO) otherwise.
*/
void stk_fastmutex_unlock(stk_fastmutex_t *mtx);

/*! \brief     Get the owner of the FastMutex.
    \param[in] mtx: FastMutex handle.
    \return    Task id of the owner, or 0 (no task) if the mutex is free.
    \note      ISR-safe.
*/
stk_tid_t stk_fastmutex_get_owner(const stk_fastmutex_t *mtx);

/*! \brief     Check whether the FastMutex is currently locked.
    \param[in] mtx: FastMutex handle.
    \return    True if the mutex is owned by a task.
    \note      Snapshot only, may be stale immediately for a non-owner. ISR-safe.
*/
bool stk_fastmutex_is_locked(const stk_fastmutex_t *mtx);

/*! \brief     Try to lock the mutex with a timeout.
    \param[in] mtx: FastMutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    True if locked successfully, False on timeout.
    \warning   Panics (KERNEL_PANIC_SYNC_DEADLOCK) if the caller already owns the mutex.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
*/
bool stk_fastmutex_timed_lock(stk_fastmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Try to lock the FastMutex with a timeout, preserving the full outcome.
    \details   Identical to \c stk_fastmutex_timed_lock(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool.
    \param[in] mtx: FastMutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      \c STK_WAIT_RESULT_SIGNAL means "lock acquired". A busy mutex with \c STK_NO_WAIT
               is reported as \c STK_WAIT_RESULT_TIMEOUT.
    \warning   Panics (KERNEL_PANIC_SYNC_DEADLOCK) if the caller already owns the mutex.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_fastmutex_timed_lock_ex(stk_fastmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Change the policy used by the FastMutex to select which blocked task is served next.
    \param[in] mtx: FastMutex handle.
    \param[in] order: Wait order, see \a stk_wait_order_t. Default is STK_WAIT_ORDER_AUTO.
    \note      Safe at any time: the wait list is never pre-sorted, the policy is applied at wake time.
    \see       stk_get_default_wait_order
*/
void stk_fastmutex_set_wait_order(stk_fastmutex_t *mtx, stk_wait_order_t order);

/*! \brief     Get the wait order configured for the FastMutex.
    \param[in] mtx: FastMutex handle.
    \return    Wait order as configured, which may be STK_WAIT_ORDER_AUTO (resolved when a waiter is selected).
*/
stk_wait_order_t stk_fastmutex_get_wait_order(const stk_fastmutex_t *mtx);

/*! \brief     Get id of the task which is served next, i.e. the one that would be woken (see stk_fastmutex_get_wait_order()).
    \param[in] mtx: FastMutex handle.
    \return    Task id of the next waiter, or 0 (no task) if nobody is waiting.
    \note      Read-only introspection. The call runs inside a critical section, but the result is a
               snapshot and may be stale by the time the caller acts on it.
    \warning   Requires a running kernel if the wait order is STK_WAIT_ORDER_AUTO and more than one task is waiting.
*/
stk_tid_t stk_fastmutex_get_next_waiter(const stk_fastmutex_t *mtx);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::FastMutex object wrapped by a \c stk_fastmutex_t handle.
    \param[in] mtx: FastMutex handle obtained via \c stk_fastmutex_create().
    \return    Pointer to the wrapped \c stk::sync::FastMutex instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::FastMutex *stk_fastmutex_get_instance(stk_fastmutex_t *mtx);
#endif // __cplusplus

// ----- UnfairMutex -----------------------------------------------------------------

/*! \brief     A memory size (multiples of stk_word_t) required for UnfairMutex instance.
    \note      The size of every synchronization object includes the wait order field of
               stk::SyncObjectBase. ConstructIn() verifies at compile time that a container is large enough.
*/
#define STK_UNFAIRMUTEX_IMPL_SIZE (11U + (STK_SYNC_DEBUG_NAMES ? 1U : 0U))

/*! \brief     Opaque memory container for an UnfairMutex instance.
*/
typedef struct stk_unfairmutex_mem_t {
    stk_word_t data[STK_UNFAIRMUTEX_IMPL_SIZE] __stk_c_aligned;
} stk_unfairmutex_mem_t;

/*! \brief     Opaque handle to an UnfairMutex instance.
*/
typedef struct stk_unfairmutex_t stk_unfairmutex_t;

/*! \brief     Create an UnfairMutex (using provided memory).
    \param[in] membuf: Pointer to static memory container.
    \return    UnfairMutex handle.
*/
stk_unfairmutex_t *stk_unfairmutex_create(stk_unfairmutex_mem_t *const membuf);

/*! \brief     Create an UnfairMutex with an explicit wait order (using provided memory).
    \details   Identical to stk_unfairmutex_create(), except the policy used to select which blocked task is woken on unlock
               (it only competes for the lock, see stk_unfairmutex_unlock()) is given by \a order.
    \param[in] membuf: Pointer to static memory container.
    \param[in] order: Wait order, STK_WAIT_ORDER_FIFO (arrival order) or STK_WAIT_ORDER_PRIORITY (highest task
               weight first, arrival order among equals). stk_unfairmutex_create() uses STK_SYNC_WAIT_ORDER_DEFAULT
               (STK_WAIT_ORDER_AUTO unless overridden). Can be changed later with stk_unfairmutex_set_wait_order().
    \return    UnfairMutex handle.
    \see       stk_unfairmutex_create, stk_wait_order_t
*/
stk_unfairmutex_t *stk_unfairmutex_create_ex(stk_unfairmutex_mem_t *const membuf, stk_wait_order_t order);

/*! \brief     Destroy an UnfairMutex.
    \param[in] mtx: UnfairMutex handle.
    \note      Tasks still waiting on it are released with \c STK_WAIT_RESULT_DELETED (see \c stk_wait_result_t).
*/
void stk_unfairmutex_destroy(stk_unfairmutex_t *mtx);

/*! \brief     Lock the mutex. Blocks until available.
    \param[in] mtx: UnfairMutex handle.
*/
void stk_unfairmutex_lock(stk_unfairmutex_t *mtx);

/*! \brief     Try locking the mutex. Does not block if already locked.
    \param[in] mtx: UnfairMutex handle.
    \return    True if locked successfully, False on timeout.
*/
bool stk_unfairmutex_trylock(stk_unfairmutex_t *mtx);

/*! \brief     Unlock the mutex.
    \param[in] mtx: UnfairMutex handle.
    \note      Release semantic: on the final release the lock is freed first, then one waiter selected by the wait
               order (see \c stk::EWaitOrder) is woken to compete for it. The woken task does not become the owner,
               the unlocker or any other running task may take the lock before it runs (no direct hand-off, no lock
               convoy). A waiter which lost the race blocks again and the remaining timeout is honored.
*/
void stk_unfairmutex_unlock(stk_unfairmutex_t *mtx);

/*! \brief     Get the owner of the mutex.
    \param[in] mtx: UnfairMutex handle.
    \return    Task id of the owner, or 0 (no task) if the mutex is free.
    \note      ISR-safe.
*/
stk_tid_t stk_unfairmutex_get_owner(const stk_unfairmutex_t *mtx);

/*! \brief     Check whether the mutex is currently locked.
    \param[in] mtx: UnfairMutex handle.
    \return    True if the mutex is owned by a task.
    \note      Snapshot only, may be stale immediately for a non-owner. ISR-safe.
*/
bool stk_unfairmutex_is_locked(const stk_unfairmutex_t *mtx);

/*! \brief     Get the current recursion depth of the mutex.
    \param[in] mtx: UnfairMutex handle.
    \return    0 if the mutex is free, otherwise the number of nested lock calls made by the owner.
    \note      Reads the counter without a critical section: stable only for the owner, a snapshot that may
               be stale immediately for any other caller. ISR-safe.
*/
uint16_t stk_unfairmutex_get_recursion_count(const stk_unfairmutex_t *mtx);

/*! \brief     Try to lock the mutex with a timeout.
    \param[in] mtx: UnfairMutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    True if locked successfully, False on timeout.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
*/
bool stk_unfairmutex_timed_lock(stk_unfairmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Try to lock the mutex with a timeout, preserving the full outcome.
    \details   Identical to \c stk_unfairmutex_timed_lock(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool.
    \param[in] mtx: UnfairMutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      \c STK_WAIT_RESULT_SIGNAL means "lock acquired" (including the immediate and
               recursive paths). A busy mutex with \c STK_NO_WAIT is reported as \c STK_WAIT_RESULT_TIMEOUT.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \note      The timeout is an absolute deadline: if the woken waiter loses the race for the lock, it waits again
               for what is left of the timeout.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_unfairmutex_timed_lock_ex(stk_unfairmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Change the policy used by the UnfairMutex to select which blocked task is served next.
    \param[in] mtx: UnfairMutex handle.
    \param[in] order: Wait order, see \a stk_wait_order_t. Default is STK_WAIT_ORDER_AUTO.
    \note      Safe at any time: the wait list is never pre-sorted, the policy is applied at wake time.
    \see       stk_get_default_wait_order
*/
void stk_unfairmutex_set_wait_order(stk_unfairmutex_t *mtx, stk_wait_order_t order);

/*! \brief     Get the wait order configured for the UnfairMutex.
    \param[in] mtx: UnfairMutex handle.
    \return    Wait order as configured, which may be STK_WAIT_ORDER_AUTO (resolved when a waiter is selected).
*/
stk_wait_order_t stk_unfairmutex_get_wait_order(const stk_unfairmutex_t *mtx);

/*! \brief     Get id of the task which is served next, i.e. the one that would be woken (see stk_unfairmutex_get_wait_order()).
    \param[in] mtx: UnfairMutex handle.
    \return    Task id of the next waiter, or 0 (no task) if nobody is waiting.
    \note      Read-only introspection. The call runs inside a critical section, but the result is a
               snapshot and may be stale by the time the caller acts on it.
    \warning   Requires a running kernel if the wait order is STK_WAIT_ORDER_AUTO and more than one task is waiting.
*/
stk_tid_t stk_unfairmutex_get_next_waiter(const stk_unfairmutex_t *mtx);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::UnfairMutex object wrapped by a \c stk_unfairmutex_t handle.
    \param[in] mtx: UnfairMutex handle obtained via \c stk_unfairmutex_create().
    \return    Pointer to the wrapped \c stk::sync::UnfairMutex instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::UnfairMutex *stk_unfairmutex_get_instance(stk_unfairmutex_t *mtx);
#endif // __cplusplus

// ----- UnfairFastMutex -------------------------------------------------------------

/*! \brief     A memory size (multiples of stk_word_t) required for UnfairFastMutex instance.
*/
#define STK_UNFAIRFASTMUTEX_IMPL_SIZE (11U + (STK_SYNC_DEBUG_NAMES ? 1U : 0U))

/*! \brief     Opaque memory container for an UnfairFastMutex instance.
*/
typedef struct stk_unfairfastmutex_mem_t {
    stk_word_t data[STK_UNFAIRFASTMUTEX_IMPL_SIZE] __stk_c_aligned;
} stk_unfairfastmutex_mem_t;

/*! \brief     Opaque handle to an UnfairFastMutex instance.
    \note      Non-recursive (binary) mutex: a task that already owns it must not lock it again.
               Doing so is an unrecoverable contract violation: the kernel panics with
               KERNEL_PANIC_SYNC_DEADLOCK in all build configurations. Use stk_mutex_t if
               recursive locking is needed.
*/
typedef struct stk_unfairfastmutex_t stk_unfairfastmutex_t;

/*! \brief     Create an UnfairFastMutex (using provided memory).
    \param[in] membuf: Pointer to static memory container.
    \return    UnfairFastMutex handle.
*/
stk_unfairfastmutex_t *stk_unfairfastmutex_create(stk_unfairfastmutex_mem_t *const membuf);

/*! \brief     Create an UnfairFastMutex with an explicit wait order (using provided memory).
    \details   Identical to stk_unfairfastmutex_create(), except the policy used to select which blocked task is woken on unlock
               (it only competes for the lock, see stk_unfairfastmutex_unlock()) is given by \a order.
    \param[in] membuf: Pointer to static memory container.
    \param[in] order: Wait order, STK_WAIT_ORDER_FIFO (arrival order) or STK_WAIT_ORDER_PRIORITY (highest task
               weight first, arrival order among equals). stk_unfairfastmutex_create() uses STK_SYNC_WAIT_ORDER_DEFAULT
               (STK_WAIT_ORDER_AUTO unless overridden). Can be changed later with stk_unfairfastmutex_set_wait_order().
    \return    UnfairFastMutex handle.
    \see       stk_unfairfastmutex_create, stk_wait_order_t
*/
stk_unfairfastmutex_t *stk_unfairfastmutex_create_ex(stk_unfairfastmutex_mem_t *const membuf, stk_wait_order_t order);

/*! \brief     Destroy an UnfairFastMutex.
    \param[in] mtx: UnfairFastMutex handle.
    \note      Tasks still waiting on it are released with \c STK_WAIT_RESULT_DELETED (see \c stk_wait_result_t).
*/
void stk_unfairfastmutex_destroy(stk_unfairfastmutex_t *mtx);

/*! \brief     Lock the mutex. Blocks until available.
    \param[in] mtx: UnfairFastMutex handle.
    \warning   Must not be called by the task that already owns the mutex (kernel panic KERNEL_PANIC_SYNC_DEADLOCK).
*/
void stk_unfairfastmutex_lock(stk_unfairfastmutex_t *mtx);

/*! \brief     Try locking the mutex. Does not block if already locked.
    \param[in] mtx: UnfairFastMutex handle.
    \return    True if locked successfully, False if locked by another task.
    \warning   Panics (KERNEL_PANIC_SYNC_DEADLOCK) if the caller already owns the mutex.
*/
bool stk_unfairfastmutex_trylock(stk_unfairfastmutex_t *mtx);

/*! \brief     Unlock the mutex.
    \param[in] mtx: UnfairFastMutex handle.
    \note      Must be called by the owner. Release semantic: the lock is freed first, then one waiter selected by the
               wait order (see \c stk::EWaitOrder) is woken to compete for it. The woken task does not become the
               owner, the unlocker or any other running task may take the lock before it runs (no direct hand-off,
               no lock convoy). A waiter which lost the race blocks again and the remaining timeout is honored.
*/
void stk_unfairfastmutex_unlock(stk_unfairfastmutex_t *mtx);

/*! \brief     Get the owner of the UnfairFastMutex.
    \param[in] mtx: UnfairFastMutex handle.
    \return    Task id of the owner, or 0 (no task) if the mutex is free.
    \note      ISR-safe.
*/
stk_tid_t stk_unfairfastmutex_get_owner(const stk_unfairfastmutex_t *mtx);

/*! \brief     Check whether the UnfairFastMutex is currently locked.
    \param[in] mtx: UnfairFastMutex handle.
    \return    True if the mutex is owned by a task.
    \note      Snapshot only, may be stale immediately for a non-owner. ISR-safe.
*/
bool stk_unfairfastmutex_is_locked(const stk_unfairfastmutex_t *mtx);

/*! \brief     Try to lock the mutex with a timeout.
    \param[in] mtx: UnfairFastMutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    True if locked successfully, False on timeout.
    \warning   Panics (KERNEL_PANIC_SYNC_DEADLOCK) if the caller already owns the mutex.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
*/
bool stk_unfairfastmutex_timed_lock(stk_unfairfastmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Try to lock the UnfairFastMutex with a timeout, preserving the full outcome.
    \details   Identical to \c stk_unfairfastmutex_timed_lock(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool.
    \param[in] mtx: UnfairFastMutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      \c STK_WAIT_RESULT_SIGNAL means "lock acquired". A busy mutex with \c STK_NO_WAIT
               is reported as \c STK_WAIT_RESULT_TIMEOUT.
    \warning   Panics (KERNEL_PANIC_SYNC_DEADLOCK) if the caller already owns the mutex.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \note      The timeout is an absolute deadline: if the woken waiter loses the race for the lock, it waits again
               for what is left of the timeout.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_unfairfastmutex_timed_lock_ex(stk_unfairfastmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Change the policy used by the UnfairFastMutex to select which blocked task is served next.
    \param[in] mtx: UnfairFastMutex handle.
    \param[in] order: Wait order, see \a stk_wait_order_t. Default is STK_WAIT_ORDER_AUTO.
    \note      Safe at any time: the wait list is never pre-sorted, the policy is applied at wake time.
    \see       stk_get_default_wait_order
*/
void stk_unfairfastmutex_set_wait_order(stk_unfairfastmutex_t *mtx, stk_wait_order_t order);

/*! \brief     Get the wait order configured for the UnfairFastMutex.
    \param[in] mtx: UnfairFastMutex handle.
    \return    Wait order as configured, which may be STK_WAIT_ORDER_AUTO (resolved when a waiter is selected).
*/
stk_wait_order_t stk_unfairfastmutex_get_wait_order(const stk_unfairfastmutex_t *mtx);

/*! \brief     Get id of the task which is served next, i.e. the one that would be woken (see stk_unfairfastmutex_get_wait_order()).
    \param[in] mtx: UnfairFastMutex handle.
    \return    Task id of the next waiter, or 0 (no task) if nobody is waiting.
    \note      Read-only introspection. The call runs inside a critical section, but the result is a
               snapshot and may be stale by the time the caller acts on it.
    \warning   Requires a running kernel if the wait order is STK_WAIT_ORDER_AUTO and more than one task is waiting.
*/
stk_tid_t stk_unfairfastmutex_get_next_waiter(const stk_unfairfastmutex_t *mtx);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::UnfairFastMutex object wrapped by a \c stk_unfairfastmutex_t handle.
    \param[in] mtx: UnfairFastMutex handle obtained via \c stk_unfairfastmutex_create().
    \return    Pointer to the wrapped \c stk::sync::UnfairFastMutex instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::UnfairFastMutex *stk_unfairfastmutex_get_instance(stk_unfairfastmutex_t *mtx);
#endif // __cplusplus

// ----- SpinLock --------------------------------------------------------------

/*! \brief     A memory size (multiples of stk_word_t) required for SpinLock instance.
*/
#define STK_SPINLOCK_IMPL_SIZE (6)

/*! \struct    stk_spinlock_mem_t
    \brief     Opaque memory container for SpinLock object.
*/
typedef struct {
    stk_word_t data[STK_SPINLOCK_IMPL_SIZE] __stk_c_aligned;
} stk_spinlock_mem_t;

/*! \brief     Opaque handle to a SpinLock instance.
*/
typedef struct stk_spinlock_t stk_spinlock_t;

/*! \brief     Create a recursive SpinLock.
    \param[in] membuf: Pointer to static memory container.
    \return    SpinLock handle.
*/
stk_spinlock_t *stk_spinlock_create(stk_spinlock_mem_t *const membuf);

/*! \brief     Destroy the SpinLock.
*/
void stk_spinlock_destroy(stk_spinlock_t *slock);

/*! \brief     Acquire the SpinLock (recursive).
*/
void stk_spinlock_lock(stk_spinlock_t *slock);

/*! \brief     Attempt to acquire the SpinLock immediately.
    \return    True if locked successfully, False otherwise.
*/
bool stk_spinlock_trylock(stk_spinlock_t *slock);

/*! \brief     Release the SpinLock.
*/
void stk_spinlock_unlock(stk_spinlock_t *slock);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::SpinLock object wrapped by a \c stk_spinlock_t handle.
    \param[in] slock: SpinLock handle obtained via \c stk_spinlock_create().
    \return    Pointer to the wrapped \c stk::sync::SpinLock instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::SpinLock *stk_spinlock_get_instance(stk_spinlock_t *slock);
#endif // __cplusplus

// ----- Condition Variable ----------------------------------------------------

/*! \brief     A memory size (multiples of stk_word_t) required for ConditionVariable instance.
*/
#define STK_CV_IMPL_SIZE (8U + (STK_SYNC_DEBUG_NAMES ? 1U : 0U))

/*! \brief     Opaque memory container for a ConditionVariable instance.
*/
typedef struct stk_cv_mem_t {
    stk_word_t data[STK_CV_IMPL_SIZE] __stk_c_aligned;
} stk_cv_mem_t;

/*! \brief     Opaque handle to a Condition Variable instance.
*/
typedef struct stk_cv_t stk_cv_t;

/*! \brief     Create a Condition Variable (using provided memory).
    \param[in] membuf:      Pointer to static memory container.
    \return    CV handle.
*/
stk_cv_t *stk_cv_create(stk_cv_mem_t *const membuf);

/*! \brief     Create a Condition Variable with an explicit wait order (using provided memory).
    \details   Identical to stk_cv_create(), except the policy used to select which waiting task is woken by
               stk_cv_notify_one() is given by \a order.
    \param[in] membuf: Pointer to static memory container.
    \param[in] order: Wait order, STK_WAIT_ORDER_FIFO (arrival order) or STK_WAIT_ORDER_PRIORITY (highest task
               weight first, arrival order among equals). stk_cv_create() uses STK_SYNC_WAIT_ORDER_DEFAULT
               (STK_WAIT_ORDER_AUTO unless overridden). Can be changed later with stk_cv_set_wait_order().
    \return    CV handle.
    \note      stk_cv_notify_all() wakes all waiters, so the order has no effect on it.
    \see       stk_cv_create, stk_wait_order_t
*/
stk_cv_t *stk_cv_create_ex(stk_cv_mem_t *const membuf, stk_wait_order_t order);

/*! \brief     Destroy a Condition Variable.
    \param[in] cv: CV handle.
*/
void stk_cv_destroy(stk_cv_t *cv);

/*! \brief     Wait for a signal on the condition variable.
    \details   Atomically releases the mutex and suspends the task.
               The mutex is re-acquired before returning.
    \param[in] cv: CV handle.
    \param[in] mtx: Locked mutex handle protecting the state.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    True if signaled, False if the wait did not end in a signal (timeout or
               an externally cancelled wait).
    \note      Collapses the distinction between timeout and cancellation. Use
               \c stk_cv_wait_ex() if the caller needs to tell them apart.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
*/
bool stk_cv_wait(stk_cv_t *cv, stk_mutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Wait for a signal on the condition variable, preserving the full outcome.
    \details   Identical to \c stk_cv_wait(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool, so a cancellation can
               be distinguished from a timeout.
    \param[in] cv: CV handle.
    \param[in] mtx: Locked mutex handle protecting the state.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, or
               \c STK_WAIT_RESULT_CANCELED.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_cv_wait_ex(stk_cv_t *cv, stk_mutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Wait for a signal on the condition variable, protected by a FastMutex.
    \details   Same as \c stk_cv_wait(), but the lock protecting the state is a \c stk_fastmutex_t.
               Atomically releases the mutex and suspends the task. The mutex is re-acquired
               before returning.
    \param[in] cv: CV handle.
    \param[in] mtx: Locked FastMutex handle protecting the state.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    True if signaled, False if the wait did not end in a signal (timeout or
               an externally cancelled wait).
    \note      The calling task must own \a mtx exactly once (FastMutex is not recursive).
    \note      Collapses the distinction between timeout and cancellation. Use
               \c stk_cv_wait_ex_fastmutex() if the caller needs to tell them apart.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
*/
bool stk_cv_wait_fastmutex(stk_cv_t *cv, stk_fastmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Wait for a signal on the condition variable protected by a FastMutex, preserving the full outcome.
    \details   Identical to \c stk_cv_wait_fastmutex(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool, so a cancellation can
               be distinguished from a timeout.
    \param[in] cv: CV handle.
    \param[in] mtx: Locked FastMutex handle protecting the state.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, or
               \c STK_WAIT_RESULT_CANCELED.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_cv_wait_ex_fastmutex(stk_cv_t *cv, stk_fastmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Wait for a signal on the condition variable, protected by an UnfairMutex.
    \details   Same as \c stk_cv_wait(), but the lock protecting the state is a \c stk_unfairmutex_t.
    \param[in] cv: Condition variable handle.
    \param[in] mtx: Locked UnfairMutex handle protecting the state.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    True if signalled, False on timeout, cancellation or deletion; use
               \c stk_cv_wait_ex_unfairmutex() if the caller needs to tell them apart.
    \note      The calling task may own \a mtx recursively, the lock depth is restored after the wait.
*/
bool stk_cv_wait_unfairmutex(stk_cv_t *cv, stk_unfairmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Wait for a signal on the condition variable protected by an UnfairMutex, preserving the full outcome.
    \details   Identical to \c stk_cv_wait_unfairmutex(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool.
    \param[in] cv: Condition variable handle.
    \param[in] mtx: Locked UnfairMutex handle protecting the state.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               \c STK_WAIT_RESULT_DELETED or \c STK_WAIT_RESULT_FAIL.
    \note      After \c STK_WAIT_RESULT_DELETED the mutex is not re-locked.
*/
stk_wait_result_t stk_cv_wait_ex_unfairmutex(stk_cv_t *cv, stk_unfairmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Wait for a signal on the condition variable, protected by an UnfairFastMutex.
    \details   Same as \c stk_cv_wait(), but the lock protecting the state is a \c stk_unfairfastmutex_t.
    \param[in] cv: Condition variable handle.
    \param[in] mtx: Locked UnfairFastMutex handle protecting the state.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    True if signalled, False on timeout, cancellation or deletion; use
               \c stk_cv_wait_ex_unfairfastmutex() if the caller needs to tell them apart.
    \note      The calling task must own \a mtx exactly once (UnfairFastMutex is not recursive).
*/
bool stk_cv_wait_unfairfastmutex(stk_cv_t *cv, stk_unfairfastmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Wait for a signal on the condition variable protected by an UnfairFastMutex, preserving the full outcome.
    \details   Identical to \c stk_cv_wait_unfairfastmutex(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool.
    \param[in] cv: Condition variable handle.
    \param[in] mtx: Locked UnfairFastMutex handle protecting the state.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               \c STK_WAIT_RESULT_DELETED or \c STK_WAIT_RESULT_FAIL.
    \note      After \c STK_WAIT_RESULT_DELETED the mutex is not re-locked.
*/
stk_wait_result_t stk_cv_wait_ex_unfairfastmutex(stk_cv_t *cv, stk_unfairfastmutex_t *mtx, stk_timeout_t timeout);

/*! \brief     Wake one task waiting on the condition variable.
    \param[in] cv: CV handle.
*/
void stk_cv_notify_one(stk_cv_t *cv);

/*! \brief     Wake all tasks waiting on the condition variable.
    \param[in] cv: CV handle.
*/
void stk_cv_notify_all(stk_cv_t *cv);

/*! \brief     Change the policy used by the Condition Variable to select which blocked task is served next.
    \param[in] cv: Condition Variable handle.
    \param[in] order: Wait order, see \a stk_wait_order_t. Default is STK_WAIT_ORDER_AUTO.
    \note      Safe at any time: the wait list is never pre-sorted, the policy is applied at wake time.
    \see       stk_get_default_wait_order
*/
void stk_cv_set_wait_order(stk_cv_t *cv, stk_wait_order_t order);

/*! \brief     Get the wait order configured for the Condition Variable.
    \param[in] cv: Condition Variable handle.
    \return    Wait order as configured, which may be STK_WAIT_ORDER_AUTO (resolved when a waiter is selected).
*/
stk_wait_order_t stk_cv_get_wait_order(const stk_cv_t *cv);

/*! \brief     Get id of the task which is served next, i.e. the one that would be woken (see stk_cv_get_wait_order()).
    \param[in] cv: Condition Variable handle.
    \return    Task id of the next waiter, or 0 (no task) if nobody is waiting.
    \note      Read-only introspection. The call runs inside a critical section, but the result is a
               snapshot and may be stale by the time the caller acts on it.
    \warning   Requires a running kernel if the wait order is STK_WAIT_ORDER_AUTO and more than one task is waiting.
*/
stk_tid_t stk_cv_get_next_waiter(const stk_cv_t *cv);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::ConditionVariable object wrapped by a \c stk_cv_t handle.
    \param[in] cv: CV handle obtained via \c stk_cv_create().
    \return    Pointer to the wrapped \c stk::sync::ConditionVariable instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::ConditionVariable *stk_cv_get_instance(stk_cv_t *cv);
#endif // __cplusplus

// ----- Event -----------------------------------------------------------------

/*! \brief     A memory size (multiples of stk_word_t) required for Event instance.
*/
#define STK_EVENT_IMPL_SIZE (8U + (STK_SYNC_DEBUG_NAMES ? 2U : 0U))

/*! \brief     Opaque memory container for an Event instance.
*/
typedef struct stk_event_mem_t {
    stk_word_t data[STK_EVENT_IMPL_SIZE] __stk_c_aligned;
} stk_event_mem_t;

/*! \brief     Opaque handle to an Event instance.
*/
typedef struct stk_event_t stk_event_t;

/*! \brief     Create an Event (using provided memory).
    \param[in] membuf: Pointer to static memory container.
    \param[in] manual_reset: True for manual-reset, False for auto-reset.
    \param[in] initial_state: Initial state of the event: True = signaled, False = non-signaled.
    \return    Event handle.
*/
stk_event_t *stk_event_create(stk_event_mem_t *const membuf,
                              bool             manual_reset,
                              bool             initial_state);

/*! \brief     Create an Event with an explicit wait order (using provided memory).
    \details   Identical to stk_event_create(), except the policy used to select which waiting task is woken by
               an auto-reset Set()/Pulse() is given by \a order.
    \param[in] membuf: Pointer to static memory container.
    \param[in] manual_reset: True for manual-reset, False for auto-reset.
    \param[in] initial_state: Initial state of the event: True = signaled, False = non-signaled.
    \param[in] order: Wait order, STK_WAIT_ORDER_FIFO (arrival order) or STK_WAIT_ORDER_PRIORITY (highest task
               weight first, arrival order among equals). stk_event_create() uses STK_SYNC_WAIT_ORDER_DEFAULT
               (STK_WAIT_ORDER_AUTO unless overridden). Can be changed later with stk_event_set_wait_order().
    \return    Event handle.
    \note      Manual-reset events wake all waiting tasks, so the order has no effect on them.
    \see       stk_event_create, stk_wait_order_t
*/
stk_event_t *stk_event_create_ex(stk_event_mem_t *const membuf,
                                 bool             manual_reset,
                                 bool             initial_state,
                                 stk_wait_order_t order);

/*! \brief     Destroy an Event.
    \param[in] ev: Event handle.
*/
void stk_event_destroy(stk_event_t *ev);

/*! \brief     Wait for the event to become signaled.
    \param[in] ev:      Event handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    True if signaled, False on timeout.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
*/
bool stk_event_wait(stk_event_t *ev, stk_timeout_t timeout);

/*! \brief     Wait for the event to become signaled, preserving the full outcome.
    \details   Identical to \c stk_event_wait(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool, so a cancellation can be
               distinguished from a timeout.
    \param[in] ev:      Event handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      A cancelled wait does not consume the event state.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_event_wait_ex(stk_event_t *ev, stk_timeout_t timeout);

/*! \brief     Wait for the event to become signaled.
    \param[in] ev: Event handle.
    \return    True if signaled, False on timeout.
*/
bool stk_event_trywait(stk_event_t *ev);

/*! \brief     Set the event to signaled state.
    \param[in] ev: Event handle.
    \return    \c true if state was changed from non-signaled to signaled,
               \c false if event was already signaled.
*/
bool stk_event_set(stk_event_t *ev);

/*! \brief     Reset the event to non-signaled state.
    \param[in] ev: Event handle.
    \return    \c true if state was changed from signaled to non-signaled,
               \c false if event was already non-signaled.
*/
bool stk_event_reset(stk_event_t *ev);

/*! \brief     Pulse the event (signal then immediately reset).
    \param[in] ev: Event handle.
*/
void stk_event_pulse(stk_event_t *ev);

/*! \brief     Change the policy used by the Event to select which blocked task is served next.
    \param[in] ev: Event handle.
    \param[in] order: Wait order, see \a stk_wait_order_t. Default is STK_WAIT_ORDER_AUTO.
    \note      Safe at any time: the wait list is never pre-sorted, the policy is applied at wake time.
    \see       stk_get_default_wait_order
*/
void stk_event_set_wait_order(stk_event_t *ev, stk_wait_order_t order);

/*! \brief     Get the wait order configured for the Event.
    \param[in] ev: Event handle.
    \return    Wait order as configured, which may be STK_WAIT_ORDER_AUTO (resolved when a waiter is selected).
*/
stk_wait_order_t stk_event_get_wait_order(const stk_event_t *ev);

/*! \brief     Get id of the task which is served next, i.e. the one that would be woken (see stk_event_get_wait_order()).
    \param[in] ev: Event handle.
    \return    Task id of the next waiter, or 0 (no task) if nobody is waiting.
    \note      Read-only introspection. The call runs inside a critical section, but the result is a
               snapshot and may be stale by the time the caller acts on it.
    \warning   Requires a running kernel if the wait order is STK_WAIT_ORDER_AUTO and more than one task is waiting.
*/
stk_tid_t stk_event_get_next_waiter(const stk_event_t *ev);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::Event object wrapped by a \c stk_event_t handle.
    \param[in] ev: Event handle obtained via \c stk_event_create().
    \return    Pointer to the wrapped \c stk::sync::Event instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::Event *stk_event_get_instance(stk_event_t *ev);
#endif // __cplusplus

// ----- Semaphore -------------------------------------------------------------

/*! \brief     Semaphore counter value type (unsigned integer type, default uint16_t).
    \note      Maps to the template argument of stk::sync::SemaphoreT. Override STK_C_SEM_VALUE_TYPE
               (uint8_t, uint16_t, uint32_t or uint64_t) before including this file to select a
               different counter width. A counter wider than a pointer (e.g. uint64_t on a 32-bit MCU)
               is supported, see stk_sem_get_count().
*/
#ifndef STK_C_SEM_VALUE_TYPE
    #define STK_C_SEM_VALUE_TYPE uint16_t
#endif
typedef STK_C_SEM_VALUE_TYPE stk_sem_val_t;

/*! \brief     A memory size (multiples of stk_word_t) required for Semaphore instance.
    \note      The semaphore holds two counters of type stk_sem_val_t. The formula includes the
               alignment padding in front of the counters and at the tail of the object, which
               matters when stk_sem_val_t is wider than stk_word_t (e.g. uint64_t on a 32-bit MCU).
*/
#define STK_SEM_BASE_BYTES ((8U + (STK_SYNC_DEBUG_NAMES ? 1U : 0U)) * sizeof(stk_word_t))
#define STK_SEM_IMPL_SIZE STK_CALC_ALIGNED_BLOCKS(STK_SEM_BASE_BYTES, sizeof(stk_sem_val_t), 2U)

/*! \brief     Opaque memory container for a Semaphore instance.
    \note      Alignment guarantees compatibility with underlying C++ representation.
*/
typedef struct stk_sem_mem_t {
    stk_word_t data[STK_SEM_IMPL_SIZE] __stk_c_align(STK_MAX(sizeof(stk_word_t), sizeof(stk_sem_val_t)));
} stk_sem_mem_t;

/*! \brief     Opaque handle to a Semaphore instance.
*/
typedef struct stk_sem_t stk_sem_t;

/*! \brief     Create a Semaphore (using provided memory).
    \param[in] membuf: Pointer to static memory container.
    \param[in] initial_count: Starting value of the resource counter.
    \param[in] max_count: Maximum value the counter is allowed to reach.
               Pass 0 to use the default maximum: the maximum value of \a stk_sem_val_t
               (65535 for the default uint16_t). Must be >= initial_count.
    \return    Semaphore handle.
*/
stk_sem_t *stk_sem_create(stk_sem_mem_t *const membuf,
                          stk_sem_val_t  initial_count,
                          stk_sem_val_t  max_count);

/*! \brief     Create a Semaphore with an explicit wait order (using provided memory).
    \details   Identical to stk_sem_create(), except the policy used to select which blocked task receives
               the token in stk_sem_signal() is given by \a order.
    \param[in] membuf: Pointer to static memory container.
    \param[in] initial_count: Starting value of the resource counter.
    \param[in] max_count: Maximum value the counter is allowed to reach.
               Pass 0 to use the default maximum: the maximum value of \a stk_sem_val_t
               (65535 for the default uint16_t). Must be >= initial_count.
    \param[in] order: Wait order, STK_WAIT_ORDER_FIFO (arrival order) or STK_WAIT_ORDER_PRIORITY (highest task
               weight first, arrival order among equals). stk_sem_create() uses STK_SYNC_WAIT_ORDER_DEFAULT
               (STK_WAIT_ORDER_AUTO unless overridden). Can be changed later with stk_sem_set_wait_order().
    \return    Semaphore handle.
    \see       stk_sem_create, stk_wait_order_t
*/
stk_sem_t *stk_sem_create_ex(stk_sem_mem_t *const membuf,
                             stk_sem_val_t  initial_count,
                             stk_sem_val_t  max_count,
                             stk_wait_order_t order);

/*! \brief     Destroy a Semaphore.
    \param[in] sem: Semaphore handle.
*/
void stk_sem_destroy(stk_sem_t *sem);

/*! \brief     Wait for a semaphore resource.
    \param[in] sem: Semaphore handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    True if resource acquired, False on timeout.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
*/
bool stk_sem_wait(stk_sem_t *sem, stk_timeout_t timeout);

/*! \brief     Wait for a semaphore resource, preserving the full outcome.
    \details   Identical to \c stk_sem_wait(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool.
    \param[in] sem: Semaphore handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      A non-signal result never consumes a token.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_sem_wait_ex(stk_sem_t *sem, stk_timeout_t timeout);

/*! \brief     Poll the semaphore without blocking.
    \details   Acquires a resource token if one is immediately available; returns
               \c false instantly if the counter is zero.
    \param[in] sem: Semaphore handle.
    \return    True if a token was acquired, False if count was zero.
    \warning   ISR-safe.
*/
bool stk_sem_trywait(stk_sem_t *sem);

/*! \brief     Signal/Release a semaphore resource.
    \param[in] sem: Semaphore handle.
    \note      If tasks are waiting, the token goes directly to the one selected by the wait order (see
               \c stk::EWaitOrder): the highest-priority waiter with a priority-based kernel strategy,
               the longest-waiting one otherwise.
    \warning   API contract: the counter must not already be at \a max_count with no task
               waiting. Violating this triggers an assertion in a debug build. Use
               \c stk_sem_trysignal() instead if a signal that would exceed \a max_count
               should be tolerated (e.g. a redundant signal) rather than treated as a caller
               error.
*/
void stk_sem_signal(stk_sem_t *sem);

/*! \brief     Try to signal/release a semaphore resource without exceeding \a max_count.
    \details   Identical to \c stk_sem_signal(), except that if the counter is already at
               \a max_count and no task is waiting, this returns \c false instead of
               asserting. The check and the increment (or hand-off to a waiter) happen
               atomically, so this is safe to call from multiple concurrent signalers
               without racing each other the way a separate \c stk_sem_get_count() check
               followed by \c stk_sem_signal() would.
    \param[in] sem: Semaphore handle.
    \return    True if signaled (incremented, or handed directly to a waiter),
               False if the counter was already at \a max_count and nobody was waiting.
    \warning   ISR-safe.
*/
bool stk_sem_trysignal(stk_sem_t *sem);

/*! \brief     Try to signal/release a semaphore resource without exceeding a caller-supplied ceiling.
    \details   Same as \c stk_sem_trysignal(), but the counter is additionally limited by
               \a ceiling (the effective limit is the smaller of \a ceiling and the
               \a max_count given to stk_sem_create()). Intended for APIs where the ceiling is
               a per-call argument (e.g. ThreadX tx_semaphore_ceiling_put). The check and
               the increment (or hand-off to a waiter) are atomic.
    \param[in] sem: Semaphore handle.
    \param[in] ceiling: Maximum counter value allowed for this call.
    \return    True if signaled (incremented, or handed directly to a waiter),
               False if the counter was already at or above the effective limit and
               nobody was waiting.
    \warning   ISR-safe.
*/
bool stk_sem_trysignal_ceiling(stk_sem_t *sem, stk_sem_val_t ceiling);

/*! \brief     Get the current counter value.
    \param[in] sem: Semaphore handle.
    \return    Advisory snapshot of the counter. May be stale by the time
               the caller acts on it.
    \note      ISR-safe. If \a stk_sem_val_t is not wider than a pointer the value is read with a
               single aligned load, otherwise (e.g. uint64_t on a 32-bit MCU) it is read under a
               critical section so it can not be torn by a concurrent update.
*/
stk_sem_val_t stk_sem_get_count(const stk_sem_t *sem);

/*! \brief     Change the policy used by the Semaphore to select which blocked task is served next.
    \param[in] sem: Semaphore handle.
    \param[in] order: Wait order, see \a stk_wait_order_t. Default is STK_WAIT_ORDER_AUTO.
    \note      Safe at any time: the wait list is never pre-sorted, the policy is applied at wake time.
    \see       stk_get_default_wait_order
*/
void stk_sem_set_wait_order(stk_sem_t *sem, stk_wait_order_t order);

/*! \brief     Get the wait order configured for the Semaphore.
    \param[in] sem: Semaphore handle.
    \return    Wait order as configured, which may be STK_WAIT_ORDER_AUTO (resolved when a waiter is selected).
*/
stk_wait_order_t stk_sem_get_wait_order(const stk_sem_t *sem);

/*! \brief     Get id of the task which is served next, i.e. the one that would be woken (see stk_sem_get_wait_order()).
    \param[in] sem: Semaphore handle.
    \return    Task id of the next waiter, or 0 (no task) if nobody is waiting.
    \note      Read-only introspection. The call runs inside a critical section, but the result is a
               snapshot and may be stale by the time the caller acts on it.
    \warning   Requires a running kernel if the wait order is STK_WAIT_ORDER_AUTO and more than one task is waiting.
*/
stk_tid_t stk_sem_get_next_waiter(const stk_sem_t *sem);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::SemaphoreT<stk_sem_val_t> object wrapped by a \c stk_sem_t handle.
    \param[in] sem: Semaphore handle obtained via \c stk_sem_create().
    \return    Pointer to the wrapped \c stk::sync::SemaphoreT<stk_sem_val_t> instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::SemaphoreT<stk_sem_val_t> *stk_sem_get_instance(stk_sem_t *sem);
#endif // __cplusplus

// ----- EventFlags ------------------------------------------------------------

/*! \brief     EventFlags flags word type (unsigned integer type, default uint32_t).
    \note      Maps to the template argument of stk::sync::EventFlagsT. Override STK_C_EF_VALUE_TYPE
               (uint8_t, uint16_t, uint32_t or uint64_t) before including this file to select a
               different flags word width. The most significant bit of the type is reserved as the
               error indicator (see STK_EF_ERROR_MASK), which leaves 8 * sizeof(stk_ef_val_t) - 1
               usable flags (7, 15, 31 or 63). A flags word wider than a pointer (e.g. uint64_t on a
               32-bit MCU) is supported, see stk_ef_get().
*/
#ifndef STK_C_EF_VALUE_TYPE
    #define STK_C_EF_VALUE_TYPE uint32_t
#endif
typedef STK_C_EF_VALUE_TYPE stk_ef_val_t;

/*! \brief     Options bitmask constants for stk_ef_wait() / stk_ef_trywait().
    \note      Options are always uint32_t regardless of \a stk_ef_val_t.
*/
#define STK_EF_OPT_WAIT_ANY (0x00000000U) /*!< Unblock when ANY requested bit is set (OR semantics, default) */
#define STK_EF_OPT_WAIT_ALL (0x00000001U) /*!< Unblock when ALL requested bits are simultaneously set (AND semantics) */
#define STK_EF_OPT_NO_CLEAR (0x00000002U) /*!< Do not clear matched bits on a successful return */

/*! \brief     Word constants derived from \a stk_ef_val_t.
*/
#define STK_EF_FLAGS_MAX (STK_STATIC_CAST(stk_ef_val_t, ~STK_STATIC_CAST(stk_ef_val_t, 0U))) /*!< Maximum value of the flags word (all bits set) */
#define STK_EF_ERROR_MASK (STK_STATIC_CAST(stk_ef_val_t, ~STK_STATIC_CAST(stk_ef_val_t, STK_EF_FLAGS_MAX >> 1U))) /*!< Reserved error bit: the most significant bit of the flags word */
#define STK_EF_FLAGS_MASK (STK_STATIC_CAST(stk_ef_val_t, ~STK_EF_ERROR_MASK)) /*!< Mask of all bits usable as flags (every bit except STK_EF_ERROR_MASK) */

/*! \brief     Return-value error sentinels (the most significant bit of \a stk_ef_val_t indicates an error).
*/
#define STK_EF_ERROR_PARAMETER (STK_STATIC_CAST(stk_ef_val_t, STK_EF_ERROR_MASK | STK_STATIC_CAST(stk_ef_val_t, 0x01U))) /*!< flags argument is 0 or has the error bit set */
#define STK_EF_ERROR_TIMEOUT   (STK_STATIC_CAST(stk_ef_val_t, STK_EF_ERROR_MASK | STK_STATIC_CAST(stk_ef_val_t, 0x02U))) /*!< Timeout expired before the flag condition was met */
#define STK_EF_ERROR_ISR       (STK_STATIC_CAST(stk_ef_val_t, STK_EF_ERROR_MASK | STK_STATIC_CAST(stk_ef_val_t, 0x04U))) /*!< Wait called from an ISR with a blocking timeout */
#define STK_EF_ERROR_CANCELED  (STK_STATIC_CAST(stk_ef_val_t, STK_EF_ERROR_MASK | STK_STATIC_CAST(stk_ef_val_t, 0x08U))) /*!< Wait was cancelled before the flag condition was met */
#define STK_EF_ERROR_FAIL      (STK_STATIC_CAST(stk_ef_val_t, STK_EF_ERROR_MASK | STK_STATIC_CAST(stk_ef_val_t, 0x10U))) /*!< The kernel rejected the wait (e.g. KERNEL_SYNC mode is not enabled) */
#define STK_EF_ERROR_DELETED   (STK_STATIC_CAST(stk_ef_val_t, STK_EF_ERROR_MASK | STK_STATIC_CAST(stk_ef_val_t, 0x20U))) /*!< The event flags object was destroyed while the task was waiting: do not use it any more */

/*! \brief     Returns true if a value returned by stk_ef_set(), stk_ef_clear(),
               stk_ef_wait(), or stk_ef_trywait() is an error sentinel (error bit set).
*/
static inline bool stk_ef_is_error(stk_ef_val_t result)
{
    return ((result & STK_EF_ERROR_MASK) != 0U);
}

/*! \brief     A memory size (multiples of stk_word_t) required for EventFlags instance.
    \note      EventFlags contains an optional debug-name word, one flags word of type stk_ef_val_t and
               one ConditionVariable (STK_CV_IMPL_SIZE words). The formula includes the alignment padding in
               front of the flags word, in front of the ConditionVariable and at the tail of the object, which
               matters when stk_ef_val_t is wider than stk_word_t (e.g. uint64_t on a 32-bit MCU).
*/
#define STK_EF_BASE_BYTES ((STK_SYNC_DEBUG_NAMES ? 1U : 0U) * sizeof(stk_word_t))
#define STK_EF_CV_OFFSET_BYTES STK_ROUND_UP(STK_ROUND_UP(STK_EF_BASE_BYTES, sizeof(stk_ef_val_t)) + sizeof(stk_ef_val_t), sizeof(stk_word_t))
#define STK_EF_IMPL_SIZE STK_C_CEIL_DIV( \
    STK_ROUND_UP(STK_EF_CV_OFFSET_BYTES + (STK_CV_IMPL_SIZE * sizeof(stk_word_t)), STK_MAX(sizeof(stk_word_t), sizeof(stk_ef_val_t))), \
    sizeof(stk_word_t))

/*! \brief     Opaque memory container for an EventFlags instance.
    \note      Alignment guarantees compatibility with underlying C++ representation.
*/
typedef struct stk_ef_mem_t {
    stk_word_t data[STK_EF_IMPL_SIZE] __stk_c_align(STK_MAX(sizeof(stk_word_t), sizeof(stk_ef_val_t)));
} stk_ef_mem_t;

/*! \brief     Opaque handle to an EventFlags instance.
*/
typedef struct stk_ef_t stk_ef_t;

/*! \brief     Create an EventFlags object (using provided memory).
    \param[in] membuf: Pointer to static memory container.
    \param[in] initial_flags: Initial value of the flags word (only bits covered by
               \c STK_EF_FLAGS_MASK are meaningful; the most significant bit is reserved
               and must not be set).
    \return    EventFlags handle.
*/
stk_ef_t *stk_ef_create(stk_ef_mem_t *const membuf,
                        stk_ef_val_t  initial_flags);

/*! \brief     Destroy an EventFlags object.
    \param[in] ef: EventFlags handle.
*/
void stk_ef_destroy(stk_ef_t *ef);

/*! \brief     Set one or more flags.
    \details   Atomically OR-sets the specified bits and wakes all current waiters
               so each can re-evaluate its own predicate.
    \param[in] ef: EventFlags handle.
    \param[in] flags: Bitmask of bits to set. Must not be 0 and must not have the error bit set.
    \return    Flags word value after setting, or \c STK_EF_ERROR_PARAMETER on invalid input.
    \note      ISR-safe.
*/
stk_ef_val_t stk_ef_set(stk_ef_t *ef, stk_ef_val_t flags);

/*! \brief     Clear one or more flags.
    \details   Atomically clears the specified bits.
    \param[in] ef: EventFlags handle.
    \param[in] flags: Bitmask of bits to clear. Must not be 0 and must not have the error bit set.
    \return    Flags word value before clearing, or \c STK_EF_ERROR_PARAMETER on invalid input.
    \note      ISR-safe.
*/
stk_ef_val_t stk_ef_clear(stk_ef_t *ef, stk_ef_val_t flags);

/*! \brief     AND the flags word with a mask (equivalent of ThreadX tx_event_flags_set(TX_AND)).
    \details   Atomically performs <tt>flags &= mask</tt>: every flag bit that is 0 in \a mask is
               cleared, every flag bit that is 1 in \a mask is preserved. This is the inverse of
               stk_ef_clear(), which clears the bits that are 1 in its argument. Any \a mask value
               is valid, including 0 (clears all flags) and \c STK_EF_FLAGS_MAX (no change).
    \param[in] ef: EventFlags handle.
    \param[in] mask: Bitmask of flags to \b keep.
    \return    Flags word value before masking.
    \note      Does not wake waiters: this operation can only remove flags, so it can never
               satisfy a pending wait condition.
    \note      ISR-safe.
*/
stk_ef_val_t stk_ef_and(stk_ef_t *ef, stk_ef_val_t mask);

/*! \brief     Read the current flags word without modifying it.
    \param[in] ef: EventFlags handle.
    \return    Point-in-time snapshot of the flags word.
    \note      ISR-safe. Never blocks or modifies state. If \a stk_ef_val_t is not wider than a pointer
               the value is read with a single aligned load, otherwise (e.g. uint64_t on a 32-bit MCU)
               it is read under a critical section so it can not be torn by a concurrent update.
*/
stk_ef_val_t stk_ef_get(stk_ef_t *ef);

/*! \brief     Wait for one or more flags to be set.
    \details   Suspends the calling task until the requested flag condition is satisfied
               or the timeout expires. On success, matched bits are atomically cleared
               unless \c STK_EF_OPT_NO_CLEAR is set in options.
    \param[in] ef: EventFlags handle.
    \param[in] flags: Bitmask of flag bits to watch. Must not be 0 and must not have the error bit set.
    \param[in] options: Combination of \c STK_EF_OPT_WAIT_ANY / \c STK_EF_OPT_WAIT_ALL
               and optionally \c STK_EF_OPT_NO_CLEAR.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use \c STK_NO_WAIT for a non-blocking poll.
    \return    Bitmask of the matched flags on success, or a \c STK_EF_ERROR_* sentinel
               on failure. Always check \c stk_ef_is_error() before using the return
               value as a flags mask.
    \note      If the predicate becomes satisfied in the same tick that the deadline
               expires, the wait succeeds and returns the matched flags.
    \note      Returns \c STK_EF_ERROR_CANCELED, not \c STK_EF_ERROR_TIMEOUT, if the wait
               was cancelled before either the flag condition was met or the deadline expired.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_ef_val_t stk_ef_wait(stk_ef_t *ef, stk_ef_val_t flags, uint32_t options, stk_timeout_t timeout);

/*! \brief     Non-blocking flag poll.
    \details   Checks immediately whether the flag condition is satisfied.
               Clears matched bits on success unless \c STK_EF_OPT_NO_CLEAR is set.
    \param[in] ef: EventFlags handle.
    \param[in] flags: Bitmask of flag bits to watch.
    \param[in] options: \c STK_EF_OPT_WAIT_ANY (default) or \c STK_EF_OPT_WAIT_ALL,
               optionally OR-ed with \c STK_EF_OPT_NO_CLEAR.
    \return    Matched flags bitmask on success, or \c STK_EF_ERROR_TIMEOUT immediately
               if the condition is not met.
    \note      ISR-safe.
*/
stk_ef_val_t stk_ef_trywait(stk_ef_t *ef, stk_ef_val_t flags, uint32_t options);

/*! \brief     Wait for one or more flags to be set, reporting the outcome as stk_wait_result_t.
    \details   Same wait semantics as stk_ef_wait(), but the status and the flags word are reported
               separately, so no bit of the flags word is overloaded as an error indicator
               (equivalent of ThreadX tx_event_flags_get() with \c actual_flags).
    \param[in]  ef: EventFlags handle.
    \param[in]  flags: Bitmask of flag bits to watch. Must not be 0 and must not have the error bit set.
    \param[in]  options: Combination of \c STK_EF_OPT_WAIT_ANY / \c STK_EF_OPT_WAIT_ALL
                and optionally \c STK_EF_OPT_NO_CLEAR.
    \param[in]  timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
                Use \c STK_NO_WAIT for a non-blocking poll.
    \param[out] actual_flags: Snapshot of the \b entire flags word taken when the call completed,
                \b before any auto-clear is applied. On \c STK_WAIT_RESULT_SIGNAL the matched subset
                is <tt>actual_flags & flags</tt> (WAIT_ANY) or \a flags (WAIT_ALL). On timeout,
                cancellation or failure it is the current flags word at that moment. May be \c NULL
                if the snapshot is not needed.
    \return    \c STK_WAIT_RESULT_SIGNAL if the condition was met (matched flags cleared unless
               \c STK_EF_OPT_NO_CLEAR), otherwise \c STK_WAIT_RESULT_TIMEOUT,
               \c STK_WAIT_RESULT_CANCELED or \c STK_WAIT_RESULT_FAIL.
    \note      Invalid arguments (\a flags is 0 or has the error bit set) and a blocking wait from an ISR
               are reported as \c STK_WAIT_RESULT_FAIL, and the wait is not performed. Use
               stk_ef_wait() if the distinct \c STK_EF_ERROR_PARAMETER / \c STK_EF_ERROR_ISR codes
               are needed.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_ef_wait_ex(stk_ef_t *ef, stk_ef_val_t flags, uint32_t options, stk_timeout_t timeout,
                                 stk_ef_val_t *actual_flags);

/*! \brief      Non-blocking flag poll with stk_wait_result_t and full flags snapshot.
    \param[in]  ef: EventFlags handle.
    \param[in]  flags: Bitmask of flag bits to watch.
    \param[in]  options: \c STK_EF_OPT_WAIT_ANY or \c STK_EF_OPT_WAIT_ALL, optionally
                OR-ed with \c STK_EF_OPT_NO_CLEAR.
    \param[out] actual_flags: Snapshot of the entire flags word (see stk_ef_wait_ex()). May be \c NULL.
    \return     \c STK_WAIT_RESULT_SIGNAL if satisfied, otherwise a non-signal result.
    \note       ISR-safe.
*/
stk_wait_result_t stk_ef_trywait_ex(stk_ef_t *ef, stk_ef_val_t flags, uint32_t options, stk_ef_val_t *actual_flags);

/*! \brief     A memory size (multiples of stk_word_t) required for a rendezvous context of stk_ef_sync().
    \note      The context holds a uint32_t generation counter followed by a flags snapshot of type
               stk_ef_val_t, the formula includes the alignment padding between them and at the tail.
*/
#define STK_EF_SYNC_CTX_IMPL_SIZE STK_CALC_ALIGNED_BLOCKS(sizeof(uint32_t), sizeof(stk_ef_val_t), 1U)

/*! \brief     Opaque memory container for a rendezvous context.
*/
typedef struct stk_ef_sync_ctx_mem_t {
    stk_word_t data[STK_EF_SYNC_CTX_IMPL_SIZE] __stk_c_align(STK_MAX(sizeof(stk_word_t), sizeof(stk_ef_val_t)));
} stk_ef_sync_ctx_mem_t;

/*! \brief     Opaque handle to a rendezvous context.
    \details   One context represents one rendezvous group: it is shared by all tasks which call
               stk_ef_sync() together (e.g. a global next to the EventFlags object).
*/
typedef struct stk_ef_sync_ctx_t stk_ef_sync_ctx_t;

/*! \brief     Create a rendezvous context (using provided memory).
    \param[in] membuf: Memory container. It must outlive all calls using the context.
    \return    Rendezvous context handle.
*/
stk_ef_sync_ctx_t *stk_ef_sync_ctx_create(stk_ef_sync_ctx_mem_t *const membuf);

/*! \brief     Destroy a rendezvous context.
    \param[in] ctx: Rendezvous context handle. No task may be blocked on it.
*/
void stk_ef_sync_ctx_destroy(stk_ef_sync_ctx_t *ctx);

/*! \brief     Atomically set flags and wait for a group of flags: a multi-task rendezvous
               (equivalent of FreeRTOS xEventGroupSync()).
    \details   Sets \a set_flags, then blocks until \b all of \a wait_flags are set. Unlike
               stk_ef_set() followed by stk_ef_wait(STK_EF_OPT_WAIT_ALL), the task which completes the
               condition clears \a wait_flags once and \b every task blocked on the same \a ctx is released.
    \param[in]  ef: EventFlags handle.
    \param[in]  ctx: Rendezvous context shared by all participants of the group.
    \param[in]  set_flags: Flags to set on entry. May be 0. Must not have the error bit set.
    \param[in]  wait_flags: Flags which must all be set to release the group. Must not be 0 and must
                not have the error bit set. All participants sharing one \a ctx must pass the same value.
    \param[in]  timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
                Use \c STK_NO_WAIT for a non-blocking attempt.
    \param[out] actual_flags: Snapshot of the entire flags word when the rendezvous completed, before
                \a wait_flags were cleared (current flags word on timeout / cancellation / failure).
                May be \c NULL.
    \return    \c STK_WAIT_RESULT_SIGNAL if the rendezvous completed, otherwise
               \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED or \c STK_WAIT_RESULT_FAIL.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_ef_sync(stk_ef_t *ef, stk_ef_sync_ctx_t *ctx, stk_ef_val_t set_flags, stk_ef_val_t wait_flags,
                              stk_timeout_t timeout, stk_ef_val_t *actual_flags);

/*! \brief     Get id of the task which is first in the EventFlags wait list (arrival order).
    \param[in] ef: EventFlags handle.
    \return    Task id of the first waiter, or 0 (no task) if nobody is waiting.
    \note      EventFlags has no configurable wait order: waiters are always woken with NotifyAll() and the
               list is kept in FIFO (arrival) order, so there is no stk_ef_set_wait_order() / stk_ef_get_wait_order().
    \note      Read-only introspection. The call runs inside a critical section, but the result is a
               snapshot and may be stale by the time the caller acts on it.
*/
stk_tid_t stk_ef_get_next_waiter(const stk_ef_t *ef);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::EventFlagsT<stk_ef_val_t> object wrapped by a \c stk_ef_t handle.
    \param[in] ef: EventFlags handle obtained via \c stk_ef_create().
    \return    Pointer to the wrapped \c stk::sync::EventFlagsT<stk_ef_val_t> instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::EventFlagsT<stk_ef_val_t> *stk_ef_get_instance(stk_ef_t *ef);
#endif // __cplusplus
// ----- Pipe (FIFO) -----------------------------------------------------------

/*! \brief     A memory size (multiples of stk_word_t) required for a Pipe control-block.
    \details   Covers the fixed-overhead fields of stk::sync::Pipe:
               one uint8_t pointer plus five size_t members (capacity, element_size,
               count, head, tail), two ConditionVariable objects (cv_not_empty,
               cv_not_full) and an optional debug-name word.
    \note      The backing data buffer is allocated separately by the caller and
               passed to stk_pipe_create() via the \a buf / \a buf_size parameters.
*/
#define STK_PIPE_IMPL_SIZE (6U + (2U * STK_CV_IMPL_SIZE) + (STK_SYNC_DEBUG_NAMES ? 1U : 0U))

/*! \brief     Opaque memory container for a Pipe control-block.
*/
typedef struct stk_pipe_mem_t {
    stk_word_t data[STK_PIPE_IMPL_SIZE] __stk_c_aligned;
} stk_pipe_mem_t;

/*! \brief     Opaque handle to a Pipe instance.
*/
typedef struct stk_pipe_t stk_pipe_t;

/*! \def       STK_PIPE_BUF_SIZE(capacity, element_size)
    \brief     Compute the required data-buffer size (in bytes) for a Pipe.
    \param[in] capacity: Maximum number of elements the pipe can hold.
    \param[in] element_size: Size of a single element in bytes.
    \note      Use this macro when declaring the \c uint8_t buffer passed to stk_pipe_create():

    \code
    #define MY_PIPE_CAP   16
    #define MY_ELEM_SIZE  sizeof(MyMsg_t)

    static uint8_t        s_pipe_buf[STK_PIPE_BUF_SIZE(MY_PIPE_CAP, MY_ELEM_SIZE)] __stk_c_aligned;
    static stk_pipe_mem_t s_pipe_mem;
    stk_pipe_t *g_pipe = stk_pipe_create(&s_pipe_mem,
                                          s_pipe_buf, sizeof(s_pipe_buf),
                                          MY_PIPE_CAP, MY_ELEM_SIZE);
    \endcode
*/
#define STK_PIPE_BUF_SIZE(capacity, element_size) \
    ((((capacity) * (element_size)) + STK_ALIGN_MASK) & ~STK_ALIGN_MASK)

/*! \brief     Create a Pipe (using provided memory).
    \details   Constructs a stk::sync::Pipe in-place inside \a membuf. The pipe will
               hold up to \a capacity elements, each \a element_size bytes wide.
               The backing ring-buffer storage must be supplied by the caller via
               \a buf / \a buf_size.
    \param[in] membuf: Pointer to static memory container for the Pipe control-block.
    \param[in] buf: Pointer to the element data buffer.
               Must be at least \a capacity * \a element_size bytes.
    \param[in] buf_size: Size of \a buf in bytes (used for the safety assertion;
               must equal \a capacity * \a element_size).
    \param[in] capacity: Maximum number of elements [1, 65534].
    \param[in] element_size: Size of each individual element in bytes (>= 1).
    \return    Pipe handle, or NULL if any size assertion fails.
    \note      Convenience macro STK_PIPE_BUF_SIZE(capacity, element_size) computes
               the required \a buf_size.
    \note      Only available when kernel is compiled with \a KERNEL_SYNC mode enabled.
*/
stk_pipe_t *stk_pipe_create(stk_pipe_mem_t *const membuf,
                            uint8_t        *buf,
                            uint32_t        buf_size,
                            size_t          capacity,
                            size_t          element_size);

/*! \brief     Create a Pipe with an explicit wait order (using provided memory).
    \details   Identical to stk_pipe_create(), except the policy used to select which blocked task is woken
               next is given by \a order. It applies to both waiting readers (pipe empty) and waiting
               writers (pipe full).
    \param[in] membuf: Pointer to static memory container for the Pipe control-block.
    \param[in] buf: Pointer to the element data buffer.
               Must be at least \a capacity * \a element_size bytes.
    \param[in] buf_size: Size of \a buf in bytes (must be >= \a capacity * \a element_size).
    \param[in] capacity: Maximum number of elements [1, 65534].
    \param[in] element_size: Size of each individual element in bytes (>= 1).
    \param[in] order: Wait order, STK_WAIT_ORDER_FIFO (arrival order) or STK_WAIT_ORDER_PRIORITY (highest task
               weight first, arrival order among equals). stk_pipe_create() uses STK_SYNC_WAIT_ORDER_DEFAULT (STK_WAIT_ORDER_AUTO unless overridden).
               The wait order can not be changed after the pipe is created.
    \return    Pipe handle, or NULL if any size assertion fails.
    \see       stk_pipe_create, stk_wait_order_t
*/
stk_pipe_t *stk_pipe_create_ex(stk_pipe_mem_t *const membuf,
                               uint8_t        *buf,
                               uint32_t        buf_size,
                               size_t          capacity,
                               size_t          element_size,
                               stk_wait_order_t order);

/*! \brief     Destroy a Pipe.
    \param[in] pipe: Pipe handle.
    \note      Any tasks still blocked on Write/Read at destruction time are considered
               a logic error; an assertion is triggered in debug builds.
*/
void stk_pipe_destroy(stk_pipe_t *pipe);

/*! \brief     Write a single element to the pipe.
    \details   Copies \a element_size bytes from \a data into the next available slot.
               Blocks if the pipe is full until space becomes available or the timeout
               expires.
    \param[in] pipe: Pipe handle.
    \param[in] data: Pointer to the element payload (must be >= element_size bytes).
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use \c STK_NO_WAIT for a non-blocking attempt.
    \return    True if the element was written, False on timeout.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
bool stk_pipe_write(stk_pipe_t *pipe, const void *data, stk_timeout_t timeout);

/*! \brief     Write a single element to the pipe, preserving the full outcome.
    \details   Identical to \c stk_pipe_write(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool.
    \param[in] pipe: Pipe handle.
    \param[in] data: Pointer to the element payload (must be >= element_size bytes).
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_pipe_write_ex(stk_pipe_t *pipe, const void *data, stk_timeout_t timeout);

/*! \brief     Attempt to write a single element to the pipe without blocking.
    \param[in] pipe: Pipe handle.
    \param[in] data: Pointer to the element payload.
    \return    True if written, False if the pipe was full.
    \warning   ISR-safe.
*/
bool stk_pipe_trywrite(stk_pipe_t *pipe, const void *data);

/*! \brief     Read a single element from the pipe.
    \details   Copies \a element_size bytes from the oldest slot into the buffer
               pointed to by \a data. Blocks if the pipe is empty until data is
               produced or the timeout expires.
    \param[in] pipe: Pipe handle.
    \param[out] data: Destination buffer (must be >= element_size bytes).
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use \c STK_NO_WAIT for a non-blocking attempt.
    \return    True if an element was read, False on timeout.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
bool stk_pipe_read(stk_pipe_t *pipe, void *data, stk_timeout_t timeout);

/*! \brief     Read a single element from the pipe, preserving the full outcome.
    \details   Identical to \c stk_pipe_read(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool.
    \param[in] pipe: Pipe handle.
    \param[out] data: Destination buffer (must be >= element_size bytes).
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_pipe_read_ex(stk_pipe_t *pipe, void *data, stk_timeout_t timeout);

/*! \brief     Attempt to read a single element from the pipe without blocking.
    \param[in] pipe: Pipe handle.
    \param[out] data: Destination buffer (must be >= element_size bytes).
    \return    True if an element was read, False if the pipe was empty.
    \warning   ISR-safe.
*/
bool stk_pipe_tryread(stk_pipe_t *pipe, void *data);

/*! \brief     Write multiple elements to the pipe.
    \details   Copies a block of \a count elements. Blocks until the full amount is
               written or the timeout expires.
    \param[in] pipe: Pipe handle.
    \param[in] src: Pointer to the source array (must hold at least \a count
               elements of \a element_size bytes each).
    \param[in] count: Number of elements to write.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use \c STK_NO_WAIT for a non-blocking attempt.
    \return    Number of elements actually written. Equal to \c count unless a timeout
               occurred.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
size_t stk_pipe_write_bulk(stk_pipe_t *pipe, const void *src, size_t count, stk_timeout_t timeout);

/*! \brief     Write multiple elements to the pipe, preserving the full outcome.
    \details   Identical to \c stk_pipe_write_bulk(), except the caller gets the raw
               \c stk_wait_result_t and the number of elements written is returned
               through \a written.
    \param[in] pipe: Pipe handle.
    \param[in] src: Pointer to the source array (must hold at least \a count elements).
    \param[in] count: Number of elements to write.
    \param[out] written: Number of elements actually written (may be \c NULL if not needed).
               Always set; holds the partial count on any non-signal result.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      \c STK_WAIT_RESULT_FAIL is also returned if \a src is \c NULL.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_pipe_write_bulk_ex(stk_pipe_t *pipe, const void *src, size_t count,
                                         size_t *written, stk_timeout_t timeout);

/*! \brief     Attempt to write multiple elements to the pipe without blocking.
    \details   Copies as many elements as possible. Elements that do not fit are discarded.
    \param[in] pipe: Pipe handle.
    \param[in] src: Pointer to the source array.
    \param[in] count: Number of elements to write.
    \return    Number of elements actually written.
    \warning   ISR-safe.
*/
size_t stk_pipe_trywrite_bulk(stk_pipe_t *pipe, const void *src, size_t count);

/*! \brief     Read multiple elements from the pipe.
    \details   Attempts to retrieve \a count elements from the FIFO. Blocks until the
               full amount is read or the timeout expires.
    \param[in] pipe: Pipe handle.
    \param[out] dst: Pointer to the destination array (must hold at least \a count
               elements of \a element_size bytes each).
    \param[in] count: Number of elements to read.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use \c STK_NO_WAIT for a non-blocking attempt.
    \return    Number of elements actually read. Equal to \c count unless a timeout occurred.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
size_t stk_pipe_read_bulk(stk_pipe_t *pipe, void *dst, size_t count, stk_timeout_t timeout);

/*! \brief     Read multiple elements from the pipe, preserving the full outcome.
    \details   Identical to \c stk_pipe_read_bulk(), except the caller gets the raw
               \c stk_wait_result_t and the number of elements read is returned
               through \a read_count.
    \param[in] pipe: Pipe handle.
    \param[out] dst: Pointer to the destination array (must hold at least \a count elements).
    \param[in] count: Number of elements to read.
    \param[out] read_count: Number of elements actually read (may be \c NULL if not needed).
               Always set; holds the partial count on any non-signal result.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      \c STK_WAIT_RESULT_FAIL is also returned if \a dst is \c NULL.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_pipe_read_bulk_ex(stk_pipe_t *pipe, void *dst, size_t count,
                                        size_t *read_count, stk_timeout_t timeout);

/*! \brief     Attempt to read multiple elements from the pipe without blocking.
    \details   Reads as many elements as are currently available without blocking.
    \param[in] pipe: Pipe handle.
    \param[out] dst: Pointer to the destination array.
    \param[in] count: Number of elements to read.
    \return    Number of elements actually read.
    \warning   ISR-safe.
*/
size_t stk_pipe_tryread_bulk(stk_pipe_t *pipe, void *dst, size_t count);

/*! \brief     Read at least \a trigger elements, then drain up to \a max_count without
               blocking.
    \details   Blocks until at least \a trigger elements are simultaneously available
               in the pipe, or the timeout expires. Once the threshold is reached the
               call dequeues min(max_count, available) elements in a single atomic pass.
    \param[in] pipe: Pipe handle.
    \param[out] dst: Destination buffer; must hold at least \a max_count elements
               of \a element_size bytes.
    \param[in] trigger: Minimum number of elements that must be available before any
               data is dequeued. Clamped to [1, max_count] internally.
    \param[in] max_count: Maximum number of elements to return in total.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use \c STK_NO_WAIT for a non-blocking attempt.
    \return    Number of elements actually read (0 if timeout fired before trigger was reached).
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
size_t stk_pipe_read_bulk_triggered(stk_pipe_t   *pipe,
                                    void         *dst,
                                    size_t        trigger,
                                    size_t        max_count,
                                    stk_timeout_t timeout);

/*! \brief     Read at least \a trigger elements, then drain up to \a max_count, preserving
               the full outcome.
    \details   Identical to \c stk_pipe_read_bulk_triggered(), except the caller gets the raw
               \c stk_wait_result_t and the number of elements read is returned
               through \a read_count.
    \param[in] pipe: Pipe handle.
    \param[out] dst: Destination buffer; must hold at least \a max_count elements.
    \param[in] trigger: Minimum number of elements that must be available before any
               data is dequeued. Clamped to [1, max_count] internally.
    \param[in] max_count: Maximum number of elements to return in total.
    \param[out] read_count: Number of elements actually read (may be \c NULL if not needed).
               On a timeout or cancellation holds the (possibly zero) number of elements drained.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      \c STK_WAIT_RESULT_FAIL is also returned if \a dst is \c NULL.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_pipe_read_bulk_triggered_ex(stk_pipe_t   *pipe,
                                                  void         *dst,
                                                  size_t        trigger,
                                                  size_t        max_count,
                                                  size_t       *read_count,
                                                  stk_timeout_t timeout);

/*! \brief     Non-blocking variant of stk_pipe_read_bulk_triggered.
    \details   Returns immediately with however many elements are available, up to
               \a max_count. The trigger threshold is not enforced.
    \param[in] pipe: Pipe handle.
    \param[out] dst: Destination buffer.
    \param[in] max_count: Maximum number of elements to read.
    \return    Number of elements actually read.
    \warning   ISR-safe.
*/
size_t stk_pipe_tryread_bulk_triggered(stk_pipe_t *pipe, void *dst, size_t max_count);

/*! \brief     Discard all elements and reset the pipe to the empty state.
    \details   Any tasks blocked in Write() are woken so they can re-evaluate.
    \param[in] pipe: Pipe handle.
    \warning   Elements that were in the pipe are silently discarded.
    \warning   ISR-safe.
*/
void stk_pipe_reset(stk_pipe_t *pipe);

/*! \brief     Get the maximum number of elements the pipe can hold.
    \param[in] pipe: Pipe handle.
    \return    Construction-time capacity.
    \note      ISR-safe.
*/
size_t stk_pipe_get_capacity(const stk_pipe_t *pipe);

/*! \brief     Get the size of each element in bytes.
    \param[in] pipe: Pipe handle.
    \return    Construction-time element size.
    \note      ISR-safe.
*/
size_t stk_pipe_get_element_size(const stk_pipe_t *pipe);

/*! \brief     Get the current number of elements in the pipe.
    \param[in] pipe: Pipe handle.
    \return    Point-in-time snapshot of the element count.
    \note      ISR-safe on targets where a size_t-aligned read is atomic.
*/
size_t stk_pipe_get_count(const stk_pipe_t *pipe);

/*! \brief     Get the number of free slots currently available.
    \param[in] pipe: Pipe handle.
    \return    Point-in-time snapshot of the free-slot count.
    \note      ISR-safe.
*/
size_t stk_pipe_get_space(const stk_pipe_t *pipe);

/*! \brief     Check whether the pipe is currently empty.
    \param[in] pipe: Pipe handle.
    \return    True if the pipe contains no elements.
    \note      ISR-safe.
*/
bool stk_pipe_is_empty(const stk_pipe_t *pipe);

/*! \brief     Check whether the pipe is currently full.
    \param[in] pipe: Pipe handle.
    \return    True if the pipe contains \a capacity elements.
    \note      ISR-safe.
*/
bool stk_pipe_is_full(const stk_pipe_t *pipe);

/*! \brief     Verify that the backing storage is valid and the pipe is ready for use.
    \param[in] pipe: Pipe handle.
    \return    True if the pipe is ready for use.
    \note      ISR-safe.
*/
bool stk_pipe_is_storage_valid(const stk_pipe_t *pipe);

/*! \brief     Get a pointer to the raw element data buffer.
    \param[in] pipe: Pipe handle.
    \return    Pointer to the beginning of the backing byte buffer supplied at construction time.
    \note      ISR-safe.
*/
uint8_t *stk_pipe_get_buffer(stk_pipe_t *pipe);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::Pipe object wrapped by a \c stk_pipe_t handle.
    \param[in] pipe: Pipe handle obtained via \c stk_pipe_create().
    \return    Pointer to the wrapped \c stk::sync::Pipe instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::Pipe *stk_pipe_get_instance(stk_pipe_t *pipe);
#endif // __cplusplus

// ----- MessageQueue ----------------------------------------------------------

/*! \brief     A memory size (multiples of stk_word_t) required for a MessageQueue instance.
    \details   Covers the fixed-overhead fields of stk::sync::MessageQueue:
               six size_t members (buffer ptr, capacity, msg_size, count, head, tail)
               plus two ConditionVariable objects (cv_not_empty, cv_not_full) and
               optional debug-name word.
    \note      The backing data buffer is allocated separately by the caller and
               passed to stk_msgq_create() via the \a buf / \a buf_size parameters.
*/
#define STK_MSGQ_IMPL_SIZE (6U + (2U * STK_CV_IMPL_SIZE) + (STK_SYNC_DEBUG_NAMES ? 1U : 0U))

/*! \brief     Opaque memory container for a MessageQueue instance.
*/
typedef struct stk_msgq_mem_t {
    stk_word_t data[STK_MSGQ_IMPL_SIZE] __stk_c_aligned;
} stk_msgq_mem_t;

/*! \brief     Opaque handle to a MessageQueue instance.
*/
typedef struct stk_msgq_t stk_msgq_t;

/*! \def       STK_MSGQ_BUF_SIZE(capacity, msg_size)
    \brief     Compute the required data-buffer size (in bytes) for a MessageQueue.
    \param[in] capacity: Maximum number of messages.
    \param[in] msg_size: Size of each message in bytes.
    \note      Use this macro when declaring the \c uint8_t buffer passed to
               stk_msgq_create():
    \code
    #define MY_QUEUE_CAP     8
    #define MY_MSG_SIZE      sizeof(MyMsg_t)

    static uint8_t        s_msgq_buf[STK_MSGQ_BUF_SIZE(MY_QUEUE_CAP, MY_MSG_SIZE)];
    static stk_msgq_mem_t s_msgq_mem;
    stk_msgq_t *g_queue = stk_msgq_create(&s_msgq_mem,
                                           s_msgq_buf,  sizeof(s_msgq_buf),
                                           MY_QUEUE_CAP, MY_MSG_SIZE);
    \endcode
*/
#define STK_MSGQ_BUF_SIZE(capacity, msg_size) ((capacity) * (msg_size))

/*! \brief     Create a MessageQueue (using provided memory).
    \details   Constructs a stk::sync::MessageQueue in-place inside \a membuf.
               The queue will hold up to \a capacity messages, each \a msg_size bytes
               wide.  The backing storage for messages must be supplied by the caller
               via \a buf / \a buf_size.

    \param[in] membuf: Pointer to static memory container for the queue object.
    \param[in] buf: Pointer to the message data buffer.
               Must be at least \a capacity * \a msg_size bytes.
    \param[in] buf_size: Size of \a buf in bytes (used only for the safety assertion; must equal
               \a capacity * \a msg_size).
    \param[in] capacity: Maximum number of messages [1, 65534].
    \param[in] msg_size: Size of each individual message in bytes (>= 1).
    \return    MessageQueue handle, or NULL if any size assertion fails.

    \note      Convenience macro STK_MSGQ_BUF_SIZE(capacity, msg_size) computes
               the required \a buf_size.
    \note      Only available when kernel is compiled with \a KERNEL_SYNC mode enabled.
*/
stk_msgq_t *stk_msgq_create(stk_msgq_mem_t *const membuf,
                            uint8_t        *buf,
                            uint32_t        buf_size,
                            size_t          capacity,
                            size_t          msg_size);

/*! \brief     Create a MessageQueue with an explicit wait order (using provided memory).
    \details   Identical to stk_msgq_create(), except the policy used to select which blocked task is woken
               next is given by \a order. It applies to both waiting consumers (queue empty) and waiting
               producers (queue full).
    \param[in] membuf: Pointer to static memory container for the queue object.
    \param[in] buf: Pointer to the message data buffer.
               Must be at least \a capacity * \a msg_size bytes.
    \param[in] buf_size: Size of \a buf in bytes (must be >= \a capacity * \a msg_size).
    \param[in] capacity: Maximum number of messages [1, 65534].
    \param[in] msg_size: Size of each individual message in bytes (>= 1).
    \param[in] order: Wait order, STK_WAIT_ORDER_FIFO (arrival order) or STK_WAIT_ORDER_PRIORITY (highest task
               weight first, arrival order among equals). stk_msgq_create() uses STK_SYNC_WAIT_ORDER_DEFAULT
               (STK_WAIT_ORDER_AUTO unless overridden).
               The wait order can not be changed after the queue is created.
    \return    MessageQueue handle, or NULL if any size assertion fails.
    \see       stk_msgq_create, stk_wait_order_t
*/
stk_msgq_t *stk_msgq_create_ex(stk_msgq_mem_t *const membuf,
                               uint8_t        *buf,
                               uint32_t        buf_size,
                               size_t          capacity,
                               size_t          msg_size,
                               stk_wait_order_t order);

/*! \brief     Destroy a MessageQueue.
    \param[in] mq: MessageQueue handle.
    \note      Any tasks still blocked on Put/Get at destruction time are considered
               a logic error; an assertion is triggered in debug builds.
*/
void stk_msgq_destroy(stk_msgq_t *mq);

/*! \brief     Put a message into the queue.
    \details   Copies \a msg_size bytes from \a msg into the next available slot.
               Blocks if the queue is full until space becomes available or the
               timeout expires.
    \param[in] mq: MessageQueue handle.
    \param[in] msg: Pointer to the message payload (must be >= msg_size bytes).
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use \c STK_NO_WAIT for a non-blocking attempt.
    \return    True if the message was enqueued, False on timeout.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
bool stk_msgq_put(stk_msgq_t *mq, const void *msg, stk_timeout_t timeout);

/*! \brief      Put a message into the queue, preserving the full outcome.
    \details    Identical to \c stk_msgq_put(), except the caller gets the raw
                \c stk_wait_result_t instead of a collapsed bool.
    \param[in]  mq: MessageQueue handle.
    \param[in] msg: Pointer to the message payload (must be >= msg_size bytes).
    \param[in]  timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
                Use \c STK_NO_WAIT for a non-blocking attempt.
    \return     \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
                or \c STK_WAIT_RESULT_FAIL.
    \note       Nothing is enqueued on a non-signal result.
    \note       If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
                to convert a millisecond value to ticks for best portability across
                different tick rates.
    \warning    ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
stk_wait_result_t stk_msgq_put_ex(stk_msgq_t *mq, const void *msg, stk_timeout_t timeout);

/*! \brief     Attempt to put a message into the queue without blocking.
    \param[in] mq: MessageQueue handle.
    \param[in] msg: Pointer to the message payload.
    \return    True if enqueued, False if the queue was full.
    \warning   ISR-safe.
*/
bool stk_msgq_tryput(stk_msgq_t *mq, const void *msg);

/*! \brief     Put a message into the front of the queue (priority insert).
    \details   Copies \a msg_size bytes from \a msg into the slot immediately
               before the current read pointer, making it the next message
               that stk_msgq_get() will return. Blocks if the queue is full
               until space becomes available or the timeout expires.
    \param[in] mq: MessageQueue handle.
    \param[in] msg: Pointer to the message payload (must be >= msg_size bytes).
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use \c STK_NO_WAIT for a non-blocking attempt.
    \return    True if the message was enqueued at the front, False on timeout.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
bool stk_msgq_putfront(stk_msgq_t *mq, const void *msg, stk_timeout_t timeout);

/*! \brief      Put a message into the front of the queue, preserving the full outcome.
    \details    Identical to \c stk_msgq_putfront(), except the caller gets the raw
                \c stk_wait_result_t instead of a collapsed bool.
    \param[in]  mq: MessageQueue handle.
    \param[in] msg: Pointer to the message payload (must be >= msg_size bytes).
    \param[in]  timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
                Use \c STK_NO_WAIT for a non-blocking attempt.
    \return     \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
                or \c STK_WAIT_RESULT_FAIL.
    \note       Nothing is enqueued on a non-signal result.
    \note       If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
                to convert a millisecond value to ticks for best portability across
                different tick rates.
    \warning    ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
stk_wait_result_t stk_msgq_putfront_ex(stk_msgq_t *mq, const void *msg, stk_timeout_t timeout);

/*! \brief     Attempt to put a message into the front of the queue without blocking.
    \param[in] mq: MessageQueue handle.
    \param[in] msg: Pointer to the message payload.
    \return    True if enqueued at the front, False if the queue was full.
    \warning   ISR-safe.
*/
bool stk_msgq_tryputfront(stk_msgq_t *mq, const void *msg);

/*! \brief      Get a message from the queue.
    \details    Copies the oldest message into \a msg. Blocks if the queue is
                empty until a message arrives or the timeout expires.
    \param[in]  mq: MessageQueue handle.
    \param[out] msg: Destination buffer (must be >= msg_size bytes).
    \param[in]  timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
                Use \c STK_NO_WAIT for a non-blocking attempt.
    \return     True if a message was retrieved, False on timeout.
    \note       If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
                to convert a millisecond value to ticks for best portability across
                different tick rates.
    \warning    ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
bool stk_msgq_get(stk_msgq_t *mq, void *msg, stk_timeout_t timeout);

/*! \brief      Get a message from the queue, preserving the full outcome.
    \details    Identical to \c stk_msgq_get(), except the caller gets the raw
                \c stk_wait_result_t instead of a collapsed bool.
    \param[in]  mq: MessageQueue handle.
    \param[out] msg: Destination buffer (must be >= msg_size bytes).
    \param[in]  timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
                Use \c STK_NO_WAIT for a non-blocking attempt.
    \return     \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
                or \c STK_WAIT_RESULT_FAIL.
    \note       Nothing is copied on a non-signal result.
    \note       If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
                to convert a millisecond value to ticks for best portability across
                different tick rates.
    \warning    ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
stk_wait_result_t stk_msgq_get_ex(stk_msgq_t *mq, void *msg, stk_timeout_t timeout);

/*! \brief      Attempt to get a message from the queue without blocking.
    \param[in]  mq: MessageQueue handle.
    \param[out] msg: Destination buffer.
    \return     True if a message was retrieved, False if the queue was empty.
    \warning    ISR-safe.
*/
bool stk_msgq_tryget(stk_msgq_t *mq, void *msg);

/*! \brief      Peek at the next message to be delivered without removing it.
    \details    Copies \a msg_size bytes from the oldest slot into \a msg,
                leaving the message in place so that a subsequent
                stk_msgq_get() returns the same message.  Blocks if the
                queue is empty until a message is available or the timeout
                expires.
    \param[in]  mq: MessageQueue handle.
    \param[out] msg: Destination buffer (must be >= msg_size bytes).
    \param[in]  timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
                Use \c STK_NO_WAIT for a non-blocking attempt.
    \return     True if a message was peeked, False on timeout.
    \note       If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
                to convert a millisecond value to ticks for best portability across
                different tick rates.
    \warning    ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
bool stk_msgq_peek(stk_msgq_t *mq, void *msg, stk_timeout_t timeout);

/*! \brief      Peek at the next message without removing it, preserving the full outcome.
    \details    Identical to \c stk_msgq_peek(), except the caller gets the raw
                \c stk_wait_result_t instead of a collapsed bool.
    \param[in]  mq: MessageQueue handle.
    \param[out] msg: Destination buffer (must be >= msg_size bytes).
    \param[in]  timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
                Use \c STK_NO_WAIT for a non-blocking attempt.
    \return     \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
                or \c STK_WAIT_RESULT_FAIL.
    \note       Nothing is copied on a non-signal result.
    \note       If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
                to convert a millisecond value to ticks for best portability across
                different tick rates.
    \warning    ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
stk_wait_result_t stk_msgq_peek_ex(stk_msgq_t *mq, void *msg, stk_timeout_t timeout);

/*! \brief      Attempt to peek at the next message without blocking.
    \param[in]  mq: MessageQueue handle.
    \param[out] msg: Destination buffer (must be >= msg_size bytes).
    \return     True if a message was peeked, False if the queue was empty.
    \warning    ISR-safe.
*/
bool stk_msgq_trypeek(stk_msgq_t *mq, void *msg);

/*! \brief      Peek at the most recently front-inserted message without removing it.
    \details    Copies \a msg_size bytes from the front slot (i.e. the message
                that stk_msgq_putfront() most recently placed) into \a msg,
                leaving the message in the queue.  Blocks if the queue is
                empty until a message is available or the timeout expires.
    \param[in]  mq: MessageQueue handle.
    \param[out] msg: Destination buffer (must be >= msg_size bytes).
    \param[in]  timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
                Use \c STK_NO_WAIT for a non-blocking attempt.
    \return     True if a message was peeked, False on timeout.
    \note       If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
                to convert a millisecond value to ticks for best portability across
                different tick rates.
    \warning    ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
bool stk_msgq_peekfront(stk_msgq_t *mq, void *msg, stk_timeout_t timeout);

/*! \brief      Peek at the front-inserted message without removing it, preserving the full outcome.
    \details    Identical to \c stk_msgq_peekfront(), except the caller gets the raw
                \c stk_wait_result_t instead of a collapsed bool.
    \param[in]  mq: MessageQueue handle.
    \param[out] msg: Destination buffer (must be >= msg_size bytes).
    \param[in]  timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
                Use \c STK_NO_WAIT for a non-blocking attempt.
    \return     \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
                or \c STK_WAIT_RESULT_FAIL.
    \note       Nothing is copied on a non-signal result.
    \note       If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
                to convert a millisecond value to ticks for best portability across
                different tick rates.
    \warning    ISR-safe only with \a timeout = \c STK_NO_WAIT.
*/
stk_wait_result_t stk_msgq_peekfront_ex(stk_msgq_t *mq, void *msg, stk_timeout_t timeout);

/*! \brief      Attempt to peek at the front message without blocking.
    \param[in]  mq: MessageQueue handle.
    \param[out] msg: Destination buffer (must be >= msg_size bytes).
    \return     True if a message was peeked, False if the queue was empty.
    \warning    ISR-safe.
*/
bool stk_msgq_trypeekfront(stk_msgq_t *mq, void *msg);

/*! \brief     Discard all messages and reset the queue to the empty state.
    \details   Tasks blocked in Put() are woken so they can re-enqueue into the
               now-empty queue.
    \param[in] mq: MessageQueue handle.
    \warning   Messages that were in the queue are silently discarded.
    \warning   ISR-safe.
*/
void stk_msgq_reset(stk_msgq_t *mq);

/*! \brief     Get the maximum number of messages the queue can hold.
    \param[in] mq: MessageQueue handle.
    \return    Construction-time capacity.
    \note      ISR-safe.
*/
size_t stk_msgq_get_capacity(const stk_msgq_t *mq);

/*! \brief     Get the size of each message in bytes.
    \param[in] mq: MessageQueue handle.
    \return    Construction-time message size.
    \note      ISR-safe.
*/
size_t stk_msgq_get_msg_size(const stk_msgq_t *mq);

/*! \brief     Get the current number of messages waiting in the queue.
    \param[in] mq: MessageQueue handle.
    \return    Point-in-time snapshot of the message count.
    \note      ISR-safe on targets where a size_t-aligned read is atomic.
*/
size_t stk_msgq_get_count(const stk_msgq_t *mq);

/*! \brief     Get the number of free slots currently available.
    \param[in] mq: MessageQueue handle.
    \return    Point-in-time snapshot of the free-slot count.
    \note      ISR-safe.
*/
size_t stk_msgq_get_space(const stk_msgq_t *mq);

/*! \brief     Check whether the queue is currently empty.
    \param[in] mq: MessageQueue handle.
    \return    True if the queue contains no messages.
    \note      ISR-safe.
*/
bool stk_msgq_is_empty(const stk_msgq_t *mq);

/*! \brief     Get a pointer to the raw message data buffer.
    \param[in] mq: MessageQueue handle.
    \return    Pointer to the beginning of the backing byte buffer supplied
               at construction time.
    \note      ISR-safe.
*/
uint8_t *stk_msgq_get_buffer(stk_msgq_t *mq);

/*! \brief     Check whether the queue is currently full.
    \param[in] mq: MessageQueue handle.
    \return    True if the queue contains \a capacity messages.
    \note      ISR-safe.
*/
bool stk_msgq_is_full(const stk_msgq_t *mq);

/*! \brief     Verify that the backing storage is valid and the queue is ready for use.
    \details   Always true for queues constructed with a non-NULL buffer.
               Useful as a post-construction sanity check in no-exceptions
               environments; stk_msgq_create() returning NULL already covers
               the primary failure path.
    \param[in] mq: MessageQueue handle.
    \return    True if the queue is ready for use.
    \note      ISR-safe.
*/
bool stk_msgq_is_storage_valid(const stk_msgq_t *mq);

/*! \brief     Change the policy used by the MessageQueue to select which blocked task is served next.
    \param[in] mq: MessageQueue handle.
    \param[in] order: Wait order, see \a stk_wait_order_t. Default is STK_WAIT_ORDER_AUTO.
    \note      Applies to both waiting receivers (queue empty) and waiting senders (queue full).
    \note      Safe at any time: the wait lists are never pre-sorted, the policy is applied at wake time.
    \note      Does not affect the order of the messages in the queue.
    \see       stk_get_default_wait_order
*/
void stk_msgq_set_wait_order(stk_msgq_t *mq, stk_wait_order_t order);

/*! \brief     Get the wait order configured for the MessageQueue.
    \param[in] mq: MessageQueue handle.
    \return    Wait order as configured, which may be STK_WAIT_ORDER_AUTO (resolved when a waiter is selected).
*/
stk_wait_order_t stk_msgq_get_wait_order(const stk_msgq_t *mq);

/*! \brief     Get id of the task which is served next, i.e. the one that would be woken (see stk_msgq_get_wait_order()).
    \param[in] mq: MessageQueue handle.
    \return    Task id of the next waiter, or 0 (no task) if nobody is waiting. Receivers (blocked in
               stk_msgq_get() / stk_msgq_peek()) are reported first, otherwise senders (blocked in
               stk_msgq_put() / stk_msgq_putfront()): only one kind of task can be blocked at a time.
    \note      Read-only introspection. The call runs inside a critical section, but the result is a
               snapshot and may be stale by the time the caller acts on it.
    \warning   Requires a running kernel if the wait order is STK_WAIT_ORDER_AUTO and more than one task is waiting.
*/
stk_tid_t stk_msgq_get_next_waiter(const stk_msgq_t *mq);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::MessageQueue object wrapped by a \c stk_msgq_t handle.
    \param[in] mq: MessageQueue handle obtained via \c stk_msgq_create().
    \return    Pointer to the wrapped \c stk::sync::MessageQueue instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::MessageQueue *stk_msgq_get_instance(stk_msgq_t *mq);
#endif // __cplusplus

// ----- RWMutex (Reader-Writer Lock) ------------------------------------------

/*! \brief     A memory size (multiples of stk_word_t) required for RWMutex instance.
*/
#define STK_RWMUTEX_IMPL_SIZE (19U + (STK_SYNC_DEBUG_NAMES ? 3U : 0U))

/*! \brief     Opaque memory container for an RWMutex instance.
*/
typedef struct stk_rwmutex_mem_t {
    stk_word_t data[STK_RWMUTEX_IMPL_SIZE] __stk_c_aligned;
} stk_rwmutex_mem_t;

/*! \brief     Opaque handle to an RWMutex instance.
*/
typedef struct stk_rwmutex_t stk_rwmutex_t;

/*! \brief     Create an RWMutex (using provided memory).
    \param[in] membuf: Pointer to static memory container.
    \return    RWMutex handle.
*/
stk_rwmutex_t *stk_rwmutex_create(stk_rwmutex_mem_t *const membuf);

/*! \brief     Create an RWMutex with an explicit writer wait order (using provided memory).
    \details   Identical to stk_rwmutex_create(), except the policy used to select which waiting writer is
               served next when the lock becomes free is given by \a order. Waiting readers are always
               released together, so the order applies to writers only. Writer preference over readers
               is the same for every order.
    \param[in] membuf: Pointer to static memory container.
    \param[in] order: Writer wait order, STK_WAIT_ORDER_FIFO (arrival order) or STK_WAIT_ORDER_PRIORITY (highest task
               weight first, arrival order among equals). stk_rwmutex_create() uses STK_SYNC_WAIT_ORDER_DEFAULT
               (STK_WAIT_ORDER_AUTO unless overridden). The wait order can not be changed after the RWMutex is created.
    \return    RWMutex handle.
    \see       stk_rwmutex_create, stk_wait_order_t
*/
stk_rwmutex_t *stk_rwmutex_create_ex(stk_rwmutex_mem_t *const membuf, stk_wait_order_t order);

/*! \brief     Destroy an RWMutex.
    \param[in] rw: RWMutex handle.
*/
void stk_rwmutex_destroy(stk_rwmutex_t *rw);

/*! \brief     Acquire the lock for shared reading. Blocks until available.
    \details   Blocks if a writer is currently active or writers are waiting
               (Writer Preference Policy).
    \param[in] rw: RWMutex handle.
*/
void stk_rwmutex_read_lock(stk_rwmutex_t *rw);

/*! \brief     Try to acquire the read lock without blocking.
    \param[in] rw: RWMutex handle.
    \return    True if the read lock was acquired, False if a writer is active or waiting.
*/
bool stk_rwmutex_try_read_lock(stk_rwmutex_t *rw);

/*! \brief     Try to acquire the read lock with a timeout.
    \param[in] rw: RWMutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use STK_NO_WAIT for non-blocking.
    \return    True if acquired, False on timeout.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
*/
bool stk_rwmutex_timed_read_lock(stk_rwmutex_t *rw, stk_timeout_t timeout);

/*! \brief     Try to acquire the read lock with a timeout, preserving the full outcome.
    \details   Identical to \c stk_rwmutex_timed_read_lock(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool.
    \param[in] rw: RWMutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use STK_NO_WAIT for non-blocking.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      \c STK_WAIT_RESULT_SIGNAL means "lock acquired".
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_rwmutex_timed_read_lock_ex(stk_rwmutex_t *rw, stk_timeout_t timeout);

/*! \brief     Release the shared reader lock.
    \details   If this is the last active reader, waiting writers are notified.
    \param[in] rw: RWMutex handle.
*/
void stk_rwmutex_read_unlock(stk_rwmutex_t *rw);

/*! \brief     Acquire the lock for exclusive writing. Blocks until available.
    \details   Blocks until all active readers have released their locks and no
               other writer is active.
    \param[in] rw: RWMutex handle.
*/
void stk_rwmutex_lock(stk_rwmutex_t *rw);

/*! \brief     Try to acquire the write lock without blocking.
    \param[in] rw: RWMutex handle.
    \return    True if the exclusive lock was acquired, False otherwise.
*/
bool stk_rwmutex_trylock(stk_rwmutex_t *rw);

/*! \brief     Try to acquire the write lock with a timeout.
    \param[in] rw: RWMutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use STK_NO_WAIT for non-blocking.
    \return    True if acquired, False on timeout.
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
*/
bool stk_rwmutex_timed_lock(stk_rwmutex_t *rw, stk_timeout_t timeout);

/*! \brief     Try to acquire the write lock with a timeout, preserving the full outcome.
    \details   Identical to \c stk_rwmutex_timed_lock(), except the caller gets the raw
               \c stk_wait_result_t instead of a collapsed bool.
    \param[in] rw: RWMutex handle.
    \param[in] timeout: Maximum time to wait in OS ticks or \a STK_WAIT_INFINITE.
               Use STK_NO_WAIT for non-blocking.
    \return    \c STK_WAIT_RESULT_SIGNAL, \c STK_WAIT_RESULT_TIMEOUT, \c STK_WAIT_RESULT_CANCELED,
               or \c STK_WAIT_RESULT_FAIL.
    \note      \c STK_WAIT_RESULT_SIGNAL means "lock acquired".
    \note      If OS tick rate is 1 kHz then 1 tick = 1 ms. Use \c stk_ticks_from_ms()
               to convert a millisecond value to ticks for best portability across
               different tick rates.
    \warning   ISR-safe only with timeout = \c STK_NO_WAIT, ISR-unsafe otherwise.
*/
stk_wait_result_t stk_rwmutex_timed_lock_ex(stk_rwmutex_t *rw, stk_timeout_t timeout);

/*! \brief     Release the exclusive writer lock.
    \details   Prioritizes waking waiting writers. If none are waiting, all
               waiting readers are woken (Writer Preference Policy).
    \param[in] rw: RWMutex handle.
*/
void stk_rwmutex_unlock(stk_rwmutex_t *rw);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::RWMutex object wrapped by a \c stk_rwmutex_t handle.
    \param[in] rw: RWMutex handle obtained via \c stk_rwmutex_create().
    \return    Pointer to the wrapped \c stk::sync::RWMutex instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::RWMutex *stk_rwmutex_get_instance(stk_rwmutex_t *rw);
#endif // __cplusplus

// ----- Barrier -----------------------------------------------------------------

/*! \brief     A memory size (multiples of stk_word_t) required for Barrier instance.
    \note      Composed of one Mutex (\a STK_MUTEX_IMPL_SIZE), one ConditionVariable
               (\a STK_CV_IMPL_SIZE), three uint32_t counters (threshold, count,
               generation), plus Barrier's own debug name if enabled.
*/
#define STK_BARRIER_IMPL_SIZE (STK_MUTEX_IMPL_SIZE + STK_CV_IMPL_SIZE + 4U + (STK_SYNC_DEBUG_NAMES ? 1U : 0U))

/*! \brief     Opaque memory container for a Barrier instance.
*/
typedef struct stk_barrier_mem_t {
    stk_word_t data[STK_BARRIER_IMPL_SIZE] __stk_c_aligned;
} stk_barrier_mem_t;

/*! \brief     Opaque handle to a Barrier instance.
*/
typedef struct stk_barrier_t stk_barrier_t;

/*! \brief     Create a Barrier (using provided memory).
    \param[in] membuf: Pointer to static memory container.
    \param[in] count: Number of tasks that must call \c stk_barrier_wait() before any of
               them is released. Must not be 0.
    \return    Barrier handle.
*/
stk_barrier_t *stk_barrier_create(stk_barrier_mem_t *const membuf, uint32_t count);

/*! \brief     Destroy a Barrier.
    \param[in] barrier: Barrier handle.
*/
void stk_barrier_destroy(stk_barrier_t *barrier);

/*! \brief     Outcome of a stk_barrier_wait_ex() call.
    \note      It is a direct match for stk::sync::Barrier::EResult.
*/
typedef enum stk_barrier_result_t {
    STK_BARRIER_RELEASED     = 0, //!< Released because the barrier tripped; this task was not the last arrival.
    STK_BARRIER_LAST_ARRIVAL = 1, //!< This task was the last arrival and tripped the barrier.
    STK_BARRIER_CANCELED     = 2, //!< Wait was cancelled before the barrier tripped; this task's arrival
                                   //!< was rolled back and does not count toward the generation it was waiting on.
    STK_BARRIER_DELETED      = 3, //!< The barrier was destroyed while this task was waiting: it must not be used any more.
    STK_BARRIER_FAILED       = 4  //!< The kernel rejected the wait (e.g. the scheduler is locked or KERNEL_SYNC is not enabled);
                                   //!< the arrival was rolled back.
} stk_barrier_result_t;

/*! \brief     Block the calling task until \a count tasks have called \c stk_barrier_wait().
    \details   Once the last task arrives, all currently waiting tasks are woken up and the
               barrier resets itself so it can be reused for the next round.
    \param[in] barrier: Barrier handle.
    \note      Cannot report a cancellation - returns False the same as a normal (non-last)
               release. Use \c stk_barrier_wait_ex() to tell the two apart.
    \warning   ISR-unsafe.
    \return    True if the calling task was the last one to arrive (and thus released the
               others), False if the calling task was one of the released waiters.
*/
bool stk_barrier_wait(stk_barrier_t *barrier);

/*! \brief     Block the calling task until \a count tasks have arrived, preserving the
               full outcome.
    \details   Identical to \c stk_barrier_wait(), except the caller can distinguish a
               normal release, being the last arrival, and a cancellation.
    \param[in] barrier: Barrier handle.
    \return    \c STK_BARRIER_LAST_ARRIVAL, \c STK_BARRIER_RELEASED, \c STK_BARRIER_CANCELED,
               \c STK_BARRIER_DELETED or \c STK_BARRIER_FAILED.
    \warning   ISR-unsafe.
*/
stk_barrier_result_t stk_barrier_wait_ex(stk_barrier_t *barrier);

/*! \brief     Get the number of tasks required to trip the barrier.
    \param[in] barrier: Barrier handle.
    \return    Construction-time threshold.
    \note      ISR-safe.
*/
uint32_t stk_barrier_get_threshold(const stk_barrier_t *barrier);

#ifdef __cplusplus
/*! \brief     Get the underlying C++ \c stk::sync::Barrier object wrapped by a \c stk_barrier_t handle.
    \param[in] barrier: Barrier handle obtained via \c stk_barrier_create().
    \return    Pointer to the wrapped \c stk::sync::Barrier instance. Never \c NULL for a valid handle.
    \note      C++ callers only (guarded by \c __cplusplus); not part of the C ABI.
*/
extern "C" stk::sync::Barrier *stk_barrier_get_instance(stk_barrier_t *barrier);
#endif // __cplusplus

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
namespace stk {
/*! \brief     Construct object T in-place inside a C memory container.
    \details   Compile-time checks that the container is large and aligned enough
               for T, run-time check that the actual storage address is aligned.
    \param[in] mem: Memory container (stk_*_mem_t), must expose a \c data member.
    \param[in] args: Constructor arguments of T.
    \return    Pointer to the constructed object.
*/
template <typename T, typename Mem, typename... Args>
static inline T *ConstructIn(Mem &mem, Args &&... args)
{
    STK_STATIC_ASSERT_DESC((sizeof(T) <= sizeof(Mem)),
        "stk_*_mem_t is too small for the C++ object");
    STK_STATIC_ASSERT_DESC((alignof(T) <= alignof(Mem)),
        "stk_*_mem_t is not sufficiently aligned for the C++ object");

    STK_ASSERT((reinterpret_cast<uintptr_t>(mem.data) % alignof(T)) == 0U);

    return new (static_cast<void *>(mem.data)) T(static_cast<Args &&>(args)...);
}
} // namespace stk
#endif // __cplusplus

/** @} */

#endif /* STK_C_H_ */
