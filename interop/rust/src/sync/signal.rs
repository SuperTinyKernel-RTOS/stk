//! Semaphore, event and event flags.
use crate::cell::{Construct, Opaque};
use crate::{ffi, layout, wait_result, Ticks, WaitError, NO_WAIT, WAIT_INFINITE};
use core::ptr::addr_of_mut;

/// `stk::sync::Semaphore` (16-bit counter). Arguments of `init`: `(initial, max)`.
pub struct Semaphore {
    object: Opaque<{ layout::SEMAPHORE }>,
}

// SAFETY: the C++ object synchronizes internally
unsafe impl Sync for Semaphore {}

// SAFETY: the only field is initialized
unsafe impl Construct for Semaphore {
    type Args = (u16, u16);
    unsafe fn construct(slot: *mut Self, (initial, max): (u16, u16)) {
        assert!(max > 0 && initial <= max, "invalid semaphore counts");
        // SAFETY: `slot` is valid for writes
        unsafe {
            ffi::stk_rs_sem_construct(Opaque::raw(addr_of_mut!((*slot).object)), initial, max)
        }
    }
}

impl Semaphore {
    pub fn acquire(&'static self) -> Result<(), WaitError> {
        self.acquire_for(WAIT_INFINITE)
    }

    pub fn acquire_for(&'static self, ticks: Ticks) -> Result<(), WaitError> {
        // SAFETY: constructed object
        wait_result(unsafe { ffi::stk_rs_sem_wait(self.object.ptr(), ticks) })
    }

    pub fn try_acquire(&'static self) -> bool {
        self.acquire_for(NO_WAIT).is_ok()
    }

    /// Increments the counter. Asserts if it is at its maximum, see [`Semaphore::try_release`].
    pub fn release(&'static self) {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_sem_signal(self.object.ptr()) }
    }

    pub fn try_release(&'static self) -> bool {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_sem_try_signal(self.object.ptr()) }
    }

    pub fn count(&'static self) -> u16 {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_sem_count(self.object.ptr()) }
    }
}

/// `stk::sync::Event`. Arguments of `init`: `(manual_reset, signaled)`.
pub struct Event {
    object: Opaque<{ layout::EVENT }>,
}

// SAFETY: the C++ object synchronizes internally
unsafe impl Sync for Event {}

// SAFETY: the only field is initialized
unsafe impl Construct for Event {
    type Args = (bool, bool);
    unsafe fn construct(slot: *mut Self, (manual_reset, signaled): (bool, bool)) {
        // SAFETY: `slot` is valid for writes
        unsafe {
            ffi::stk_rs_event_construct(
                Opaque::raw(addr_of_mut!((*slot).object)),
                manual_reset,
                signaled,
            )
        }
    }
}

impl Event {
    pub fn set(&'static self) -> bool {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_event_set(self.object.ptr()) }
    }

    pub fn reset(&'static self) -> bool {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_event_reset(self.object.ptr()) }
    }

    pub fn pulse(&'static self) {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_event_pulse(self.object.ptr()) }
    }

    pub fn wait(&'static self) -> Result<(), WaitError> {
        self.wait_for(WAIT_INFINITE)
    }

    pub fn wait_for(&'static self, ticks: Ticks) -> Result<(), WaitError> {
        // SAFETY: constructed object
        wait_result(unsafe { ffi::stk_rs_event_wait(self.object.ptr(), ticks) })
    }
}

/// How [`EventFlags::wait_for`] matches and consumes flags.
#[derive(Clone, Copy, Debug, Default)]
pub struct FlagsOptions {
    /// Require every requested flag instead of any.
    pub all: bool,
    /// Leave the matched flags set.
    pub keep: bool,
}

/// State of one [`EventFlags::sync`] rendezvous group (`EventFlagsT::SyncContext`). Share one between all tasks
/// which meet, e.g. next to the flags; independent groups use separate ones. Argument of `init`: `()`.
pub struct SyncContext {
    object: Opaque<{ layout::SYNC_CONTEXT }>,
}

// SAFETY: the C++ code accesses it in critical sections only
unsafe impl Sync for SyncContext {}

// SAFETY: the only field is initialized
unsafe impl Construct for SyncContext {
    type Args = ();
    unsafe fn construct(slot: *mut Self, (): ()) {
        // SAFETY: `slot` is valid for writes
        unsafe { ffi::stk_rs_flags_context_construct(Opaque::raw(addr_of_mut!((*slot).object))) }
    }
}

/// `stk::sync::EventFlagsT<uint32_t>`. Bit 31 is reserved. Argument of `init`: initial flags.
pub struct EventFlags {
    object: Opaque<{ layout::EVENT_FLAGS }>,
}

// SAFETY: the C++ object synchronizes internally
unsafe impl Sync for EventFlags {}

// SAFETY: the only field is initialized
unsafe impl Construct for EventFlags {
    type Args = u32;
    unsafe fn construct(slot: *mut Self, initial: u32) {
        assert!(initial & EventFlags::RESERVED == 0, "bit 31 is reserved");
        // SAFETY: `slot` is valid for writes
        unsafe { ffi::stk_rs_flags_construct(Opaque::raw(addr_of_mut!((*slot).object)), initial) }
    }
}

impl EventFlags {
    const RESERVED: u32 = 1 << 31;

    /// Sets flags and wakes satisfied waiters. Returns the flags left set.
    pub fn set(&'static self, flags: u32) -> Result<u32, WaitError> {
        // SAFETY: constructed object
        Self::check(unsafe { ffi::stk_rs_flags_set(self.object.ptr(), flags) })
    }

    /// Clears flags. Returns the previous value.
    pub fn clear(&'static self, flags: u32) -> Result<u32, WaitError> {
        // SAFETY: constructed object
        Self::check(unsafe { ffi::stk_rs_flags_clear(self.object.ptr(), flags) })
    }

    pub fn get(&'static self) -> u32 {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_flags_get(self.object.ptr()) }
    }

    /// Rendezvous of tasks (`EventFlagsT::Sync`): sets `set_flags`, then waits until all of `wait_flags` are set.
    /// Whoever completes the set clears `wait_flags` once and releases every task waiting in `sync` with the
    /// same `group`. All of them must pass the same `wait_flags`; `set_flags` of 0 waits without contributing.
    ///
    /// Returns the flags as they were at completion, before clearing; if the group completes again before a
    /// released task runs, that task gets the later value. Flags set by a call which then times out
    /// stay set. [`WaitError::Failed`] without setting anything if `wait_flags` is 0, bit 31 is used, or an ISR
    /// passes a timeout other than [`crate::NO_WAIT`].
    pub fn sync(
        &'static self,
        group: &'static SyncContext,
        set_flags: u32,
        wait_flags: u32,
        ticks: Ticks,
    ) -> Result<u32, WaitError> {
        let mut actual = 0;
        // SAFETY: constructed objects, valid out pointer
        wait_result(unsafe {
            ffi::stk_rs_flags_sync(
                self.object.ptr(),
                group.object.ptr(),
                set_flags,
                wait_flags,
                ticks,
                &mut actual,
            )
        })?;
        Ok(actual)
    }

    /// Waits for flags. Returns the value which satisfied the wait.
    pub fn wait_for(
        &'static self,
        flags: u32,
        options: FlagsOptions,
        ticks: Ticks,
    ) -> Result<u32, WaitError> {
        let bits = u32::from(options.all) | (u32::from(options.keep) << 1);
        let mut actual = 0;
        // SAFETY: constructed object, valid out pointer
        wait_result(unsafe {
            ffi::stk_rs_flags_wait(self.object.ptr(), flags, bits, ticks, &mut actual)
        })?;
        Ok(actual)
    }

    fn check(value: u32) -> Result<u32, WaitError> {
        if value & Self::RESERVED == 0 {
            Ok(value)
        } else {
            Err(WaitError::Failed)
        }
    }
}
