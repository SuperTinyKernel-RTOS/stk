use crate::cell::{Construct, Opaque};
use crate::{ffi, layout, WaitError};
use core::ptr::addr_of_mut;

/// `stk::sync::Barrier`: releases its waiters when `count` tasks have arrived, then starts over.
/// Initialize with `BARRIER.init(count)`. Task context only.
pub struct Barrier {
    object: Opaque<{ layout::BARRIER }>,
}

// SAFETY: the C++ object synchronizes internally
unsafe impl Sync for Barrier {}

// SAFETY: the only field is initialized
unsafe impl Construct for Barrier {
    type Args = u32;
    unsafe fn construct(slot: *mut Self, count: u32) {
        assert!(count > 0, "barrier for zero tasks");
        // SAFETY: `slot` is valid for writes
        unsafe { ffi::stk_rs_barrier_construct(Opaque::raw(addr_of_mut!((*slot).object)), count) }
    }
}

impl Barrier {
    /// Waits for the others. `Ok(true)` in the task which arrived last, `Ok(false)` in the rest.
    /// A cancelled waiter no longer counts as arrived.
    pub fn wait(&'static self) -> Result<bool, WaitError> {
        // SAFETY: constructed object
        match unsafe { ffi::stk_rs_barrier_wait(self.object.ptr()) } {
            0 => Ok(false),
            1 => Ok(true),
            2 => Err(WaitError::Canceled),
            3 => Err(WaitError::Deleted),
            _ => Err(WaitError::Failed),
        }
    }
}
