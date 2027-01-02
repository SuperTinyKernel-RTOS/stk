//! Tests of pipes, barrier, fast and unfair mutexes, recursive spin lock, byte pool, heap, TLS, triggers and polled timers.
extern crate alloc;

use super::{check, println};
use alloc::{boxed::Box, vec::Vec};
use core::cell::Cell;
use core::sync::atomic::{AtomicU32, Ordering::SeqCst};
use stk::kernel::Kernel;
use stk::memory::{BytePool, Heap};
use stk::sync::{
    Barrier, Condvar, Event, FastMutex, Pipe, ReentrantSpinLock, UnfairFastMutex, UnfairMutex,
};
use stk::time::PeriodicTrigger;
use stk::timer::{Callback, Timer, TimerArgs, TimerHost};
use stk::tls::{self, Local};
use stk::{thread, Static, WaitError, WAIT_INFINITE};

#[global_allocator]
// SAFETY: a static
static HEAP: Heap<4096> = unsafe { Heap::new() };

const ROUNDS: u32 = 30;

static GO: Static<Event> = Static::new();
static PIPE: Static<Pipe<u32, 4>> = Static::new();
static BARRIER: Static<Barrier> = Static::new();
static FAST: Static<FastMutex<u32>> = Static::new();
static UNFAIR: Static<UnfairMutex<u32>> = Static::new();
static UNFAIR_FAST: Static<UnfairFastMutex<u32>> = Static::new();
static UNFAIR_CV: Static<Condvar> = Static::new();
static RSPIN: Static<ReentrantSpinLock<Cell<u32>>> = Static::new();
static BYTES: Static<BytePool<512>> = Static::new();
static POLLED: Static<TimerHost> = Static::new();
static POLLED_TIMER: Static<Timer> = Static::new();
static POLLED_HITS: AtomicU32 = AtomicU32::new(0);
static POLLED_CB: Callback<AtomicU32> = Callback {
    func: on_timer,
    param: &POLLED_HITS,
};
static LEADERS: AtomicU32 = AtomicU32::new(0);
static PEER_OK: AtomicU32 = AtomicU32::new(0);

static MAIN_VALUE: u32 = 11;
static PEER_VALUE: u32 = 22;
static MAIN_LOCAL: Local = Local::new(&MAIN_VALUE);
static PEER_LOCAL: Local = Local::new(&PEER_VALUE);

fn on_timer(hits: &'static AtomicU32) {
    hits.fetch_add(1, SeqCst);
}

pub fn init(kernel: Kernel) {
    GO.init((true, false));
    PIPE.init(());
    BARRIER.init(2);
    FAST.init(0);
    UNFAIR.init(0);
    UNFAIR_FAST.init(0);
    UNFAIR_CV.init(());
    RSPIN.init(Cell::new(0));
    BYTES.init(());
    let host = POLLED.init(());
    POLLED_TIMER.init(TimerArgs::new(host, &POLLED_CB));
    host.start_polled(kernel);

    // the heap works before the kernel starts, including over-aligned types
    #[repr(align(64))]
    struct Wide(u8);
    let boxed = Box::new(Wide(5));
    check(
        boxed.0 == 5 && (&*boxed as *const Wide as usize) % 64 == 0,
        "heap before start",
    );
}

fn meet() {
    if BARRIER.get().unwrap().wait().unwrap() {
        LEADERS.fetch_add(1, SeqCst);
    }
}

fn bump() {
    for _ in 0..ROUNDS {
        let mut c = FAST.get().unwrap().lock();
        let seen = *c;
        thread::yield_now();
        *c = seen + 1;
        drop(c);

        let mut c = UNFAIR.get().unwrap().lock();
        let seen = *c;
        thread::yield_now();
        *c = seen + 1;
        drop(c);

        let mut c = UNFAIR_FAST.get().unwrap().lock();
        let seen = *c;
        thread::yield_now();
        *c = seen + 1;
        drop(c);

        let spin = RSPIN.get().unwrap();
        let outer = spin.lock();
        let inner = spin.lock();
        let seen = inner.get();
        drop(inner);
        thread::yield_now(); // still held by the outer guard
        outer.set(seen + 1);
    }
}

/// Checks on an unfair mutex which the peer is blocked on: unlocking does not hand
/// it over, and a condition variable releases and takes it again.
/// The peer side is [`unfair_peer`].
macro_rules! unfair_checks {
    ($mutex:expr, $name:literal) => {{
        let m = $mutex;
        let cv = UNFAIR_CV.get().unwrap();
        let mut held = m.lock();
        check(
            matches!(m.try_lock_for(1), Err(WaitError::Recursive)),
            concat!($name, " rejects recursion"),
        );
        *held = 0;
        meet();
        thread::sleep(3); // the peer blocks on the mutex meanwhile
        let again = thread::critical_section(|| {
            drop(held);
            m.try_lock()
        });
        check(again.is_some(), concat!($name, " is not handed over"));
        let mut held = again.unwrap();
        while *held == 0 {
            let (guard, result) = cv.wait_for(held, 100);
            held = guard;
            if result.is_err() {
                break;
            }
        }
        check(*held == 1, concat!($name, " with a condition variable"));
    }};
}

macro_rules! unfair_peer {
    ($mutex:expr) => {{
        meet();
        let mut held = $mutex.lock();
        *held = 1;
        UNFAIR_CV.get().unwrap().notify_one();
    }};
}

pub fn peer(_: &'static ()) {
    GO.get().unwrap().wait().unwrap();
    tls::set(&PEER_LOCAL);
    let pipe = PIPE.get().unwrap();
    meet();

    // consumer of the pipe test: the bulk write is larger than the pipe
    let mut block = [0u32; 10];
    let bulk = pipe.read_exact(&mut block, WAIT_INFINITE) == Ok(10);
    let ordered = block.iter().enumerate().all(|(i, &v)| v == i as u32);
    let single = pipe.read() == Ok(100);

    meet();
    bump();
    if bulk && ordered && single && tls::get::<u32>() == Some(&22) {
        PEER_OK.store(1, SeqCst);
    }
    meet();

    unfair_peer!(UNFAIR.get().unwrap());
    unfair_peer!(UNFAIR_FAST.get().unwrap());
}

pub fn run() {
    // TLS
    check(tls::get::<u32>().is_none(), "tls starts empty");
    check(tls::set(&MAIN_LOCAL), "tls set");
    check(tls::get::<i32>().is_none(), "tls is typed");
    check(
        thread::with_scheduler_locked(|| tls::get::<u32>().copied()) == Some(Some(11)),
        "tls with the scheduler locked",
    );

    GO.get().unwrap().set();
    let pipe = PIPE.get().unwrap();
    meet();

    // pipe
    let source: [u32; 10] = core::array::from_fn(|i| i as u32);
    check(
        pipe.write_all(&source, WAIT_INFINITE) == Ok(10),
        "pipe bulk write",
    );
    check(pipe.write(100).is_ok(), "pipe single write");
    meet();
    {
        let mut out = [0u32; 4];
        check(pipe.is_empty(), "pipe drained");
        check(
            pipe.read_for(2) == Err(WaitError::Timeout),
            "pipe read timeout",
        );
        check(
            pipe.write_all(&[1, 2], 0) == Ok(2)
                && pipe.read_triggered(&mut out, 3, 2) == Err((2, WaitError::Timeout))
                && out[..2] == [1, 2],
            "pipe trigger timeout drains",
        );
        check(
            pipe.write_all(&[3, 4, 5, 6, 7], 2) == Err((4, WaitError::Timeout)),
            "pipe partial write",
        );
        check(
            pipe.read_triggered(&mut out, 3, 2) == Ok(4) && out == [3, 4, 5, 6],
            "pipe triggered read",
        );
        check(
            pipe.write(9).is_ok() && pipe.try_read(&mut out) == 1 && out[0] == 9,
            "pipe try_read",
        );
        pipe.write(1).unwrap();
        pipe.clear();
        check(pipe.is_empty(), "pipe clear");
    }

    // fast mutex and recursive spin lock under contention
    {
        let fast = FAST.get().unwrap();
        let guard = fast.lock();
        check(
            matches!(fast.try_lock_for(1), Err(WaitError::Recursive)),
            "fast mutex rejects recursion",
        );
        drop(guard);
    }
    bump();
    meet();
    check(
        *FAST.get().unwrap().lock() == 2 * ROUNDS,
        "fast mutex excludes",
    );
    check(
        RSPIN.get().unwrap().lock().get() == 2 * ROUNDS,
        "recursive spin lock excludes",
    );
    check(
        LEADERS.load(SeqCst) == 3,
        "barrier has one leader per round",
    );
    thread::sleep(2);
    check(PEER_OK.load(SeqCst) == 1, "peer results and its own tls");
    check(tls::get::<u32>() == Some(&11), "tls survives switching");
    check(tls::clear() && tls::get::<u32>().is_none(), "tls clear");

    // unfair mutexes
    check(
        *UNFAIR.get().unwrap().lock() == 2 * ROUNDS,
        "unfair mutex excludes",
    );
    check(
        *UNFAIR_FAST.get().unwrap().lock() == 2 * ROUNDS,
        "unfair fast mutex excludes",
    );
    unfair_checks!(UNFAIR.get().unwrap(), "unfair mutex");
    unfair_checks!(UNFAIR_FAST.get().unwrap(), "unfair fast mutex");

    // byte pool
    {
        let pool = BYTES.get().unwrap();
        let empty = pool.info();
        let a = pool.alloc_bytes(100, 0).unwrap();
        let b = pool.alloc_value([7u64; 8], 0).ok().unwrap();
        check(
            a.len() == 100 && a.iter().all(|&x| x == 0) && b[7] == 7,
            "byte pool blocks",
        );
        check(
            matches!(pool.alloc_bytes(400, 3), Err(WaitError::Timeout)),
            "byte pool exhausted",
        );
        check(
            matches!(pool.alloc_bytes(4096, 3), Err(WaitError::Failed)),
            "byte pool oversize fails at once",
        );
        drop((a, b));
        check_alignment_and_arrays(pool);
        check(
            pool.info().available == empty.available && pool.peak_used() > 160,
            "byte pool refilled",
        );
        // the timeout and the oversize request failed
        check(
            pool.alloc_failures() == 2 && pool.largest_request() == 4096,
            "byte pool statistics",
        );
    }

    // heap
    {
        let used = HEAP.pool().unwrap().info().available;
        {
            let mut v: Vec<u32> = Vec::new();
            v.extend(0..100);
            check(v.iter().sum::<u32>() == 4950, "heap vector");
        }
        check(HEAP.pool().unwrap().info().available == used, "heap freed");
        let mut big: Vec<u8> = Vec::new();
        check(big.try_reserve(8000).is_err(), "heap exhaustion reported");
    }

    // trigger
    {
        let mut trigger = PeriodicTrigger::new(5);
        check(!trigger.poll(), "trigger waits one period");
        let start = thread::ticks();
        let mut fired = 0;
        while thread::ticks() - start < 26 {
            if trigger.poll() {
                fired += 1;
            }
            thread::sleep(1);
        }
        check((4..=6).contains(&fired), "periodic trigger");
    }

    // polled timer host
    {
        let host = POLLED.get().unwrap();
        let timer = POLLED_TIMER.get().unwrap();
        timer.start(3, 3).unwrap();
        let start = thread::ticks();
        while thread::ticks() - start < 16 {
            host.process().unwrap();
            thread::sleep(1);
        }
        let hits = POLLED_HITS.load(SeqCst);
        check((4..=6).contains(&hits), "polled timer");
        timer.stop().unwrap();
        let next = host.process().unwrap();
        check(
            !timer.is_active() && next == WAIT_INFINITE,
            "polled timer stopped",
        );
    }
    println!("ok: extra");
}

#[inline(never)]
fn check_alignment_and_arrays(pool: &'static BytePool<512>) {
    let buffer = pool.alloc_aligned(40, 64, 0).unwrap();
    check(
        buffer.as_ptr() as usize % 64 == 0 && buffer.len() == 40 && buffer.iter().all(|&x| x == 0),
        "aligned block",
    );

    #[repr(align(32))]
    struct Wide(u32);
    let wide = pool.alloc_value(Wide(5), 0).ok().unwrap();
    check(
        core::ptr::addr_of!(*wide) as usize % 32 == 0 && wide.0 == 5,
        "over-aligned value",
    );
    drop((buffer, wide));

    let items = pool
        .alloc_array(8, 0, |i| Wide(i as u32 * 3))
        .ok()
        .unwrap();
    check(
        items.len() == 8 && items.as_ptr() as usize % 32 == 0 && items[7].0 == 21,
        "array",
    );
    let failures = pool.alloc_failures();
    check(
        matches!(
            pool.alloc_array(usize::MAX, 0, |_| 0u32),
            Err(WaitError::Failed)
        ) && pool.alloc_failures() == failures,
        "array size overflow is rejected",
    );
}
