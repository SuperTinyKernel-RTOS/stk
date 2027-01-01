//! Software timers (`stk::time::TimerHost`).
use crate::cell::{Construct, Opaque};
use crate::kernel::{Kernel, State};
#[cfg(not(feature = "hrt"))]
use crate::task::Access;
use crate::task::TaskId;
use crate::{ffi, layout, Ticks, WAIT_INFINITE};
use core::cell::UnsafeCell;
use core::ffi::c_void;
#[cfg(not(feature = "hrt"))]
use core::mem::MaybeUninit;
use core::ptr::addr_of_mut;
use core::sync::atomic::{AtomicBool, Ordering};

/// Kernel task slots used by a [`TimerHost`] with tasks. A polled host uses none.
pub const HOST_TASKS: usize = layout::TIMER_HOST_TASKS;

/// Handler tasks of a [`TimerHost`] (`STK_TIMER_THREADS_COUNT`); the remaining one is the tick task.
pub const HANDLER_TASKS: usize = HOST_TASKS - 1;

#[cfg(not(feature = "hrt"))]
#[repr(C, align(16))]
struct Words<const WORDS: usize>(UnsafeCell<MaybeUninit<[usize; WORDS]>>);

/// Stack for a task of a [`TimerHost`], see [`Config`]. Declare it as a `static`. It serves one task.
#[cfg(not(feature = "hrt"))]
pub struct Stack<const WORDS: usize> {
    words: Words<WORDS>,
    used: UnsafeCell<u8>,
}

// SAFETY: the words are handed out once, the flag is only accessed by stk_rs_claim
#[cfg(not(feature = "hrt"))]
unsafe impl<const WORDS: usize> Sync for Stack<WORDS> {}

#[cfg(not(feature = "hrt"))]
impl<const WORDS: usize> Stack<WORDS> {
    const SIZE_OK: () = assert!(
        WORDS >= layout::STACK_WORDS_MIN,
        "timer stack is below STK_STACK_SIZE_MIN"
    );

    pub const fn new() -> Self {
        Self {
            words: Words(UnsafeCell::new(MaybeUninit::uninit())),
            used: UnsafeCell::new(0),
        }
    }

    fn claim(&'static self) -> *mut usize {
        let () = Self::SIZE_OK;
        // SAFETY: the flag is only accessed by stk_rs_claim
        assert!(
            unsafe { ffi::stk_rs_claim(self.used.get()) },
            "timer stack used twice"
        );
        self.words.0.get().cast()
    }
}

#[cfg(not(feature = "hrt"))]
impl<const WORDS: usize> Default for Stack<WORDS> {
    fn default() -> Self {
        Self::new()
    }
}

/// Configuration of the tasks of a [`TimerHost`] (`TimerHost::Config`).
///
/// The meaning of a weight depends on `STK_STRATEGY`; the default of 1 suits `rr`. With `pt32` and `pt32_ts` set
/// the weights (see `task::preemption_weight`), 1 means the lowest priority there.
#[cfg(not(feature = "hrt"))]
#[must_use]
pub struct Config {
    tick_weight: i32,
    handler_weight: i32,
    tick_access: Access,
    tick_stack: Option<(*mut usize, usize)>,
    handler_stacks: Option<([*mut usize; HANDLER_TASKS], usize)>,
}

#[cfg(not(feature = "hrt"))]
impl Config {
    pub fn new() -> Self {
        Self {
            tick_weight: 1,
            handler_weight: 1,
            tick_access: Access::User,
            tick_stack: None,
            handler_stacks: None,
        }
    }

    /// Weights of the tick task and of the handler tasks. The tick task should be at least as urgent as the
    /// handlers and as every task which uses the synchronous commands.
    ///
    /// # Panics
    /// If a weight is negative.
    pub fn weights(mut self, tick: i32, handler: i32) -> Self {
        assert!(tick >= 0 && handler >= 0, "invalid weight");
        self.tick_weight = tick;
        self.handler_weight = handler;
        self
    }

    /// Access mode of the tick task, [`Access::User`] by default. It runs no application code.
    pub fn tick_access(mut self, access: Access) -> Self {
        self.tick_access = access;
        self
    }

    /// # Panics
    /// If the stack is already in use.
    pub fn tick_stack<const WORDS: usize>(mut self, stack: &'static Stack<WORDS>) -> Self {
        self.tick_stack = Some((stack.claim(), WORDS));
        self
    }

    /// One stack per handler task, where the callbacks run.
    ///
    /// # Panics
    /// If a stack is already in use.
    pub fn handler_stacks<const WORDS: usize>(
        mut self,
        stacks: [&'static Stack<WORDS>; HANDLER_TASKS],
    ) -> Self {
        self.handler_stacks = Some((stacks.map(Stack::claim), WORDS));
        self
    }
}

#[cfg(not(feature = "hrt"))]
impl Default for Config {
    fn default() -> Self {
        Self::new()
    }
}

/// `stk_rs_timer_config` in stk_rs.cpp.
#[cfg(not(feature = "hrt"))]
#[repr(C)]
pub(crate) struct RawConfig {
    tick_weight: i32,
    handler_weight: i32,
    tick_access: u32,
    tick_stack: *mut usize,
    tick_stack_words: usize,
    handler_stacks: *const *mut usize,
    handler_stack_words: usize,
}

/// How a synchronous command was carried out.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Done {
    /// The tick task has executed it, the result is exact.
    Executed,
    /// The caller cannot wait (ISR, kernel not running or locked, polled host): the command was only queued and
    /// its outcome is unknown.
    Queued,
}

/// Snapshot of a timer (`TimerHost::TimerInfo`), see [`Timer::query`].
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct TimerInfo {
    pub active: bool,
    /// Ticks until the next expiration, 0 if not active or overdue.
    pub remaining: Ticks,
    /// Initial delay stored by the last start, restart or change command.
    pub delay: Ticks,
    /// Reload period, 0 for a one-shot timer.
    pub period: Ticks,
}

/// Failure of a timer command (`stk::time::TimerHost::EResult`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TimerError {
    Cancelled,
    InvalidParam,
    QueueFull,
    NotReady,
    Failed,
    Active,
    Inactive,
    NotPeriodic,
}

fn timer_result(code: i8) -> Result<(), TimerError> {
    sync_result(code).map(|_| ())
}

fn sync_result(code: i8) -> Result<Done, TimerError> {
    Err(match code {
        0 => return Ok(Done::Executed),
        4 => return Ok(Done::Queued),
        -5 => TimerError::Cancelled,
        -4 => TimerError::InvalidParam,
        -3 => TimerError::QueueFull,
        -2 => TimerError::NotReady,
        1 => TimerError::Active,
        2 => TimerError::Inactive,
        3 => TimerError::NotPeriodic,
        _ => TimerError::Failed,
    })
}

/// Host of software timers: runs their callbacks in its own tasks, or in [`TimerHost::process`].
pub struct TimerHost {
    object: Opaque<{ layout::TIMER_HOST }>,
    _align: [layout::TimerHostAlign; 0],
    started: UnsafeCell<u8>,
    polled: AtomicBool,
    processing: UnsafeCell<u8>,
}

// SAFETY: commands go through the thread-safe queue of the host
unsafe impl Sync for TimerHost {}

// SAFETY: both fields are initialized
unsafe impl Construct for TimerHost {
    type Args = ();
    unsafe fn construct(slot: *mut Self, (): ()) {
        // SAFETY: `slot` is valid for writes
        unsafe {
            addr_of_mut!((*slot).started).cast::<u8>().write(0);
            addr_of_mut!((*slot).polled).write(AtomicBool::new(false));
            addr_of_mut!((*slot).processing).cast::<u8>().write(0);
            ffi::stk_rs_timer_host_construct(Opaque::raw(addr_of_mut!((*slot).object)));
        }
    }
}

impl TimerHost {
    /// Adds the host's tasks ([`HOST_TASKS`]) to the kernel. Call once, after [`Kernel::initialize`] and, for a
    /// static kernel, before [`Kernel::start`]. `access` is the mode of the handler tasks, which run the callbacks.
    ///
    /// # Panics
    /// If called twice or the tasks cannot be added.
    #[cfg(not(feature = "hrt"))]
    pub fn start_tasks(&'static self, kernel: Kernel, access: Access) {
        self.start_tasks_with(kernel, access, Config::new());
    }

    /// [`TimerHost::start_tasks`] with weights and stacks of your own.
    ///
    /// # Panics
    /// If called twice or the tasks cannot be added.
    #[cfg(not(feature = "hrt"))]
    pub fn start_tasks_with(&'static self, kernel: Kernel, access: Access, config: Config) {
        self.claim_start(kernel);
        let (tick_stack, tick_stack_words) =
            config.tick_stack.unwrap_or((core::ptr::null_mut(), 0));
        let (handler_stacks, handler_stack_words) = match &config.handler_stacks {
            Some((stacks, words)) => (stacks.as_ptr(), *words),
            None => (core::ptr::null(), 0),
        };
        let raw = RawConfig {
            tick_weight: config.tick_weight,
            handler_weight: config.handler_weight,
            tick_access: config.tick_access as u32,
            tick_stack,
            tick_stack_words,
            handler_stacks,
            handler_stack_words,
        };
        // SAFETY: constructed, initialized once; the stacks are static and claimed, `raw` is only read
        let code =
            unsafe { ffi::stk_rs_timer_host_initialize(self.object.ptr(), access as u32, &raw) };
        assert!(
            code == 0,
            "TimerHost tasks do not fit into the kernel, raise STK_MAX_TASKS"
        );
    }

    /// Stops all timers. The tasks of the host exit, after that it cannot be used or started again. A polled host
    /// stops its timers in the next [`TimerHost::process`] and stays usable.
    ///
    /// # Panics
    /// For a host with tasks if the feature `dynamic` is off, as tasks of a static kernel cannot exit.
    pub fn shutdown(&'static self) -> Result<(), TimerError> {
        assert!(
            cfg!(feature = "dynamic") || self.polled.load(Ordering::Acquire),
            "shutdown of a TimerHost with tasks needs the feature `dynamic`"
        );
        // SAFETY: constructed object
        timer_result(unsafe { ffi::stk_rs_timer_host_shutdown(self.object.ptr()) })
    }

    /// Is `task` one of this host's tasks, e.g. is the caller running in a callback? Always false if polled.
    pub fn is_host_task(&'static self, task: TaskId) -> bool {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_timer_host_is_host_task(self.object.ptr(), task.0) }
    }

    /// No active timers. May change right after the call, as may [`TimerHost::len`].
    pub fn is_empty(&'static self) -> bool {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_timer_host_is_empty(self.object.ptr()) }
    }

    /// Number of active timers.
    pub fn len(&'static self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_timer_host_size(self.object.ptr()) }
    }

    /// Tick count of the host's last evaluation of the deadlines, see [`crate::thread::ticks`] for the current one.
    pub fn time_now(&'static self) -> i64 {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_timer_host_time_now(self.object.ptr()) }
    }

    fn claim_start(&'static self, kernel: Kernel) {
        assert!(
            kernel.state() != State::Inactive,
            "kernel is not initialized"
        );
        // SAFETY: the flag is only accessed by stk_rs_claim
        assert!(
            unsafe { ffi::stk_rs_claim(self.started.get()) },
            "TimerHost started twice"
        );
    }

    /// Polled mode: no kernel tasks are created, the application calls [`TimerHost::process`] periodically and
    /// expired callbacks run inside that call. This is the mode for a hard real-time kernel. Call once, after
    /// [`Kernel::initialize`].
    pub fn start_polled(&'static self, kernel: Kernel) {
        self.claim_start(kernel);
        // SAFETY: constructed, initialized once
        unsafe { ffi::stk_rs_timer_host_initialize_polled(self.object.ptr()) };
        self.polled.store(true, Ordering::Release);
    }

    /// Handles pending commands and expired timers of a polled host. Returns the ticks until the earliest
    /// deadline ([`crate::WAIT_INFINITE`] without active timers), or `None` if another call is in progress
    /// (another task, or a callback calling this).
    ///
    /// Commands such as [`Timer::start`] take effect in the next call.
    ///
    /// # Panics
    /// If the host was not started with [`TimerHost::start_polled`].
    pub fn process(&'static self) -> Option<Ticks> {
        assert!(
            self.polled.load(Ordering::Acquire),
            "TimerHost is not in polled mode"
        );
        // SAFETY: the flag is only accessed by stk_rs_claim and stk_rs_release
        unsafe {
            if !ffi::stk_rs_claim(self.processing.get()) {
                return None;
            }
            let next = ffi::stk_rs_timer_host_process(self.object.ptr());
            ffi::stk_rs_release(self.processing.get());
            Some(next)
        }
    }
}

/// Arguments of a [`Timer`].
pub struct TimerArgs {
    host: &'static TimerHost,
    func: unsafe extern "C" fn(*const c_void),
    arg: *const c_void,
}

/// Data of a timer callback: the function and its parameter, both 'static.
pub struct Callback<P: Sync + 'static> {
    pub func: fn(&'static P),
    pub param: &'static P,
}

unsafe extern "C" fn thunk<P: Sync + 'static>(arg: *const c_void) {
    // SAFETY: created from a &'static Callback<P> in `TimerArgs::new`
    let callback = unsafe { &*arg.cast::<Callback<P>>() };
    (callback.func)(callback.param);
}

impl TimerArgs {
    pub fn new<P: Sync + 'static>(
        host: &'static TimerHost,
        callback: &'static Callback<P>,
    ) -> Self {
        Self {
            host,
            func: thunk::<P>,
            arg: (callback as *const Callback<P>).cast(),
        }
    }
}

/// A software timer, bound to one host for its lifetime.
pub struct Timer {
    object: Opaque<{ layout::TIMER }>,
    host: &'static TimerHost,
}

// SAFETY: commands go through the thread-safe queue of the host
unsafe impl Sync for Timer {}

// SAFETY: both fields are initialized
unsafe impl Construct for Timer {
    type Args = TimerArgs;
    unsafe fn construct(slot: *mut Self, a: TimerArgs) {
        // SAFETY: `slot` is valid for writes
        unsafe {
            addr_of_mut!((*slot).host).write(a.host);
            ffi::stk_rs_timer_construct(Opaque::raw(addr_of_mut!((*slot).object)), a.func, a.arg);
        }
    }
}

/// Delays and periods above [`WAIT_INFINITE`] are invalid.
fn check_range(values: &[Ticks]) -> Result<(), TimerError> {
    if values.iter().any(|&v| v > WAIT_INFINITE) {
        return Err(TimerError::InvalidParam);
    }
    Ok(())
}

/// Commands. Each only queues a request for the tick task and does not report its outcome: `Active`, `Inactive` and
/// `NotPeriodic` are judged from the timer's state at the call. If the command queue
/// (`STK_TIMER_COMMAND_QUEUE_SIZE`) is full, a task waits for a free slot, so do not issue commands with
/// interrupts masked; a caller which cannot wait gets `QueueFull`.
impl Timer {
    /// Starts an inactive timer; `period` 0 means one-shot.
    pub fn start(&'static self, delay: Ticks, period: Ticks) -> Result<(), TimerError> {
        check_range(&[delay, period])?;
        // SAFETY: constructed objects
        timer_result(unsafe {
            ffi::stk_rs_timer_start(self.host.object.ptr(), self.object.ptr(), delay, period)
        })
    }

    /// Starts the timer anew whether it is active or not. Calls which are still queued are merged,
    /// the latest wins.
    pub fn restart(&'static self, delay: Ticks, period: Ticks) -> Result<(), TimerError> {
        check_range(&[delay, period])?;
        // SAFETY: constructed objects
        timer_result(unsafe {
            ffi::stk_rs_timer_restart(self.host.object.ptr(), self.object.ptr(), delay, period)
        })
    }

    /// Starts an inactive timer, resets an active periodic one (the arguments are then ignored).
    /// An active one-shot timer is left alone.
    pub fn start_or_reset(&'static self, delay: Ticks, period: Ticks) -> Result<(), TimerError> {
        check_range(&[delay, period])?;
        // SAFETY: constructed objects
        timer_result(unsafe {
            ffi::stk_rs_timer_start_or_reset(
                self.host.object.ptr(),
                self.object.ptr(),
                delay,
                period,
            )
        })
    }

    /// Stops an active timer.
    pub fn stop(&'static self) -> Result<(), TimerError> {
        // SAFETY: constructed objects
        timer_result(unsafe { ffi::stk_rs_timer_stop(self.host.object.ptr(), self.object.ptr()) })
    }

    /// Restarts the period of an active periodic timer from now.
    pub fn reset(&'static self) -> Result<(), TimerError> {
        // SAFETY: constructed objects
        timer_result(unsafe { ffi::stk_rs_timer_reset(self.host.object.ptr(), self.object.ptr()) })
    }

    /// New period of an active periodic timer, used after the current deadline.
    pub fn set_period(&'static self, period: Ticks) -> Result<(), TimerError> {
        check_range(&[period])?;
        // SAFETY: constructed objects
        timer_result(unsafe {
            ffi::stk_rs_timer_set_period(self.host.object.ptr(), self.object.ptr(), period)
        })
    }

    pub fn is_active(&'static self) -> bool {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_timer_is_active(self.object.ptr()) }
    }
}

/// Synchronous commands: the caller blocks until the tick task has executed the command, so the result is exact.
/// See [`Done`] for callers which cannot wait. Do not call them with interrupts masked.
impl Timer {
    /// [`Timer::start`].
    pub fn start_sync(&'static self, delay: Ticks, period: Ticks) -> Result<Done, TimerError> {
        check_range(&[delay, period])?;
        // SAFETY: constructed objects
        sync_result(unsafe {
            ffi::stk_rs_timer_start_sync(self.host.object.ptr(), self.object.ptr(), delay, period)
        })
    }

    /// [`Timer::restart`], never merged with other calls.
    pub fn restart_sync(&'static self, delay: Ticks, period: Ticks) -> Result<Done, TimerError> {
        check_range(&[delay, period])?;
        // SAFETY: constructed objects
        sync_result(unsafe {
            ffi::stk_rs_timer_restart_sync(self.host.object.ptr(), self.object.ptr(), delay, period)
        })
    }

    /// Stores a new delay and period in an inactive timer without starting it.
    pub fn change_sync(&'static self, delay: Ticks, period: Ticks) -> Result<Done, TimerError> {
        check_range(&[delay, period])?;
        // SAFETY: constructed objects
        sync_result(unsafe {
            ffi::stk_rs_timer_change_sync(self.host.object.ptr(), self.object.ptr(), delay, period)
        })
    }

    /// Starts an inactive timer with its stored delay and period.
    pub fn activate_sync(&'static self) -> Result<Done, TimerError> {
        // SAFETY: constructed objects
        sync_result(unsafe {
            ffi::stk_rs_timer_activate_sync(self.host.object.ptr(), self.object.ptr())
        })
    }

    /// [`Timer::stop`]. Also waits for a running callback to return, except when called from a callback.
    pub fn stop_sync(&'static self) -> Result<Done, TimerError> {
        // SAFETY: constructed objects
        sync_result(unsafe {
            ffi::stk_rs_timer_stop_sync(self.host.object.ptr(), self.object.ptr())
        })
    }

    /// [`Timer::reset`].
    pub fn reset_sync(&'static self) -> Result<Done, TimerError> {
        // SAFETY: constructed objects
        sync_result(unsafe {
            ffi::stk_rs_timer_reset_sync(self.host.object.ptr(), self.object.ptr())
        })
    }

    /// [`Timer::set_period`].
    pub fn set_period_sync(&'static self, period: Ticks) -> Result<Done, TimerError> {
        check_range(&[period])?;
        // SAFETY: constructed objects
        sync_result(unsafe {
            ffi::stk_rs_timer_set_period_sync(self.host.object.ptr(), self.object.ptr(), period)
        })
    }

    /// Consistent snapshot, taken by the tick task. A caller which cannot wait gets an unsynchronized one.
    pub fn query(&'static self) -> Result<TimerInfo, TimerError> {
        let mut info = TimerInfo::default();
        // SAFETY: constructed objects, the out pointers are valid
        sync_result(unsafe {
            ffi::stk_rs_timer_query(
                self.host.object.ptr(),
                self.object.ptr(),
                &mut info.active,
                &mut info.remaining,
                &mut info.delay,
                &mut info.period,
            )
        })?;
        Ok(info)
    }
}

/// Values of the timer, read without synchronization: they may be stale. [`Timer::query`] is consistent.
impl Timer {
    /// Tick count at which an active timer expires.
    pub fn deadline(&'static self) -> i64 {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_timer_deadline(self.object.ptr()) }
    }

    /// Tick count of the last expiration, 0 if it never expired.
    pub fn timestamp(&'static self) -> i64 {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_timer_timestamp(self.object.ptr()) }
    }

    /// Reload period, 0 for a one-shot timer.
    pub fn period(&'static self) -> Ticks {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_timer_period(self.object.ptr()) }
    }

    /// Stored initial delay.
    pub fn delay(&'static self) -> Ticks {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_timer_delay(self.object.ptr()) }
    }

    /// Ticks until the next expiration, 0 if not active or overdue.
    pub fn remaining(&'static self) -> Ticks {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_timer_remaining(self.object.ptr()) }
    }
}
