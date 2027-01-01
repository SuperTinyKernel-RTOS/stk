//! Fixed-block memory pool (`stk::memory::BlockMemoryPool`).
use crate::cell::{Construct, Opaque};
use crate::{ffi, layout, Ticks, NO_WAIT};
use core::cell::UnsafeCell;
use core::mem::{ManuallyDrop, MaybeUninit};
use core::ops::{Deref, DerefMut};
use core::ptr::{addr_of_mut, NonNull};

/// A block holds a `T`, or the free-list pointer while free.
#[repr(C)]
union Block<T> {
    _value: ManuallyDrop<T>,
    _next: usize,
}

/// Pool of `N` blocks of type `T`.
pub struct Pool<T, const N: usize> {
    object: Opaque<{ layout::BLOCK_POOL }>,
    storage: UnsafeCell<MaybeUninit<[Block<T>; N]>>,
}

// SAFETY: the C++ object synchronizes internally; blocks move between tasks with their owner
unsafe impl<T: Send, const N: usize> Sync for Pool<T, N> {}

// SAFETY: the object is initialized, the storage needs no initialization
unsafe impl<T: Send, const N: usize> Construct for Pool<T, N> {
    type Args = ();
    unsafe fn construct(slot: *mut Self, (): ()) {
        assert!(N > 0, "empty pool");
        // SAFETY: `slot` is valid for writes
        unsafe {
            let storage = addr_of_mut!((*slot).storage).cast::<u8>();
            let object = Opaque::raw(addr_of_mut!((*slot).object));
            ffi::stk_rs_pool_construct(
                object,
                N,
                core::mem::size_of::<Block<T>>(),
                storage,
                core::mem::size_of::<[Block<T>; N]>(),
                core::mem::align_of::<Block<T>>(),
            );
        }
    }
}

impl<T: Send, const N: usize> Pool<T, N> {
    /// Takes a block and moves `value` into it, waiting up to `ticks` for a free one.
    pub fn alloc_for(&'static self, value: T, ticks: Ticks) -> Result<PoolBox<T>, T> {
        // SAFETY: constructed object
        match NonNull::new(unsafe { ffi::stk_rs_pool_alloc(self.object.ptr(), ticks) }.cast::<T>())
        {
            Some(ptr) => {
                // SAFETY: the block is exclusively ours, large and aligned enough for T
                unsafe { ptr.as_ptr().write(value) };
                Ok(PoolBox {
                    ptr,
                    pool: self.object.ptr(),
                })
            }
            None => Err(value),
        }
    }

    pub fn try_alloc(&'static self, value: T) -> Result<PoolBox<T>, T> {
        self.alloc_for(value, NO_WAIT)
    }

    pub fn available(&'static self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_pool_free_count(self.object.ptr()) }
    }

    pub fn capacity(&'static self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_pool_capacity(self.object.ptr()) }
    }

    /// Number of blocks allocated now.
    pub fn used(&'static self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_pool_used_count(self.object.ptr()) }
    }

    /// Highest number of blocks allocated at the same time.
    pub fn peak_used(&'static self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_pool_peak_used(self.object.ptr()) }
    }

    /// Number of allocations which failed because no block was free (including timeouts).
    pub fn alloc_failures(&'static self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_pool_alloc_failures(self.object.ptr()) }
    }
}

/// Owner of a pool block. Drops the value and returns the block.
pub struct PoolBox<T> {
    ptr: NonNull<T>,
    pool: *mut u8,
}

// SAFETY: unique owner of a value in a 'static, thread-safe pool
unsafe impl<T: Send> Send for PoolBox<T> {}
// SAFETY: `&PoolBox<T>` gives `&T` only
unsafe impl<T: Sync> Sync for PoolBox<T> {}

impl<T> Deref for PoolBox<T> {
    type Target = T;
    fn deref(&self) -> &T {
        // SAFETY: initialized and owned
        unsafe { self.ptr.as_ref() }
    }
}

impl<T> DerefMut for PoolBox<T> {
    fn deref_mut(&mut self) -> &mut T {
        // SAFETY: initialized and uniquely owned
        unsafe { self.ptr.as_mut() }
    }
}

impl<T> Drop for PoolBox<T> {
    fn drop(&mut self) {
        // SAFETY: value dropped once, then the block goes back to the pool it came from
        unsafe {
            self.ptr.as_ptr().drop_in_place();
            ffi::stk_rs_pool_free(self.pool, self.ptr.as_ptr().cast());
        }
    }
}
