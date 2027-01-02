/*
 * SuperTinyKernel(TM) RTOS: Rust interface, C++ types instantiated on behalf of Rust.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 * License: MIT License, see LICENSE for a full text.
 */
#ifndef STK_RS_TYPES_H_
#define STK_RS_TYPES_H_

#include <stk.h>
#include <time/stk_time_util.h>
#if STK_RS_HAS_SYNC
#include <sync/stk_sync.h>
#include <memory/stk_memory.h>
#include <time/stk_time.h>
#endif

#ifdef _STK_CORTEX_M_TRUSTZONE_NON_SECURE
#error "The Rust interface does not support TrustZone Non-Secure builds"
#endif
#if STK_MPU && !STK_RS_MPU
#error "STK_MPU=1: enable it with the mpu feature of the stk crate"
#endif
#if STK_MPU_STACK_GUARD && !STK_RS_MPU_STACK_GUARD
#error "STK_MPU_STACK_GUARD=1: enable it with the mpu-stack-guard feature of the stk crate"
#endif

#if STK_RS_HAS_TLS && STK_TLS_PREFER_REGISTER && !defined(_STK_ARCH_RISC_V)
// r9 would have to be reserved in every translation unit, the Rust ones included
#error "The Rust interface requires STK_TLS_PREFER_REGISTER=0 on this architecture"
#endif

#if STK_EXTERNAL_TICK && !STK_RS_EXTERNAL_TICK
#error "STK_EXTERNAL_TICK=1: enable it with the external-tick feature of the stk crate"
#endif
#if STK_RS_EXTERNAL_TICK && STK_TICKLESS_IDLE && !STK_RS_TICKLESS
#error "external-tick with STK_TICKLESS_IDLE=1 requires the tickless feature"
#endif

namespace stk_rs {

typedef void (*UserFn)(const void *);
typedef void (*Thunk)(UserFn fn, const void *arg);
typedef void (*DeadlineFn)(const void *fn, uint32_t duration);

//! User task whose entry, argument and stack are owned by Rust.
class Task final : public stk::ITask
{
public:
    Task(Thunk thunk, UserFn fn, const void *arg, stk::Word *stack, size_t words, stk::EAccessMode mode)
        : m_thunk(thunk), m_fn(fn), m_arg(arg), m_stack(stack), m_words(words), m_name(nullptr),
          m_weight(stk::DEFAULT_WEIGHT), m_mode(mode), m_missed(nullptr), m_missed_fn(nullptr),
          m_exit(nullptr), m_exit_fn(nullptr), m_exit_arg(nullptr)
    {}

#if STK_ARCH_CPU_COUNT > 1
    //! AMP: the first core which adds the task owns it for good, two kernels must never share a stack.
    bool BindToCore(uint8_t core)
    {
        const stk::hw::CriticalSection::ScopedLock guard;
        if (m_core == NO_CORE)
        {
            m_core = core;
        }
        return (m_core == core);
    }
#endif

#if STK_MPU
    //! Gives the task its MPU regions and the stack guard. Before the task is added.
    void SetMpuRegions(const stk::MpuRegionConfig *regions, size_t count)
    {
        m_regions = stk::MpuRegionList(regions, count);
        m_guarded = true;
    }
    // null: the driver applies neither regions nor a stack guard to the task
    const stk::MpuRegionList *GetMpuRegions() const override { return (m_guarded ? &m_regions : nullptr); }
#endif

    const stk::Word *GetStack() const override { return m_stack; }
    size_t GetStackSize() const override { return m_words; }
    stk::EAccessMode GetAccessMode() const override { return m_mode; }
    stk::Weight GetWeight() const override { return m_weight; }
    const char *GetTraceName() const override { return m_name; }

    void SetWeight(stk::Weight weight) { m_weight = weight; }
    void SetName(const char *name) { m_name = name; }
    void SetDeadlineHandler(DeadlineFn thunk, const void *fn)
    {
        m_missed    = thunk;
        m_missed_fn = fn;
    }
    //! Must not be preempted by OnExit(): call in a critical section.
    void SetExitHandler(Thunk thunk, UserFn fn, const void *arg)
    {
        m_exit     = thunk;
        m_exit_fn  = fn;
        m_exit_arg = arg;
    }

private:
#if STK_ARCH_CPU_COUNT > 1
    static const uint8_t NO_CORE = 0xFFU;
    uint8_t m_core = NO_CORE;
#endif
    void Run() override { m_thunk(m_fn, m_arg); }
    void OnExit() override // dynamic only, storage is static so nothing to release
    {
        if (m_exit != nullptr)
        {
            m_exit(m_exit_fn, m_exit_arg);
        }
    }
    void OnDeadlineMissed(uint32_t duration) override // hrt only
    {
        if (m_missed != nullptr)
        {
            m_missed(m_missed_fn, duration);
        }
    }

    Thunk             m_thunk;
    UserFn            m_fn;
    const void       *m_arg;
    stk::Word        *m_stack;
    size_t            m_words;
    const char       *m_name;
    stk::Weight       m_weight;
    stk::EAccessMode  m_mode;
    DeadlineFn        m_missed;
    const void       *m_missed_fn;
    Thunk             m_exit;
    UserFn            m_exit_fn;
    const void       *m_exit_arg;
#if STK_MPU
    stk::MpuRegionList m_regions{nullptr, 0U};
    bool               m_guarded = false;
#endif
};

#if STK_MPU
//! Fault state passed to Rust, layout of `stk::mpu::Fault`.
struct Fault
{
    uint32_t pc;
    uint32_t lr;
    uint32_t cfsr;
    uint32_t mmfar;
    bool     mmfar_valid;
};
#endif

//! Platform events forwarded to Rust functions.
class EventOverrider final : public stk::IPlatform::IEventOverrider
{
public:
    typedef bool (*SleepFn)(const void *, uint32_t);
    typedef bool (*HardFaultFn)(const void *);

#if STK_MPU
    typedef bool (*ConfigureMpuFn)(const void *, const stk::MpuRegionConfig **, size_t *, uint32_t *);
    typedef bool (*ExceptionFn)(const void *, uint8_t, uintptr_t, const Fault *);
#endif

    EventOverrider(SleepFn sleep, HardFaultFn fault, const void *arg) : m_sleep(sleep), m_fault(fault), m_arg(arg) {}
#if STK_MPU
    void SetMpuHandlers(ConfigureMpuFn configure, ExceptionFn exception)
    {
        m_configure = configure;
        m_exception = exception;
    }

    const stk::MpuConfig *OnConfigureMpu() const override
    {
        const stk::MpuRegionConfig *regions = nullptr;
        size_t count = 0U;
        uint32_t mode = 0U;
        if ((m_configure == nullptr) || !m_configure(m_arg, &regions, &count, &mode))
        {
            return nullptr;
        }
        m_config.regions = stk::MpuRegionList(regions, count);
        m_config.mode    = mode;
        return &m_config;
    }

    bool OnException(stk::EHwException exc_id, stk::TId tid, const struct stk::FaultContext *const ctx) override
    {
        if (m_exception == nullptr)
        {
            return false;
        }
        const Fault fault = { static_cast<uint32_t>(ctx->frame.PC), static_cast<uint32_t>(ctx->frame.LR),
                              static_cast<uint32_t>(ctx->CFSR), static_cast<uint32_t>(ctx->MMFAR),
                              ctx->mmfar_valid };
        return m_exception(m_arg, static_cast<uint8_t>(exc_id), tid.Value, &fault);
    }
#endif
    bool OnSleep(stk::Timeout sleep_ticks) override { return m_sleep(m_arg, static_cast<uint32_t>(sleep_ticks)); }
    bool OnHardFault() override { return m_fault(m_arg); }

private:
    SleepFn     m_sleep;
    HardFaultFn m_fault;
    const void *m_arg;
#if STK_MPU
    ConfigureMpuFn         m_configure = nullptr;
    ExceptionFn            m_exception = nullptr;
    mutable stk::MpuConfig m_config;
#endif
};

#if STK_RS_HAS_SYNC
//! Software timer calling a Rust function.
class Timer final : public stk::time::TimerHost::Timer
{
public:
    Timer(UserFn thunk, const void *arg) : m_thunk(thunk), m_arg(arg) {}
    void OnExpired(stk::time::TimerHost *) override { m_thunk(m_arg); }

private:
    UserFn      m_thunk;
    const void *m_arg;
};

typedef stk::sync::SemaphoreT<uint16_t>  Semaphore;
typedef stk::sync::EventFlagsT<uint32_t> EventFlags;
#endif

} // namespace stk_rs

#endif
