//! Time utilities (`stk::time`).
use crate::cell::Opaque;
use crate::{ffi, layout, Ticks};
use core::marker::PhantomData;
use core::mem::MaybeUninit;
use core::ptr::addr_of_mut;

/// `stk::time::PeriodicTrigger`: [`PeriodicTrigger::poll`] returns `true` once per period, without drift.
/// A plain value, owned by the task which polls it.
pub struct PeriodicTrigger {
    object: Opaque<{ layout::TRIGGER }>,
    started: bool,
    _not_sync: PhantomData<*mut ()>,
}

// SAFETY: plain data without address dependencies
unsafe impl Send for PeriodicTrigger {}

impl PeriodicTrigger {
    /// Creates a stopped trigger, see [`PeriodicTrigger::restart`].
    ///
    /// # Panics
    /// If `period` is 0.
    pub fn new(period: Ticks) -> Self {
        assert!(period > 0, "zero period");
        let mut slot = MaybeUninit::<Self>::uninit();
        let p = slot.as_mut_ptr();
        // SAFETY: every field is initialized, the marker is zero-sized
        unsafe {
            ffi::stk_rs_trigger_construct(Opaque::raw(addr_of_mut!((*p).object)), period);
            addr_of_mut!((*p).started).write(false);
            slot.assume_init()
        }
    }

    /// Starts (or re-phases) the trigger: it fires one period from now.
    pub fn restart(&mut self) {
        // SAFETY: exclusive access
        unsafe { ffi::stk_rs_trigger_restart(self.object.ptr()) };
        self.started = true;
    }

    /// `true` if the trigger time has been reached. A trigger which was never started is started by the
    /// first call.
    pub fn poll(&mut self) -> bool {
        if !self.started {
            self.restart();
        }
        // SAFETY: exclusive access, started
        unsafe { ffi::stk_rs_trigger_poll(self.object.ptr()) }
    }

    /// Changes the period, keeping the phase.
    ///
    /// # Panics
    /// If `period` is 0.
    pub fn set_period(&mut self, period: Ticks) {
        assert!(period > 0, "zero period");
        // SAFETY: exclusive access
        unsafe { ffi::stk_rs_trigger_set_period(self.object.ptr(), period) }
    }

    pub fn period(&self) -> Ticks {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_trigger_period(self.object.ptr()) }
    }
}

/// `stk::time::Stopwatch`: counter units elapsed between successive calls. The counter is supplied by the
/// caller, e.g. [`crate::thread::HiResClock::cycles`]. One wrap-around of a 64-bit counter is handled.
///
/// ```ignore
/// let mut clock = HiResClock::new();
/// let mut watch = Stopwatch::new();
/// watch.start(|| clock.cycles());
/// work();
/// let cycles = watch.update(|| clock.cycles());
/// ```
#[derive(Clone, Copy, Debug, Default)]
pub struct Stopwatch {
    previous: Option<u64>,
}

impl Stopwatch {
    /// Creates a stopped stopwatch.
    pub const fn new() -> Self {
        Self { previous: None }
    }

    /// Takes the current counter value as the reference point.
    pub fn start(&mut self, now: impl FnOnce() -> u64) {
        self.previous = Some(now());
    }

    /// Units elapsed since the last [`Stopwatch::start`] or `update`, which then becomes the reference point.
    /// The first call on a stopped stopwatch starts it and returns 0.
    pub fn update(&mut self, now: impl FnOnce() -> u64) -> u64 {
        let now = now();
        let elapsed = self
            .previous
            .map_or(0, |previous| now.wrapping_sub(previous));
        self.previous = Some(now);
        elapsed
    }
}
