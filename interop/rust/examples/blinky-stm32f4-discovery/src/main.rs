//! Blinky: four LED tasks pass a baton to each other with `stk::sync::EventFlags`.
//!
//! Rust port of `build/example/blinky`. A task blocks until its own flag is set, lights its LED exclusively,
//! sleeps until the next point of a shared timeline (250 ms, drift-free) and sets the flag of the next task.
#![no_std]
#![no_main]

mod board;

use board::Led;
use stk::kernel::Kernel;
use stk::sync::{EventFlags, FlagsOptions, Mutex};
use stk::task::{Access, Task};
use stk::{thread, Static, Ticks, WAIT_INFINITE};

/// The core runs from the 16 MHz internal oscillator (HSI), the reset default. STK derives the tick from this.
#[no_mangle]
#[allow(non_upper_case_globals)]
static mut SystemCoreClock: u32 = 16_000_000;

const PERIOD_MS: u32 = 250;

/// Stack of each task. The C++ example has 256 words, which an unoptimized (debug) Rust build overflows.
const STACK_WORDS: usize = 512;

/// What one task needs: its LED, its own flag and the flag of the task which follows.
struct Baton {
    led: Led,
    mine: u32,
    next: u32,
}

const fn flag(led: Led) -> u32 {
    1 << (led as u32 - Led::Green as u32)
}

// clockwise around the board: red, blue, green, orange
static RED: Baton = Baton {
    led: Led::Red,
    mine: flag(Led::Red),
    next: flag(Led::Blue),
};
static BLUE: Baton = Baton {
    led: Led::Blue,
    mine: flag(Led::Blue),
    next: flag(Led::Green),
};
static GREEN: Baton = Baton {
    led: Led::Green,
    mine: flag(Led::Green),
    next: flag(Led::Orange),
};
static ORANGE: Baton = Baton {
    led: Led::Orange,
    mine: flag(Led::Orange),
    next: flag(Led::Red),
};

static FLAGS: Static<EventFlags> = Static::new();
/// Point in time of the next LED switch, in ticks.
static TIMELINE: Static<Mutex<i64>> = Static::new();

static TASK_RED: Static<Task<STACK_WORDS>> = Static::new();
static TASK_BLUE: Static<Task<STACK_WORDS>> = Static::new();
static TASK_GREEN: Static<Task<STACK_WORDS>> = Static::new();
static TASK_ORANGE: Static<Task<STACK_WORDS>> = Static::new();

fn led_task(baton: &'static Baton) {
    let (Some(flags), Some(timeline)) = (FLAGS.get(), TIMELINE.get()) else {
        panic!("initialized by main");
    };
    let period: Ticks = thread::ms_to_ticks(PERIOD_MS);

    loop {
        // block until this task's flag is set, it is cleared on return
        if flags
            .wait_for(baton.mine, FlagsOptions::default(), WAIT_INFINITE)
            .is_err()
        {
            continue;
        }

        board::switch_on_exclusive(baton.led);

        // the guard is dropped at the end of the statement, the lock is not held while sleeping
        let wake_at = {
            let mut t = timeline.lock();
            *t += i64::from(period);
            *t
        };
        thread::sleep_until(wake_at);

        let _ = flags.set(baton.next);
    }
}

#[cortex_m_rt::entry]
fn main() -> ! {
    board::init();

    FLAGS.init(RED.mine); // RED goes first
    TIMELINE.init(0); // the kernel starts counting ticks at 0

    let Some(kernel) = Kernel::take() else {
        panic!("kernel taken twice");
    };
    kernel.initialize(1000); // 1 ms tick

    // privileged: the tasks write to GPIO registers
    for task in [
        TASK_RED.spawn_with(Access::Privileged, led_task, &RED),
        TASK_BLUE.spawn_with(Access::Privileged, led_task, &BLUE),
        TASK_GREEN.spawn_with(Access::Privileged, led_task, &GREEN),
        TASK_ORANGE.spawn_with(Access::Privileged, led_task, &ORANGE),
    ] {
        // a static kernel asserts on failure
        let _ = kernel.add_task(task);
    }

    kernel.start();
    panic!("a static kernel does not return");
}

/// Stops with all four LEDs lit.
#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    // no task may continue after a panic
    stk::thread::critical_section(|| {
        board::init();
        board::all_on();
        loop {}
    })
}
