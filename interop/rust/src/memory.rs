//! Variable-size allocation: `stk::memory::BytePool`, and a global allocator on top of it.
use crate::cell::{Construct, Opaque};
use crate::{ffi, layout, wait_result, Static, Ticks, WaitError, NO_WAIT};
use core::alloc::{GlobalAlloc, Layout};
use core::cell::UnsafeCell;
use core::mem::{align_of, size_of, ManuallyDrop, MaybeUninit};
use core::ops::{Deref, DerefMut};
use core::ptr::{addr_of_mut, null_mut, NonNull};

/// Alignment of every block of a [`BytePool`].
pub const BLOCK_ALIGN: usize = layout::BYTE_POOL_ALIGN;

#[repr(C, align(16))]
struct Storage<const SIZE: usize>(UnsafeCell<MaybeUninit<[u8; SIZE]>>);

/// Snapshot of the free memory of a pool, in payload bytes.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Info {
    pub available: usize,
    /// The biggest request which would succeed now.
    pub largest: usize,
    pub fragments: usize,
}

/// First-fit pool of `SIZE` bytes (block headers included). Allocation time grows with the number of blocks.
pub struct BytePool<const SIZE: usize> {
    object: Opaque<{ layout::BYTE_POOL }>,
    storage: Storage<SIZE>,
}

// SAFETY: the C++ object synchronizes internally
unsafe impl<const SIZE: usize> Sync for BytePool<SIZE> {}

impl<const SIZE: usize> BytePool<SIZE> {
    const VALID: () = assert!(SIZE >= 64, "BytePool is too small");
}

// SAFETY: the object is initialized, the storage needs no initialization
unsafe impl<const SIZE: usize> Construct for BytePool<SIZE> {
    type Args = ();
    unsafe fn construct(slot: *mut Self, (): ()) {
        let () = Self::VALID;
        // SAFETY: `slot` is valid for writes
        unsafe {
            let storage = addr_of_mut!((*slot).storage).cast::<u8>();
            let object = Opaque::raw(addr_of_mut!((*slot).object));
            ffi::stk_rs_bpool_construct(object, storage, SIZE);
        }
    }
}

impl<const SIZE: usize> BytePool<SIZE> {
    fn raw_alloc(&self, size: usize, ticks: Ticks) -> Result<NonNull<u8>, WaitError> {
        let mut block = null_mut();
        // SAFETY: constructed object, valid out pointer
        wait_result(unsafe {
            ffi::stk_rs_bpool_alloc(self.object.ptr(), &mut block, size, ticks)
        })?;
        NonNull::new(block.cast()).ok_or(WaitError::Failed)
    }

    /// Moves `value` into a new block, waiting up to `ticks` for memory. On failure the value is handed back.
    pub fn alloc_value<T: Send>(
        &'static self,
        value: T,
        ticks: Ticks,
    ) -> Result<ByteBox<T>, (T, WaitError)> {
        match self.raw_alloc_aligned(size_of::<T>(), align_of::<T>(), ticks) {
            Ok((block, data)) => {
                let ptr = data.cast::<T>();
                // SAFETY: the memory is exclusively ours, large and aligned enough for T
                unsafe { ptr.as_ptr().write(value) };
                Ok(ByteBox {
                    ptr,
                    block,
                    pool: self.object.ptr(),
                })
            }
            Err(e) => Err((value, e)),
        }
    }

    /// A block of at least `size` bytes and an address inside it which is a multiple of `align`
    /// (a power of two), with `size` bytes behind it.
    fn raw_alloc_aligned(
        &self,
        size: usize,
        align: usize,
        ticks: Ticks,
    ) -> Result<(NonNull<u8>, NonNull<u8>), WaitError> {
        // blocks are multiples of BLOCK_ALIGN, only a stricter alignment needs slack
        let slack = align.saturating_sub(BLOCK_ALIGN);
        let total = size.max(1).checked_add(slack).ok_or(WaitError::Failed)?;
        let block = self.raw_alloc(total, ticks)?;
        let gap = (block.as_ptr() as usize).wrapping_neg() & (align - 1);
        // SAFETY: gap <= slack, so the result and `size` bytes behind it are inside the block
        let data = unsafe { NonNull::new_unchecked(block.as_ptr().add(gap)) };
        Ok((block, data))
    }

    /// A zeroed block of `len` bytes, waiting up to `ticks` for memory.
    pub fn alloc_bytes(
        &'static self,
        len: usize,
        ticks: Ticks,
    ) -> Result<ByteBox<[u8]>, WaitError> {
        self.alloc_aligned(len, BLOCK_ALIGN, ticks)
    }

    /// Like [`BytePool::alloc_bytes`] with an address which is a multiple of `align`, e.g. for a DMA buffer.
    /// An alignment above [`BLOCK_ALIGN`] costs up to `align - BLOCK_ALIGN` extra bytes of the pool.
    ///
    /// # Panics
    /// If `align` is not a power of two.
    pub fn alloc_aligned(
        &'static self,
        len: usize,
        align: usize,
        ticks: Ticks,
    ) -> Result<ByteBox<[u8]>, WaitError> {
        assert!(align.is_power_of_two(), "alignment must be a power of two");
        let (block, data) = self.raw_alloc_aligned(len, align, ticks)?;
        // SAFETY: at least `len` bytes belong to us
        unsafe { data.as_ptr().write_bytes(0, len) };
        Ok(ByteBox {
            ptr: NonNull::slice_from_raw_parts(data, len),
            block,
            pool: self.object.ptr(),
        })
    }

    /// An array of `len` elements, element `i` made by `init(i)`, waiting up to `ticks` for memory. `init`
    /// is not called if the allocation fails. Dropping the box drops the elements.
    pub fn alloc_array<T: Send>(
        &'static self,
        len: usize,
        ticks: Ticks,
        mut init: impl FnMut(usize) -> T,
    ) -> Result<ByteBox<[T]>, WaitError> {
        let size = size_of::<T>().checked_mul(len).ok_or(WaitError::Failed)?;
        let (block, data) = self.raw_alloc_aligned(size, align_of::<T>(), ticks)?;
        let first = data.cast::<T>();
        for i in 0..len {
            // SAFETY: element `i` is inside the allocation and aligned
            unsafe { first.as_ptr().add(i).write(init(i)) };
        }
        Ok(ByteBox {
            ptr: NonNull::slice_from_raw_parts(first, len),
            block,
            pool: self.object.ptr(),
        })
    }

    pub fn try_alloc_bytes(&'static self, len: usize) -> Option<ByteBox<[u8]>> {
        self.alloc_bytes(len, NO_WAIT).ok()
    }

    /// Walks the block list with interrupts masked.
    pub fn info(&'static self) -> Info {
        let mut i = Info {
            available: 0,
            largest: 0,
            fragments: 0,
        };
        // SAFETY: constructed object, valid out pointers
        unsafe {
            ffi::stk_rs_bpool_info(
                self.object.ptr(),
                &mut i.available,
                &mut i.largest,
                &mut i.fragments,
            )
        };
        i
    }

    /// Highest number of bytes in use so far, headers included.
    pub fn peak_used(&'static self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_bpool_peak_used(self.object.ptr()) }
    }

    /// Number of requests which could not be satisfied (too large, exhausted, fragmented or timed out).
    pub fn alloc_failures(&'static self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_bpool_alloc_failures(self.object.ptr()) }
    }

    /// Largest size in bytes ever requested, successful or not. Over-aligned requests include their
    /// alignment slack.
    pub fn largest_request(&'static self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_bpool_largest_request(self.object.ptr()) }
    }
}

/// Owner of a [`BytePool`] block. Drops the value and returns the block.
pub struct ByteBox<T: ?Sized> {
    ptr: NonNull<T>,
    /// Start of the pool block, below `ptr` if the value is over-aligned.
    block: NonNull<u8>,
    pool: *mut u8,
}

// SAFETY: unique owner of a value in a 'static, thread-safe pool
unsafe impl<T: ?Sized + Send> Send for ByteBox<T> {}
// SAFETY: `&ByteBox<T>` gives `&T` only
unsafe impl<T: ?Sized + Sync> Sync for ByteBox<T> {}

impl<T> ByteBox<T> {
    /// Gives up ownership, e.g. to pass the value on. The block is never returned to the pool.
    pub fn leak(b: Self) -> &'static mut T {
        let b = ManuallyDrop::new(b);
        // SAFETY: the owner is consumed, the storage is 'static
        unsafe { &mut *b.ptr.as_ptr() }
    }
}

impl<T: ?Sized> Deref for ByteBox<T> {
    type Target = T;
    fn deref(&self) -> &T {
        // SAFETY: initialized and owned
        unsafe { self.ptr.as_ref() }
    }
}

impl<T: ?Sized> DerefMut for ByteBox<T> {
    fn deref_mut(&mut self) -> &mut T {
        // SAFETY: initialized and uniquely owned
        unsafe { self.ptr.as_mut() }
    }
}

impl<T: ?Sized> Drop for ByteBox<T> {
    fn drop(&mut self) {
        // SAFETY: value dropped once, then the block goes back to the pool it came from
        unsafe {
            self.ptr.as_ptr().drop_in_place();
            ffi::stk_rs_bpool_free(self.pool, self.block.as_ptr().cast());
        }
    }
}

/// A heap of `SIZE` bytes for the `alloc` crate, backed by a [`BytePool`]. It never blocks: an exhausted heap
/// returns null. Usable before the kernel is started.
///
/// ```ignore
/// #[global_allocator]
/// // SAFETY: a static
/// static HEAP: stk::memory::Heap<16384> = unsafe { stk::memory::Heap::new() };
/// ```
pub struct Heap<const SIZE: usize> {
    pool: Static<BytePool<SIZE>>,
}

impl<const SIZE: usize> Heap<SIZE> {
    /// # Safety
    /// The value must be placed in a `static`: after the first allocation it must never move.
    #[allow(clippy::new_without_default)]
    pub const unsafe fn new() -> Self {
        Self {
            pool: Static::new(),
        }
    }

    /// The pool behind the heap (for [`BytePool::info`]).
    pub fn pool(&'static self) -> Option<&'static BytePool<SIZE>> {
        // None only while an interrupted context is constructing the pool
        self.pool.try_init(()).or_else(|| self.pool.get())
    }
}

// SAFETY: blocks are distinct, sized and aligned as requested; the pool is thread and interrupt safe
unsafe impl<const SIZE: usize> GlobalAlloc for Heap<SIZE> {
    unsafe fn alloc(&self, l: Layout) -> *mut u8 {
        // SAFETY: the value is in a static, see `Heap::new`
        let this: &'static Self = unsafe { &*(self as *const Self) };
        let Some(pool) = this.pool() else {
            return null_mut();
        };
        // over-aligned requests: allocate more and remember the block start below the returned address
        let extra = if l.align() > BLOCK_ALIGN {
            l.align()
        } else {
            0
        };
        let Some(size) = l.size().checked_add(extra) else {
            return null_mut();
        };
        // SAFETY: constructed object
        let raw = unsafe { ffi::stk_rs_bpool_try_alloc(pool.object.ptr(), size) }.cast::<u8>();
        if raw.is_null() || extra == 0 {
            return raw;
        }
        // the gap is at least BLOCK_ALIGN bytes, because both addresses are multiples of it
        let gap = l.align() - (raw as usize & (l.align() - 1));
        // SAFETY: gap <= extra, and the word below the result is inside the block
        unsafe {
            let out = raw.add(gap);
            out.cast::<*mut u8>().sub(1).write(raw);
            out
        }
    }

    unsafe fn dealloc(&self, ptr: *mut u8, l: Layout) {
        // SAFETY: as in `alloc`
        let this: &'static Self = unsafe { &*(self as *const Self) };
        let Some(pool) = this.pool.get() else {
            return;
        };
        let raw = if l.align() > BLOCK_ALIGN {
            // SAFETY: written by `alloc`
            unsafe { ptr.cast::<*mut u8>().sub(1).read() }
        } else {
            ptr
        };
        // SAFETY: a block of this pool
        unsafe { ffi::stk_rs_bpool_free(pool.object.ptr(), raw.cast()) };
    }
}

// BLOCK_ALIGN >= size_of::<usize>() is needed for the back pointer of over-aligned blocks
const _: () = assert!(BLOCK_ALIGN >= size_of::<*mut u8>());
