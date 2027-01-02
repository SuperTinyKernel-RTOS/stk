//! Self-test of the MPU support of the STK Rust interface. Exit code 0 on success.
//!
//! The first boot runs unprivileged tasks through the kernel services. Then every boot ends with one forbidden
//! access which must raise MemManage at the expected address; the fault handler resets the core for the next one.
#![no_std]
#![no_main]

#[path = "semihosting.rs"]
mod platform;

use core::ptr::{addr_of, addr_of_mut};
use core::sync::atomic::{AtomicU32, AtomicUsize, Ordering::SeqCst};
use stk::kernel::{EventOverrider, Kernel};
use stk::mpu::{self, Exception, Fault, Permission, Region, Section};
use stk::sync::{Event, Mutex, Semaphore};
use stk::task::{Access, Task, TaskId};
use stk::timer::{self, Callback, Timer, TimerArgs, TimerHost};
use stk::{mpu_stack, thread, Static};

#[no_mangle]
#[allow(non_upper_case_globals)]
static mut SystemCoreClock: u32 = platform::CORE_CLOCK;

const FAULTS: u32 = 4;
const MAGIC: u32 = 0x5754_4B00;

/// Survives the reset between the scenarios.
#[link_section = ".uninit.SCENARIO"]
static mut SCENARIO: u32 = 0;

// Objects of unprivileged code live in the shared window of stk-mpu.x
macro_rules! shared {
    ($($name:ident: $type:ty = $value:expr;)*) => {
        $(#[link_section = ".stk_mpu_shared_bss"] static $name: $type = $value;)*
    };
}
shared! {
    COUNTER: Static<Mutex<u32>> = Static::new();
    WORKED: Static<Semaphore> = Static::new();
    OWNER_READY: Static<Event> = Static::new();
    OWNER_LOCAL: AtomicUsize = AtomicUsize::new(0);
    EXPECTED: AtomicUsize = AtomicUsize::new(0);
    CHECKS: AtomicU32 = AtomicU32::new(0);
    TIMER_HITS: AtomicU32 = AtomicU32::new(0);
    // plain tasks have no region of their own: the whole task, stack included, is shared
    PLAIN: Static<Task<512>> = Static::new();
    HOST: Static<TimerHost> = Static::new();
    TIMER: Static<Timer> = Static::new();
    // an unoptimized build needs more than the default stacks of the host
    TICK_STACK: timer::Stack<512> = timer::Stack::new();
    HANDLER_STACK: timer::Stack<512> = timer::Stack::new();
}
#[link_section = ".stk_mpu_shared_data"]
static INITIALIZED: AtomicU32 = AtomicU32::new(0x1234_5678);

static TIMER_CB: Callback<AtomicU32> = Callback {
    func: on_timer,
    param: &TIMER_HITS,
};

// ordinary .bss, which the global regions make read only for unprivileged code
static OWNER: Static<mpu::Task> = Static::new();
static OTHER: Static<mpu::Task> = Static::new();
static CHECKER: Static<Task<1024>> = Static::new();
static GLOBAL: Static<[Region; 3]> = Static::new();
static OWNER_REGIONS: Static<[Region; 1]> = Static::new();
static PRIVILEGED_DATA: AtomicU32 = AtomicU32::new(0);
static mut OFFENDER: Option<TaskId> = None;

mpu_stack!(static OWNER_STACK: 2048);
mpu_stack!(static OTHER_STACK: 2048);

/// Memory granted to the owner task only.
#[repr(C, align(32))]
struct Private([u32; 8]);
static mut PRIVATE: Private = Private([0; 8]);

fn scenario() -> u32 {
    // SAFETY: single core, read and written before the kernel starts or in the fault handler
    unsafe { addr_of!(SCENARIO).read_volatile() }
}

fn check(ok: bool, what: &str) {
    if !ok {
        println!("FAIL: {}", what);
        platform::exit(1);
    }
    println!("ok: {}", what);
}

fn is_unprivileged() -> bool {
    let control: u32;
    // SAFETY: CONTROL is readable in both modes
    unsafe { core::arch::asm!("mrs {}, CONTROL", out(reg) control) };
    control & 1 != 0
}

/// A write which the MPU is expected to reject.
fn forbidden(address: usize) -> ! {
    EXPECTED.store(address, SeqCst);
    // SAFETY: never happens, the MPU faults the write
    unsafe { core::arch::asm!("str {0}, [{0}]", in(reg) address) };
    EXPECTED.store(0, SeqCst);
    panic!("a forbidden write went through");
}

/// Services used by every unprivileged task.
fn work() {
    assert!(is_unprivileged());
    assert!(!thread::is_privileged() && !thread::is_in_isr());
    assert_eq!(INITIALIZED.load(SeqCst), 0x1234_5678);
    let before = thread::ticks();
    for _ in 0..5 {
        *COUNTER.get().unwrap().lock() += 1;
        thread::sleep(1);
        thread::yield_now();
    }
    assert!(thread::ticks() > before);
    thread::critical_section(|| CHECKS.fetch_add(1, SeqCst));
    WORKED.get().unwrap().release();
}

fn owner(_: &'static ()) {
    let mut local = [0u32; 4];
    work();
    // own region
    // SAFETY: only this task can access PRIVATE once the kernel runs
    unsafe {
        let word = addr_of_mut!(PRIVATE).cast::<u32>();
        word.write_volatile(7);
        assert_eq!(word.read_volatile(), 7);
    }
    // own stack
    // SAFETY: a local of this task
    unsafe { addr_of_mut!(local).cast::<u32>().write_volatile(1) };
    OWNER_LOCAL.store(addr_of!(local) as usize, SeqCst);
    OWNER_READY.get().unwrap().set();
    loop {
        thread::sleep(100);
    }
}

fn other(_: &'static ()) {
    let local = 0u32;
    work();
    OWNER_READY.get().unwrap().wait().unwrap();
    // reading is fine: SRAM is read only for unprivileged code
    // SAFETY: a static
    let _ = unsafe { addr_of!(PRIVATE).cast::<u32>().read_volatile() };
    let scenario = scenario();
    // let the checker see the results of the first boot before anything faults
    thread::sleep(20);
    forbidden(match scenario {
        // memory of another task
        0 => addr_of!(PRIVATE) as usize,
        // privileged data
        1 => &PRIVILEGED_DATA as *const AtomicU32 as usize,
        // stack of another task
        2 => OWNER_LOCAL.load(SeqCst),
        // overflow of the own stack (aligned to its size)
        _ => (addr_of!(local) as usize & !2047) - 4,
    });
}

fn plain(_: &'static ()) {
    work();
    loop {
        thread::sleep(100);
    }
}

fn on_timer(hits: &'static AtomicU32) {
    hits.fetch_add(1, SeqCst);
}

fn checker(_: &'static ()) {
    for _ in 0..3 {
        WORKED
            .get()
            .unwrap()
            .acquire_for(1000)
            .expect("a task is stuck");
    }
    check(true, "unprivileged tasks run kernel services");
    check(
        *COUNTER.get().unwrap().lock() == 15,
        "mutex in shared memory",
    );
    check(CHECKS.load(SeqCst) == 3, "unprivileged critical section");
    let timer = TIMER.get().unwrap();
    timer.start(1, 0).expect("timer");
    thread::sleep(10);
    check(
        TIMER_HITS.load(SeqCst) == 1,
        "timer host with the stack guard",
    );
    thread::sleep(1000);
    check(false, "the expected fault did not happen");
}

struct Handler;

impl EventOverrider for Handler {
    fn on_configure_mpu(&self) -> Option<mpu::Config> {
        let regions = GLOBAL.get()?;
        Some(
            mpu::Config::new(regions)
                .privileged_default_map()
                .clear_on_init(),
        )
    }

    fn on_exception(&self, exception: Exception, task: TaskId, fault: &Fault) -> bool {
        let expected = EXPECTED.load(SeqCst);
        check(exception == Exception::MemoryAccess, "MemManage reported");
        check(
            expected != 0 && fault.address() == Some(expected),
            "fault at the forbidden address",
        );
        // SAFETY: written before the kernel started
        check(
            unsafe { addr_of!(OFFENDER).read() } == Some(task),
            "fault of the offending task",
        );
        let next = scenario() + 1;
        if next == FAULTS {
            println!("PASS");
            platform::exit(0);
        }
        // SAFETY: as in `scenario`; then request a system reset
        unsafe {
            addr_of_mut!(SCENARIO).write_volatile(next);
            (addr_of!(MAGIC_WORD) as *mut u32).write_volatile(MAGIC);
            core::arch::asm!("dsb");
            (0xE000_ED0C as *mut u32).write_volatile(0x05FA_0004);
        }
        loop {
            core::hint::spin_loop();
        }
    }
}
static HANDLER: Handler = Handler;

/// Tells a reset of the test from a power-on.
#[link_section = ".uninit.MAGIC"]
static MAGIC_WORD: core::mem::MaybeUninit<u32> = core::mem::MaybeUninit::uninit();

#[cortex_m_rt::entry]
fn main() -> ! {
    // SAFETY: first thing in main
    unsafe { mpu::init_memory() };
    // SAFETY: plain words, nothing else runs yet
    unsafe {
        if (addr_of!(MAGIC_WORD) as *const u32).read_volatile() != MAGIC {
            addr_of_mut!(SCENARIO).write_volatile(0);
        }
        (addr_of!(MAGIC_WORD) as *mut u32).write_volatile(0);
    }
    println!("scenario {}", scenario());

    GLOBAL.init([
        // code and constants
        Region::new(core::ptr::null(), 4 << 20, Permission::PrivRoUserRo).executable(),
        // RAM: unprivileged code may read it all but write nothing
        Region::new(0x2000_0000 as *const u8, 4 << 20, Permission::PrivRwUserRo),
        // except for the shared window
        Section::SharedData.region(Permission::Full),
    ]);
    let granted = OWNER_REGIONS.init([Region::new(
        addr_of!(PRIVATE).cast(),
        core::mem::size_of::<Private>(),
        Permission::Full,
    )]);

    let kernel = Kernel::take().unwrap();
    kernel.initialize(1000);
    kernel.set_event_overrider(&HANDLER);

    COUNTER.init(0);
    WORKED.init((0, 3));
    OWNER_READY.init((true, false));
    let host = HOST.init(());
    TIMER.init(TimerArgs::new(host, &TIMER_CB));
    host.start_tasks_with(
        kernel,
        Access::User,
        timer::Config::new()
            .tick_stack(&TICK_STACK)
            .handler_stacks([&HANDLER_STACK]),
    );

    kernel
        .add_task(OWNER.spawn(&OWNER_STACK, granted, Access::User, owner))
        .unwrap();
    let offender = OTHER.spawn(&OTHER_STACK, &[], Access::User, other);
    // SAFETY: the kernel is not running yet
    unsafe { addr_of_mut!(OFFENDER).write(Some(offender.id())) };
    kernel.add_task(offender).unwrap();
    kernel.add_task(PLAIN.spawn(Access::User, plain)).unwrap();
    kernel
        .add_task(CHECKER.spawn(Access::Privileged, checker))
        .unwrap();
    kernel.start();
    unreachable!()
}

#[panic_handler]
fn panic(info: &core::panic::PanicInfo) -> ! {
    // semihosting works in privileged mode only: an unprivileged panic faults and is reported as a failed check
    println!("FAIL: {}", info);
    platform::exit(1)
}
