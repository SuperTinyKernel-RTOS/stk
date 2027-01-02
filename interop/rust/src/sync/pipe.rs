use crate::cell::{Construct, Opaque};
use crate::{ffi, layout, wait_result, Ticks, WaitError, NO_WAIT, WAIT_INFINITE};
use core::cell::UnsafeCell;
use core::mem::{ManuallyDrop, MaybeUninit};
use core::ptr::addr_of_mut;

/// `stk::sync::Pipe`: a FIFO of `N` elements with single and bulk transfers.
///
/// Unlike [`super::Queue`] it moves blocks of elements, and a reader can wait for a minimum amount.
/// A bulk transfer is not atomic: with several writers or readers their elements may interleave.
pub struct Pipe<T, const N: usize> {
    object: Opaque<{ layout::PIPE }>,
    buffer: UnsafeCell<MaybeUninit<[T; N]>>,
}

// SAFETY: the C++ object synchronizes internally; values only cross tasks by move or copy
unsafe impl<T: Send, const N: usize> Sync for Pipe<T, N> {}

impl<T, const N: usize> Pipe<T, N> {
    // 0xFFFE is the C++ limit, but its full-pipe assertion only allows one less
    const VALID: () = assert!(
        N > 0 && N < 0xFFFE && core::mem::size_of::<T>() > 0,
        "invalid Pipe type"
    );
}

// SAFETY: the object is initialized, the buffer needs no initialization
unsafe impl<T: Send, const N: usize> Construct for Pipe<T, N> {
    type Args = ();
    unsafe fn construct(slot: *mut Self, (): ()) {
        let () = Self::VALID;
        // SAFETY: `slot` is valid for writes
        unsafe {
            let buffer = addr_of_mut!((*slot).buffer).cast::<u8>();
            let object = Opaque::raw(addr_of_mut!((*slot).object));
            ffi::stk_rs_pipe_construct(object, buffer, N, core::mem::size_of::<T>());
        }
    }
}

impl<T: Send, const N: usize> Pipe<T, N> {
    /// Blocks while full. On failure the value is handed back.
    pub fn write(&'static self, value: T) -> Result<(), (T, WaitError)> {
        self.write_for(value, WAIT_INFINITE)
    }

    pub fn write_for(&'static self, value: T, ticks: Ticks) -> Result<(), (T, WaitError)> {
        let value = ManuallyDrop::new(value);
        // SAFETY: the pipe copies size_of::<T>() bytes, on success it owns the value
        let code = unsafe {
            ffi::stk_rs_pipe_write(self.object.ptr(), (&*value as *const T).cast(), ticks)
        };
        wait_result(code).map_err(|e| (ManuallyDrop::into_inner(value), e))
    }

    /// Blocks while empty.
    pub fn read(&'static self) -> Result<T, WaitError> {
        self.read_for(WAIT_INFINITE)
    }

    pub fn read_for(&'static self, ticks: Ticks) -> Result<T, WaitError> {
        let mut value = MaybeUninit::<T>::uninit();
        // SAFETY: the buffer has room for one T
        wait_result(unsafe {
            ffi::stk_rs_pipe_read(self.object.ptr(), value.as_mut_ptr().cast(), ticks)
        })?;
        // SAFETY: success means a complete value was copied out and removed from the pipe
        Ok(unsafe { value.assume_init() })
    }

    pub fn len(&'static self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_pipe_count(self.object.ptr()) }
    }

    pub fn is_empty(&'static self) -> bool {
        self.len() == 0
    }

    pub const fn capacity(&self) -> usize {
        N
    }
}

/// How far a bulk transfer got.
pub type Partial = Result<usize, (usize, WaitError)>;

fn partial(code: i8, done: usize) -> Partial {
    wait_result(code).map(|()| done).map_err(|e| (done, e))
}

impl<T: Copy + Send, const N: usize> Pipe<T, N> {
    /// Writes all of `src`, waiting up to `ticks` in total. The error carries the number of elements which
    /// were written (and stay in the pipe).
    pub fn write_all(&'static self, src: &[T], ticks: Ticks) -> Partial {
        let mut done = 0;
        // SAFETY: `src` has `len` elements
        let code = unsafe {
            ffi::stk_rs_pipe_write_bulk(
                self.object.ptr(),
                src.as_ptr().cast(),
                src.len(),
                &mut done,
                ticks,
            )
        };
        partial(code, done)
    }

    /// Fills all of `dst`, waiting up to `ticks` in total. The error carries the number of elements which
    /// were read into `dst`.
    pub fn read_exact(&'static self, dst: &mut [T], ticks: Ticks) -> Partial {
        let mut done = 0;
        // SAFETY: `dst` has room for `len` elements, which receive values written by `write*`
        let code = unsafe {
            ffi::stk_rs_pipe_read_bulk(
                self.object.ptr(),
                dst.as_mut_ptr().cast(),
                dst.len(),
                &mut done,
                ticks,
            )
        };
        partial(code, done)
    }

    /// Waits until at least `trigger` elements are available, then takes as many as fit into `dst`. On timeout
    /// whatever is available is read and counted in the error.
    pub fn read_triggered(&'static self, dst: &mut [T], trigger: usize, ticks: Ticks) -> Partial {
        let mut done = 0;
        // SAFETY: as in `read_exact`
        let code = unsafe {
            ffi::stk_rs_pipe_read_triggered(
                self.object.ptr(),
                dst.as_mut_ptr().cast(),
                trigger,
                dst.len(),
                &mut done,
                ticks,
            )
        };
        partial(code, done)
    }

    /// Takes what is there without waiting.
    pub fn try_read(&'static self, dst: &mut [T]) -> usize {
        match self.read_triggered(dst, 1, NO_WAIT) {
            Ok(n) | Err((n, _)) => n,
        }
    }

    /// Discards the content and wakes blocked writers.
    pub fn clear(&'static self) {
        // SAFETY: constructed object, T: Copy needs no drop
        unsafe { ffi::stk_rs_pipe_reset(self.object.ptr()) }
    }
}
