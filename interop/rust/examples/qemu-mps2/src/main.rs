//! Self-test of the STK Rust interface. Exit code 0 on success.
//! Shared with `../selftest-stm32f4-discovery`, which builds it with `--cfg discovery`.
#![no_std]
#![no_main]

mod extra;
#[cfg_attr(not(discovery), path = "semihosting.rs")]
#[cfg_attr(discovery, path = "../../selftest-stm32f4-discovery/src/platform.rs")]
mod platform;
mod timers;

use core::sync::atomic::{AtomicU32, Ordering::SeqCst};
use stk::kernel::{AddError, EventOverrider, Kernel, Resume, Suspend, TaskState};
use stk::pool::Pool;
use stk::sync::{
    Condvar, Event, EventFlags, FlagsOptions, Mutex, Queue, RwLock, Semaphore, SpinLock,
    SyncContext,
};
use stk::task::{Access, Task, TaskRef};
use stk::thread::HiResClock;
use stk::time::Stopwatch;
use stk::timer::{Callback, Timer, TimerArgs, TimerHost};
use stk::{thread, Static, WaitError, WAIT_INFINITE};

#[no_mangle]
#[allow(non_upper_case_globals)]
static mut SystemCoreClock: u32 = platform::CORE_CLOCK;

const ROUNDS: u32 = 50;

static COUNTER: Static<Mutex<u32>> = Static::new();
static QUEUE: Static<Queue<u32, 4>> = Static::new();
static SMALL: Static<Queue<u32, 2>> = Static::new();
static OWNED: Static<Queue<Tracked, 2>> = Static::new();
static DROPS: AtomicU32 = AtomicU32::new(0);
static RESET_TIMER: Static<Timer> = Static::new();
static RESET_CB: Callback<Static<Queue<u32, 2>>> = Callback {
    func: reset_queue,
    param: &SMALL,
};
static DONE: Static<Semaphore> = Static::new();
static START: Static<Event> = Static::new();
static FLAGS: Static<EventFlags> = Static::new();
static MEETING: Static<EventFlags> = Static::new();
static GROUP: Static<SyncContext> = Static::new();
static SOLO: Static<SyncContext> = Static::new();
static READY: Static<Mutex<bool>> = Static::new();
static READY_CV: Static<Condvar> = Static::new();
static TABLE: Static<RwLock<[u32; 4]>> = Static::new();
static SPIN: Static<SpinLock<u32>> = Static::new();
static POOL: Static<Pool<[u32; 3], 2>> = Static::new();
static NEVER: Static<Semaphore> = Static::new();
static HOST: Static<TimerHost> = Static::new();
static TIMER: Static<Timer> = Static::new();
static TIMER_HITS: AtomicU32 = AtomicU32::new(0);
static TIMER_CB: Callback<AtomicU32> = Callback {
    func: on_timer,
    param: &TIMER_HITS,
};
static SUM: AtomicU32 = AtomicU32::new(0);
static MET: AtomicU32 = AtomicU32::new(0);
static CANCELED: AtomicU32 = AtomicU32::new(0);
static EXITS: AtomicU32 = AtomicU32::new(0);

static PRODUCER: Static<Task<256>> = Static::new();
static CONSUMER: Static<Task<256>> = Static::new();
static WORKER: Static<Task<256>> = Static::new();
static VICTIM: Static<Task<256>> = Static::new();
static PEER: Static<Task<256>> = Static::new();
static CHECKER: Static<Task<1024>> = Static::new();

struct Ctx {
    kernel: Kernel,
    victim: TaskRef,
}
static CTX: Static<Holder> = Static::new();

/// Counts the calls of the idle context and leaves the sleeping to STK.
struct IdleCounter(AtomicU32);
impl EventOverrider for IdleCounter {
    fn on_sleep(&self, _ticks: u32) -> bool {
        self.0.fetch_add(1, SeqCst);
        false
    }
}
static IDLE: IdleCounter = IdleCounter(AtomicU32::new(0));

struct Holder(Ctx);
// SAFETY: constructs the only field
unsafe impl stk::Construct for Holder {
    type Args = Ctx;
    unsafe fn construct(slot: *mut Self, args: Ctx) {
        // SAFETY: `slot` is valid for writes
        unsafe { slot.write(Holder(args)) }
    }
}

fn on_timer(hits: &'static AtomicU32) {
    hits.fetch_add(1, SeqCst);
}

fn on_exit(exits: &'static AtomicU32) {
    exits.fetch_add(1, SeqCst);
}

/// The victim has returned once. Runs it again and removes it while it is blocked.
#[inline(never)]
fn check_exit_handler(kernel: Kernel, victim: TaskRef) {
    check(EXITS.load(SeqCst) == 1, "exit handler after return");
    check(kernel.add_task(victim).is_ok(), "exited task added again");
    thread::sleep(3);
    check(EXITS.load(SeqCst) == 1, "no exit while blocked");
    // SAFETY: the victim has no locals to drop
    unsafe { kernel.schedule_task_removal(victim) };
    thread::sleep(3);
    check(EXITS.load(SeqCst) == 2, "exit handler after removal");
}

struct Tracked(#[allow(dead_code)] u8);
impl Drop for Tracked {
    fn drop(&mut self) {
        DROPS.fetch_add(1, SeqCst);
    }
}

fn reset_queue(queue: &'static Static<Queue<u32, 2>>) {
    queue.get().unwrap().reset();
}

#[inline(never)]
fn check_queue(host: &'static TimerHost) {
    let q = SMALL.init(());
    check(q.capacity() == 2 && q.free_space() == 2, "empty queue space");
    check(
        q.peek_for(stk::NO_WAIT).is_err() && q.peek_for(2) == Err(WaitError::Timeout),
        "peek of empty queue",
    );
    q.send(1).unwrap();
    q.send_front(2).unwrap();
    check(q.free_space() == 0 && q.len() == 2, "full queue space");
    check(
        matches!(q.send_front_for(3, 2), Err((3, WaitError::Timeout))),
        "send_front to full queue",
    );
    check(q.peek() == Ok(2) && q.len() == 2, "peek keeps the value");
    check(q.recv() == Ok(2) && q.recv() == Ok(1), "front is received first");
    q.send(1).unwrap();
    q.send(2).unwrap();
    q.reset();
    check(q.is_empty() && q.free_space() == 2, "reset");

    q.send(1).unwrap();
    q.send(2).unwrap();
    let timer = RESET_TIMER.init(TimerArgs::new(host, &RESET_CB));
    timer.start(3, 0).unwrap();
    check(q.send_for(3, 100).is_ok(), "reset releases a blocked sender");
    check(q.recv() == Ok(3) && q.is_empty(), "only the new value is left");

    let owned = OWNED.init(());
    check(owned.send(Tracked(1)).is_ok() && owned.send_front(Tracked(2)).is_ok(), "owned values queued");
    owned.reset();
    check(DROPS.load(SeqCst) == 2 && owned.is_empty(), "reset drops owned values");
}

fn bump() {
    for _ in 0..ROUNDS {
        let mut c = COUNTER.get().unwrap().lock();
        let seen = *c;
        thread::yield_now(); // others must block on the mutex meanwhile
        *c = seen + 1;
    }
}

/// Producer (bit 0), consumer (bit 1) and checker (bit 2) meet twice.
fn meet(bit: u32) {
    let (flags, group) = (MEETING.get().unwrap(), GROUP.get().unwrap());
    for _ in 0..2 {
        let all = flags.sync(group, bit, 0b111, WAIT_INFINITE);
        if all == Ok(0b111) {
            MET.fetch_add(1, SeqCst);
        }
    }
}

fn producer(_: &'static ()) {
    START.get().unwrap().wait().unwrap();
    for i in 1..=ROUNDS {
        QUEUE.get().unwrap().send(i).unwrap();
    }
    bump();
    FLAGS.get().unwrap().set(0b001).unwrap();
    DONE.get().unwrap().release();
    meet(0b001);
}

fn consumer(_: &'static ()) {
    START.get().unwrap().wait().unwrap();
    for _ in 0..ROUNDS {
        SUM.fetch_add(QUEUE.get().unwrap().recv().unwrap(), SeqCst);
    }
    bump();
    FLAGS.get().unwrap().set(0b010).unwrap();
    DONE.get().unwrap().release();
    meet(0b010);
}

fn worker(_: &'static ()) {
    START.get().unwrap().wait().unwrap();
    bump();
    *SPIN.get().unwrap().lock() += 1;
    TABLE.get().unwrap().write()[2] = 7;
    *READY.get().unwrap().lock() = true;
    READY_CV.get().unwrap().notify_all();
    FLAGS.get().unwrap().set(0b100).unwrap();
    DONE.get().unwrap().release();
}

/// Blocks forever unless its wait is cancelled.
fn victim(_: &'static ()) {
    if NEVER.get().unwrap().acquire() == Err(WaitError::Canceled) {
        CANCELED.fetch_add(1, SeqCst);
    }
}

pub(crate) fn check(ok: bool, what: &str) {
    if !ok {
        println!("FAIL: {}", what);
        platform::exit(1);
    }
    println!("ok: {}", what);
}

/// Task enumeration. The kernel also holds the tasks of the timer host.
/// Not inlined: the lists would stay in the caller's stack frame.
#[inline(never)]
fn check_listed(kernel: Kernel, victim: TaskRef) {
    let tasks = kernel.tasks::<8>();
    let me = tasks.iter().find(|t| t.id() == thread::current());
    check(
        matches!(me, Some(t) if t.name() == Some(c"checker")
            && t.is_privileged() && t.stack_words() == 1024 && t.stack_space() < 1024),
        "this task is listed",
    );
    let found = tasks.iter().find(|t| t.id() == victim.id());
    check(
        matches!(found, Some(t) if t.name().is_none()
            && matches!(t.state(), Some((TaskState::Waiting, _)))),
        "victim is listed",
    );
    check(
        tasks.iter().any(|t| !t.is_privileged()),
        "the user task is listed",
    );
    check(tasks.len() > 6, "timer host tasks are listed");
    check(kernel.tasks::<1>().len() == 1, "short list");
}

#[inline(never)]
fn check_exited(kernel: Kernel, victim: TaskRef) {
    check(
        kernel.tasks::<8>().iter().all(|t| t.id() != victim.id()),
        "an exited task is not listed",
    );
    // its slot is free now, tasks behind it must still be found by a short list
    let all = kernel.tasks::<8>().len();
    check(
        kernel.tasks::<8>().len() == all && kernel.tasks::<5>().len() == 5,
        "free slots are skipped",
    );
}

#[inline(never)]
fn check_try_lock() {
    let table = TABLE.get().unwrap();
    {
        let _reader = table.try_read();
        check(
            _reader.is_some() && table.try_read().is_some(),
            "try_read shares",
        );
        check(table.try_write().is_none(), "try_write with a reader");
    }
    {
        let writer = table.try_write();
        check(writer.is_some(), "try_write");
        check(
            table.try_read().is_none() && table.try_write().is_none(),
            "try lock with a writer",
        );
    }
    check(table.try_read().is_some(), "released");
}

#[inline(never)]
fn check_sync_alone() {
    // an own group: tasks released above may still have to read the result from theirs
    let (flags, group) = (MEETING.get().unwrap(), SOLO.get().unwrap());
    check(flags.get() == 0, "rendezvous clears its flags");
    check(
        flags.sync(group, 0b1000, 0b1000, stk::NO_WAIT) == Ok(0b1000) && flags.get() == 0,
        "rendezvous of one",
    );
    check(
        flags.sync(group, 0b001, 0b011, 3) == Err(WaitError::Timeout),
        "rendezvous timeout",
    );
    check(flags.get() == 0b001, "arrival flag stays set");
    check(
        flags.sync(group, 0, 0, 0) == Err(WaitError::Failed),
        "nothing to wait for",
    );
    flags.clear(0b001).unwrap();
}

#[inline(never)]
fn check_timing() {
    let (ms, ticks) = (thread::time_now_ms(), thread::ticks());
    thread::delay_ms(5);
    let (ms, ticks) = (thread::time_now_ms() - ms, thread::ticks() - ticks);
    check(ms >= 4 && ticks >= 4, "delay_ms");
    let expected = ticks * i64::from(thread::tick_resolution_us()) / 1000;
    check((ms - expected).abs() <= 1, "time in milliseconds");

    let mut watch = Stopwatch::new();
    let mut counter = u64::MAX - 1;
    check(watch.update(|| counter) == 0, "first update starts");
    counter = counter.wrapping_add(5);
    check(watch.update(|| counter) == 5, "counter wraps around");

    let mut clock = HiResClock::new();
    watch.start(|| clock.cycles());
    thread::delay_ms(2);
    // QEMU does not model the cycle counter of Cortex-M, so the value is not checked
    println!("HiResClock: {} cycles", watch.update(|| clock.cycles()));
}

fn checker(ctx: &'static Holder) {
    let Ctx { kernel, victim } = ctx.0;

    check_timing();

    check(
        !thread::is_in_isr() && thread::is_privileged(),
        "context of a privileged task",
    );

    // timeouts and time
    let before = thread::ticks();
    check(
        NEVER.get().unwrap().acquire_for(5) == Err(WaitError::Timeout),
        "semaphore timeout",
    );
    check(thread::ticks() - before >= 5, "ticks advance");
    check(thread::sleep_ms(3), "sleep");
    check(IDLE.0.load(SeqCst) > 0, "on_sleep is called when idle");

    // recursion must not give a second &mut
    {
        let m = COUNTER.get().unwrap();
        let guard = m.lock();
        check(
            matches!(m.try_lock_for(1), Err(WaitError::Recursive)),
            "recursive lock rejected",
        );
        drop(guard);
        check(m.try_lock().is_some(), "unlocked again");
    }

    // task control
    check(
        matches!(kernel.task_state(victim), Some((TaskState::Waiting, _))),
        "victim is waiting",
    );
    check(
        kernel.suspend_task(victim) == Suspend::Deferred,
        "suspend deferred",
    );
    check(
        kernel.resume_task(victim) == Resume::Lifted,
        "suspend lifted",
    );
    check(
        kernel.add_task(victim) == Err(AddError::Duplicate),
        "duplicate rejected",
    );
    check_listed(kernel, victim);

    kernel.cancel_task_wait(victim);
    thread::sleep(3);
    check(CANCELED.load(SeqCst) == 1, "wait cancelled");
    check(
        matches!(kernel.task_state(victim), Some((TaskState::Removed, _))),
        "victim exited",
    );
    check_exited(kernel, victim);
    check_exit_handler(kernel, victim);

    // pool
    {
        let pool = POOL.get().unwrap();
        let a = pool.try_alloc([1; 3]).ok().unwrap();
        let b = pool.try_alloc([2; 3]).ok().unwrap();
        check(
            pool.try_alloc([3; 3]).is_err() && pool.available() == 0,
            "pool exhausted",
        );
        check(
            pool.used() == 2 && pool.peak_used() == 2 && pool.alloc_failures() == 1,
            "pool statistics when full",
        );
        check(a[2] == 1 && b[0] == 2, "pool blocks are distinct");
        drop((a, b));
        check(pool.available() == pool.capacity(), "pool refilled");
        check(
            pool.used() == 0 && pool.peak_used() == 2 && pool.alloc_failures() == 1,
            "pool statistics are kept",
        );
    }

    // go
    START.get().unwrap().set();
    let cv = READY_CV.get().unwrap();
    let mut ready = READY.get().unwrap().lock();
    while !*ready {
        ready = cv.wait(ready);
    }
    drop(ready);
    check(true, "condition variable");

    let all = FlagsOptions {
        all: true,
        keep: false,
    };
    check(
        FLAGS.get().unwrap().wait_for(0b111, all, 2000) == Ok(0b111),
        "event flags",
    );
    for _ in 0..3 {
        DONE.get().unwrap().acquire().unwrap();
    }
    check(
        SUM.load(SeqCst) == ROUNDS * (ROUNDS + 1) / 2,
        "queue transfers every value",
    );
    check(
        *COUNTER.get().unwrap().lock() == 3 * ROUNDS,
        "mutex excludes",
    );
    {
        let spin = SPIN.get().unwrap();
        let held = spin.lock();
        check(*held == 1 && spin.try_lock().is_none(), "spin lock");
    }
    check(TABLE.get().unwrap().read()[2] == 7, "rwlock");
    check_try_lock();
    thread::sleep(3); // producer and consumer wait in the rendezvous
    meet(0b100);
    thread::sleep(3);
    check(MET.load(SeqCst) == 6, "rendezvous");
    check_sync_alone();
    check(
        thread::critical_section(|| 41) + 1 == 42,
        "critical section",
    );
    check(
        thread::with_scheduler_locked(|| thread::ticks()).is_some(),
        "scheduler lock",
    );

    let timer = TIMER.get().unwrap();
    timer.start(2, 2).unwrap();
    thread::sleep(11);
    timer.stop().unwrap();
    thread::sleep(2);
    let hits = TIMER_HITS.load(SeqCst);
    check(
        (4..=6).contains(&hits) && !timer.is_active(),
        "periodic timer",
    );

    check(thread::current() != victim.id(), "task id");
    check_queue(HOST.get().unwrap());
    extra::run();
    timers::run();
    println!("PASS");
    platform::exit(0);
}

#[cortex_m_rt::entry]
fn main() -> ! {
    platform::init();
    COUNTER.init(0);
    QUEUE.init(());
    DONE.init((0, 3));
    START.init((true, false));
    FLAGS.init(0);
    MEETING.init(0);
    GROUP.init(());
    SOLO.init(());
    READY.init(false);
    READY_CV.init(());
    TABLE.init([0; 4]);
    SPIN.init(0);
    POOL.init(());
    NEVER.init((0, 1));
    let host = HOST.init(());
    TIMER.init(TimerArgs::new(host, &TIMER_CB));

    let kernel = Kernel::take().unwrap();
    assert!(Kernel::take().is_none());
    kernel.initialize(1000);
    host.start_tasks_with(kernel, Access::Privileged, timers::config());
    timers::init(host);
    extra::init(kernel);

    let victim_task = VICTIM.spawn(Access::Privileged, victim);
    let ctx = CTX.init(Ctx {
        kernel,
        victim: victim_task,
    });

    let checker_task = CHECKER.spawn_with(Access::Privileged, checker, ctx);
    // SAFETY: not added yet
    unsafe { checker_task.set_name(c"checker") };

    for task in [
        victim_task,
        PRODUCER.spawn(Access::Privileged, producer),
        CONSUMER.spawn(Access::Privileged, consumer),
        WORKER.spawn(Access::User, worker),
        PEER.spawn(Access::Privileged, extra::peer),
        checker_task,
    ] {
        kernel.add_task(task).unwrap();
    }
    kernel.set_exit_handler(victim_task, on_exit, &EXITS);
    kernel.set_event_overrider(&IDLE);
    kernel.start();
    platform::exit(2);
}

#[panic_handler]
fn panic(info: &core::panic::PanicInfo) -> ! {
    println!("PANIC: {}", info);
    platform::exit(3);
}
