use crate::cell::{Construct, Opaque};
use crate::{ffi, layout};
use core::cell::UnsafeCell;
use core::marker::PhantomData;
use core::ops::{Deref, DerefMut};
use core::ptr::addr_of_mut;

/// `stk::hw::SpinLock` protecting a value. Not recursive: locking twice from one task never returns.
pub struct SpinLock<T> {
    object: Opaque<{ layout::SPINLOCK }>,
    data: UnsafeCell<T>,
}

// SAFETY: the lock gives exclusive access to `data`
unsafe impl<T: Send> Sync for SpinLock<T> {}

// SAFETY: both fields are initialized
unsafe impl<T: Send> Construct for SpinLock<T> {
    type Args = T;
    unsafe fn construct(slot: *mut Self, value: T) {
        // SAFETY: `slot` is valid for writes
        unsafe {
            addr_of_mut!((*slot).data).cast::<T>().write(value);
            ffi::stk_rs_spin_construct(Opaque::raw(addr_of_mut!((*slot).object)));
        }
    }
}

impl<T> SpinLock<T> {
    pub fn lock(&self) -> SpinLockGuard<'_, T> {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_spin_lock(self.object.ptr()) };
        SpinLockGuard {
            lock: self,
            _not_send: PhantomData,
        }
    }

    pub fn try_lock(&self) -> Option<SpinLockGuard<'_, T>> {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_spin_try_lock(self.object.ptr()) }.then(|| SpinLockGuard {
            lock: self,
            _not_send: PhantomData,
        })
    }
}

pub struct SpinLockGuard<'a, T> {
    lock: &'a SpinLock<T>,
    _not_send: PhantomData<*mut ()>,
}

// SAFETY: sharing the guard shares `&T` only
unsafe impl<T: Sync> Sync for SpinLockGuard<'_, T> {}

impl<T> Deref for SpinLockGuard<'_, T> {
    type Target = T;
    fn deref(&self) -> &T {
        // SAFETY: locked
        unsafe { &*self.lock.data.get() }
    }
}

impl<T> DerefMut for SpinLockGuard<'_, T> {
    fn deref_mut(&mut self) -> &mut T {
        // SAFETY: locked, guard borrowed mutably
        unsafe { &mut *self.lock.data.get() }
    }
}

impl<T> Drop for SpinLockGuard<'_, T> {
    fn drop(&mut self) {
        // SAFETY: locked by this guard
        unsafe { ffi::stk_rs_spin_unlock(self.lock.object.ptr()) }
    }
}
