use crate::cell::{Construct, Opaque};
use crate::{ffi, layout};
use core::marker::PhantomData;
use core::ops::Deref;
use core::ptr::addr_of_mut;

/// `stk::sync::SpinLock` (recursive, owned by a task) protecting a value.
///
/// The same task may lock it again, therefore the guard only gives `&T`: use `Cell` or `RefCell` inside to
/// mutate. ([`super::SpinLock`] is `stk::hw::SpinLock`: not recursive, gives `&mut T`.) Waiting tasks spin, so
/// keep the locked region short. Task context only.
pub struct ReentrantSpinLock<T> {
    object: Opaque<{ layout::REENTRANT_SPINLOCK }>,
    data: T,
}

// SAFETY: only the owning task reaches `data` while it holds the lock
unsafe impl<T: Send> Sync for ReentrantSpinLock<T> {}

// SAFETY: both fields are initialized
unsafe impl<T: Send> Construct for ReentrantSpinLock<T> {
    type Args = T;
    unsafe fn construct(slot: *mut Self, value: T) {
        // SAFETY: `slot` is valid for writes
        unsafe {
            addr_of_mut!((*slot).data).write(value);
            ffi::stk_rs_rspin_construct(Opaque::raw(addr_of_mut!((*slot).object)));
        }
    }
}

impl<T> ReentrantSpinLock<T> {
    fn guard(&'static self) -> ReentrantSpinLockGuard<T> {
        ReentrantSpinLockGuard {
            lock: self,
            _not_send: PhantomData,
        }
    }

    /// # Panics
    /// If called from an ISR.
    #[track_caller]
    pub fn lock(&'static self) -> ReentrantSpinLockGuard<T> {
        // SAFETY: constructed object
        assert!(
            unsafe { ffi::stk_rs_rspin_lock(self.object.ptr()) },
            "ReentrantSpinLock used in an ISR"
        );
        self.guard()
    }

    /// `None` if another task holds it (or in an ISR).
    pub fn try_lock(&'static self) -> Option<ReentrantSpinLockGuard<T>> {
        // SAFETY: constructed object
        if unsafe { ffi::stk_rs_rspin_try_lock(self.object.ptr()) } {
            Some(self.guard())
        } else {
            None
        }
    }
}

/// Unlocks once on drop. Bound to the task which locked.
#[must_use]
pub struct ReentrantSpinLockGuard<T: 'static> {
    lock: &'static ReentrantSpinLock<T>,
    _not_send: PhantomData<*mut ()>,
}

impl<T> Deref for ReentrantSpinLockGuard<T> {
    type Target = T;
    fn deref(&self) -> &T {
        &self.lock.data
    }
}

impl<T> Drop for ReentrantSpinLockGuard<T> {
    fn drop(&mut self) {
        // SAFETY: locked by this task
        unsafe { ffi::stk_rs_rspin_unlock(self.lock.object.ptr()) }
    }
}
