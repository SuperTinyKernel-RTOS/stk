//! Hard real-time scheduling: periodic tasks, schedulability analysis and a missed deadline.
//!
//! `STK_STRATEGY` selects `rm` (default), `dm`, `edf` or `rr`.
#![no_std]
#![no_main]

#[path = "../../qemu-mps2/src/semihosting.rs"]
mod platform;

use core::sync::atomic::{AtomicBool, AtomicU32, Ordering::SeqCst};
use stk::kernel::{EventOverrider, Kernel};
use stk::task::{Access, Task};
use stk::{thread, Static, Ticks};

#[no_mangle]
#[allow(non_upper_case_globals)]
static mut SystemCoreClock: u32 = platform::CORE_CLOCK;

// period, deadline, start delay
const FAST: (Ticks, Ticks, Ticks) = (100, 20, 0);
const SLOW: (Ticks, Ticks, Ticks) = (200, 40, 10);
const CHECKER: (Ticks, Ticks, Ticks) = (500, 100, 0);

static FAST_TASK: Static<Task<512>> = Static::new();
static SLOW_TASK: Static<Task<512>> = Static::new();
static CHECKER_TASK: Static<Task<512>> = Static::new();

static FAST_JOBS: AtomicU32 = AtomicU32::new(0);
static SLOW_JOBS: AtomicU32 = AtomicU32::new(0);
static OVERRUN: AtomicBool = AtomicBool::new(false);
static MISSED_AFTER: AtomicU32 = AtomicU32::new(0);

fn check(ok: bool, what: &str) {
    if !ok {
        println!("FAIL: {}", what);
        platform::exit(1);
    }
    println!("ok: {}", what);
}

fn fast(_: &'static ()) {
    loop {
        FAST_JOBS.fetch_add(1, SeqCst);
        thread::yield_now(); // job done
    }
}

fn slow(_: &'static ()) {
    loop {
        SLOW_JOBS.fetch_add(1, SeqCst);
        if OVERRUN.load(SeqCst) {
            let start = thread::ticks();
            while thread::ticks() - start < 3 * i64::from(SLOW.1) {}
        }
        thread::yield_now();
    }
}

fn checker(_: &'static ()) {
    check(!thread::sleep(1), "a hard real-time task cannot sleep");
    thread::yield_now();

    // one period of the checker later
    let (fast, slow) = (FAST_JOBS.load(SeqCst), SLOW_JOBS.load(SeqCst));
    check((4..=7).contains(&fast), "fast task runs at its period");
    check((2..=4).contains(&slow), "slow task runs at its period");
    check(MISSED_AFTER.load(SeqCst) == 0, "no deadline missed so far");

    // the fault handlers end the test
    OVERRUN.store(true, SeqCst);
    loop {
        thread::yield_now();
    }
}

fn on_slow_missed(active: Ticks) {
    MISSED_AFTER.store(active, SeqCst);
}

struct Fault;

impl EventOverrider for Fault {
    fn on_hard_fault(&self) -> bool {
        check(
            MISSED_AFTER.load(SeqCst) > SLOW.1,
            "the task's handler saw the missed deadline",
        );
        println!("PASS");
        platform::exit(0)
    }
}

static FAULT: Fault = Fault;

#[panic_handler]
fn panic(info: &core::panic::PanicInfo) -> ! {
    println!("panic: {}", info.message());
    platform::exit(2)
}

#[cortex_m_rt::entry]
fn main() -> ! {
    platform::init();
    let kernel = Kernel::take().unwrap();
    kernel.initialize(1000);

    // added out of priority order
    let tasks = [
        (CHECKER_TASK.spawn(Access::Privileged, checker), CHECKER),
        (SLOW_TASK.spawn(Access::Privileged, slow), SLOW),
        (FAST_TASK.spawn(Access::Privileged, fast), FAST),
    ];
    kernel.set_deadline_handler(tasks[1].0, on_slow_missed);
    for (task, (period, deadline, delay)) in tasks {
        kernel.add_task_hrt(task, period, deadline, delay).unwrap();
    }
    kernel.set_event_overrider(&FAULT);

    #[cfg(monotonic)]
    {
        let analysis = kernel.schedulability::<4>();
        check(analysis.is_schedulable(), "task set is schedulable");
        check(analysis.len() == 3, "all tasks analysed");
        check(
            analysis[0].id() == tasks[2].0.id() && analysis[2].id() == tasks[0].0.id(),
            "highest priority first",
        );
        let wcrt = [analysis[0].wcrt, analysis[1].wcrt, analysis[2].wcrt];
        check(wcrt == [20, 60, 180], "worst-case response times");
        check(analysis[2].total_cpu_load == 60, "CPU load");
        check(kernel.schedulability::<1>().len() == 1, "short result list");
    }

    kernel.start();
    platform::exit(3)
}
