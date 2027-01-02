//! `stk::sync::UnfairMutex` and `UnfairFastMutex`.

use super::mutex::sealed::Sealed;
use crate::cell::{Construct, Opaque};
use crate::{ffi, layout, wait_result, Ticks, WaitError};
use core::cell::UnsafeCell;
use core::marker::PhantomData;
use core::ops::{Deref, DerefMut};
use core::ptr::addr_of_mut;

macro_rules! unfair_mutex {
    (
        $(#[$doc:meta])*
        $mutex:ident, $guard:ident, $size:ident,
        $construct:ident, $lock:ident, $timed_lock:ident, $unlock:ident, $cv_wait:ident
    ) => {
        $(#[$doc])*
        pub struct $mutex<T> {
            object: Opaque<{ layout::$size }>,
            data: UnsafeCell<T>,
        }

        // SAFETY: the mutex gives exclusive access to `data`
        unsafe impl<T: Send> Sync for $mutex<T> {}

        // SAFETY: both fields are initialized
        unsafe impl<T: Send> Construct for $mutex<T> {
            type Args = T;
            unsafe fn construct(slot: *mut Self, value: T) {
                // SAFETY: `slot` is valid for writes
                unsafe {
                    addr_of_mut!((*slot).data).cast::<T>().write(value);
                    ffi::$construct(Opaque::raw(addr_of_mut!((*slot).object)));
                }
            }
        }

        impl<T> $mutex<T> {
            fn guard(&'static self) -> $guard<T> {
                $guard {
                    mutex: self,
                    _not_send: PhantomData,
                }
            }

            /// Blocks until the lock is taken.
            ///
            /// # Panics
            /// If the calling task already holds it.
            #[track_caller]
            pub fn lock(&'static self) -> $guard<T> {
                // SAFETY: constructed object
                match wait_result(unsafe { ffi::$lock(self.object.ptr()) }) {
                    Ok(()) => self.guard(),
                    Err(_) => panic!(concat!(
                        "stk::sync::",
                        stringify!($mutex),
                        " is already locked by this task"
                    )),
                }
            }

            pub fn try_lock_for(&'static self, ticks: Ticks) -> Result<$guard<T>, WaitError> {
                // SAFETY: constructed object
                wait_result(unsafe { ffi::$timed_lock(self.object.ptr(), ticks) })?;
                Ok(self.guard())
            }

            pub fn try_lock(&'static self) -> Option<$guard<T>> {
                self.try_lock_for(crate::NO_WAIT).ok()
            }
        }

        /// Unlocks on drop. Bound to the task which locked.
        #[must_use]
        pub struct $guard<T: 'static> {
            mutex: &'static $mutex<T>,
            _not_send: PhantomData<*mut ()>,
        }

        // SAFETY: sharing the guard shares `&T` only
        unsafe impl<T: Sync> Sync for $guard<T> {}

        impl<T> Deref for $guard<T> {
            type Target = T;
            fn deref(&self) -> &T {
                // SAFETY: locked
                unsafe { &*self.mutex.data.get() }
            }
        }

        impl<T> DerefMut for $guard<T> {
            fn deref_mut(&mut self) -> &mut T {
                // SAFETY: locked, guard borrowed mutably
                unsafe { &mut *self.mutex.data.get() }
            }
        }

        impl<T> Drop for $guard<T> {
            fn drop(&mut self) {
                // SAFETY: locked by this task
                unsafe { ffi::$unlock(self.mutex.object.ptr()) }
            }
        }

        impl<T> Sealed for $guard<T> {
            unsafe fn cv_wait(&self, cv: *mut u8, ticks: u32) -> i8 {
                // SAFETY: the guard proves the calling task owns the mutex
                unsafe { ffi::$cv_wait(cv, self.mutex.object.ptr(), ticks) }
            }
        }
    };
}

unfair_mutex!(
    /// `stk::sync::UnfairMutex` (with priority inheritance) protecting a value.
    ///
    /// Unlike [`super::Mutex`], unlocking does not hand the lock to a waiter: it frees the lock and wakes one
    /// waiter to compete for it. A task which unlocks and locks again does not block, so there is no lock
    /// convoy, but there is no order between waiters and no bound on their waiting time.
    ///
    /// Recursive locking is rejected because it would create two `&mut` to the value. Task context only.
    UnfairMutex,
    UnfairMutexGuard,
    UNFAIR_MUTEX,
    stk_rs_umutex_construct,
    stk_rs_umutex_lock,
    stk_rs_umutex_timed_lock,
    stk_rs_umutex_unlock,
    stk_rs_cv_wait_umutex
);

unfair_mutex!(
    /// `stk::sync::UnfairFastMutex` protecting a value: [`super::UnfairMutex`] without the recursion counter.
    ///
    /// Recursive locking is rejected because it would create two `&mut` to the value. Task context only.
    UnfairFastMutex,
    UnfairFastMutexGuard,
    UNFAIR_FAST_MUTEX,
    stk_rs_ufmutex_construct,
    stk_rs_ufmutex_lock,
    stk_rs_ufmutex_timed_lock,
    stk_rs_ufmutex_unlock,
    stk_rs_cv_wait_ufmutex
);
