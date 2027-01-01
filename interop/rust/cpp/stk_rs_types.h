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
#if defined(STK_MPU_STACK_GUARD) && STK_MPU_STACK_GUARD
#error "The Rust interface does not support STK_MPU_STACK_GUARD (stack alignment)"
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
};

//! Platform events forwarded to Rust functions.
class EventOverrider final : public stk::IPlatform::IEventOverrider
{
public:
    typedef bool (*SleepFn)(const void *, uint32_t);
    typedef bool (*HardFaultFn)(const void *);

    EventOverrider(SleepFn sleep, HardFaultFn fault, const void *arg) : m_sleep(sleep), m_fault(fault), m_arg(arg) {}
    bool OnSleep(stk::Timeout sleep_ticks) override { return m_sleep(m_arg, static_cast<uint32_t>(sleep_ticks)); }
    bool OnHardFault() override { return m_fault(m_arg); }

private:
    SleepFn     m_sleep;
    HardFaultFn m_fault;
    const void *m_arg;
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
