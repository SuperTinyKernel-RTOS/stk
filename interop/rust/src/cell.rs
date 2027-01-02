//! In-place, construct-once storage for objects which must never move.
use crate::ffi;
use core::cell::UnsafeCell;
use core::marker::PhantomPinned;
use core::mem::MaybeUninit;
use core::sync::atomic::{AtomicBool, Ordering};

/// An object which can be constructed in place inside a [`Static`].
///
/// # Safety
/// `construct` must fully initialize `*slot`.
pub unsafe trait Construct {
    /// Constructor arguments.
    type Args;
    /// # Safety
    /// `slot` must be valid for writes, `'static`, and never constructed before.
    unsafe fn construct(slot: *mut Self, args: Self::Args);
}

/// Static storage of a kernel object.
///
/// ```ignore
/// static LOCK: Static<Mutex<u32>> = Static::new();
/// let lock: &'static Mutex<u32> = LOCK.init(0);
/// ```
pub struct Static<T> {
    claimed: UnsafeCell<u8>,
    ready: AtomicBool,
    value: UnsafeCell<MaybeUninit<T>>,
}

// SAFETY: the value is written once by the caller which won the claim, and is only shared after `ready`.
// `T: Sync` is required to share it.
unsafe impl<T: Sync> Sync for Static<T> {}

impl<T> Static<T> {
    #[allow(clippy::new_without_default)]
    pub const fn new() -> Self {
        Self {
            claimed: UnsafeCell::new(0),
            ready: AtomicBool::new(false),
            value: UnsafeCell::new(MaybeUninit::uninit()),
        }
    }

    /// The object, if it has been constructed.
    pub fn get(&'static self) -> Option<&'static T> {
        if self.ready.load(Ordering::Acquire) {
            // SAFETY: constructed and never written again
            Some(unsafe { (*self.value.get()).assume_init_ref() })
        } else {
            None
        }
    }
}

impl<T: Construct> Static<T> {
    /// Constructs the object. Returns `None` if it was already constructed (or is being constructed).
    pub fn try_init(&'static self, args: T::Args) -> Option<&'static T> {
        // SAFETY: the flag is only accessed by stk_rs_claim, inside a critical section
        if !unsafe { ffi::stk_rs_claim(self.claimed.get()) } {
            return None;
        }
        // SAFETY: the claim is exclusive and `self` is 'static
        unsafe { T::construct(self.value.get().cast::<T>(), args) };
        self.ready.store(true, Ordering::Release);
        self.get()
    }

    /// Constructs the object.
    ///
    /// # Panics
    /// If it was already constructed.
    #[track_caller]
    pub fn init(&'static self, args: T::Args) -> &'static T {
        match self.try_init(args) {
            Some(value) => value,
            None => panic!("stk::Static initialized twice"),
        }
    }
}

/// Memory of a C++ object of `N` bytes. Mutated only by the C++ side.
#[repr(C, align(8))]
pub(crate) struct Opaque<const N: usize> {
    bytes: UnsafeCell<MaybeUninit<[u8; N]>>,
    _pinned: PhantomPinned,
}

impl<const N: usize> Opaque<N> {
    pub(crate) fn ptr(&self) -> *mut u8 {
        self.bytes.get().cast()
    }

    /// Address of the C++ object inside of the not yet initialized `slot`.
    ///
    /// # Safety
    /// `slot` must point into an allocation.
    pub(crate) unsafe fn raw(slot: *mut Self) -> *mut u8 {
        // SAFETY: repr(C), `bytes` is at offset 0 and UnsafeCell/MaybeUninit are transparent
        slot.cast()
    }
}
