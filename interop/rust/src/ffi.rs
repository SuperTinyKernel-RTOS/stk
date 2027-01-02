//! Declarations of `cpp/stk_rs.cpp`.
use core::ffi::{c_char, c_void};

#[cfg(feature = "sync")]
pub(crate) type UserFn = unsafe extern "C" fn(*const c_void);
pub(crate) type Thunk = unsafe extern "C" fn(*const c_void, *const c_void);

extern "C" {
    pub(crate) fn stk_rs_claim(flag: *mut u8) -> bool;

    pub(crate) fn stk_rs_cpu_id() -> u32;
    pub(crate) fn stk_rs_kernel_create();
    pub(crate) fn stk_rs_kernel_initialize(period_us: u32);
    pub(crate) fn stk_rs_kernel_start();
    pub(crate) fn stk_rs_kernel_set_event_overrider(
        sleep: unsafe extern "C" fn(*const c_void, u32) -> bool,
        fault: unsafe extern "C" fn(*const c_void) -> bool,
        arg: *const c_void,
    );
    #[cfg(feature = "mpu")]
    pub(crate) fn stk_rs_kernel_set_mpu_handlers(
        configure: unsafe extern "C" fn(
            *const c_void,
            *mut *const crate::mpu::Region,
            *mut usize,
            *mut u32,
        ) -> bool,
        exception: unsafe extern "C" fn(*const c_void, u8, usize, *const crate::mpu::Fault) -> bool,
    );
    #[cfg(feature = "mpu-stack-guard")]
    pub(crate) fn stk_rs_task_set_mpu_regions(
        t: *mut u8,
        regions: *const crate::mpu::Region,
        count: usize,
    );
    pub(crate) fn stk_rs_kernel_state() -> u8;
    #[cfg(not(feature = "hrt"))]
    pub(crate) fn stk_rs_kernel_add_task(t: *mut u8) -> i8;
    #[cfg(feature = "hrt")]
    pub(crate) fn stk_rs_task_set_deadline_handler(
        t: *mut u8,
        thunk: unsafe extern "C" fn(*const c_void, u32),
        handler: *const c_void,
    );
    #[cfg(feature = "dynamic")]
    pub(crate) fn stk_rs_task_set_exit_handler(
        t: *mut u8,
        thunk: Thunk,
        handler: *const c_void,
        param: *const c_void,
    );
    #[cfg(stk_schedulability)]
    pub(crate) fn stk_rs_kernel_schedulability(
        out: *mut crate::kernel::TaskResponse,
        capacity: usize,
        count: *mut usize,
    ) -> bool;
    #[cfg(feature = "hrt")]
    pub(crate) fn stk_rs_kernel_add_task_hrt(
        t: *mut u8,
        period: u32,
        deadline: u32,
        delay: u32,
    ) -> i8;
    #[cfg(feature = "dynamic")]
    pub(crate) fn stk_rs_kernel_remove_task(t: *mut u8);
    #[cfg(feature = "dynamic")]
    pub(crate) fn stk_rs_kernel_schedule_removal(t: *mut u8);
    pub(crate) fn stk_rs_kernel_suspend_task(t: *mut u8) -> i8;
    pub(crate) fn stk_rs_kernel_resume_task(t: *mut u8) -> i8;
    pub(crate) fn stk_rs_kernel_cancel_wait(t: *mut u8);
    pub(crate) fn stk_rs_kernel_tasks(out: *mut crate::kernel::TaskInfo, capacity: usize) -> usize;
    pub(crate) fn stk_rs_itask_stack_space(t: *const u8) -> usize;
    #[cfg(feature = "telemetry")]
    pub(crate) fn stk_rs_kernel_task_state(t: *mut u8, state: *mut u8, remaining: *mut u32)
        -> bool;

    pub(crate) fn stk_rs_task_construct(
        mem: *mut u8,
        thunk: Thunk,
        func: *const c_void,
        arg: *const c_void,
        stack: *mut usize,
        words: usize,
        mode: u32,
    );
    pub(crate) fn stk_rs_task_set_weight(t: *mut u8, weight: i32);
    pub(crate) fn stk_rs_get_weight(tid: usize) -> i32;
    #[cfg(stk_weight_api)]
    pub(crate) fn stk_rs_set_weight(tid: usize, weight: i32) -> i32;
    #[cfg(feature = "timeslice")]
    pub(crate) fn stk_rs_set_time_slice(tid: usize, ticks: u32) -> u32;
    pub(crate) fn stk_rs_task_set_name(t: *mut u8, name: *const c_char);
    pub(crate) fn stk_rs_task_tid(t: *const u8) -> usize;
    pub(crate) fn stk_rs_task_stack_space(t: *const u8) -> usize;

    pub(crate) fn stk_rs_tid() -> usize;
    pub(crate) fn stk_rs_ticks() -> i64;
    pub(crate) fn stk_rs_tick_resolution() -> u32;
    pub(crate) fn stk_rs_sleep(ticks: u32) -> bool;
    pub(crate) fn stk_rs_sleep_until(timestamp: i64) -> bool;
    pub(crate) fn stk_rs_delay(ticks: u32);
    pub(crate) fn stk_rs_yield();
    #[cfg(feature = "dynamic")]
    pub(crate) fn stk_rs_exit_task();
    pub(crate) fn stk_rs_is_in_isr() -> bool;
    pub(crate) fn stk_rs_is_privileged() -> bool;
    pub(crate) fn stk_rs_sleep_cancel(tid: usize);
    pub(crate) fn stk_rs_lock_scheduler() -> i8;
    pub(crate) fn stk_rs_restore_scheduler(locked: bool);
    pub(crate) fn stk_rs_cs_enter() -> u32;
    pub(crate) fn stk_rs_cs_exit(session: u32);

    pub(crate) fn stk_rs_hires_construct(mem: *mut u8);
    pub(crate) fn stk_rs_hires_cycles(c: *mut u8) -> u64;
    pub(crate) fn stk_rs_hires_frequency(c: *const u8) -> u32;

    pub(crate) fn stk_rs_spin_construct(mem: *mut u8);
    pub(crate) fn stk_rs_spin_lock(s: *mut u8);
    pub(crate) fn stk_rs_spin_try_lock(s: *mut u8) -> bool;
    pub(crate) fn stk_rs_spin_unlock(s: *mut u8);
}

#[cfg(feature = "sync")]
extern "C" {
    pub(crate) fn stk_rs_mutex_construct(mem: *mut u8);
    pub(crate) fn stk_rs_mutex_lock(m: *mut u8) -> i8;
    pub(crate) fn stk_rs_mutex_timed_lock(m: *mut u8, ticks: u32) -> i8;
    pub(crate) fn stk_rs_mutex_unlock(m: *mut u8);

    pub(crate) fn stk_rs_sem_construct(mem: *mut u8, initial: u16, max: u16);
    pub(crate) fn stk_rs_sem_wait(s: *mut u8, ticks: u32) -> i8;
    pub(crate) fn stk_rs_sem_signal(s: *mut u8);
    pub(crate) fn stk_rs_sem_try_signal(s: *mut u8) -> bool;
    pub(crate) fn stk_rs_sem_count(s: *const u8) -> u16;

    pub(crate) fn stk_rs_event_construct(mem: *mut u8, manual_reset: bool, signaled: bool);
    pub(crate) fn stk_rs_event_set(e: *mut u8) -> bool;
    pub(crate) fn stk_rs_event_reset(e: *mut u8) -> bool;
    pub(crate) fn stk_rs_event_pulse(e: *mut u8);
    pub(crate) fn stk_rs_event_wait(e: *mut u8, ticks: u32) -> i8;

    pub(crate) fn stk_rs_flags_context_construct(mem: *mut u8);
    pub(crate) fn stk_rs_flags_sync(
        f: *mut u8,
        ctx: *mut u8,
        set_flags: u32,
        wait_flags: u32,
        ticks: u32,
        actual: *mut u32,
    ) -> i8;
    pub(crate) fn stk_rs_flags_construct(mem: *mut u8, initial: u32);
    pub(crate) fn stk_rs_flags_set(f: *mut u8, flags: u32) -> u32;
    pub(crate) fn stk_rs_flags_clear(f: *mut u8, flags: u32) -> u32;
    pub(crate) fn stk_rs_flags_get(f: *const u8) -> u32;
    pub(crate) fn stk_rs_flags_wait(
        f: *mut u8,
        flags: u32,
        options: u32,
        ticks: u32,
        actual: *mut u32,
    ) -> i8;

    pub(crate) fn stk_rs_cv_construct(mem: *mut u8);
    pub(crate) fn stk_rs_cv_wait(cv: *mut u8, mutex: *mut u8, ticks: u32) -> i8;
    pub(crate) fn stk_rs_cv_notify_one(cv: *mut u8);
    pub(crate) fn stk_rs_cv_notify_all(cv: *mut u8);

    pub(crate) fn stk_rs_queue_construct(
        mem: *mut u8,
        buf: *mut u8,
        capacity: usize,
        msg_size: usize,
    );
    pub(crate) fn stk_rs_queue_put(q: *mut u8, msg: *const c_void, ticks: u32) -> i8;
    pub(crate) fn stk_rs_queue_get(q: *mut u8, msg: *mut c_void, ticks: u32) -> i8;
    pub(crate) fn stk_rs_queue_put_front(q: *mut u8, msg: *const c_void, ticks: u32) -> i8;
    pub(crate) fn stk_rs_queue_peek(q: *mut u8, msg: *mut c_void, ticks: u32) -> i8;
    pub(crate) fn stk_rs_queue_reset(q: *mut u8);
    pub(crate) fn stk_rs_queue_count(q: *const u8) -> usize;

    pub(crate) fn stk_rs_rw_construct(mem: *mut u8);
    pub(crate) fn stk_rs_rw_read_lock(rw: *mut u8, ticks: u32) -> i8;
    pub(crate) fn stk_rs_rw_write_lock(rw: *mut u8, ticks: u32) -> i8;
    pub(crate) fn stk_rs_rw_read_unlock(rw: *mut u8);
    pub(crate) fn stk_rs_rw_write_unlock(rw: *mut u8);

    pub(crate) fn stk_rs_pool_construct(
        mem: *mut u8,
        capacity: usize,
        block_size: usize,
        storage: *mut u8,
        storage_size: usize,
        align: usize,
    );
    pub(crate) fn stk_rs_pool_alloc(p: *mut u8, ticks: u32) -> *mut c_void;
    pub(crate) fn stk_rs_pool_free(p: *mut u8, block: *mut c_void);
    pub(crate) fn stk_rs_pool_free_count(p: *const u8) -> usize;
    pub(crate) fn stk_rs_pool_capacity(p: *const u8) -> usize;
    pub(crate) fn stk_rs_pool_used_count(p: *const u8) -> usize;
    pub(crate) fn stk_rs_pool_peak_used(p: *const u8) -> usize;
    pub(crate) fn stk_rs_pool_alloc_failures(p: *const u8) -> usize;

    pub(crate) fn stk_rs_timer_host_construct(mem: *mut u8);
    #[cfg(not(feature = "hrt"))]
    pub(crate) fn stk_rs_timer_host_initialize(
        h: *mut u8,
        mode: u32,
        config: *const crate::timer::RawConfig,
    ) -> i8;
    pub(crate) fn stk_rs_timer_construct(mem: *mut u8, thunk: UserFn, arg: *const c_void);
    pub(crate) fn stk_rs_timer_start(h: *mut u8, t: *mut u8, delay: u32, period: u32) -> i8;
    pub(crate) fn stk_rs_timer_restart(h: *mut u8, t: *mut u8, delay: u32, period: u32) -> i8;
    pub(crate) fn stk_rs_timer_start_or_reset(
        h: *mut u8,
        t: *mut u8,
        delay: u32,
        period: u32,
    ) -> i8;
    pub(crate) fn stk_rs_timer_start_sync(h: *mut u8, t: *mut u8, delay: u32, period: u32) -> i8;
    pub(crate) fn stk_rs_timer_restart_sync(h: *mut u8, t: *mut u8, delay: u32, period: u32) -> i8;
    pub(crate) fn stk_rs_timer_change_sync(h: *mut u8, t: *mut u8, delay: u32, period: u32) -> i8;
    pub(crate) fn stk_rs_timer_stop(h: *mut u8, t: *mut u8) -> i8;
    pub(crate) fn stk_rs_timer_reset(h: *mut u8, t: *mut u8) -> i8;
    pub(crate) fn stk_rs_timer_activate_sync(h: *mut u8, t: *mut u8) -> i8;
    pub(crate) fn stk_rs_timer_stop_sync(h: *mut u8, t: *mut u8) -> i8;
    pub(crate) fn stk_rs_timer_reset_sync(h: *mut u8, t: *mut u8) -> i8;
    pub(crate) fn stk_rs_timer_set_period(h: *mut u8, t: *mut u8, period: u32) -> i8;
    pub(crate) fn stk_rs_timer_set_period_sync(h: *mut u8, t: *mut u8, period: u32) -> i8;
    pub(crate) fn stk_rs_timer_query(
        h: *mut u8,
        t: *mut u8,
        active: *mut bool,
        remaining: *mut u32,
        delay: *mut u32,
        period: *mut u32,
    ) -> i8;
    pub(crate) fn stk_rs_timer_is_active(t: *const u8) -> bool;
    pub(crate) fn stk_rs_timer_deadline(t: *const u8) -> i64;
    pub(crate) fn stk_rs_timer_timestamp(t: *const u8) -> i64;
    pub(crate) fn stk_rs_timer_period(t: *const u8) -> u32;
    pub(crate) fn stk_rs_timer_delay(t: *const u8) -> u32;
    pub(crate) fn stk_rs_timer_remaining(t: *const u8) -> u32;
    pub(crate) fn stk_rs_timer_host_is_host_task(h: *mut u8, tid: usize) -> bool;
    pub(crate) fn stk_rs_timer_host_is_empty(h: *const u8) -> bool;
    pub(crate) fn stk_rs_timer_host_size(h: *const u8) -> usize;
    pub(crate) fn stk_rs_timer_host_time_now(h: *const u8) -> i64;
    pub(crate) fn stk_rs_timer_host_shutdown(h: *mut u8) -> i8;
}

extern "C" {
    pub(crate) fn stk_rs_trigger_construct(mem: *mut u8, period: u32);
    pub(crate) fn stk_rs_trigger_restart(t: *mut u8);
    pub(crate) fn stk_rs_trigger_poll(t: *mut u8) -> bool;
    pub(crate) fn stk_rs_trigger_set_period(t: *mut u8, period: u32);
    pub(crate) fn stk_rs_trigger_period(t: *const u8) -> u32;
}

#[cfg(feature = "tls")]
extern "C" {
    pub(crate) fn stk_rs_tls_get() -> usize;
    pub(crate) fn stk_rs_tls_set(value: usize) -> bool;
}

#[cfg(feature = "sync")]
extern "C" {
    pub(crate) fn stk_rs_release(flag: *mut u8);

    pub(crate) fn stk_rs_pipe_construct(
        mem: *mut u8,
        buf: *mut u8,
        capacity: usize,
        element_size: usize,
    );
    pub(crate) fn stk_rs_pipe_write(p: *mut u8, data: *const c_void, ticks: u32) -> i8;
    pub(crate) fn stk_rs_pipe_read(p: *mut u8, data: *mut c_void, ticks: u32) -> i8;
    pub(crate) fn stk_rs_pipe_write_bulk(
        p: *mut u8,
        src: *const c_void,
        count: usize,
        done: *mut usize,
        ticks: u32,
    ) -> i8;
    pub(crate) fn stk_rs_pipe_read_bulk(
        p: *mut u8,
        dst: *mut c_void,
        count: usize,
        done: *mut usize,
        ticks: u32,
    ) -> i8;
    pub(crate) fn stk_rs_pipe_read_triggered(
        p: *mut u8,
        dst: *mut c_void,
        trigger: usize,
        max_count: usize,
        done: *mut usize,
        ticks: u32,
    ) -> i8;
    pub(crate) fn stk_rs_pipe_reset(p: *mut u8);
    pub(crate) fn stk_rs_pipe_count(p: *const u8) -> usize;

    pub(crate) fn stk_rs_barrier_construct(mem: *mut u8, count: u32);
    pub(crate) fn stk_rs_barrier_wait(b: *mut u8) -> u8;

    pub(crate) fn stk_rs_fmutex_construct(mem: *mut u8);
    pub(crate) fn stk_rs_fmutex_lock(m: *mut u8) -> i8;
    pub(crate) fn stk_rs_fmutex_timed_lock(m: *mut u8, ticks: u32) -> i8;
    pub(crate) fn stk_rs_fmutex_unlock(m: *mut u8);
    pub(crate) fn stk_rs_umutex_construct(mem: *mut u8);
    pub(crate) fn stk_rs_umutex_lock(m: *mut u8) -> i8;
    pub(crate) fn stk_rs_umutex_timed_lock(m: *mut u8, ticks: u32) -> i8;
    pub(crate) fn stk_rs_umutex_unlock(m: *mut u8);
    pub(crate) fn stk_rs_cv_wait_umutex(cv: *mut u8, mutex: *mut u8, ticks: u32) -> i8;
    pub(crate) fn stk_rs_ufmutex_construct(mem: *mut u8);
    pub(crate) fn stk_rs_ufmutex_lock(m: *mut u8) -> i8;
    pub(crate) fn stk_rs_ufmutex_timed_lock(m: *mut u8, ticks: u32) -> i8;
    pub(crate) fn stk_rs_ufmutex_unlock(m: *mut u8);
    pub(crate) fn stk_rs_cv_wait_ufmutex(cv: *mut u8, mutex: *mut u8, ticks: u32) -> i8;

    pub(crate) fn stk_rs_rspin_construct(mem: *mut u8);
    pub(crate) fn stk_rs_rspin_lock(s: *mut u8) -> bool;
    pub(crate) fn stk_rs_rspin_try_lock(s: *mut u8) -> bool;
    pub(crate) fn stk_rs_rspin_unlock(s: *mut u8);

    pub(crate) fn stk_rs_bpool_construct(mem: *mut u8, storage: *mut u8, size: usize);
    pub(crate) fn stk_rs_bpool_try_alloc(p: *mut u8, size: usize) -> *mut c_void;
    pub(crate) fn stk_rs_bpool_alloc(
        p: *mut u8,
        block: *mut *mut c_void,
        size: usize,
        ticks: u32,
    ) -> i8;
    pub(crate) fn stk_rs_bpool_free(p: *mut u8, block: *mut c_void) -> bool;
    pub(crate) fn stk_rs_bpool_info(
        p: *const u8,
        available: *mut usize,
        largest: *mut usize,
        fragments: *mut usize,
    );
    pub(crate) fn stk_rs_bpool_peak_used(p: *const u8) -> usize;
    pub(crate) fn stk_rs_bpool_alloc_failures(p: *const u8) -> usize;
    pub(crate) fn stk_rs_bpool_largest_request(p: *const u8) -> usize;

    pub(crate) fn stk_rs_timer_host_initialize_polled(h: *mut u8);
    pub(crate) fn stk_rs_timer_host_process(h: *mut u8) -> u32;
}

#[cfg(all(feature = "external-tick", feature = "tickless"))]
extern "C" {
    pub(crate) fn stk_rs_tick_elapsed(elapsed: u32) -> i64;
}

#[cfg(all(feature = "external-tick", not(feature = "tickless")))]
extern "C" {
    pub(crate) fn stk_rs_tick() -> i64;
}

#[cfg(feature = "tickless")]
extern "C" {
    pub(crate) fn stk_rs_suspend() -> i64;
    pub(crate) fn stk_rs_resume(elapsed: u32) -> bool;
}
