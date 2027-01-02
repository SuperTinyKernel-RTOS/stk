//! Self-test of run-time weights and time slices. Exit code 0 on success.
//!
//! Default build: `pt32_ts` with time slices. For fixed priorities only:
//! `STK_STRATEGY=fp32 cargo run --release --no-default-features`,
//! and likewise `swrr`, where a weight is a share of CPU time.
#![no_std]
#![no_main]

#[path = "../../qemu-mps2/src/semihosting.rs"]
mod platform;

use core::sync::atomic::{AtomicU32, Ordering::Relaxed};
use stk::kernel::Kernel;
use stk::sync::SpinLock;
use stk::task::{Access, Task, TaskId};
use stk::{thread, Static};

#[no_mangle]
#[allow(non_upper_case_globals)]
static mut SystemCoreClock: u32 = platform::CORE_CLOCK;

static CHECKER: Static<Task<512>> = Static::new();
static FIRST: Static<Task<256>> = Static::new();
static SECOND: Static<Task<256>> = Static::new();

static FIRST_RUNS: AtomicU32 = AtomicU32::new(0);
static SECOND_RUNS: AtomicU32 = AtomicU32::new(0);
static IDS: Static<SpinLock<Option<(TaskId, TaskId)>>> = Static::new();

/// A weight which means "priority `p`" for the strategy in use.
fn priority(p: u16) -> i32 {
    #[cfg(preemption_threshold)]
    return stk::task::preemption_weight(p, p);
    #[cfg(not(preemption_threshold))]
    return i32::from(p);
}

fn check(ok: bool, what: &str) {
    if ok {
        println!("ok: {}", what);
    } else {
        println!("FAIL: {}", what);
        platform::exit(1);
    }
}

fn spin(runs: &'static AtomicU32) {
    loop {
        runs.fetch_add(1, Relaxed);
    }
}

/// Lets the spinning tasks run and returns how often each did.
fn measure(ms: u32) -> (u32, u32) {
    FIRST_RUNS.store(0, Relaxed);
    SECOND_RUNS.store(0, Relaxed);
    thread::sleep_ms(ms);
    (FIRST_RUNS.load(Relaxed), SECOND_RUNS.load(Relaxed))
}

#[cfg(not(weighted_share))]
fn priorities(first: TaskId, second: TaskId) {
    #[cfg(not(feature = "timeslice"))]
    let _ = first;

    let me = thread::current();
    check(me.weight() == priority(10), "own weight");
    check(
        me.set_weight(priority(11)) == priority(10),
        "previous weight",
    );
    check(me.weight() == priority(11), "own weight changed");
    #[cfg(preemption_threshold)]
    {
        check(me.preemption() == (11, 11), "priority and threshold");
        me.set_weight(stk::task::preemption_weight(11, 13));
        check(me.preemption() == (11, 13), "raised threshold");
        me.set_weight(priority(11));
    }

    let (a, b) = measure(20);
    check(a > 0 && b == 0, "the higher priority runs");

    check(second.set_weight(priority(3)) == priority(1), "raise");
    let (a, b) = measure(20);
    check(a == 0 && b > 0, "a raised task takes over");

    check(second.set_weight(priority(1)) == priority(3), "lower");
    let (a, b) = measure(20);
    check(a > 0 && b == 0, "and gives way again");

    #[cfg(feature = "timeslice")]
    {
        second.set_weight(priority(2));
        let (a, b) = measure(40);
        check(
            (a == 0) != (b == 0),
            "equal priorities, no slice: no rotation",
        );

        check(first.set_time_slice(6) == 0, "no slice before");
        check(second.set_time_slice(2) == 0, "no slice before");
        let (a, b) = measure(160);
        println!("runs with slices 6 and 2: {} {}", a, b);
        check(b > 0 && a > 2 * b, "time is shared as the slices say");

        check(first.set_time_slice(2) == 6, "previous slice");
        check(second.set_time_slice(6) == 2, "previous slice");
        let (a, b) = measure(160);
        check(a > 0 && b > 2 * a, "new slices take effect");
    }
}

#[cfg(weighted_share)]
fn shares(first: TaskId, second: TaskId) {
    /// Is `a : b` close to `3 : 1`? Debug builds add overhead which skews it.
    fn three_to_one(a: u32, b: u32) -> bool {
        let (a, b) = (u64::from(a), u64::from(b));
        b > 0 && a > 2 * b && a < 5 * b
    }

    let me = thread::current();
    check(me.set_weight(2) == 10, "previous weight");
    check(me.weight() == 2, "own weight changed");

    // the start weights are 2 and 1
    check(first.set_weight(3) == 2, "previous weight");
    let (a, b) = measure(200);
    println!("runs with weights 3 and 1: {} {}", a, b);
    check(three_to_one(a, b), "time is shared as the weights say");

    check(first.set_weight(1) == 3, "previous weight");
    check(second.set_weight(3) == 1, "previous weight");
    let (a, b) = measure(200);
    println!("runs with weights 1 and 3: {} {}", a, b);
    check(three_to_one(b, a), "new weights take effect");
}

fn checker(_: &'static ()) {
    let (first, second) = IDS.get().unwrap().lock().unwrap();

    #[cfg(not(weighted_share))]
    priorities(first, second);
    #[cfg(weighted_share)]
    shares(first, second);

    println!("PASS");
    platform::exit(0);
}

#[cortex_m_rt::entry]
fn main() -> ! {
    platform::init();
    let kernel = Kernel::take().unwrap();
    kernel.initialize(1000);

    let checker_task = CHECKER.spawn_with(Access::Privileged, checker, &());
    let first = FIRST.spawn_with(Access::Privileged, spin, &FIRST_RUNS);
    let second = SECOND.spawn_with(Access::Privileged, spin, &SECOND_RUNS);
    // SAFETY: not added yet
    unsafe {
        checker_task.set_weight(priority(10));
        first.set_weight(priority(2));
        second.set_weight(priority(1));
    }
    IDS.init(Some((first.id(), second.id())));

    for task in [checker_task, first, second] {
        let _ = kernel.add_task(task);
    }
    kernel.start();
    platform::exit(2);
}

#[panic_handler]
fn panic(info: &core::panic::PanicInfo) -> ! {
    println!("PANIC: {}", info);
    platform::exit(3);
}
