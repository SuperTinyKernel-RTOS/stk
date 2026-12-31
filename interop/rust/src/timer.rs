//! Software timers (`stk::time::TimerHost`).
use crate::cell::{Construct, Opaque};
use crate::kernel::{Kernel, State};
#[cfg(not(feature = "hrt"))]
use crate::task::Access;
use crate::{ffi, layout, Ticks};
use core::cell::UnsafeCell;
use core::ffi::c_void;
use core::ptr::addr_of_mut;
use core::sync::atomic::{AtomicBool, Ordering};

/// Kernel task slots used by a [`TimerHost`] with tasks. A polled host uses none.
pub const HOST_TASKS: usize = layout::TIMER_HOST_TASKS;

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
    Err(match code {
        0 | 4 => return Ok(()), // done, or queued from a context which cannot wait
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
    /// static kernel, before [`Kernel::start`].
    ///
    /// # Panics
    /// If called twice or the tasks cannot be added.
    #[cfg(not(feature = "hrt"))]
    pub fn start_tasks(&'static self, kernel: Kernel, access: Access) {
        self.claim_start(kernel);
        // SAFETY: constructed, initialized once
        let code = unsafe { ffi::stk_rs_timer_host_initialize(self.object.ptr(), access as u32) };
        assert!(
            code == 0,
            "TimerHost tasks do not fit into the kernel, raise STK_MAX_TASKS"
        );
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

impl Timer {
    /// Starts an inactive timer; `period` 0 means one-shot.
    pub fn start(&'static self, delay: Ticks, period: Ticks) -> Result<(), TimerError> {
        // SAFETY: constructed objects
        timer_result(unsafe {
            ffi::stk_rs_timer_start(self.host.object.ptr(), self.object.ptr(), delay, period)
        })
    }

    pub fn restart(&'static self, delay: Ticks, period: Ticks) -> Result<(), TimerError> {
        // SAFETY: constructed objects
        timer_result(unsafe {
            ffi::stk_rs_timer_restart(self.host.object.ptr(), self.object.ptr(), delay, period)
        })
    }

    pub fn stop(&'static self) -> Result<(), TimerError> {
        // SAFETY: constructed objects
        timer_result(unsafe { ffi::stk_rs_timer_stop(self.host.object.ptr(), self.object.ptr()) })
    }

    pub fn is_active(&'static self) -> bool {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_timer_is_active(self.object.ptr()) }
    }
}
