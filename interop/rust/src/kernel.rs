//! The kernel instance.
use crate::ffi;
use crate::task::{TaskId, TaskRef};
#[cfg(any(feature = "hrt", feature = "telemetry"))]
use crate::Ticks;
use core::cell::UnsafeCell;
use core::ffi::{c_char, CStr};
use core::marker::PhantomData;
use core::ops::Deref;

/// Why a task was not added (`stk::EAddResult`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AddError {
    Invalid,
    Duplicate,
    PoolFull,
}

/// `stk::ESuspendResult`
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Suspend {
    Failed,
    Done,
    /// Applies when the current sleep or wait ends.
    Deferred,
    Already,
}

/// `stk::EResumeResult`
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Resume {
    Failed,
    NotSuspended,
    Done,
    Lifted,
}

/// `stk::IKernel::EKernelState`
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum State {
    Inactive,
    Ready,
    Running,
    Suspended,
    /// Running with the scheduler locked, see [`crate::thread::with_scheduler_locked`].
    Locked,
}

/// `stk::ETaskState`
#[cfg(feature = "telemetry")]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TaskState {
    Removed,
    Ready,
    Sleeping,
    Waiting,
    Suspended,
    Exiting,
}

#[cfg(feature = "telemetry")]
impl TaskState {
    fn from_raw(state: u8) -> Self {
        match state {
            1 => TaskState::Ready,
            2 => TaskState::Sleeping,
            3 => TaskState::Waiting,
            4 => TaskState::Suspended,
            5 => TaskState::Exiting,
            _ => TaskState::Removed,
        }
    }
}

/// A task of the kernel, as found by [`Kernel::tasks`]. It may belong to STK itself, e.g. to
/// [`crate::timer::TimerHost`].
#[derive(Clone, Copy)]
#[repr(C)]
pub struct TaskInfo {
    // layout of `stk_rs_task_info` in stk_rs.cpp
    task: *const u8,
    id: usize,
    name: *const c_char,
    stack_words: usize,
    privileged: bool,
}

impl TaskInfo {
    const EMPTY: Self = Self {
        task: core::ptr::null(),
        id: 0,
        name: core::ptr::null(),
        stack_words: 0,
        privileged: false,
    };

    pub fn id(&self) -> TaskId {
        TaskId(self.id)
    }

    /// Trace name, if the task has one.
    pub fn name(&self) -> Option<&'static CStr> {
        if self.name.is_null() {
            return None;
        }
        // SAFETY: trace names are static strings, see `TaskRef::set_name`
        Some(unsafe { CStr::from_ptr(self.name) })
    }

    pub fn is_privileged(&self) -> bool {
        self.privileged
    }

    /// Size of the stack in machine words.
    pub fn stack_words(&self) -> usize {
        self.stack_words
    }

    /// Stack words never used so far. Measured now, not when the list was made.
    pub fn stack_space(&self) -> usize {
        // SAFETY: task objects are static, also after a task has left the kernel
        unsafe { ffi::stk_rs_itask_stack_space(self.task) }
    }

    /// State and ticks left of the sleep or wait, now. [`TaskState::Removed`] if the task has left the kernel.
    #[cfg(feature = "telemetry")]
    pub fn state(&self) -> Option<(TaskState, Ticks)> {
        let (mut state, mut remaining) = (0u8, 0u32);
        // SAFETY: the task is static, the kernel does not modify it through this pointer
        if !unsafe {
            ffi::stk_rs_kernel_task_state(self.task.cast_mut(), &mut state, &mut remaining)
        } {
            return None;
        }
        Some((TaskState::from_raw(state), remaining))
    }
}

/// Snapshot of up to `N` tasks of the kernel, dereferences to a slice.
pub struct Tasks<const N: usize> {
    items: [TaskInfo; N],
    len: usize,
}

impl<const N: usize> Deref for Tasks<N> {
    type Target = [TaskInfo];
    fn deref(&self) -> &[TaskInfo] {
        &self.items[..self.len]
    }
}

/// Handle of the kernel. There is one, obtained with [`Kernel::take`].
#[derive(Clone, Copy)]
pub struct Kernel(PhantomData<&'static ()>);

struct Flag(UnsafeCell<u8>);
// SAFETY: only accessed by stk_rs_claim inside a critical section
unsafe impl Sync for Flag {}
static TAKEN: Flag = Flag(UnsafeCell::new(0));

impl Kernel {
    /// The tasks which are in the kernel now, at most `N` of them. `N` of `STK_MAX_TASKS` always holds all.
    ///
    /// Interrupts are masked while the list is made. It takes `N` entries of stack.
    pub fn tasks<const N: usize>(self) -> Tasks<N> {
        let mut items = [TaskInfo::EMPTY; N];
        // SAFETY: the kernel exists and `items` holds `N` entries
        let len = unsafe { ffi::stk_rs_kernel_tasks(items.as_mut_ptr(), N) };
        Tasks { items, len }
    }

    /// Constructs the kernel on the first call, `None` afterwards.
    pub fn take() -> Option<Kernel> {
        // SAFETY: the flag makes the construction happen once
        unsafe {
            if !ffi::stk_rs_claim(TAKEN.0.get()) {
                return None;
            }
            ffi::stk_rs_kernel_create();
        }
        Some(Kernel(PhantomData))
    }

    pub fn state(self) -> State {
        // SAFETY: a `Kernel` proves construction
        match unsafe { ffi::stk_rs_kernel_state() } {
            0 => State::Inactive,
            1 => State::Ready,
            2 => State::Running,
            3 => State::Suspended,
            _ => State::Locked,
        }
    }

    /// Initializes the kernel with a tick period in microseconds (1000 is the STK default).
    ///
    /// # Panics
    /// If already initialized, or the period is out of range.
    pub fn initialize(self, tick_period_us: u32) {
        assert!(
            self.state() == State::Inactive,
            "kernel is already initialized"
        );
        assert!(
            tick_period_us > 0 && tick_period_us <= 99_000,
            "tick period out of range"
        );
        // SAFETY: checked above
        unsafe { ffi::stk_rs_kernel_initialize(tick_period_us) }
    }

    /// Starts scheduling. Does not return in a static kernel; a dynamic kernel returns when all tasks exited.
    pub fn start(self) {
        assert!(self.state() == State::Ready, "kernel is not ready to start");
        // SAFETY: initialized
        unsafe { ffi::stk_rs_kernel_start() }
    }

    fn add_result(code: i8) -> Result<(), AddError> {
        match code {
            0 => Ok(()),
            -2 => Err(AddError::Duplicate),
            -1 => Err(AddError::PoolFull),
            _ => Err(AddError::Invalid),
        }
    }

    /// Adds a task. A static kernel accepts tasks only before [`Kernel::start`] and treats a failure as a bug
    /// (assertion).
    #[cfg(not(feature = "hrt"))]
    pub fn add_task(self, task: TaskRef) -> Result<(), AddError> {
        // SAFETY: the task is 'static
        Self::add_result(unsafe { ffi::stk_rs_kernel_add_task(task.ptr()) })
    }

    /// Adds a periodic hard real-time task, only before [`Kernel::start`].
    #[cfg(feature = "hrt")]
    pub fn add_task_hrt(
        self,
        task: TaskRef,
        period: Ticks,
        deadline: Ticks,
        start_delay: Ticks,
    ) -> Result<(), AddError> {
        // SAFETY: the task is 'static
        Self::add_result(unsafe {
            ffi::stk_rs_kernel_add_task_hrt(task.ptr(), period, deadline, start_delay)
        })
    }

    /// Removes a task which was added but never started.
    ///
    /// # Panics
    /// If the kernel has been started.
    #[cfg(feature = "dynamic")]
    pub fn remove_task(self, task: TaskRef) {
        assert!(
            matches!(self.state(), State::Inactive | State::Ready),
            "kernel is running"
        );
        // SAFETY: not running
        unsafe { ffi::stk_rs_kernel_remove_task(task.ptr()) }
    }

    /// Removes a task of a running kernel on a following tick.
    ///
    /// # Safety
    /// The task stops wherever it is: destructors of its locals do not run and its stack is reused if it is added
    /// again. The caller must know that nothing relies on those locals being dropped.
    #[cfg(feature = "dynamic")]
    pub unsafe fn schedule_task_removal(self, task: TaskRef) {
        assert!(
            matches!(
                self.state(),
                State::Running | State::Suspended | State::Locked
            ),
            "kernel is not running"
        );
        // SAFETY: caller's contract
        unsafe { ffi::stk_rs_kernel_schedule_removal(task.ptr()) }
    }

    pub fn suspend_task(self, task: TaskRef) -> Suspend {
        // SAFETY: the task is 'static
        match unsafe { ffi::stk_rs_kernel_suspend_task(task.ptr()) } {
            0 => Suspend::Done,
            1 => Suspend::Deferred,
            2 => Suspend::Already,
            _ => Suspend::Failed,
        }
    }

    pub fn resume_task(self, task: TaskRef) -> Resume {
        // SAFETY: the task is 'static
        match unsafe { ffi::stk_rs_kernel_resume_task(task.ptr()) } {
            0 => Resume::NotSuspended,
            1 => Resume::Done,
            2 => Resume::Lifted,
            _ => Resume::Failed,
        }
    }

    /// Wakes a sleeping or blocked task; its wait returns [`crate::WaitError::Canceled`].
    pub fn cancel_task_wait(self, task: TaskRef) {
        // SAFETY: the task is 'static
        unsafe { ffi::stk_rs_kernel_cancel_wait(task.ptr()) }
    }

    /// State of the task and ticks left of its sleep or wait.
    #[cfg(feature = "telemetry")]
    pub fn task_state(self, task: TaskRef) -> Option<(TaskState, Ticks)> {
        let (mut state, mut remaining) = (0u8, 0u32);
        // SAFETY: the task is 'static, out pointers are valid
        if !unsafe { ffi::stk_rs_kernel_task_state(task.ptr(), &mut state, &mut remaining) } {
            return None;
        }
        Some((TaskState::from_raw(state), remaining))
    }
}
