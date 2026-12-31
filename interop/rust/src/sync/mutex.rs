use crate::cell::{Construct, Opaque};
use crate::{ffi, layout, wait_result, Ticks, WaitError};
use core::cell::UnsafeCell;
use core::marker::PhantomData;
use core::ops::{Deref, DerefMut};
use core::ptr::addr_of_mut;

/// `stk::sync::Mutex` (with priority inheritance) protecting a value.
///
/// Recursive locking is rejected because it would create two `&mut` to the value. Task context only.
pub struct Mutex<T> {
    object: Opaque<{ layout::MUTEX }>,
    data: UnsafeCell<T>,
}

// SAFETY: the mutex gives exclusive access to `data`
unsafe impl<T: Send> Sync for Mutex<T> {}

// SAFETY: both fields are initialized
unsafe impl<T: Send> Construct for Mutex<T> {
    type Args = T;
    unsafe fn construct(slot: *mut Self, value: T) {
        // SAFETY: `slot` is valid for writes
        unsafe {
            addr_of_mut!((*slot).data).cast::<T>().write(value);
            ffi::stk_rs_mutex_construct(Opaque::raw(addr_of_mut!((*slot).object)));
        }
    }
}

impl<T> Mutex<T> {
    fn guard(&'static self) -> MutexGuard<T> {
        MutexGuard {
            mutex: self,
            _not_send: PhantomData,
        }
    }

    /// Blocks until the lock is taken.
    ///
    /// # Panics
    /// If the calling task already holds it.
    #[track_caller]
    pub fn lock(&'static self) -> MutexGuard<T> {
        // SAFETY: constructed object
        match wait_result(unsafe { ffi::stk_rs_mutex_lock(self.object.ptr()) }) {
            Ok(()) => self.guard(),
            Err(_) => panic!("stk::sync::Mutex is already locked by this task"),
        }
    }

    pub fn try_lock_for(&'static self, ticks: Ticks) -> Result<MutexGuard<T>, WaitError> {
        // SAFETY: constructed object
        wait_result(unsafe { ffi::stk_rs_mutex_timed_lock(self.object.ptr(), ticks) })?;
        Ok(self.guard())
    }

    pub fn try_lock(&'static self) -> Option<MutexGuard<T>> {
        self.try_lock_for(crate::NO_WAIT).ok()
    }
}

/// Unlocks on drop. Bound to the task which locked.
#[must_use]
pub struct MutexGuard<T: 'static> {
    mutex: &'static Mutex<T>,
    _not_send: PhantomData<*mut ()>,
}

// SAFETY: sharing the guard shares `&T` only
unsafe impl<T: Sync> Sync for MutexGuard<T> {}

impl<T> Deref for MutexGuard<T> {
    type Target = T;
    fn deref(&self) -> &T {
        // SAFETY: locked
        unsafe { &*self.mutex.data.get() }
    }
}

impl<T> DerefMut for MutexGuard<T> {
    fn deref_mut(&mut self) -> &mut T {
        // SAFETY: locked, guard borrowed mutably
        unsafe { &mut *self.mutex.data.get() }
    }
}

impl<T> Drop for MutexGuard<T> {
    fn drop(&mut self) {
        // SAFETY: locked by this task
        unsafe { ffi::stk_rs_mutex_unlock(self.mutex.object.ptr()) }
    }
}

pub(super) mod sealed {
    pub trait Sealed {
        /// Waits on the condition variable `cv` with the mutex this guard holds.
        ///
        /// # Safety
        /// `cv` must be a constructed `ConditionVariable`.
        unsafe fn cv_wait(&self, cv: *mut u8, ticks: u32) -> i8;
    }
}

/// A guard [`Condvar`] can wait with: [`MutexGuard`], [`super::UnfairMutexGuard`] or
/// [`super::UnfairFastMutexGuard`].
pub trait CondvarGuard: sealed::Sealed {}

impl<G: sealed::Sealed> CondvarGuard for G {}

impl<T> sealed::Sealed for MutexGuard<T> {
    unsafe fn cv_wait(&self, cv: *mut u8, ticks: u32) -> i8 {
        // SAFETY: the guard proves the calling task owns the mutex
        unsafe { ffi::stk_rs_cv_wait(cv, self.mutex.object.ptr(), ticks) }
    }
}

/// `stk::sync::ConditionVariable`
pub struct Condvar {
    object: Opaque<{ layout::CONDVAR }>,
}

// SAFETY: the C++ object synchronizes internally
unsafe impl Sync for Condvar {}

// SAFETY: the only field is initialized
unsafe impl Construct for Condvar {
    type Args = ();
    unsafe fn construct(slot: *mut Self, (): ()) {
        // SAFETY: `slot` is valid for writes
        unsafe { ffi::stk_rs_cv_construct(Opaque::raw(addr_of_mut!((*slot).object))) }
    }
}

impl Condvar {
    /// Releases the mutex, waits for a notification and takes the mutex again. The guard is returned in every
    /// case, together with how the wait ended.
    pub fn wait_for<G: CondvarGuard>(
        &'static self,
        guard: G,
        ticks: Ticks,
    ) -> (G, Result<(), WaitError>) {
        // SAFETY: constructed object; the mutex of the guard is locked again on return
        let code = unsafe { guard.cv_wait(self.object.ptr(), ticks) };
        (guard, wait_result(code))
    }

    /// Waits without timeout. Re-check the condition in a loop: the wait may also be cancelled.
    pub fn wait<G: CondvarGuard>(&'static self, guard: G) -> G {
        self.wait_for(guard, crate::WAIT_INFINITE).0
    }

    pub fn notify_one(&'static self) {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_cv_notify_one(self.object.ptr()) }
    }

    pub fn notify_all(&'static self) {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_cv_notify_all(self.object.ptr()) }
    }
}
