//! Tasks: static storage and handle.
use crate::cell::{Construct, Opaque};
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
    access: Access,
    thunk: ffi::Thunk,
    func: *const c_void,
    param: *const c_void,
}

impl<P: Sync + 'static> Entry<P> {
    fn erase(self) -> RawEntry {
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

/// Handle of a constructed task.
#[derive(Clone, Copy)]
pub struct TaskRef(&'static Opaque<{ layout::TASK }>);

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
