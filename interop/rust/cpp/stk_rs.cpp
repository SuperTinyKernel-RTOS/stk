/*
 * SuperTinyKernel(TM) RTOS: Rust interface, C++ side.
 *
 * Every function here is a direct call into the native C++ API (no registry, no handle tables). It is only the
 * language boundary; with cross-language LTO it is inlined into the Rust caller.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 * License: MIT License, see LICENSE for a full text.
 */
#include "stk_rs_types.h"
#include "arch/stk_arch_common.h" // STK_ARCH_GET_CPU_ID
#include <new>

using namespace stk;

extern "C" __attribute__((noreturn)) void stk_rs_no_kernel();

namespace {

typedef Kernel<STK_RS_MODE, STK_RS_MAX_TASKS, STK_RS_STRATEGY, PlatformDefault> KernelType;

// AMP: every core runs its own kernel instance, single-core builds have one
constexpr size_t CPU_COUNT = STK_ARCH_CPU_COUNT;

inline size_t CpuId() { return ((CPU_COUNT > 1U) ? static_cast<size_t>(STK_ARCH_GET_CPU_ID()) : 0U); }

// constructed on request in static storage: a Rust firmware does not necessarily run C++ static constructors
alignas(KernelType) uint8_t s_kernel_mem[CPU_COUNT][sizeof(KernelType)];
KernelType *s_kernels[CPU_COUNT] = {};

alignas(stk_rs::EventOverrider) uint8_t s_overrider_mem[CPU_COUNT][sizeof(stk_rs::EventOverrider)];

// kernel of the calling core, nullptr if it has none
inline KernelType *FindKernel() { return s_kernels[CpuId()]; }

// a Rust Kernel handle may have travelled to a core which did not create a kernel of its own
inline KernelType *ThisKernel()
{
    KernelType *const kernel = FindKernel();
    if ((CPU_COUNT > 1U) && (kernel == nullptr))
    {
        stk_rs_no_kernel();
    }
    return kernel;
}

inline Timeout ToTimeout(uint32_t ticks)
{
    return ((ticks >= static_cast<uint32_t>(WAIT_INFINITE)) ? WAIT_INFINITE : static_cast<Timeout>(ticks));
}

// IKernelService::GetInstance() is null until Kernel::Initialize(): refuse with a Rust panic instead
inline void RequireKernel()
{
#if STK_MPU
    // the kernel object is privileged memory, and unprivileged code is a task of an initialized kernel
    if (!hw::IsPrivilegedContext())
    {
        return;
    }
#endif
    const KernelType *const kernel = FindKernel();
    if ((kernel == nullptr) || (kernel->GetState() == IKernel::KSTATE_INACTIVE))
    {
        stk_rs_no_kernel();
    }
}

inline IKernelService *Service()
{
    RequireKernel();
    return IKernelService::GetInstance();
}

} // namespace

extern "C" {

// note: only referenced if a pure virtual function is called during construction/destruction
__attribute__((weak)) void __cxa_pure_virtual() { for (;;) {} }

// ---- once ------------------------------------------------------------------
bool stk_rs_claim(uint8_t *flag)
{
    const hw::CriticalSection::ScopedLock guard;
    const bool first = (*flag == 0U);
    *flag = 1U;
    return first;
}

void stk_rs_release(uint8_t *flag)
{
    const hw::CriticalSection::ScopedLock guard;
    *flag = 0U;
}

// ---- kernel ----------------------------------------------------------------
uint32_t stk_rs_cpu_id() { return static_cast<uint32_t>(CpuId()); }
void stk_rs_kernel_create() { s_kernels[CpuId()] = ::new (s_kernel_mem[CpuId()]) KernelType(); }
void stk_rs_kernel_initialize(uint32_t period_us) { ThisKernel()->Initialize(period_us); }
void stk_rs_kernel_start() { ThisKernel()->Start(); }
void stk_rs_kernel_set_event_overrider(stk_rs::EventOverrider::SleepFn sleep,
                                       stk_rs::EventOverrider::HardFaultFn fault, const void *arg)
{
    ThisKernel()->GetPlatform()->SetEventOverrider(::new (s_overrider_mem[CpuId()]) stk_rs::EventOverrider(sleep, fault, arg));
}
#if STK_MPU
void stk_rs_kernel_set_mpu_handlers(stk_rs::EventOverrider::ConfigureMpuFn configure,
                                    stk_rs::EventOverrider::ExceptionFn exception)
{
    // the object of stk_rs_kernel_set_event_overrider(), which was called just before
    reinterpret_cast<stk_rs::EventOverrider *>(s_overrider_mem[CpuId()])->SetMpuHandlers(configure, exception);
}
#endif
#if STK_MPU_STACK_GUARD
void stk_rs_task_set_mpu_regions(stk_rs::Task *t, const MpuRegionConfig *regions, size_t count)
{
    t->SetMpuRegions(regions, count);
}
#endif
uint8_t stk_rs_kernel_state() { return static_cast<uint8_t>(ThisKernel()->GetState()); }
int8_t stk_rs_kernel_add_task(stk_rs::Task *t)
{
#if STK_ARCH_CPU_COUNT > 1
    if (!t->BindToCore(static_cast<uint8_t>(CpuId())))
    {
        return static_cast<int8_t>(ADD_FAIL_DUPLICATE);
    }
#endif
    return static_cast<int8_t>(ThisKernel()->AddTask(t));
}
int8_t stk_rs_kernel_add_task_hrt(stk_rs::Task *t, uint32_t period, uint32_t deadline, uint32_t delay)
{
#if STK_ARCH_CPU_COUNT > 1
    if (!t->BindToCore(static_cast<uint8_t>(CpuId())))
    {
        return static_cast<int8_t>(ADD_FAIL_DUPLICATE);
    }
#endif
    return static_cast<int8_t>(ThisKernel()->AddTask(t, ToTimeout(period), ToTimeout(deadline), ToTimeout(delay)));
}
void stk_rs_task_set_deadline_handler(stk_rs::Task *t, stk_rs::DeadlineFn thunk, const void *fn)
{
    t->SetDeadlineHandler(thunk, fn);
}
void stk_rs_task_set_exit_handler(stk_rs::Task *t, stk_rs::Thunk thunk, stk_rs::UserFn fn, const void *arg)
{
    const hw::CriticalSection::ScopedLock guard; // OnExit() fires from the tick
    t->SetExitHandler(thunk, fn, arg);
}
void stk_rs_kernel_remove_task(stk_rs::Task *t) { ThisKernel()->RemoveTask(t); }
void stk_rs_kernel_schedule_removal(stk_rs::Task *t) { ThisKernel()->ScheduleTaskRemoval(t); }
int8_t stk_rs_kernel_suspend_task(stk_rs::Task *t) { return static_cast<int8_t>(ThisKernel()->SuspendTask(t)); }
int8_t stk_rs_kernel_resume_task(stk_rs::Task *t) { return static_cast<int8_t>(ThisKernel()->ResumeTask(t)); }
void stk_rs_kernel_cancel_wait(stk_rs::Task *t) { ThisKernel()->CancelTaskWait(t); }
struct stk_rs_task_info
{
    const ITask *task;
    uintptr_t    id;
    const char  *name;
    size_t       stack_words;
    bool         privileged;
};

size_t stk_rs_kernel_tasks(stk_rs_task_info *out, size_t capacity)
{
    // full size: EnumerateTasks() looks at as many task slots as the array holds, a shorter one would miss tasks
    ITask *tasks[STK_RS_MAX_TASKS];

    // one critical section, so that no task leaves the kernel while it is being described
    const hw::CriticalSection::ScopedLock cs_;

    size_t count = ThisKernel()->EnumerateTasks(ArrayView<ITask *>(tasks));
    if (count > capacity)
    {
        count = capacity;
    }

    for (size_t i = 0U; i < count; ++i)
    {
        const ITask *const task = tasks[i];

        out[i].task        = task;
        out[i].id          = GetTidFromUserTask(task).Value;
        out[i].name        = task->GetTraceName();
        out[i].stack_words = task->GetStackSize();
        out[i].privileged  = (task->GetAccessMode() == ACCESS_PRIVILEGED);
    }

    return count;
}
size_t stk_rs_itask_stack_space(const ITask *t) { return t->GetStackSpace(); }

bool stk_rs_kernel_task_state(ITask *t, uint8_t *state, uint32_t *remaining)
{
    TaskStateInfo info = {};
    const bool ok = ThisKernel()->GetTaskState(t, info);
    if (ok)
    {
        *state     = static_cast<uint8_t>(info.state);
        *remaining = static_cast<uint32_t>(info.remaining);
    }
    return ok;
}

#if STK_RS_SCHEDULABILITY
struct stk_rs_response
{
    uintptr_t id;
    uint32_t  period;
    uint32_t  deadline;
    uint32_t  wcrt;
    uint16_t  cpu_load;
    uint16_t  total_cpu_load;
};

// SchedulabilityCheck::IsSchedulableWCRT<N>() needs the task count at compile time, so use its parts
bool stk_rs_kernel_schedulability(stk_rs_response *out, size_t capacity, size_t *count)
{
    using sched::SchedulabilityCheck;

    ITask *users[STK_RS_MAX_TASKS];
    *count = ThisKernel()->EnumerateTasks(ArrayView<ITask *>(users));
    if (*count == 0U)
    {
        return true;
    }

    SchedulabilityCheck::TaskTiming timing[STK_RS_MAX_TASKS] = {};
    SchedulabilityCheck::TaskInfo   info[STK_RS_MAX_TASKS]   = {};
    uintptr_t                       ids[STK_RS_MAX_TASKS]    = {};

    // the strategy keeps the tasks in the order of their priority
    IKernelTask *const first = ThisKernel()->GetSwitchStrategy()->template GetFirst<IKernelTask>();
    const IKernelTask::ListHeadType *const head = first->GetHead();
    const IKernelTask *itr = (*head->GetFirst()), *const start = itr;
    uint32_t n = 0U;
    do
    {
        timing[n].period   = static_cast<uint32_t>(itr->GetHrtPeriodicity());
        timing[n].duration = static_cast<uint32_t>(itr->GetHrtDeadline());
        ids[n]             = GetTidFromUserTask(const_cast<IKernelTask *>(itr)->GetUserTask()).Value;
        ++n;
        itr = (*itr->GetNext());
    }
    while ((itr != start) && (n < STK_RS_MAX_TASKS));

    SchedulabilityCheck::GetTaskCpuLoad(timing, n, info);
    const bool schedulable = SchedulabilityCheck::CalculateWCRT(timing, n, info);

    for (size_t i = 0U; (i < n) && (i < capacity); ++i)
    {
        out[i].id             = ids[i];
        out[i].period         = timing[i].period;
        out[i].deadline       = timing[i].duration;
        out[i].wcrt           = info[i].wcrt;
        out[i].cpu_load       = info[i].cpu_load.task;
        out[i].total_cpu_load = info[i].cpu_load.total;
    }
    *count = n;
    return schedulable;
}
#endif

// ---- task ------------------------------------------------------------------
void stk_rs_task_construct(void *mem, stk_rs::Thunk thunk, stk_rs::UserFn fn, const void *arg,
                           Word *stack, size_t words, uint32_t mode)
{
    ::new (mem) stk_rs::Task(thunk, fn, arg, stack, words, static_cast<EAccessMode>(mode));
}
void stk_rs_task_set_weight(stk_rs::Task *t, int32_t weight) { t->SetWeight(weight); }
void stk_rs_task_set_name(stk_rs::Task *t, const char *name) { t->SetName(name); }
uintptr_t stk_rs_task_tid(const stk_rs::Task *t) { return GetTidFromUserTask(t).Value; }
size_t stk_rs_task_stack_space(const stk_rs::Task *t) { return t->GetStackSpace(); }

// ---- services --------------------------------------------------------------
uintptr_t stk_rs_tid() { RequireKernel(); return GetTid().Value; }
// STK asserts if the strategy or the kernel mode does not support the call, or if the task is not in the kernel
int32_t stk_rs_get_weight(uintptr_t tid) { RequireKernel(); return Service()->GetWeight(TId(tid)); }
int32_t stk_rs_set_weight(uintptr_t tid, int32_t weight) { RequireKernel(); return Service()->SetWeight(TId(tid), weight); }
uint32_t stk_rs_set_time_slice(uintptr_t tid, uint32_t ticks)
{
    RequireKernel();
    return static_cast<uint32_t>(Service()->SetTimeSlice(TId(tid), ToTimeout(ticks)));
}
int64_t stk_rs_ticks() { return Service()->GetTicks(); }
uint32_t stk_rs_tick_resolution() { return Service()->GetTickResolution(); }
bool stk_rs_sleep(uint32_t ticks) { return Service()->Sleep(ToTimeout(ticks)); }
bool stk_rs_sleep_until(int64_t timestamp) { return Service()->SleepUntil(timestamp); }
void stk_rs_delay(uint32_t ticks) { Service()->Delay(ToTimeout(ticks)); }
void stk_rs_yield() { Service()->SwitchToNext(); }
void stk_rs_exit_task() { Service()->ExitTask(); }
void stk_rs_sleep_cancel(uintptr_t tid) { Service()->SleepCancel(TId(tid)); }
bool stk_rs_is_in_isr() { return hw::IsInsideISR(); }
bool stk_rs_is_privileged() { return hw::IsPrivilegedContext(); }
int8_t stk_rs_lock_scheduler() { return static_cast<int8_t>(Service()->LockScheduler()); }
void stk_rs_restore_scheduler(bool locked) { Service()->RestoreSchedulerLock(locked); }
uint32_t stk_rs_cs_enter() { return static_cast<uint32_t>(hw::CriticalSection::Enter()); }
void stk_rs_cs_exit(uint32_t ses) { hw::CriticalSection::Exit(static_cast<hw::CriticalSection::Session>(ses)); }

// ---- periodic trigger ------------------------------------------------------
void stk_rs_trigger_construct(void *mem, uint32_t period) { ::new (mem) time::PeriodicTrigger(period); }
void stk_rs_trigger_restart(time::PeriodicTrigger *t) { RequireKernel(); t->Restart(); }
bool stk_rs_trigger_poll(time::PeriodicTrigger *t) { RequireKernel(); return t->Poll(); }
void stk_rs_trigger_set_period(time::PeriodicTrigger *t, uint32_t period) { t->SetPeriod(period); }
uint32_t stk_rs_trigger_period(const time::PeriodicTrigger *t) { return t->GetPeriod(); }

#if STK_RS_TICKLESS || STK_RS_EXTERNAL_TICK
// leaves headroom: the port adds pending ticks to the value
static __stk_forceinline Timeout ClampElapsed(uint32_t ticks)
{
    return static_cast<Timeout>((ticks > 0x3FFFFFFFU) ? 0x3FFFFFFFU : ticks);
}
#endif

// ---- application-driven tick, suspension -----------------------------------
#if STK_RS_EXTERNAL_TICK
// -1: not in an ISR, -2: the scheduler is not running, -3: it is suspended
static int64_t TickAllowed()
{
#ifndef _STK_ARCH_RISC_V // the RISC-V port does not recognize an application's ISR
    if (!hw::IsInsideISR())
    {
        return -1;
    }
#endif
    const KernelType *const kernel = FindKernel();
    if (kernel == nullptr)
    {
        return -2;
    }
    const IKernel::EKernelState state = kernel->GetState();
    if (state == IKernel::KSTATE_SUSPENDED)
    {
        return -3;
    }
    return ((state == IKernel::KSTATE_RUNNING) || (state == IKernel::KSTATE_LOCKED)) ? 0 : -2;
}
#if STK_TICKLESS_IDLE
int64_t stk_rs_tick_elapsed(uint32_t elapsed)
{
    const int64_t status = TickAllowed();
    return (status != 0) ? status : ThisKernel()->GetPlatform()->ProcessTick(ClampElapsed(elapsed));
}
#else
int64_t stk_rs_tick()
{
    const int64_t status = TickAllowed();
    if (status == 0)
    {
        ThisKernel()->GetPlatform()->ProcessTick();
    }
    return status;
}
#endif
#endif // STK_RS_EXTERNAL_TICK

#if STK_RS_TICKLESS
// The port masks interrupts with instructions which unprivileged code silently can not execute
static bool CanSuspend()
{
#ifdef _STK_ARCH_ARM_CORTEX_M
    return hw::IsInsideISR() || ((__get_CONTROL() & 1U) == 0U);
#else
    return true;
#endif
}
int64_t stk_rs_suspend()
{
    KernelType *const kernel = FindKernel();
    if ((kernel == nullptr) || (kernel->GetState() != IKernel::KSTATE_RUNNING) || !CanSuspend())
    {
        return -1;
    }
    return kernel->GetPlatform()->Suspend();
}
bool stk_rs_resume(uint32_t elapsed)
{
    KernelType *const kernel = FindKernel();
    if ((kernel == nullptr) || (kernel->GetState() != IKernel::KSTATE_SUSPENDED) || !CanSuspend())
    {
        return false;
    }
    kernel->GetPlatform()->Resume(ClampElapsed(elapsed));
    return true;
}
#endif // STK_RS_TICKLESS

#if STK_RS_HAS_TLS
// ---- thread-local storage --------------------------------------------------
// Task context of a running kernel only: before that there is no active task slot to access.
static bool IsTaskContext()
{
    const KernelType *const kernel = FindKernel();
    return (kernel != nullptr) && !hw::IsInsideISR() &&
           ((kernel->GetState() == IKernel::KSTATE_RUNNING) || (kernel->GetState() == IKernel::KSTATE_LOCKED));
}
uintptr_t stk_rs_tls_get() { return IsTaskContext() ? static_cast<uintptr_t>(hw::GetTls()) : 0U; }
bool stk_rs_tls_set(uintptr_t value)
{
    const bool ok = IsTaskContext();
    if (ok)
    {
        hw::SetTls(static_cast<Word>(value));
    }
    return ok;
}
#endif

// ---- high-resolution clock -------------------------------------------------
void stk_rs_hires_construct(void *mem) { ::new (mem) hw::HiResClock(); }
uint64_t stk_rs_hires_cycles(hw::HiResClock *c) { return c->GetCycles(); }
uint32_t stk_rs_hires_frequency(const hw::HiResClock *c) { return c->GetFrequency(); }

// ---- spin lock -------------------------------------------------------------
void stk_rs_spin_construct(void *mem) { ::new (mem) hw::SpinLock(); }
void stk_rs_spin_lock(hw::SpinLock *s) { s->Lock(); }
bool stk_rs_spin_try_lock(hw::SpinLock *s) { return s->TryLock(); }
void stk_rs_spin_unlock(hw::SpinLock *s) { s->Unlock(); }

#if STK_RS_HAS_SYNC
// ---- mutex -----------------------------------------------------------------
// Rust hands out &mut to the protected data, therefore the recursion of sync::Mutex is rejected (result -2).
static int8_t RejectRecursion(sync::Mutex *m, EWaitResult result)
{
    int8_t r = static_cast<int8_t>(result);
    if ((result == WAIT_RESULT_SIGNAL) && (m->GetRecursionCount() > 1U))
    {
        m->Unlock();
        r = -2;
    }
    return r;
}
void stk_rs_mutex_construct(void *mem) { ::new (mem) sync::Mutex(); }
int8_t stk_rs_mutex_lock(sync::Mutex *m)
{
    RequireKernel();
    m->Lock();
    return RejectRecursion(m, WAIT_RESULT_SIGNAL);
}
int8_t stk_rs_mutex_timed_lock(sync::Mutex *m, uint32_t ticks) { RequireKernel(); return RejectRecursion(m, m->TimedLockEx(ToTimeout(ticks))); }
void stk_rs_mutex_unlock(sync::Mutex *m) { m->Unlock(); }

// ---- semaphore -------------------------------------------------------------
void stk_rs_sem_construct(void *mem, uint16_t initial, uint16_t max) { ::new (mem) stk_rs::Semaphore(initial, max); }
int8_t stk_rs_sem_wait(stk_rs::Semaphore *s, uint32_t ticks) { RequireKernel(); return static_cast<int8_t>(s->WaitEx(ToTimeout(ticks))); }
void stk_rs_sem_signal(stk_rs::Semaphore *s) { RequireKernel(); s->Signal(); }
bool stk_rs_sem_try_signal(stk_rs::Semaphore *s) { RequireKernel(); return s->TrySignal(); }
uint16_t stk_rs_sem_count(const stk_rs::Semaphore *s) { return s->GetCount(); }

// ---- event -----------------------------------------------------------------
void stk_rs_event_construct(void *mem, bool manual_reset, bool signaled) { ::new (mem) sync::Event(manual_reset, signaled); }
bool stk_rs_event_set(sync::Event *e) { RequireKernel(); return e->Set(); }
bool stk_rs_event_reset(sync::Event *e) { RequireKernel(); return e->Reset(); }
void stk_rs_event_pulse(sync::Event *e) { RequireKernel(); e->Pulse(); }
int8_t stk_rs_event_wait(sync::Event *e, uint32_t ticks) { RequireKernel(); return static_cast<int8_t>(e->WaitEx(ToTimeout(ticks))); }

// ---- event flags -----------------------------------------------------------
void stk_rs_flags_construct(void *mem, uint32_t initial) { ::new (mem) stk_rs::EventFlags(initial); }
uint32_t stk_rs_flags_set(stk_rs::EventFlags *f, uint32_t flags) { RequireKernel(); return f->Set(flags); }
uint32_t stk_rs_flags_clear(stk_rs::EventFlags *f, uint32_t flags) { RequireKernel(); return f->Clear(flags); }
uint32_t stk_rs_flags_get(const stk_rs::EventFlags *f) { return f->Get(); }
int8_t stk_rs_flags_wait(stk_rs::EventFlags *f, uint32_t flags, uint32_t options, uint32_t ticks, uint32_t *actual)
{
    RequireKernel();
    return static_cast<int8_t>(f->WaitEx(flags, options, ToTimeout(ticks), *actual));
}

void stk_rs_flags_context_construct(void *mem) { ::new (mem) stk_rs::EventFlags::SyncContext(); }
int8_t stk_rs_flags_sync(stk_rs::EventFlags *f, stk_rs::EventFlags::SyncContext *ctx, uint32_t set_flags,
                         uint32_t wait_flags, uint32_t ticks, uint32_t *actual)
{
    RequireKernel();
    return static_cast<int8_t>(f->Sync(*ctx, set_flags, wait_flags, ToTimeout(ticks), *actual));
}

// ---- condition variable ----------------------------------------------------
void stk_rs_cv_construct(void *mem) { ::new (mem) sync::ConditionVariable(); }
int8_t stk_rs_cv_wait(sync::ConditionVariable *cv, sync::Mutex *m, uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(cv->WaitEx(*m, ToTimeout(ticks)));
}
void stk_rs_cv_notify_one(sync::ConditionVariable *cv) { RequireKernel(); cv->NotifyOne(); }
void stk_rs_cv_notify_all(sync::ConditionVariable *cv) { RequireKernel(); cv->NotifyAll(); }

// ---- message queue ---------------------------------------------------------
void stk_rs_queue_construct(void *mem, uint8_t *buf, size_t capacity, size_t msg_size)
{
    ::new (mem) sync::MessageQueue(buf, capacity, msg_size);
}
int8_t stk_rs_queue_put(sync::MessageQueue *q, const void *msg, uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(q->PutEx(msg, ToTimeout(ticks)));
}
int8_t stk_rs_queue_get(sync::MessageQueue *q, void *msg, uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(q->GetEx(msg, ToTimeout(ticks)));
}
int8_t stk_rs_queue_put_front(sync::MessageQueue *q, const void *msg, uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(q->PutFrontEx(msg, ToTimeout(ticks)));
}
int8_t stk_rs_queue_peek(sync::MessageQueue *q, void *msg, uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(q->PeekEx(msg, ToTimeout(ticks)));
}
void stk_rs_queue_reset(sync::MessageQueue *q) { RequireKernel(); q->Reset(); }
size_t stk_rs_queue_count(const sync::MessageQueue *q) { return q->GetCount(); }

// ---- reader/writer lock ----------------------------------------------------
void stk_rs_rw_construct(void *mem) { ::new (mem) sync::RWMutex(); }
int8_t stk_rs_rw_read_lock(sync::RWMutex *rw, uint32_t ticks) { RequireKernel(); return static_cast<int8_t>(rw->TimedReadLockEx(ToTimeout(ticks))); }
int8_t stk_rs_rw_write_lock(sync::RWMutex *rw, uint32_t ticks) { RequireKernel(); return static_cast<int8_t>(rw->TimedLockEx(ToTimeout(ticks))); }
void stk_rs_rw_read_unlock(sync::RWMutex *rw) { rw->ReadUnlock(); }
void stk_rs_rw_write_unlock(sync::RWMutex *rw) { rw->Unlock(); }

// ---- block memory pool -----------------------------------------------------
void stk_rs_pool_construct(void *mem, size_t capacity, size_t block_size, uint8_t *storage, size_t storage_size, size_t align)
{
    ::new (mem) memory::BlockMemoryPool(capacity, block_size, storage, storage_size, nullptr, align);
}
void *stk_rs_pool_alloc(memory::BlockMemoryPool *p, uint32_t ticks)
{
    RequireKernel();
    void *block = nullptr;
    p->TimedAllocEx(&block, ToTimeout(ticks));
    return block;
}
void stk_rs_pool_free(memory::BlockMemoryPool *p, void *block) { RequireKernel(); p->Free(block); }
size_t stk_rs_pool_free_count(const memory::BlockMemoryPool *p) { return p->GetFreeCount(); }
size_t stk_rs_pool_capacity(const memory::BlockMemoryPool *p) { return p->GetCapacity(); }
size_t stk_rs_pool_used_count(const memory::BlockMemoryPool *p) { return p->GetUsedCount(); }
size_t stk_rs_pool_peak_used(const memory::BlockMemoryPool *p) { return p->GetPeakUsedCount(); }
size_t stk_rs_pool_alloc_failures(const memory::BlockMemoryPool *p) { return p->GetAllocFailCount(); }

// ---- pipe ------------------------------------------------------------------
void stk_rs_pipe_construct(void *mem, uint8_t *buf, size_t capacity, size_t element_size)
{
    ::new (mem) sync::Pipe(buf, capacity, element_size);
}
int8_t stk_rs_pipe_write(sync::Pipe *p, const void *data, uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(p->WriteEx(data, ToTimeout(ticks)));
}
int8_t stk_rs_pipe_read(sync::Pipe *p, void *data, uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(p->ReadEx(data, ToTimeout(ticks)));
}
int8_t stk_rs_pipe_write_bulk(sync::Pipe *p, const void *src, size_t count, size_t *done, uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(p->WriteBulkEx(src, count, *done, ToTimeout(ticks)));
}
int8_t stk_rs_pipe_read_bulk(sync::Pipe *p, void *dst, size_t count, size_t *done, uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(p->ReadBulkEx(dst, count, *done, ToTimeout(ticks)));
}
int8_t stk_rs_pipe_read_triggered(sync::Pipe *p, void *dst, size_t trigger, size_t max_count, size_t *done,
                                  uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(p->ReadBulkTriggeredEx(dst, trigger, max_count, *done, ToTimeout(ticks)));
}
void stk_rs_pipe_reset(sync::Pipe *p) { RequireKernel(); p->Reset(); }
size_t stk_rs_pipe_count(const sync::Pipe *p) { return p->GetCount(); }

// ---- barrier ---------------------------------------------------------------
void stk_rs_barrier_construct(void *mem, uint32_t count) { ::new (mem) sync::Barrier(count); }
uint8_t stk_rs_barrier_wait(sync::Barrier *b) { RequireKernel(); return static_cast<uint8_t>(b->WaitEx()); }

// ---- fast mutex ------------------------------------------------------------
// The C++ object treats recursion as a deadlock (kernel panic): report it (-2) instead.
void stk_rs_fmutex_construct(void *mem) { ::new (mem) sync::FastMutex(); }
int8_t stk_rs_fmutex_lock(sync::FastMutex *m)
{
    RequireKernel();
    if (m->IsLocked() && (m->GetOwner() == GetTid()))
    {
        return -2;
    }
    m->Lock();
    return static_cast<int8_t>(WAIT_RESULT_SIGNAL);
}
int8_t stk_rs_fmutex_timed_lock(sync::FastMutex *m, uint32_t ticks)
{
    RequireKernel();
    if (m->IsLocked() && (m->GetOwner() == GetTid()))
    {
        return -2;
    }
    return static_cast<int8_t>(m->TimedLockEx(ToTimeout(ticks)));
}
void stk_rs_fmutex_unlock(sync::FastMutex *m) { m->Unlock(); }

// ---- unfair mutexes --------------------------------------------------------
// Same recursion rules as above: -2 to the second lock by the owner.
static int8_t RejectUnfairRecursion(sync::UnfairMutex *m, EWaitResult result)
{
    int8_t r = static_cast<int8_t>(result);
    if ((result == WAIT_RESULT_SIGNAL) && (m->GetRecursionCount() > 1U))
    {
        m->Unlock();
        r = -2;
    }
    return r;
}
void stk_rs_umutex_construct(void *mem) { ::new (mem) sync::UnfairMutex(); }
int8_t stk_rs_umutex_lock(sync::UnfairMutex *m)
{
    RequireKernel();
    m->Lock();
    return RejectUnfairRecursion(m, WAIT_RESULT_SIGNAL);
}
int8_t stk_rs_umutex_timed_lock(sync::UnfairMutex *m, uint32_t ticks) { RequireKernel(); return RejectUnfairRecursion(m, m->TimedLockEx(ToTimeout(ticks))); }
void stk_rs_umutex_unlock(sync::UnfairMutex *m) { m->Unlock(); }
int8_t stk_rs_cv_wait_umutex(sync::ConditionVariable *cv, sync::UnfairMutex *m, uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(cv->WaitEx(*m, ToTimeout(ticks)));
}

void stk_rs_ufmutex_construct(void *mem) { ::new (mem) sync::UnfairFastMutex(); }
int8_t stk_rs_ufmutex_lock(sync::UnfairFastMutex *m)
{
    RequireKernel();
    if (m->IsLocked() && (m->GetOwner() == GetTid()))
    {
        return -2;
    }
    m->Lock();
    return static_cast<int8_t>(WAIT_RESULT_SIGNAL);
}
int8_t stk_rs_ufmutex_timed_lock(sync::UnfairFastMutex *m, uint32_t ticks)
{
    RequireKernel();
    if (m->IsLocked() && (m->GetOwner() == GetTid()))
    {
        return -2;
    }
    return static_cast<int8_t>(m->TimedLockEx(ToTimeout(ticks)));
}
void stk_rs_ufmutex_unlock(sync::UnfairFastMutex *m) { m->Unlock(); }
int8_t stk_rs_cv_wait_ufmutex(sync::ConditionVariable *cv, sync::UnfairFastMutex *m, uint32_t ticks)
{
    RequireKernel();
    return static_cast<int8_t>(cv->WaitEx(*m, ToTimeout(ticks)));
}

// ---- recursive spin lock ---------------------------------------------------
// Not from an ISR: it could not unlock (asserted by STK).
void stk_rs_rspin_construct(void *mem) { ::new (mem) sync::SpinLock(); }
bool stk_rs_rspin_lock(sync::SpinLock *s)
{
    RequireKernel();
    const bool ok = !hw::IsInsideISR();
    if (ok)
    {
        s->Lock();
    }
    return ok;
}
bool stk_rs_rspin_try_lock(sync::SpinLock *s)
{
    RequireKernel();
    return !hw::IsInsideISR() && s->TryLock();
}
void stk_rs_rspin_unlock(sync::SpinLock *s) { s->Unlock(); }

// ---- byte pool -------------------------------------------------------------
void stk_rs_bpool_construct(void *mem, uint8_t *storage, size_t size) { ::new (mem) memory::BytePool(storage, size); }
void *stk_rs_bpool_try_alloc(memory::BytePool *p, size_t size) { return p->TryAlloc(size); }
int8_t stk_rs_bpool_alloc(memory::BytePool *p, void **block, size_t size, uint32_t ticks)
{
    if (ticks != 0U)
    {
        RequireKernel();
    }
    return static_cast<int8_t>(p->TimedAllocEx(block, size, ToTimeout(ticks)));
}
bool stk_rs_bpool_free(memory::BytePool *p, void *block) { return p->Free(block); }
void stk_rs_bpool_info(const memory::BytePool *p, size_t *available, size_t *largest, size_t *fragments)
{
    p->GetInfo(*available, *largest, *fragments);
}
size_t stk_rs_bpool_peak_used(const memory::BytePool *p) { return p->GetPeakUsedSize(); }
size_t stk_rs_bpool_alloc_failures(const memory::BytePool *p) { return p->GetAllocFailCount(); }
size_t stk_rs_bpool_largest_request(const memory::BytePool *p) { return p->GetLargestRequest(); }

// ---- software timers -------------------------------------------------------
void stk_rs_timer_host_construct(void *mem) { ::new (mem) time::TimerHost(); }
struct stk_rs_timer_config
{
    int32_t       tick_weight;
    int32_t       handler_weight;
    uint32_t      tick_access;
    Word         *tick_stack;         // nullptr: the host's own
    size_t        tick_stack_words;
    Word *const  *handler_stacks;     // nullptr: the host's own, else STK_TIMER_THREADS_COUNT stacks
    size_t        handler_stack_words;
};
int8_t stk_rs_timer_host_initialize(time::TimerHost *h, uint32_t mode, const stk_rs_timer_config *c)
{
    time::TimerHost::Config cfg;
    cfg.tick_weight     = c->tick_weight;
    cfg.handler_weight  = c->handler_weight;
    cfg.tick_mode       = static_cast<EAccessMode>(c->tick_access);
    cfg.tick_stack      = c->tick_stack;
    cfg.tick_stack_size = c->tick_stack_words;
    if (c->handler_stacks != nullptr)
    {
        for (size_t i = 0U; i < STK_TIMER_THREADS_COUNT; ++i)
        {
            cfg.handler_stack[i] = c->handler_stacks[i];
        }
        cfg.handler_stack_size = c->handler_stack_words;
    }
    return static_cast<int8_t>(h->Initialize(ThisKernel(), static_cast<EAccessMode>(mode), cfg));
}
void stk_rs_timer_construct(void *mem, stk_rs::UserFn thunk, const void *arg) { ::new (mem) stk_rs::Timer(thunk, arg); }
int8_t stk_rs_timer_start(time::TimerHost *h, stk_rs::Timer *t, uint32_t delay, uint32_t period)
{
    RequireKernel();
    return static_cast<int8_t>(h->Start(*t, delay, period));
}
int8_t stk_rs_timer_restart(time::TimerHost *h, stk_rs::Timer *t, uint32_t delay, uint32_t period)
{
    RequireKernel();
    return static_cast<int8_t>(h->Restart(*t, delay, period));
}
int8_t stk_rs_timer_start_or_reset(time::TimerHost *h, stk_rs::Timer *t, uint32_t delay, uint32_t period)
{
    RequireKernel();
    return static_cast<int8_t>(h->StartOrReset(*t, delay, period));
}
int8_t stk_rs_timer_stop(time::TimerHost *h, stk_rs::Timer *t)
{
    RequireKernel();
    return static_cast<int8_t>(h->Stop(*t));
}
int8_t stk_rs_timer_reset(time::TimerHost *h, stk_rs::Timer *t)
{
    RequireKernel();
    return static_cast<int8_t>(h->Reset(*t));
}
int8_t stk_rs_timer_set_period(time::TimerHost *h, stk_rs::Timer *t, uint32_t period)
{
    RequireKernel();
    return static_cast<int8_t>(h->SetPeriod(*t, period));
}
int8_t stk_rs_timer_start_sync(time::TimerHost *h, stk_rs::Timer *t, uint32_t delay, uint32_t period)
{
    RequireKernel();
    return static_cast<int8_t>(h->StartSync(*t, delay, period));
}
int8_t stk_rs_timer_restart_sync(time::TimerHost *h, stk_rs::Timer *t, uint32_t delay, uint32_t period)
{
    RequireKernel();
    return static_cast<int8_t>(h->RestartSync(*t, delay, period));
}
int8_t stk_rs_timer_change_sync(time::TimerHost *h, stk_rs::Timer *t, uint32_t delay, uint32_t period)
{
    RequireKernel();
    return static_cast<int8_t>(h->ChangeSync(*t, delay, period));
}
int8_t stk_rs_timer_activate_sync(time::TimerHost *h, stk_rs::Timer *t)
{
    RequireKernel();
    return static_cast<int8_t>(h->ActivateSync(*t));
}
int8_t stk_rs_timer_stop_sync(time::TimerHost *h, stk_rs::Timer *t)
{
    RequireKernel();
    return static_cast<int8_t>(h->StopSync(*t));
}
int8_t stk_rs_timer_reset_sync(time::TimerHost *h, stk_rs::Timer *t)
{
    RequireKernel();
    return static_cast<int8_t>(h->ResetSync(*t));
}
int8_t stk_rs_timer_set_period_sync(time::TimerHost *h, stk_rs::Timer *t, uint32_t period)
{
    RequireKernel();
    return static_cast<int8_t>(h->SetPeriodSync(*t, period));
}
int8_t stk_rs_timer_query(time::TimerHost *h, stk_rs::Timer *t, bool *active, uint32_t *remaining,
                          uint32_t *delay, uint32_t *period)
{
    RequireKernel();
    time::TimerHost::TimerInfo info = {};
    const time::TimerHost::EResult result = h->QuerySync(*t, info);
    *active    = info.active;
    *remaining = info.remaining;
    *delay     = info.delay;
    *period    = info.period;
    return static_cast<int8_t>(result);
}
bool stk_rs_timer_is_active(const stk_rs::Timer *t) { return t->IsActive(); }
int64_t stk_rs_timer_deadline(const stk_rs::Timer *t) { return t->GetDeadline(); }
int64_t stk_rs_timer_timestamp(const stk_rs::Timer *t) { return t->GetTimestamp(); }
uint32_t stk_rs_timer_period(const stk_rs::Timer *t) { return t->GetPeriod(); }
uint32_t stk_rs_timer_delay(const stk_rs::Timer *t) { return t->GetDelay(); }
uint32_t stk_rs_timer_remaining(const stk_rs::Timer *t) { RequireKernel(); return t->GetRemainingTicks(); }
bool stk_rs_timer_host_is_host_task(time::TimerHost *h, uintptr_t tid) { return h->IsHostTid(TId(tid)); }
bool stk_rs_timer_host_is_empty(const time::TimerHost *h) { return h->IsEmpty(); }
size_t stk_rs_timer_host_size(const time::TimerHost *h) { return h->GetSize(); }
int64_t stk_rs_timer_host_time_now(const time::TimerHost *h) { return h->GetTimeNow(); }
int8_t stk_rs_timer_host_shutdown(time::TimerHost *h)
{
    RequireKernel();
    return static_cast<int8_t>(h->Shutdown());
}
void stk_rs_timer_host_initialize_polled(time::TimerHost *h) { h->InitializePolled(); }
uint32_t stk_rs_timer_host_process(time::TimerHost *h)
{
    RequireKernel();
    return static_cast<uint32_t>(h->Process());
}
#endif // STK_RS_HAS_SYNC

} // extern "C"
