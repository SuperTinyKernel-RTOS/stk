//! Application-driven time: the tick from your own timer (feature `external-tick`) and suspension of the
//! scheduler (feature `tickless`).
//!
//! With `external-tick` STK touches no tick timer. Your timer interrupt reports the time to the kernel. With
//! `tickless` too (and `STK_TICKLESS_IDLE 1` in `stk_config.h`), the kernel answers when it needs the next call, so
//! the core can sleep in between: see `process_elapsed` and `examples/qemu-mps2-external-tick`.

use crate::ffi;
#[cfg(feature = "tickless")]
use crate::Ticks;

/// The tick was not delivered.
#[cfg(feature = "external-tick")]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TickError {
    /// The scheduler is not running: try again one tick later.
    NotRunning,
    /// The scheduler is suspended: stop the alarm until `resume`.
    Suspended,
}

#[cfg(feature = "external-tick")]
fn status(code: i64) -> Result<u32, TickError> {
    match code {
        -1 => panic!("the tick must be delivered from an interrupt"),
        -2 => Err(TickError::NotRunning),
        -3 => Err(TickError::Suspended),
        n => Ok(n as u32),
    }
}

/// Delivers one tick. Call once per tick period.
///
/// # Safety
/// Call only from one interrupt, which is not re-entered and has exactly the priority of PendSV: the lowest
/// one (`NVIC_SetPriority(irq, (1 << __NVIC_PRIO_BITS) - 1)`). If PendSV can preempt it, the core faults.
///
/// # Panics
/// If called outside of an interrupt (not detected on RISC-V).
#[cfg(all(feature = "external-tick", not(feature = "tickless")))]
pub unsafe fn process() -> Result<(), TickError> {
    // SAFETY: the context is the caller's contract
    status(unsafe { ffi::stk_rs_tick() }).map(|_| ())
}

/// Delivers the whole ticks which passed since the previous call (since [`crate::kernel::Kernel::start`] for the
/// first one). `Ok(next)`: arm your timer for `next` ticks, counted from this call's tick boundary. Calling
/// earlier is allowed, `elapsed` may be 0.
///
/// The alarm does not move when another interrupt wakes a task while the core is idle: pend the tick interrupt
/// there, otherwise the task waits until the previously armed deadline.
///
/// # Safety
/// Call only from one interrupt, which is not re-entered and has exactly the priority of PendSV: the lowest
/// one (`NVIC_SetPriority(irq, (1 << __NVIC_PRIO_BITS) - 1)`). If PendSV can preempt it, the core faults.
///
/// # Panics
/// If called outside of an interrupt (not detected on RISC-V).
#[cfg(all(feature = "external-tick", feature = "tickless"))]
pub unsafe fn process_elapsed(elapsed: Ticks) -> Result<Ticks, TickError> {
    // SAFETY: the context is the caller's contract
    status(unsafe { ffi::stk_rs_tick_elapsed(elapsed) })
}

/// Suspends scheduling, e.g. before a deep sleep or a clock change. Returns the ticks until the next wake-up
/// which the kernel knows about, or `None` if nothing was done (not running, scheduler locked, unprivileged).
///
/// A task which calls this is switched out, and continues after [`resume`]. So something else must call
/// [`resume`]: typically the interrupt which ends the sleep.
///
/// # Safety
/// Privileged code only. Not inside [`crate::thread::critical_section`] (it would end it) or while holding a
/// lock, and no blocking kernel service may be used until [`resume`].
#[cfg(feature = "tickless")]
pub unsafe fn suspend() -> Option<Ticks> {
    // SAFETY: the context is the caller's contract
    let ticks = unsafe { ffi::stk_rs_suspend() };
    u32::try_from(ticks).ok()
}

/// Resumes after [`suspend`]. `elapsed` is the time spent suspended; with `external-tick` it is all time since the
/// last tick which was delivered, and you restart your timer for 1 tick. `false` if the scheduler was not
/// suspended (or the caller is unprivileged).
#[cfg(feature = "tickless")]
pub fn resume(elapsed: Ticks) -> bool {
    // SAFETY: checked by the glue
    unsafe { ffi::stk_rs_resume(elapsed) }
}
