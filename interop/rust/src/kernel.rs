//! The kernel instance.
use crate::ffi;
use crate::task::{TaskId, TaskRef};
use crate::{layout, Ticks};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_void, CStr};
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

#[cfg(feature = "hrt")]
unsafe extern "C" fn on_deadline_missed(handler: *const c_void, duration: u32) {
    // SAFETY: created from a `fn(Ticks)` in `set_deadline_handler`
    let handler = unsafe { core::mem::transmute::<*const c_void, fn(Ticks)>(handler) };
    handler(duration);
}

#[cfg(feature = "dynamic")]
unsafe extern "C" fn on_exit<P: Sync + 'static>(handler: *const c_void, param: *const c_void) {
    // SAFETY: both pointers were created from these types in `set_exit_handler`
    let (handler, param) = unsafe {
        (
            core::mem::transmute::<*const c_void, fn(&'static P)>(handler),
            &*param.cast::<P>(),
        )
    };
    handler(param);
}

/// One task of a [`Schedulability`] analysis. Times are in ticks, loads in percent.
#[cfg(stk_schedulability)]
#[derive(Clone, Copy, Debug)]
#[repr(C)]
pub struct TaskResponse {
    // layout of `stk_rs_response` in stk_rs.cpp
    id: usize,
    pub period: Ticks,
    pub deadline: Ticks,
    /// Worst-case response time.
    pub wcrt: Ticks,
    /// Share of the CPU taken by this task.
    pub cpu_load: u16,
    /// Share taken by this task and all of higher priority.
    pub total_cpu_load: u16,
}

#[cfg(stk_schedulability)]
impl TaskResponse {
    const EMPTY: Self = Self {
        id: 0,
        period: 0,
        deadline: 0,
        wcrt: 0,
        cpu_load: 0,
        total_cpu_load: 0,
    };

    pub fn id(&self) -> TaskId {
        TaskId(self.id)
    }
}

/// Result of [`Kernel::schedulability`], dereferences to its tasks.
#[cfg(stk_schedulability)]
pub struct Schedulability<const N: usize> {
    schedulable: bool,
    items: [TaskResponse; N],
    len: usize,
}

#[cfg(stk_schedulability)]
impl<const N: usize> Schedulability<N> {
    /// Every task responds within its period.
    pub fn is_schedulable(&self) -> bool {
        self.schedulable
    }
}

#[cfg(stk_schedulability)]
impl<const N: usize> Deref for Schedulability<N> {
    type Target = [TaskResponse];
    fn deref(&self) -> &[TaskResponse] {
        &self.items[..self.len]
    }
}

/// Handlers of platform events (`IPlatform::IEventOverrider`), see [`Kernel::set_event_overrider`]. Each returns
/// `true` if it handled the event, `false` leaves it to STK.
///
/// They do not run in a task: do not block, sleep or lock a mutex in them.
pub trait EventOverrider: Sync + 'static {
    /// All tasks are waiting. Called over and over from the idle context while that lasts. `ticks` is how long
    /// the sleep may be with the feature `tickless`, otherwise 1. On `false` STK puts the CPU to sleep (WFI).
    ///
    /// This runs on the small stack of the idle context: raise `STK_SLEEP_TRAP_STACK_SIZE` in `stk_config.h`
    /// if the handler does more than set a few flags or registers.
    fn on_sleep(&self, ticks: Ticks) -> bool {
        let _ = ticks;
        false
    }

    /// A task of an `hrt` kernel missed its deadline. Called from the tick interrupt. On `false` STK panics.
    fn on_hard_fault(&self) -> bool {
        false
    }

    /// The global MPU regions, applied when the kernel starts. `None` leaves the MPU untouched, which is also
    /// what happens without an event overrider.
    ///
    /// Also called when a task is added, with interrupts masked: return the same value every time, and quickly.
    #[cfg(feature = "mpu")]
    fn on_configure_mpu(&self) -> Option<crate::mpu::Config> {
        None
    }

    /// A hardware fault. Called from the fault handler, and only if `stk_config.h` sets
    /// `STK_USE_MEMMANAGE_HANDLER` or `STK_USE_HARDFAULT_HANDLER`. `task` is meaningful with the feature
    /// `mpu-stack-guard` only.
    ///
    /// On `false` STK breaks into the debugger and resets the device. Returning `true` resumes the faulting
    /// code, which repeats the access unless the cause has been removed: usually do not return, reset instead.
    #[cfg(feature = "mpu")]
    fn on_exception(
        &self,
        exception: crate::mpu::Exception,
        task: TaskId,
        fault: &crate::mpu::Fault,
    ) -> bool {
        let _ = (exception, task, fault);
        false
    }
}

#[cfg(feature = "mpu")]
unsafe extern "C" fn on_configure_mpu<T: EventOverrider>(
    arg: *const c_void,
    regions: *mut *const crate::mpu::Region,
    count: *mut usize,
    mode: *mut u32,
) -> bool {
    // SAFETY: created from a &'static T in `set_event_overrider`
    let Some(config) = unsafe { &*arg.cast::<T>() }.on_configure_mpu() else {
        return false;
    };
    // SAFETY: the C++ caller passes valid out pointers
    unsafe {
        *regions = config.regions.as_ptr();
        *count = config.regions.len();
        *mode = config.flags;
    }
    true
}

#[cfg(feature = "mpu")]
unsafe extern "C" fn on_exception<T: EventOverrider>(
    arg: *const c_void,
    exception: u8,
    task: usize,
    fault: *const crate::mpu::Fault,
) -> bool {
    let exception = if exception == 1 {
        crate::mpu::Exception::MemoryAccess
    } else {
        crate::mpu::Exception::Fatal
    };
    // SAFETY: `arg` as above, `fault` lives for the duration of the call
    unsafe { &*arg.cast::<T>() }.on_exception(exception, TaskId(task), unsafe { &*fault })
}

unsafe extern "C" fn on_sleep<T: EventOverrider>(arg: *const c_void, ticks: u32) -> bool {
    // SAFETY: created from a &'static T in `set_event_overrider`
    unsafe { &*arg.cast::<T>() }.on_sleep(ticks)
}

unsafe extern "C" fn on_hard_fault<T: EventOverrider>(arg: *const c_void) -> bool {
    // SAFETY: as above
    unsafe { &*arg.cast::<T>() }.on_hard_fault()
}

/// Handle of the kernel. There is one, obtained with [`Kernel::take`].
#[derive(Clone, Copy)]
pub struct Kernel(PhantomData<&'static ()>);

/// Number of CPU cores (`STK_ARCH_CPU_COUNT` of `stk_config.h`). Above 1 every core runs its own kernel (AMP).
pub const CPU_COUNT: usize = layout::CPU_COUNT;

struct Flag(UnsafeCell<[u8; CPU_COUNT]>);
// SAFETY: only accessed by stk_rs_claim inside a critical section
unsafe impl Sync for Flag {}
static TAKEN: Flag = Flag(UnsafeCell::new([0; CPU_COUNT]));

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

    /// Constructs the kernel of the calling core on its first call, `None` afterwards.
    ///
    /// With [`CPU_COUNT`] above 1 every core takes, initializes and starts its own kernel. A `Kernel` value
    /// always stands for the kernel of the core which uses it: on a core which has not taken one its methods
    /// panic.
    ///
    /// # Panics
    /// If `STK_ARCH_GET_CPU_ID()` is not below [`CPU_COUNT`].
    pub fn take() -> Option<Kernel> {
        #[cfg(feature = "mpu")]
        assert!(
            crate::mpu::memory_initialized(),
            "call stk::mpu::init_memory first"
        );
        // SAFETY: the flag makes the construction happen once
        unsafe {
            let core = crate::thread::cpu_id();
            assert!(core < CPU_COUNT, "unexpected CPU id");
            if !ffi::stk_rs_claim(TAKEN.0.get().cast::<u8>().add(core)) {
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

    /// Registers handlers of platform events (`IPlatform::SetEventOverrider`), replacing an earlier one. Call
    /// after [`Kernel::initialize`] and before [`Kernel::start`].
    ///
    /// # Panics
    /// If the kernel is not initialized or already running.
    pub fn set_event_overrider<T: EventOverrider>(self, overrider: &'static T) {
        assert!(
            self.state() == State::Ready,
            "set the event overrider between initialize and start"
        );
        // SAFETY: the kernel is not running; the thunks get back the `T` which lives forever
        unsafe {
            ffi::stk_rs_kernel_set_event_overrider(
                on_sleep::<T>,
                on_hard_fault::<T>,
                core::ptr::from_ref(overrider).cast(),
            );
            #[cfg(feature = "mpu")]
            ffi::stk_rs_kernel_set_mpu_handlers(on_configure_mpu::<T>, on_exception::<T>);
        }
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

    /// Adds a periodic hard real-time task, only before [`Kernel::start`]. All values are in ticks.
    ///
    /// The task is activated every `period` ticks, the first time after `start_delay`. It runs an endless loop and
    /// ends each job with [`crate::thread::yield_now`]. A job which is not done after `deadline` ticks of being
    /// active fails the system: first the task's handler ([`Kernel::set_deadline_handler`]) is called, then
    /// [`EventOverrider::on_hard_fault`]. Tasks of an `hrt` kernel must not block.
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

    /// Called if `task` misses its deadline (`ITask::OnDeadlineMissed`), with the ticks it has been active. It
    /// runs in the tick interrupt and is meant for logging and a safe state. Only before [`Kernel::start`].
    ///
    /// # Panics
    /// If the kernel has been started.
    #[cfg(feature = "hrt")]
    pub fn set_deadline_handler(self, task: TaskRef, handler: fn(Ticks)) {
        assert!(
            matches!(self.state(), State::Inactive | State::Ready),
            "kernel is running"
        );
        // SAFETY: the kernel is not running, so nothing reads the task's handler
        unsafe {
            ffi::stk_rs_task_set_deadline_handler(
                task.ptr(),
                on_deadline_missed,
                handler as *const c_void,
            )
        }
    }

    /// Worst-case response time analysis of the added tasks (`sched::SchedulabilityCheck`), for
    /// `STK_STRATEGY=rm` or `dm`. It takes each task's deadline as its worst-case execution time and expects the
    /// response within its period. Lists the first `N` tasks, highest priority first; the verdict covers all.
    ///
    /// # Panics
    /// Unless the kernel is initialized and not yet started.
    #[cfg(stk_schedulability)]
    pub fn schedulability<const N: usize>(self) -> Schedulability<N> {
        assert!(
            self.state() == State::Ready,
            "check schedulability between initialize and start"
        );
        let mut items = [TaskResponse::EMPTY; N];
        let mut count = 0;
        // SAFETY: the kernel is not running, `items` holds `N` entries
        let schedulable =
            unsafe { ffi::stk_rs_kernel_schedulability(items.as_mut_ptr(), N, &mut count) };
        Schedulability {
            schedulable,
            items,
            len: count.min(N),
        }
    }

    /// Calls `handler(param)` when the kernel removes `task` (`ITask::OnExit`): after its entry function returned,
    /// after [`crate::thread::exit`], or on [`Kernel::schedule_task_removal`] and [`Kernel::remove_task`].
    /// Replaces an earlier handler and stays set if the task is added again. Set it before adding the task,
    /// or the exit may be missed.
    ///
    /// The handler usually runs in the tick interrupt ([`Kernel::remove_task`] calls it directly). Keep it
    /// short: do not block, sleep or lock a mutex. To wake a joiner, release a semaphore or set event flags.
    ///
    /// The task is still in the kernel while the handler runs, so adding it again there fails. It is free once
    /// another task observes what the handler signalled.
    #[cfg(feature = "dynamic")]
    pub fn set_exit_handler<P: Sync + 'static>(
        self,
        task: TaskRef,
        handler: fn(&'static P),
        param: &'static P,
    ) {
        // SAFETY: the task is 'static, the C++ side excludes the tick while it stores the handler, and the
        // thunk gets back the types which are erased here
        unsafe {
            ffi::stk_rs_task_set_exit_handler(
                task.ptr(),
                on_exit::<P>,
                handler as *const c_void,
                core::ptr::from_ref(param).cast(),
            )
        }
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
