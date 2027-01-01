//! Memory Protection Unit of Arm Cortex-M (`stk::hw::mpu`, feature `mpu`).
//!
//! * Global regions: return a [`Config`] from [`crate::kernel::EventOverrider::on_configure_mpu`].
//! * Per-task regions and a stack guard: [`Task`] (feature `mpu-stack-guard`).
//! * Faults: [`crate::kernel::EventOverrider::on_exception`].
//!
//! Add `INCLUDE stk-mpu.x` to `memory.x` and call [`init_memory`] before anything else. Memory which [`crate::task::Access::User`]
//! tasks use must be covered by a region: put shared statics into the shared window,
//!
//! ```ignore
//! #[link_section = ".stk_mpu_shared_bss"] // `#[unsafe(link_section = ...)]` in edition 2024
//! static EVENT: Static<Event> = Static::new();
//! ```
//!
//! The [`crate::kernel::Kernel`] handle is for privileged code: a user task which calls it faults. The functions
//! of [`crate::thread`] and the objects of `stk::sync` work in both modes. See `interop/rust/README.md`.
use crate::cell::Construct;
use crate::layout;
use core::sync::atomic::{AtomicBool, Ordering};

#[cfg(stk_armv8m)]
type Raw = u8;
#[cfg(not(stk_armv8m))]
type Raw = u32;

const _: () = assert!(core::mem::size_of::<Region>() == layout::MPU_REGION);

/// Region slots of each task (`STK_MPU_TASK_REGIONS`). With the stack guard, one of them is the guard.
pub const TASK_REGIONS: usize = layout::MPU_TASK_REGIONS;

/// Access permissions of privileged and unprivileged code.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Permission {
    /// Privileged read/write, unprivileged nothing.
    PrivRwUserNone,
    /// Read/write for both.
    Full,
    /// Privileged read only, unprivileged nothing.
    PrivRoUserNone,
    /// Read only for both.
    PrivRoUserRo,
    /// Privileged read/write, unprivileged read only. ARMv7-M only.
    #[cfg(not(stk_armv8m))]
    PrivRwUserRo,
    /// Nobody. ARMv7-M only.
    #[cfg(not(stk_armv8m))]
    None,
}

/// Memory type of a region.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MemType {
    StronglyOrdered,
    Device,
    NormalNonCacheable,
    NormalCacheable,
}

/// Shareability of a region.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Share {
    Non,
    Outer,
    Inner,
}

/// One MPU region (`stk::MpuRegionConfig`).
///
/// ARMv7-M: the size is a power of two and at least 32, the address is a multiple of it. A region with a higher
/// number wins where regions overlap; task regions are above the global ones.
/// ARMv8-M: address and size are multiples of 32, and regions must not overlap.
/// STK panics when a region which breaks these rules is applied.
#[derive(Clone, Copy)]
#[repr(C)]
pub struct Region {
    // layout of stk::MpuRegionConfig
    addr: *const u8,
    size: usize,
    access: Raw,
    mem_type: Raw,
    share: Raw,
    exec: Raw,
}

// SAFETY: the address is only a number which is written to the MPU, it is never dereferenced
unsafe impl Send for Region {}
// SAFETY: as above, and the region is immutable
unsafe impl Sync for Region {}

impl Region {
    /// A region of cacheable, non-shareable normal memory from which nothing can be executed.
    pub const fn new(addr: *const u8, size: usize, permission: Permission) -> Self {
        let access = match permission {
            Permission::PrivRwUserNone => layout::MPU_ACCESS_PRIV_RW_USER_NO,
            Permission::Full => layout::MPU_ACCESS_FULL,
            Permission::PrivRoUserNone => layout::MPU_ACCESS_PRIV_RO_USER_NO,
            Permission::PrivRoUserRo => layout::MPU_ACCESS_PRIV_RO_USER_RO,
            #[cfg(not(stk_armv8m))]
            Permission::PrivRwUserRo => layout::MPU_ACCESS_PRIV_RW_USER_RO,
            #[cfg(not(stk_armv8m))]
            Permission::None => layout::MPU_ACCESS_NONE,
        };
        Self {
            addr,
            size,
            access: access as Raw,
            mem_type: layout::MPU_TYPE_NORMAL_CACHEABLE as Raw,
            share: layout::MPU_SHARE_NON as Raw,
            exec: layout::MPU_EXEC_NEVER as Raw,
        }
    }

    /// Allows to execute code from the region.
    pub const fn executable(mut self) -> Self {
        self.exec = layout::MPU_EXEC_ALLOWED as Raw;
        self
    }

    pub const fn mem_type(mut self, mem_type: MemType) -> Self {
        self.mem_type = match mem_type {
            MemType::StronglyOrdered => layout::MPU_TYPE_STRONGLY_ORDERED,
            MemType::Device => layout::MPU_TYPE_DEVICE,
            MemType::NormalNonCacheable => layout::MPU_TYPE_NORMAL_NON_CACHE,
            MemType::NormalCacheable => layout::MPU_TYPE_NORMAL_CACHEABLE,
        } as Raw;
        self
    }

    pub const fn share(mut self, share: Share) -> Self {
        self.share = match share {
            Share::Non => layout::MPU_SHARE_NON,
            Share::Outer => layout::MPU_SHARE_OUTER,
            Share::Inner => layout::MPU_SHARE_INNER,
        } as Raw;
        self
    }
}

/// Table of regions in a [`crate::Static`], for regions which are only known at run time (linker symbols).
///
/// ```ignore
/// static TABLE: Static<[Region; 2]> = Static::new();
/// let table: &'static [Region; 2] = TABLE.init([flash, Section::SharedData.region(Permission::Full)]);
/// ```
// SAFETY: the array is written completely
unsafe impl<const N: usize> Construct for [Region; N] {
    type Args = [Region; N];

    unsafe fn construct(slot: *mut Self, regions: Self) {
        // SAFETY: `slot` is valid for writes
        unsafe { slot.write(regions) }
    }
}

/// Global MPU configuration (`stk::MpuConfig`).
#[derive(Clone, Copy)]
#[must_use]
pub struct Config {
    pub(crate) regions: &'static [Region],
    pub(crate) flags: u32,
}

impl Config {
    /// The MPU is enabled with `regions` as regions 0, 1, ... There is room for the number of regions of the
    /// MPU minus [`TASK_REGIONS`] (without `mpu-stack-guard` too).
    pub const fn new(regions: &'static [Region]) -> Self {
        Self { regions, flags: 0 }
    }

    /// Privileged code can access what no region covers (`PRIVDEFENA`).
    pub const fn privileged_default_map(mut self) -> Self {
        self.flags |= layout::MPU_CFG_PRIVILEGED_BG_MEM as u32;
        self
    }

    /// Keep the MPU on in HardFault and NMI handlers.
    pub const fn active_in_faults(mut self) -> Self {
        self.flags |= layout::MPU_CFG_IN_FAULTS as u32;
        self
    }

    /// Disable all regions of the MPU before applying these.
    pub const fn clear_on_init(mut self) -> Self {
        self.flags |= layout::MPU_CFG_CLEAR_ON_INIT as u32;
        self
    }
}

/// Windows of `stk-mpu.x`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Section {
    /// `.stk_mpu_shared_code`: must be executable for user tasks (STK enters and leaves privileges here).
    SharedCode,
    /// `.stk_mpu_shared_data` and `.stk_mpu_shared_bss`: must be read/write for user tasks.
    SharedData,
    /// `.stk_mpu_kernel_code`
    KernelCode,
    /// `.stk_mpu_kernel_data` and `.stk_mpu_kernel_bss`
    KernelData,
}

macro_rules! symbols {
    ($($name:ident),*) => { extern "C" { $(static mut $name: u32;)* } };
}
symbols!(
    __stk_mpu_shared_code_start,
    __stk_mpu_shared_code_end,
    __stk_mpu_kernel_code_start,
    __stk_mpu_kernel_code_end,
    __stk_mpu_shared_data_start,
    __stk_mpu_shared_data_raw_end,
    __stk_mpu_shared_data_load,
    __stk_mpu_shared_bss_start,
    __stk_mpu_shared_bss_end,
    __stk_mpu_shared_data_end,
    __stk_mpu_kernel_data_start,
    __stk_mpu_kernel_data_raw_end,
    __stk_mpu_kernel_data_load,
    __stk_mpu_kernel_bss_start,
    __stk_mpu_kernel_bss_end,
    __stk_mpu_kernel_data_end
);

macro_rules! address {
    ($name:ident) => {{
        // SAFETY: only the address of the linker symbol is taken (needed before Rust 1.82)
        #[allow(unused_unsafe)]
        let address = unsafe { core::ptr::addr_of_mut!($name) };
        address
    }};
}

impl Section {
    /// The region which covers the window, executable for the code sections.
    pub fn region(self, permission: Permission) -> Region {
        let (start, end) = match self {
            Section::SharedCode => (
                address!(__stk_mpu_shared_code_start),
                address!(__stk_mpu_shared_code_end),
            ),
            Section::SharedData => (
                address!(__stk_mpu_shared_data_start),
                address!(__stk_mpu_shared_data_end),
            ),
            Section::KernelCode => (
                address!(__stk_mpu_kernel_code_start),
                address!(__stk_mpu_kernel_code_end),
            ),
            Section::KernelData => (
                address!(__stk_mpu_kernel_data_start),
                address!(__stk_mpu_kernel_data_end),
            ),
        };
        let region = Region::new(start.cast(), end as usize - start as usize, permission);
        match self {
            Section::SharedCode | Section::KernelCode => region.executable(),
            Section::SharedData | Section::KernelData => region,
        }
    }
}

static MEMORY_READY: AtomicBool = AtomicBool::new(false);

pub(crate) fn memory_initialized() -> bool {
    MEMORY_READY.load(Ordering::Relaxed)
}

unsafe fn load(mut from: *const u32, mut to: *mut u32, end: *mut u32) {
    while to < end {
        // SAFETY: the linker script describes both ranges
        unsafe {
            to.write_volatile(from.read_volatile());
            to = to.add(1);
            from = from.add(1);
        }
    }
}

unsafe fn zero(mut to: *mut u32, end: *mut u32) {
    while to < end {
        // SAFETY: as above
        unsafe {
            to.write_volatile(0);
            to = to.add(1);
        }
    }
}

/// Initializes the STK MPU sections, which the startup code of `cortex-m-rt` does not know.
/// [`crate::kernel::Kernel::take`] panics without it.
///
/// # Safety
/// Call once, at the very start of `main`: before any static in those sections is used, and before interrupts
/// which use them are enabled.
pub unsafe fn init_memory() {
    // SAFETY: caller's contract, the symbols come from stk-mpu.x
    unsafe {
        load(
            address!(__stk_mpu_shared_data_load),
            address!(__stk_mpu_shared_data_start),
            address!(__stk_mpu_shared_data_raw_end),
        );
        zero(
            address!(__stk_mpu_shared_bss_start),
            address!(__stk_mpu_shared_bss_end),
        );
        load(
            address!(__stk_mpu_kernel_data_load),
            address!(__stk_mpu_kernel_data_start),
            address!(__stk_mpu_kernel_data_raw_end),
        );
        zero(
            address!(__stk_mpu_kernel_bss_start),
            address!(__stk_mpu_kernel_bss_end),
        );
    }
    MEMORY_READY.store(true, Ordering::Relaxed);
}

/// A hardware fault, see [`crate::kernel::EventOverrider::on_exception`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Exception {
    /// HardFault
    Fatal,
    /// MemManage
    MemoryAccess,
}

/// Processor state at a fault.
#[derive(Clone, Copy, Debug)]
#[repr(C)]
pub struct Fault {
    // layout of stk_rs::Fault
    /// Faulting instruction.
    pub pc: u32,
    pub lr: u32,
    /// Configurable Fault Status Register.
    pub cfsr: u32,
    mmfar: u32,
    mmfar_valid: bool,
}

impl Fault {
    /// The address whose access was denied, if the processor recorded it.
    pub fn address(&self) -> Option<usize> {
        self.mmfar_valid.then_some(self.mmfar as usize)
    }
}

#[cfg(feature = "mpu-stack-guard")]
pub use guard::{Stack, Task};

#[cfg(feature = "mpu-stack-guard")]
mod guard {
    use super::{Region, TASK_REGIONS};
    use crate::cell::{Construct, Opaque};
    use crate::task::{Access, Entry, RawEntry, TaskRef};
    use crate::{ffi, layout, Static};
    use core::cell::UnsafeCell;
    use core::ptr::addr_of_mut;

    /// Stack of a [`Task`], declared with [`crate::mpu_stack!`]. It serves one task.
    pub struct Stack {
        words: *mut usize,
        len: usize,
        used: UnsafeCell<u8>,
    }

    // SAFETY: the words are handed out once, the flag is only accessed by stk_rs_claim
    unsafe impl Sync for Stack {}

    impl Stack {
        /// # Safety
        /// `words` points to `len` words which nothing else uses, aligned to their size in bytes.
        #[doc(hidden)]
        pub const unsafe fn from_raw(words: *mut usize, len: usize) -> Self {
            assert!(
                len >= layout::STACK_WORDS_MIN && len >= 8,
                "task stack is below the minimum"
            );
            Self {
                words,
                len,
                used: UnsafeCell::new(0),
            }
        }
    }

    /// A task with its own MPU regions and a stack guard. Place it into a [`Static`], its stack is a [`Stack`].
    ///
    /// The region of the guard gives the task read/write access to its stack. The task object itself must be
    /// readable by the task: cover it with a global region, best read only, as it holds function pointers which
    /// privileged code calls.
    #[repr(C)]
    pub struct Task {
        object: Opaque<{ layout::TASK }>,
    }

    // SAFETY: the object is only accessed through the kernel, which synchronizes internally.
    unsafe impl Sync for Task {}

    pub struct GuardedEntry {
        stack: &'static Stack,
        regions: &'static [Region],
        entry: RawEntry,
    }

    // SAFETY: the C++ object is constructed over `object`
    unsafe impl Construct for Task {
        type Args = GuardedEntry;

        unsafe fn construct(slot: *mut Self, a: GuardedEntry) {
            // SAFETY: the flag is only accessed by stk_rs_claim
            assert!(
                unsafe { ffi::stk_rs_claim(a.stack.used.get()) },
                "task stack used twice"
            );
            // SAFETY: `slot` is valid for writes, the claim gives the stack to this task only
            unsafe {
                let object = Opaque::raw(addr_of_mut!((*slot).object));
                ffi::stk_rs_task_construct(
                    object,
                    a.entry.thunk,
                    a.entry.func,
                    a.entry.param,
                    a.stack.words,
                    a.stack.len,
                    a.entry.access as u32,
                );
                ffi::stk_rs_task_set_mpu_regions(object, a.regions.as_ptr(), a.regions.len());
            }
        }
    }

    impl Static<Task> {
        /// Constructs the task. `regions` are granted to it on top of the global ones and its stack.
        ///
        /// # Panics
        /// If called twice for the same task or stack, or with [`TASK_REGIONS`] regions or more.
        pub fn spawn_with<P: Sync + 'static>(
            &'static self,
            stack: &'static Stack,
            regions: &'static [Region],
            access: Access,
            func: fn(&'static P),
            param: &'static P,
        ) -> TaskRef {
            assert!(regions.len() < TASK_REGIONS, "too many task regions");
            let task: &'static Task = self.init(GuardedEntry {
                stack,
                regions,
                entry: Entry::new(access, func, param).erase(),
            });
            TaskRef(&task.object)
        }

        /// Like [`Static::spawn_with`] for an entry function without data.
        pub fn spawn(
            &'static self,
            stack: &'static Stack,
            regions: &'static [Region],
            access: Access,
            func: fn(&'static ()),
        ) -> TaskRef {
            self.spawn_with(stack, regions, access, func, &())
        }
    }

    /// Declares the [`Stack`] of a [`Task`]: its size in bytes, a power of two.
    ///
    /// ```ignore
    /// stk::mpu_stack!(static STACK: 1024);
    /// ```
    #[macro_export]
    macro_rules! mpu_stack {
        ($(#[$attr:meta])* $vis:vis static $name:ident: $bytes:literal) => {
            $(#[$attr])*
            $vis static $name: $crate::mpu::Stack = {
                #[repr(C, align($bytes))]
                struct Memory(::core::cell::UnsafeCell<::core::mem::MaybeUninit<[u8; $bytes]>>);
                // SAFETY: only reachable through the `Stack`, which hands it out once
                unsafe impl Sync for Memory {}
                static MEMORY: Memory = Memory(::core::cell::UnsafeCell::new(
                    ::core::mem::MaybeUninit::zeroed(),
                ));
                // SAFETY: `MEMORY` is private to this block and aligned to its size
                unsafe {
                    $crate::mpu::Stack::from_raw(
                        MEMORY.0.get().cast(),
                        $bytes / ::core::mem::size_of::<usize>(),
                    )
                }
            };
        };
    }
}
