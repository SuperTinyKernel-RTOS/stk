//! Self-test of tickless operation with an application-owned tick timer, on QEMU `mps2-an385`.
//!
//! SysTick is the one-shot alarm, CMSDK timer 1 the free-running clock, CMSDK timer 0 an unrelated event source.
#![no_std]
#![no_main]

mod semihosting;

use core::ptr::{read_volatile, write_volatile};
use core::sync::atomic::{AtomicU32, Ordering::SeqCst};
use stk::kernel::{Kernel, State};
use stk::sync::Semaphore;
use stk::task::{Access, Task};
use stk::tick::{self, TickError};
use stk::{thread, Static, Ticks};

const CPU_HZ: u32 = 25_000_000;
const COUNTS_PER_TICK: u32 = CPU_HZ / 1000; // 1 ms
/// Keeps the alarm within the 24 bits of SysTick; calling earlier than requested is allowed.
const MAX_SLEEP_TICKS: Ticks = 500;

#[no_mangle]
#[allow(non_upper_case_globals)]
static mut SystemCoreClock: u32 = CPU_HZ;

const SYST_CSR: *mut u32 = 0xE000_E010 as *mut u32;
const SYST_RVR: *mut u32 = 0xE000_E014 as *mut u32;
const SYST_CVR: *mut u32 = 0xE000_E018 as *mut u32;
const ICSR: *mut u32 = 0xE000_ED04 as *mut u32;
const SYSTICK_PRIORITY: *mut u8 = 0xE000_ED23 as *mut u8;
const NVIC_ISER0: *mut u32 = 0xE000_E100 as *mut u32;
/// Exactly the priority STK gives to PendSV: the lowest one of `__NVIC_PRIO_BITS` (3, see device.h).
const PENDSV_PRIORITY: u8 = 0xE0;
const TIMER0: usize = 0x4000_0000;
const TIMER1: usize = 0x4000_1000;
const TIMER0_IRQ: u32 = 8;

/// Counter value at the last tick boundary given to the kernel.
static LAST: AtomicU32 = AtomicU32::new(0);
static ALARMS: AtomicU32 = AtomicU32::new(0);
static SUSPENDED_ALARMS: AtomicU32 = AtomicU32::new(0);
/// What timer 0 does: 0 = signal the semaphore, otherwise resume and credit this many ticks.
static RESUME_TICKS: AtomicU32 = AtomicU32::new(0);
static EVENT: Static<Semaphore> = Static::new();
static CHECKER: Static<Task<1024>> = Static::new();

fn now() -> u32 {
    // SAFETY: CMSDK timer 1 VALUE, counts down
    u32::MAX - unsafe { read_volatile((TIMER1 + 4) as *const u32) }
}

/// Fires SysTick `counts` clock cycles from now.
fn set_alarm(counts: u32) {
    // SAFETY: SysTick is owned by the application with `external-tick`
    unsafe {
        write_volatile(SYST_CSR, 0);
        write_volatile(SYST_RVR, counts.clamp(2, 0x00FF_FFFF) - 1);
        write_volatile(SYST_CVR, 0);
        write_volatile(SYST_CSR, 0b111); // core clock, interrupt, enable
    }
}

fn stop_alarm() {
    // SAFETY: as above
    unsafe { write_volatile(SYST_CSR, 0) };
}

fn one_shot_event(ticks: u32) {
    // SAFETY: CMSDK timer 0
    unsafe {
        write_volatile(TIMER0 as *mut u32, 0);
        write_volatile((TIMER0 + 8) as *mut u32, 0);
        write_volatile((TIMER0 + 4) as *mut u32, ticks * COUNTS_PER_TICK);
        write_volatile(TIMER0 as *mut u32, 0b1001); // interrupt, enable
    }
}

/// The tick interrupt.
#[cortex_m_rt::exception]
fn SysTick() {
    stop_alarm();
    ALARMS.fetch_add(1, SeqCst);

    let elapsed = now().wrapping_sub(LAST.load(SeqCst)) / COUNTS_PER_TICK;
    // the remainder stays: no drift
    let last = LAST.load(SeqCst).wrapping_add(elapsed * COUNTS_PER_TICK);

    // SAFETY: the only caller, at the lowest priority (set in main)
    match unsafe { tick::process_elapsed(elapsed) } {
        Ok(next) => {
            LAST.store(last, SeqCst);
            let at = last.wrapping_add(next.min(MAX_SLEEP_TICKS) * COUNTS_PER_TICK);
            // `at` may be in the past already, then the alarm fires at once
            let wait = at.wrapping_sub(now()) as i32;
            set_alarm(wait.max(2) as u32);
        }
        Err(TickError::NotRunning) => set_alarm(COUNTS_PER_TICK),
        Err(TickError::Suspended) => {
            SUSPENDED_ALARMS.fetch_add(1, SeqCst);
        }
    }
}

unsafe extern "C" fn timer0_handler() {
    // SAFETY: stop timer 0 and clear its interrupt
    unsafe {
        write_volatile(TIMER0 as *mut u32, 0);
        write_volatile((TIMER0 + 0xC) as *mut u32, 1);
    }
    if !thread::is_in_isr() || !thread::is_privileged() {
        check(false, "context of an interrupt handler");
    }

    let slept = RESUME_TICKS.swap_to_zero();
    if slept != 0 {
        // all ticks since the last one which was delivered
        let ticks = now().wrapping_sub(LAST.load(SeqCst)) / COUNTS_PER_TICK;
        LAST.store(
            LAST.load(SeqCst).wrapping_add(ticks * COUNTS_PER_TICK),
            SeqCst,
        );
        check(tick::resume(ticks), "resume from an interrupt");
        set_alarm(COUNTS_PER_TICK);
    } else {
        EVENT.get().unwrap().release();
        // the armed alarm may be far away: run the tick interrupt now
        // SAFETY: PENDSTSET
        unsafe { write_volatile(ICSR, 1 << 26) };
    }
}

/// `swap` is not available on every Cortex-M; this is only used in one interrupt.
trait SwapToZero {
    fn swap_to_zero(&self) -> u32;
}
impl SwapToZero for AtomicU32 {
    fn swap_to_zero(&self) -> u32 {
        let v = self.load(SeqCst);
        self.store(0, SeqCst);
        v
    }
}

unsafe extern "C" fn unused_handler() {
    check(false, "unexpected interrupt");
}

#[link_section = ".vector_table.interrupts"]
#[no_mangle]
static __INTERRUPTS: [unsafe extern "C" fn(); 32] = {
    let mut table = [unused_handler as unsafe extern "C" fn(); 32];
    table[TIMER0_IRQ as usize] = timer0_handler;
    table
};

fn check(ok: bool, what: &str) {
    if ok {
        println!("ok: {}", what);
    } else {
        println!("FAIL: {}", what);
        semihosting::exit(1);
    }
}

fn checker(kernel: &'static Kernel) {
    // kernel time advances when a tick is delivered: start on a fresh one
    thread::sleep(1);
    // sleeping: the kernel asks for one alarm instead of 100
    let (ticks, clock, alarms) = (thread::ticks(), now(), ALARMS.load(SeqCst));
    thread::sleep(100);
    let passed = thread::ticks() - ticks;
    let real = now().wrapping_sub(clock) / COUNTS_PER_TICK;
    let used = ALARMS.load(SeqCst) - alarms;
    println!("sleep: {} ticks, {} ms, {} alarms", passed, real, used);
    check((100..=102).contains(&passed), "kernel time");
    check((99..=103).contains(&real), "real time");
    check(used <= 4, "tickless");

    // another interrupt wakes a task long before the armed alarm
    let ticks = thread::ticks();
    one_shot_event(30);
    check(
        EVENT.get().unwrap().acquire_for(400).is_ok(),
        "woken by an event",
    );
    let passed = thread::ticks() - ticks;
    println!("event after {} ticks", passed);
    check((30..=33).contains(&passed), "woken in time");

    // the scheduler lock is not a suspension
    check(
        thread::with_scheduler_locked(|| kernel.state()) == Some(State::Locked),
        "locked state",
    );

    // suspension: this task is switched out until timer 0 resumes
    let (ticks, clock) = (thread::ticks(), now());
    RESUME_TICKS.store(1, SeqCst);
    one_shot_event(50);
    // SAFETY: privileged task, no locks held, nothing blocks until the resume
    let available = unsafe { tick::suspend() };
    check(available.is_some(), "suspend");
    let real = now().wrapping_sub(clock) / COUNTS_PER_TICK;
    thread::sleep(2);
    let passed = thread::ticks() - ticks;
    println!("suspended: {} ms, kernel time {} ticks", real, passed);
    check((49..=53).contains(&real), "resumed by the interrupt");
    check((50..=56).contains(&passed), "suspended time is credited");
    check(!tick::resume(0), "resume without suspend is refused");
    check(kernel.state() == State::Running, "running again");

    println!(
        "alarms {}, while suspended {}",
        ALARMS.load(SeqCst),
        SUSPENDED_ALARMS.load(SeqCst)
    );
    println!("PASS");
    semihosting::exit(0);
}

#[cortex_m_rt::entry]
fn main() -> ! {
    static mut KERNEL: Option<Kernel> = None;

    EVENT.init((0, 1));
    let kernel = Kernel::take().unwrap();
    kernel.initialize(1000);
    let shared: &'static Kernel = KERNEL.insert(kernel);
    let _ = kernel.add_task(CHECKER.spawn_with(Access::Privileged, checker, shared));

    // SAFETY: interrupts and timers are not in use yet
    unsafe {
        write_volatile((TIMER1 + 8) as *mut u32, u32::MAX);
        write_volatile((TIMER1 + 4) as *mut u32, u32::MAX);
        write_volatile(TIMER1 as *mut u32, 1);
        write_volatile(SYSTICK_PRIORITY, PENDSV_PRIORITY);
        write_volatile(NVIC_ISER0, 1 << TIMER0_IRQ);
    }
    LAST.store(now(), SeqCst);
    set_alarm(COUNTS_PER_TICK);

    kernel.start();
    semihosting::exit(2);
}

#[panic_handler]
fn panic(info: &core::panic::PanicInfo) -> ! {
    println!("PANIC: {}", info);
    semihosting::exit(3);
}
