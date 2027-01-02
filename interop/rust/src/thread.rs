//! Services of the calling task, plus critical section and scheduler lock.
use crate::cell::{Construct, Opaque};
use crate::task::TaskId;
use crate::{ffi, layout, Ticks};
use core::marker::PhantomData;
use core::ptr::addr_of_mut;

pub fn current() -> TaskId {
    // SAFETY: valid after the kernel is initialized, asserted by STK
    TaskId(unsafe { ffi::stk_rs_tid() })
}

/// Index of the calling CPU core (`STK_ARCH_GET_CPU_ID()`), always 0 if [`crate::kernel::CPU_COUNT`] is 1.
pub fn cpu_id() -> usize {
    // SAFETY: reads a CPU identification register
    unsafe { ffi::stk_rs_cpu_id() as usize }
}

/// `true` inside an interrupt handler (`stk::hw::IsInsideISR`). The RISC-V port does not recognize an
/// application's own interrupt handlers.
pub fn is_in_isr() -> bool {
    // SAFETY: reads a CPU register
    unsafe { ffi::stk_rs_is_in_isr() }
}

/// `true` if the caller runs with privileges (`stk::hw::IsPrivilegedContext`): an interrupt handler, a
/// [`crate::Access::Privileged`] task or code before the kernel is started.
pub fn is_privileged() -> bool {
    // SAFETY: reads a CPU register
    unsafe { ffi::stk_rs_is_privileged() }
}

/// Ticks since the kernel started.
pub fn ticks() -> i64 {
    // SAFETY: plain query
    unsafe { ffi::stk_rs_ticks() }
}

/// Milliseconds since the kernel started (`stk::GetTimeNowMs`), with the precision of one tick.
pub fn time_now_ms() -> i64 {
    let resolution = i64::from(tick_resolution_us());
    if resolution == 1000 {
        ticks() // no 64-bit multiply and divide
    } else {
        ticks() * resolution / 1000
    }
}

/// Microseconds per tick.
pub fn tick_resolution_us() -> u32 {
    // SAFETY: plain query
    unsafe { ffi::stk_rs_tick_resolution() }
}

pub fn ms_to_ticks(ms: u32) -> Ticks {
    let res = u64::from(tick_resolution_us().max(1));
    (u64::from(ms) * 1000 / res).min(u64::from(crate::WAIT_INFINITE)) as Ticks
}

/// Puts the calling task to sleep. `false` if not possible (HRT mode or scheduler locked).
pub fn sleep(ticks: Ticks) -> bool {
    if cfg!(feature = "hrt") {
        return false; // STK asserts on it
    }
    // SAFETY: task context, asserted by STK
    unsafe { ffi::stk_rs_sleep(ticks) }
}

pub fn sleep_ms(ms: u32) -> bool {
    sleep(ms_to_ticks(ms))
}

pub fn sleep_until(timestamp: i64) -> bool {
    if cfg!(feature = "hrt") {
        return false; // STK asserts on it
    }
    // SAFETY: task context, asserted by STK
    unsafe { ffi::stk_rs_sleep_until(timestamp) }
}

/// Busy-waits, keeping the task scheduled.
pub fn delay(ticks: Ticks) {
    // SAFETY: task context, asserted by STK
    unsafe { ffi::stk_rs_delay(ticks) }
}

/// [`delay`] in milliseconds (`stk::DelayMs`), rounded down to whole ticks.
pub fn delay_ms(ms: u32) {
    delay(ms_to_ticks(ms))
}

/// Gives up the CPU. In an `hrt` kernel it ends the current job: the task runs again at its next period.
pub fn yield_now() {
    // SAFETY: task context, asserted by STK
    unsafe { ffi::stk_rs_yield() }
}

/// Ends the sleep or wait of a task early.
pub fn wake(task: TaskId) {
    // SAFETY: STK ignores unknown or running tasks
    unsafe { ffi::stk_rs_sleep_cancel(task.0) }
}

/// Exits the calling task of a dynamic kernel.
///
/// # Safety
/// There is no unwinding: destructors of the task's locals do not run, although its stack memory is reused when
/// the task is added again. Prefer returning from the entry function.
#[cfg(feature = "dynamic")]
pub unsafe fn exit() -> ! {
    // SAFETY: caller's contract
    unsafe { ffi::stk_rs_exit_task() };
    unreachable!("ExitTask returned");
}

/// Runs `f` with interrupts masked (`stk::hw::CriticalSection`). Do not block inside.
pub fn critical_section<R>(f: impl FnOnce() -> R) -> R {
    struct Guard(u32);
    impl Drop for Guard {
        fn drop(&mut self) {
            // SAFETY: matches the enter below
            unsafe { ffi::stk_rs_cs_exit(self.0) }
        }
    }
    // SAFETY: exited by the guard
    let _guard = Guard(unsafe { ffi::stk_rs_cs_enter() });
    f()
}

/// Runs `f` without task switching; interrupts stay enabled. Do not block inside.
/// Returns `None` without calling `f` if the scheduler cannot be locked (ISR, HRT, not running).
pub fn with_scheduler_locked<R>(f: impl FnOnce() -> R) -> Option<R> {
    struct Guard(bool);
    impl Drop for Guard {
        fn drop(&mut self) {
            // SAFETY: restores the state seen by the lock below
            unsafe { ffi::stk_rs_restore_scheduler(self.0) }
        }
    }
    // SAFETY: restored by the guard
    let previous = unsafe { ffi::stk_rs_lock_scheduler() };
    if previous < 0 {
        return None;
    }
    let _guard = Guard(previous == 1);
    Some(f())
}

/// `stk::hw::HiResClock`: a cycle counter. One instance per owner, it is not re-entrant.
pub struct HiResClock {
    object: Opaque<{ layout::HIRES_CLOCK }>,
    _not_sync: PhantomData<*mut ()>,
}

// SAFETY: constructed in place by C++
unsafe impl Construct for HiResClock {
    type Args = ();
    unsafe fn construct(slot: *mut Self, (): ()) {
        // SAFETY: `slot` is valid for writes
        unsafe { ffi::stk_rs_hires_construct(Opaque::raw(addr_of_mut!((*slot).object))) }
    }
}

impl HiResClock {
    /// Creates a clock on the stack. It holds counters only and may move.
    pub fn new() -> Self {
        let mut slot = core::mem::MaybeUninit::<Self>::uninit();
        // SAFETY: construct initializes the object, the marker is zero-sized
        unsafe {
            Self::construct(slot.as_mut_ptr(), ());
            slot.assume_init()
        }
    }

    pub fn cycles(&mut self) -> u64 {
        // SAFETY: exclusive access
        unsafe { ffi::stk_rs_hires_cycles(self.object.ptr()) }
    }

    pub fn frequency_hz(&self) -> u32 {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_hires_frequency(self.object.ptr()) }
    }
}

impl Default for HiResClock {
    fn default() -> Self {
        Self::new()
    }
}
