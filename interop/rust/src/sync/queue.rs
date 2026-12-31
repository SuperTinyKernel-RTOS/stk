use crate::cell::{Construct, Opaque};
use crate::{ffi, layout, wait_result, Ticks, WaitError, WAIT_INFINITE};
use core::cell::UnsafeCell;
use core::mem::{ManuallyDrop, MaybeUninit};
use core::ptr::addr_of_mut;

/// `stk::sync::MessageQueue` of `N` values of type `T`. Values are moved through the queue by copying bytes.
pub struct Queue<T, const N: usize> {
    object: Opaque<{ layout::MSG_QUEUE }>,
    buffer: UnsafeCell<MaybeUninit<[T; N]>>,
}

// SAFETY: the C++ object synchronizes internally; values only cross tasks by move
unsafe impl<T: Send, const N: usize> Sync for Queue<T, N> {}

impl<T, const N: usize> Queue<T, N> {
    const VALID: () = assert!(
        N > 0 && N <= 0xFFFE && core::mem::size_of::<T>() > 0,
        "invalid Queue type"
    );
}

// SAFETY: the object is initialized, the buffer needs no initialization
unsafe impl<T: Send, const N: usize> Construct for Queue<T, N> {
    type Args = ();
    unsafe fn construct(slot: *mut Self, (): ()) {
        let () = Self::VALID;
        // SAFETY: `slot` is valid for writes
        unsafe {
            let buffer = addr_of_mut!((*slot).buffer).cast::<u8>();
            let object = Opaque::raw(addr_of_mut!((*slot).object));
            ffi::stk_rs_queue_construct(object, buffer, N, core::mem::size_of::<T>());
        }
    }
}

impl<T: Send, const N: usize> Queue<T, N> {
    /// Blocks while full. On failure the value is handed back.
    pub fn send(&'static self, value: T) -> Result<(), (T, WaitError)> {
        self.send_for(value, WAIT_INFINITE)
    }

    pub fn send_for(&'static self, value: T, ticks: Ticks) -> Result<(), (T, WaitError)> {
        let value = ManuallyDrop::new(value);
        // SAFETY: the queue copies size_of::<T>() bytes, on success it owns the value
        let code = unsafe {
            ffi::stk_rs_queue_put(self.object.ptr(), (&*value as *const T).cast(), ticks)
        };
        wait_result(code).map_err(|e| (ManuallyDrop::into_inner(value), e))
    }

    /// Blocks while empty.
    pub fn recv(&'static self) -> Result<T, WaitError> {
        self.recv_for(WAIT_INFINITE)
    }

    pub fn recv_for(&'static self, ticks: Ticks) -> Result<T, WaitError> {
        let mut value = MaybeUninit::<T>::uninit();
        // SAFETY: the buffer has room for one T
        wait_result(unsafe {
            ffi::stk_rs_queue_get(self.object.ptr(), value.as_mut_ptr().cast(), ticks)
        })?;
        // SAFETY: success means a complete value was copied out and removed from the queue
        Ok(unsafe { value.assume_init() })
    }

    pub fn len(&'static self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_queue_count(self.object.ptr()) }
    }

    pub fn is_empty(&'static self) -> bool {
        self.len() == 0
    }
}
