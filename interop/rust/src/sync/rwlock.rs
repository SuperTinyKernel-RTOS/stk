use crate::cell::{Construct, Opaque};
use crate::{ffi, layout, wait_result, Ticks, WaitError, NO_WAIT, WAIT_INFINITE};
use core::cell::UnsafeCell;
use core::marker::PhantomData;
use core::ops::{Deref, DerefMut};
use core::ptr::addr_of_mut;

/// `stk::sync::RWMutex` protecting a value. Writers have preference.
pub struct RwLock<T> {
    object: Opaque<{ layout::RWMUTEX }>,
    data: UnsafeCell<T>,
}

// SAFETY: readers share `&T` (needs Sync), a writer gets `&mut T` exclusively (needs Send)
unsafe impl<T: Send + Sync> Sync for RwLock<T> {}

// SAFETY: both fields are initialized
unsafe impl<T: Send + Sync> Construct for RwLock<T> {
    type Args = T;
    unsafe fn construct(slot: *mut Self, value: T) {
        // SAFETY: `slot` is valid for writes
        unsafe {
            addr_of_mut!((*slot).data).cast::<T>().write(value);
            ffi::stk_rs_rw_construct(Opaque::raw(addr_of_mut!((*slot).object)));
        }
    }
}

impl<T> RwLock<T> {
    pub fn read_for(&'static self, ticks: Ticks) -> Result<ReadGuard<T>, WaitError> {
        // SAFETY: constructed object
        wait_result(unsafe { ffi::stk_rs_rw_read_lock(self.object.ptr(), ticks) })?;
        Ok(ReadGuard {
            lock: self,
            _not_send: PhantomData,
        })
    }

    pub fn write_for(&'static self, ticks: Ticks) -> Result<WriteGuard<T>, WaitError> {
        // SAFETY: constructed object
        wait_result(unsafe { ffi::stk_rs_rw_write_lock(self.object.ptr(), ticks) })?;
        Ok(WriteGuard {
            lock: self,
            _not_send: PhantomData,
        })
    }

    /// Read lock without waiting, `None` while a writer holds or waits for the lock.
    pub fn try_read(&'static self) -> Option<ReadGuard<T>> {
        self.read_for(NO_WAIT).ok()
    }

    /// Write lock without waiting, `None` while the lock is held.
    pub fn try_write(&'static self) -> Option<WriteGuard<T>> {
        self.write_for(NO_WAIT).ok()
    }

    /// # Panics
    /// If the wait fails or is cancelled.
    #[track_caller]
    pub fn read(&'static self) -> ReadGuard<T> {
        match self.read_for(WAIT_INFINITE) {
            Ok(guard) => guard,
            Err(_) => panic!("stk::sync::RWMutex read lock failed"),
        }
    }

    /// # Panics
    /// If the wait fails or is cancelled.
    #[track_caller]
    pub fn write(&'static self) -> WriteGuard<T> {
        match self.write_for(WAIT_INFINITE) {
            Ok(guard) => guard,
            Err(_) => panic!("stk::sync::RWMutex write lock failed"),
        }
    }
}

#[must_use]
pub struct ReadGuard<T: 'static> {
    lock: &'static RwLock<T>,
    _not_send: PhantomData<*mut ()>,
}

#[must_use]
pub struct WriteGuard<T: 'static> {
    lock: &'static RwLock<T>,
    _not_send: PhantomData<*mut ()>,
}

// SAFETY: sharing a guard shares `&T` only
unsafe impl<T: Sync> Sync for ReadGuard<T> {}
// SAFETY: as above
unsafe impl<T: Sync> Sync for WriteGuard<T> {}

impl<T> Deref for ReadGuard<T> {
    type Target = T;
    fn deref(&self) -> &T {
        // SAFETY: read locked
        unsafe { &*self.lock.data.get() }
    }
}

impl<T> Deref for WriteGuard<T> {
    type Target = T;
    fn deref(&self) -> &T {
        // SAFETY: write locked
        unsafe { &*self.lock.data.get() }
    }
}

impl<T> DerefMut for WriteGuard<T> {
    fn deref_mut(&mut self) -> &mut T {
        // SAFETY: write locked, guard borrowed mutably
        unsafe { &mut *self.lock.data.get() }
    }
}

impl<T> Drop for ReadGuard<T> {
    fn drop(&mut self) {
        // SAFETY: read locked by this guard
        unsafe { ffi::stk_rs_rw_read_unlock(self.lock.object.ptr()) }
    }
}

impl<T> Drop for WriteGuard<T> {
    fn drop(&mut self) {
        // SAFETY: write locked by this guard
        unsafe { ffi::stk_rs_rw_write_unlock(self.lock.object.ptr()) }
    }
}
