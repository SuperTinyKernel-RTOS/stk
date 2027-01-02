use crate::cell::{Construct, Opaque};
use crate::{ffi, layout, wait_result, Ticks, WaitError};
use core::cell::UnsafeCell;
use core::marker::PhantomData;
use core::ops::{Deref, DerefMut};
use core::ptr::addr_of_mut;

/// `stk::sync::FastMutex` protecting a value: smaller and faster than [`super::Mutex`], it cannot be used with
/// [`super::Condvar`].
///
/// Recursive locking is rejected because it would create two `&mut` to the value. Task context only.
pub struct FastMutex<T> {
    object: Opaque<{ layout::FAST_MUTEX }>,
    data: UnsafeCell<T>,
}

// SAFETY: the mutex gives exclusive access to `data`
unsafe impl<T: Send> Sync for FastMutex<T> {}

// SAFETY: both fields are initialized
unsafe impl<T: Send> Construct for FastMutex<T> {
    type Args = T;
    unsafe fn construct(slot: *mut Self, value: T) {
        // SAFETY: `slot` is valid for writes
        unsafe {
            addr_of_mut!((*slot).data).cast::<T>().write(value);
            ffi::stk_rs_fmutex_construct(Opaque::raw(addr_of_mut!((*slot).object)));
        }
    }
}

impl<T> FastMutex<T> {
    fn guard(&'static self) -> FastMutexGuard<T> {
        FastMutexGuard {
            mutex: self,
            _not_send: PhantomData,
        }
    }

    /// Blocks until the lock is taken.
    ///
    /// # Panics
    /// If the calling task already holds it.
    #[track_caller]
    pub fn lock(&'static self) -> FastMutexGuard<T> {
        // SAFETY: constructed object
        match wait_result(unsafe { ffi::stk_rs_fmutex_lock(self.object.ptr()) }) {
            Ok(()) => self.guard(),
            Err(_) => panic!("stk::sync::FastMutex is already locked by this task"),
        }
    }

    pub fn try_lock_for(&'static self, ticks: Ticks) -> Result<FastMutexGuard<T>, WaitError> {
        // SAFETY: constructed object
        wait_result(unsafe { ffi::stk_rs_fmutex_timed_lock(self.object.ptr(), ticks) })?;
        Ok(self.guard())
    }

    pub fn try_lock(&'static self) -> Option<FastMutexGuard<T>> {
        self.try_lock_for(crate::NO_WAIT).ok()
    }
}

/// Unlocks on drop. Bound to the task which locked.
#[must_use]
pub struct FastMutexGuard<T: 'static> {
    mutex: &'static FastMutex<T>,
    _not_send: PhantomData<*mut ()>,
}

// SAFETY: sharing the guard shares `&T` only
unsafe impl<T: Sync> Sync for FastMutexGuard<T> {}

impl<T> Deref for FastMutexGuard<T> {
    type Target = T;
    fn deref(&self) -> &T {
        // SAFETY: locked
        unsafe { &*self.mutex.data.get() }
    }
}

impl<T> DerefMut for FastMutexGuard<T> {
    fn deref_mut(&mut self) -> &mut T {
        // SAFETY: locked, guard borrowed mutably
        unsafe { &mut *self.mutex.data.get() }
    }
}

impl<T> Drop for FastMutexGuard<T> {
    fn drop(&mut self) {
        // SAFETY: locked by this task
        unsafe { ffi::stk_rs_fmutex_unlock(self.mutex.object.ptr()) }
    }
}
