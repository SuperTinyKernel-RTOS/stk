//! Tasks: static storage and handle.
use crate::cell::{Construct, Opaque};
#[cfg(feature = "timeslice")]
use crate::Ticks;
use crate::{ffi, layout, Static};
use core::cell::UnsafeCell;
use core::ffi::{c_void, CStr};
use core::mem::MaybeUninit;
use core::ptr::addr_of_mut;

/// Hardware access mode of a task.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Access {
    User = 0,
    Privileged = 1,
}

/// Identifier of a task, see [`crate::thread::current`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct TaskId(pub(crate) usize);

#[repr(C, align(16))]
struct Stack<const WORDS: usize>(UnsafeCell<MaybeUninit<[usize; WORDS]>>);

/// A task with a stack of `WORDS` machine words. Place it into a [`Static`].
#[repr(C)]
pub struct Task<const WORDS: usize> {
    object: Opaque<{ layout::TASK }>,
    stack: Stack<WORDS>,
}

// SAFETY: the object is only accessed through the kernel, which synchronizes internally.
unsafe impl<const WORDS: usize> Sync for Task<WORDS> {}

/// Arguments of a [`Task`]: access mode, entry function and the data it receives.
pub struct Entry<P: Sync + 'static> {
    access: Access,
    func: fn(&'static P),
    param: &'static P,
}

impl<P: Sync + 'static> Entry<P> {
    pub fn new(access: Access, func: fn(&'static P), param: &'static P) -> Self {
        Self {
            access,
            func,
            param,
        }
    }
}

unsafe extern "C" fn thunk<P: Sync + 'static>(func: *const c_void, param: *const c_void) {
    // SAFETY: both pointers were created from these types in `construct_task`
    let (func, param) = unsafe {
        (
            core::mem::transmute::<*const c_void, fn(&'static P)>(func),
            &*param.cast::<P>(),
        )
    };
    func(param);
    #[cfg(not(feature = "dynamic"))]
    panic!("a task of a static kernel must not return");
}

impl<const WORDS: usize> Task<WORDS> {
    const STACK_OK: () = assert!(
        WORDS >= layout::STACK_WORDS_MIN,
        "task stack is below STK_STACK_SIZE_MIN"
    );
}

impl<const WORDS: usize> Static<Task<WORDS>> {
    /// Constructs the task and returns its handle. Add it with [`crate::kernel::Kernel::add_task`].
    ///
    /// # Panics
    /// If called twice for the same storage.
    pub fn spawn_with<P: Sync + 'static>(
        &'static self,
        access: Access,
        func: fn(&'static P),
        param: &'static P,
    ) -> TaskRef {
        let () = Task::<WORDS>::STACK_OK;
        let task: &'static Task<WORDS> = self.init(Entry::new(access, func, param).erase());
        TaskRef(&task.object)
    }

    /// Like [`Static::spawn_with`] for an entry function without data.
    pub fn spawn(&'static self, access: Access, func: fn(&'static ())) -> TaskRef {
        self.spawn_with(access, func, &())
    }
}

/// Type-erased [`Entry`].
pub struct RawEntry {
    pub(crate) access: Access,
    pub(crate) thunk: ffi::Thunk,
    pub(crate) func: *const c_void,
    pub(crate) param: *const c_void,
}

impl<P: Sync + 'static> Entry<P> {
    pub(crate) fn erase(self) -> RawEntry {
        RawEntry {
            access: self.access,
            thunk: thunk::<P>,
            func: self.func as *const c_void,
            param: (self.param as *const P).cast(),
        }
    }
}

// SAFETY: the C++ object is constructed over `object`, the stack needs no initialization
unsafe impl<const WORDS: usize> Construct for Task<WORDS> {
    type Args = RawEntry;

    unsafe fn construct(slot: *mut Self, e: RawEntry) {
        // SAFETY: `slot` is valid for writes
        unsafe {
            let stack = addr_of_mut!((*slot).stack).cast::<usize>();
            stack.write_bytes(0, WORDS);
            let object = Opaque::raw(addr_of_mut!((*slot).object));
            ffi::stk_rs_task_construct(
                object,
                e.thunk,
                e.func,
                e.param,
                stack,
                WORDS,
                e.access as u32,
            );
        }
    }
}

impl TaskId {
    /// Effective weight of the task: the inherited one while priority inheritance boosts it.
    ///
    /// # Panics
    /// If the task is not in the kernel.
    pub fn weight(self) -> i32 {
        // SAFETY: STK checks the id
        unsafe { ffi::stk_rs_get_weight(self.0) }
    }

    /// Priority and preemption threshold of a task of a `pt32` kernel, the counterpart of
    /// [`preemption_weight`]. The threshold is never reported below the priority. While priority inheritance
    /// boosts the task both values come from the inherited weight.
    ///
    /// # Panics
    /// If the task is not in the kernel.
    #[cfg(stk_preemption_threshold)]
    pub fn preemption(self) -> (u16, u16) {
        let weight = self.weight() as u32;
        let (priority, threshold) = ((weight >> 16) as u16, weight as u16);
        (priority, threshold.max(priority))
    }

    /// Changes the base weight of a task which is in the kernel and returns the previous one. With `fp32` and
    /// `fp64` the weight is the priority (higher is more urgent), with `pt32` see [`preemption_weight`], with `swrr`
    /// it is the share of CPU time (1..=0x7FFFFF).
    ///
    /// Exists only if `STK_STRATEGY` is `swrr`, `fp32`, `fp64`, `pt32` or `pt32_ts`. A raised priority of another task
    /// or a new share, takes effect at the next
    /// scheduling point, at the latest on the next tick. Task context only.
    ///
    /// # Panics
    /// If the task is not in the kernel or the weight is out of the range of the strategy.
    #[cfg(stk_weight_api)]
    pub fn set_weight(self, weight: i32) -> i32 {
        // SAFETY: STK checks the id and the weight
        unsafe { ffi::stk_rs_set_weight(self.0, weight) }
    }

    /// Changes the time slice of a task which is in the kernel, restarts its current slice and returns the
    /// previous value. Zero disables time slicing for the task, which is what every task starts with.
    ///
    /// # Panics
    /// If the task is not in the kernel.
    #[cfg(feature = "timeslice")]
    pub fn set_time_slice(self, ticks: Ticks) -> Ticks {
        // SAFETY: STK checks the id
        unsafe { ffi::stk_rs_set_time_slice(self.0, ticks) }
    }
}

/// Weight of a task for the `pt32` strategies: its priority and its preemption threshold (0..=31, higher is more
/// urgent). Only tasks with a priority above the threshold preempt it.
#[cfg(stk_preemption_threshold)]
pub const fn preemption_weight(priority: u16, threshold: u16) -> i32 {
    ((priority as i32) << 16) | threshold as i32
}

/// Handle of a constructed task.
#[derive(Clone, Copy)]
pub struct TaskRef(pub(crate) &'static Opaque<{ layout::TASK }>);

// SAFETY: every operation goes through the kernel which synchronizes internally.
unsafe impl Send for TaskRef {}
// SAFETY: as above.
unsafe impl Sync for TaskRef {}

impl TaskRef {
    pub(crate) fn ptr(self) -> *mut u8 {
        self.0.ptr()
    }

    pub fn id(self) -> TaskId {
        // SAFETY: constructed object
        TaskId(unsafe { ffi::stk_rs_task_tid(self.ptr()) })
    }

    /// Scheduling weight or priority (meaning depends on `STK_STRATEGY`). Set before adding the task.
    ///
    /// # Safety
    /// The task must not be bound to the kernel: the value is read without synchronization.
    pub unsafe fn set_weight(self, weight: i32) {
        // SAFETY: caller's contract
        unsafe { ffi::stk_rs_task_set_weight(self.ptr(), weight) }
    }

    /// Trace name. Set before adding the task.
    ///
    /// # Safety
    /// As [`TaskRef::set_weight`].
    pub unsafe fn set_name(self, name: &'static CStr) {
        // SAFETY: caller's contract, the string is 'static
        unsafe { ffi::stk_rs_task_set_name(self.ptr(), name.as_ptr()) }
    }

    /// Stack words never used so far.
    pub fn stack_space(self) -> usize {
        // SAFETY: constructed object
        unsafe { ffi::stk_rs_task_stack_space(self.ptr()) }
    }
}
