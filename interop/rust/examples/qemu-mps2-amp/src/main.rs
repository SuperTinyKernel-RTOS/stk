//! Self-test of two kernels on two cores (AMP) on the Arm MPS2-AN521. Exit code 0 on success.
#![no_std]
#![no_main]

#[path = "../../qemu-mps2/src/semihosting.rs"]
#[allow(dead_code)] // the core clock of this board is different
mod platform;

use core::ptr::{addr_of_mut, read_volatile, write_volatile};
use core::sync::atomic::{AtomicU32, Ordering::SeqCst};
use stk::kernel::{AddError, Kernel, CPU_COUNT};
use stk::sync::{Mutex, Queue, SpinLock};
use stk::task::{Access, Task, TaskRef};
use stk::{thread, Static};

#[no_mangle]
#[allow(non_upper_case_globals)]
static mut SystemCoreClock: u32 = 20_000_000;

const MESSAGES: u32 = 100;
const INCREMENTS: u32 = 2000;

static CHECKER: Static<Task<768>> = Static::new(); // core 0
static ECHO: Static<Task<512>> = Static::new(); // core 1
static COUNTER0: Static<Task<256>> = Static::new(); // core 0
static COUNTER1: Static<Task<256>> = Static::new(); // core 1

static REQUESTS: Static<Queue<u32, 2>> = Static::new();
static REPLIES: Static<Queue<u32, 2>> = Static::new();
static COUNTER: Static<Mutex<u32>> = Static::new();

/// What core 0 hands over: its kernel handle and one of its tasks.
static CORE0: Static<SpinLock<Option<(Kernel, TaskRef)>>> = Static::new();
static COUNTED: AtomicU32 = AtomicU32::new(0);
static CORE1_ERRORS: AtomicU32 = AtomicU32::new(0);

fn check(ok: bool, what: &str) {
    if ok {
        println!("ok: {}", what);
    } else {
        println!("FAIL: {}", what);
        platform::exit(1);
    }
}

/// Both cores contend for one mutex. The waits are endless, see the README about timeouts across cores.
fn count(_: &'static ()) {
    let counter = COUNTER.get().unwrap();
    for _ in 0..INCREMENTS {
        *counter.lock() += 1;
    }
    COUNTED.fetch_add(1, SeqCst);
    loop {
        thread::sleep_ms(1000);
    }
}

/// Runs on core 1: answers every request of core 0.
fn echo(_: &'static ()) {
    if thread::cpu_id() != 1 {
        CORE1_ERRORS.fetch_add(1, SeqCst);
    }
    let requests = REQUESTS.get().unwrap();
    let replies = REPLIES.get().unwrap();
    loop {
        let value = requests.recv().unwrap();
        replies.send(value * 2 + thread::cpu_id() as u32).unwrap();
    }
}

/// Runs on core 0.
fn checker(_: &'static ()) {
    check(thread::cpu_id() == 0, "core id");

    let requests = REQUESTS.get().unwrap();
    let replies = REPLIES.get().unwrap();
    let mut good = true;
    for i in 0..MESSAGES {
        requests.send(i).unwrap();
        good &= replies.recv() == Ok(i * 2 + 1);
    }
    check(good, "messages go to core 1 and back");
    check(CORE1_ERRORS.load(SeqCst) == 0, "core id of core 1");

    while COUNTED.load(SeqCst) < 2 {
        thread::sleep_ms(1);
    }
    check(
        *COUNTER.get().unwrap().lock() == 2 * INCREMENTS,
        "mutex excludes across cores",
    );

    // a handle of this core's own kernel
    let (kernel, _) = CORE0.get().unwrap().lock().unwrap();
    let own = kernel.tasks::<4>();
    check(own.len() == 2, "a kernel lists its own tasks");

    println!("PASS");
    platform::exit(0);
}

/// Entry of core 1, on its own main stack.
unsafe extern "C" fn core1_main() -> ! {
    let kernel = Kernel::take().unwrap();
    kernel.initialize(1000);

    // the task which core 0 has added can not be added here
    let (other, foreign) = CORE0.get().unwrap().lock().unwrap();
    check(
        kernel.add_task(foreign) == Err(AddError::Duplicate),
        "a task stays on its core",
    );
    // a handle which came from core 0 stands for the kernel of the core which uses it
    check(
        other.state() == kernel.state() && other.tasks::<4>().is_empty(),
        "kernel handle is per core",
    );

    kernel
        .add_task(ECHO.spawn(Access::Privileged, echo))
        .unwrap();
    kernel
        .add_task(COUNTER1.spawn(Access::Privileged, count))
        .unwrap();
    kernel.start();
    unreachable!("a static kernel does not return");
}

/// Releases core 1 from reset with its own vector table: the one of core 0 with another stack and entry.
fn start_core1() {
    const VECTORS: usize = 16;
    const VTOR: *const u32 = 0xE000_ED08 as *const u32;
    // SSE-200 system control block, secure alias
    const INITSVTOR1: *mut u32 = 0x5002_1114 as *mut u32;
    const CPUWAIT: *mut u32 = 0x5002_1118 as *mut u32;

    #[repr(C, align(128))]
    struct Vectors([u32; VECTORS]);
    #[repr(C, align(8))]
    struct MainStack([u32; 1024]);
    static mut TABLE: Vectors = Vectors([0; VECTORS]);
    static mut STACK: MainStack = MainStack([0; 1024]);

    // SAFETY: core 1 is held in reset while its table and stack are prepared
    unsafe {
        let source = read_volatile(VTOR) as *const u32;
        let table = addr_of_mut!(TABLE).cast::<u32>();
        for i in 0..VECTORS {
            table.add(i).write_volatile(source.add(i).read_volatile());
        }
        let top = addr_of_mut!(STACK).cast::<u32>().add(1024);
        table.write_volatile(top as u32);
        table
            .add(1)
            .write_volatile(core1_main as unsafe extern "C" fn() -> ! as usize as u32);
        core::arch::asm!("dsb");
        write_volatile(INITSVTOR1, table as u32);
        write_volatile(CPUWAIT, read_volatile(CPUWAIT) & !2);
    }
}

#[cortex_m_rt::entry]
fn main() -> ! {
    platform::init();
    check(CPU_COUNT == 2, "two cores");

    // shared objects first, then the second core
    REQUESTS.init(());
    REPLIES.init(());
    COUNTER.init(0);

    let kernel = Kernel::take().unwrap();
    check(Kernel::take().is_none(), "one kernel per core");
    kernel.initialize(1000);

    let check_task = CHECKER.spawn(Access::Privileged, checker);
    kernel.add_task(check_task).unwrap();
    kernel
        .add_task(COUNTER0.spawn(Access::Privileged, count))
        .unwrap();
    CORE0.init(Some((kernel, check_task)));

    start_core1();
    kernel.start();
    unreachable!("a static kernel does not return");
}

#[panic_handler]
fn panic(info: &core::panic::PanicInfo) -> ! {
    println!("PANIC: {}", info);
    platform::exit(2);
}
