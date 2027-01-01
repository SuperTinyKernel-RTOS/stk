//! Tests of the commands and queries of `TimerHost`.
use super::check;
use core::sync::atomic::{AtomicPtr, AtomicU32, Ordering::SeqCst};
use stk::timer::{
    Callback, Config, Done, Stack, Timer, TimerArgs, TimerError, TimerHost, TimerInfo,
};
use stk::{thread, Static, WAIT_INFINITE};

static TIMER: Static<Timer> = Static::new();
static HITS: AtomicU32 = AtomicU32::new(0);
static CALLER_IS_HOST: AtomicU32 = AtomicU32::new(0);
static HOST: AtomicPtr<TimerHost> = AtomicPtr::new(core::ptr::null_mut());
static CB: Callback<AtomicU32> = Callback {
    func: on_expired,
    param: &HITS,
};

fn host() -> &'static TimerHost {
    // SAFETY: set by `init` from a &'static TimerHost
    unsafe { &*HOST.load(SeqCst) }
}

static TICK_STACK: Stack<384> = Stack::new();
static HANDLER_STACK: Stack<512> = Stack::new();

/// Tasks of the host use stacks of the application.
pub fn config() -> Config {
    Config::new()
        .weights(1, 1)
        .tick_stack(&TICK_STACK)
        .handler_stacks([&HANDLER_STACK])
}

fn on_expired(hits: &'static AtomicU32) {
    hits.fetch_add(1, SeqCst);
    if host().is_host_task(thread::current()) {
        CALLER_IS_HOST.fetch_add(1, SeqCst);
    }
}

pub fn init(host: &'static TimerHost) {
    HOST.store(core::ptr::from_ref(host).cast_mut(), SeqCst);
    TIMER.init(TimerArgs::new(host, &CB));
}

/// Synchronous and asynchronous commands on a host with tasks. Ends with its shutdown.
#[inline(never)]
pub fn run() {
    let host = host();
    let timer = TIMER.get().unwrap();

    check(host.is_empty() && host.len() == 0, "no active timers");
    check(!host.is_host_task(thread::current()), "not a host task");
    check(timer.stop() == Err(TimerError::Inactive), "stop inactive");
    check(
        timer.stop_sync() == Err(TimerError::Inactive),
        "stop_sync inactive",
    );
    check(
        timer.start(WAIT_INFINITE + 1, 0) == Err(TimerError::InvalidParam),
        "delay out of range",
    );

    check(timer.change_sync(100, 50) == Ok(Done::Executed), "change");
    check(
        !timer.is_active() && timer.delay() == 100 && timer.period() == 50,
        "changed values are stored",
    );
    check(timer.activate_sync() == Ok(Done::Executed), "activate");
    check(host.len() == 1 && !host.is_empty(), "one active timer");
    check(
        timer.start_sync(1, 1) == Err(TimerError::Active),
        "already active",
    );
    check(
        timer.change_sync(1, 1) == Err(TimerError::Active),
        "change of an active timer",
    );
    let info = timer.query().unwrap();
    check(
        info.active && info.delay == 100 && info.period == 50 && info.remaining <= 100,
        "query",
    );
    check(
        timer.remaining() > 0 && timer.deadline() > thread::ticks(),
        "deadline",
    );
    check(
        timer.set_period_sync(0) == Err(TimerError::InvalidParam),
        "zero period",
    );
    check(
        timer.set_period_sync(60) == Ok(Done::Executed) && timer.period() == 60,
        "set period",
    );
    thread::sleep(10);
    check(timer.reset_sync() == Ok(Done::Executed), "reset");
    check(
        (55..=60).contains(&timer.remaining()),
        "reset restarts the period from now",
    );
    check(timer.stop_sync() == Ok(Done::Executed), "stop_sync");
    check(
        timer.query()
            == Ok(TimerInfo {
                active: false,
                remaining: 0,
                delay: 100,
                period: 60,
            }),
        "query of a stopped timer",
    );

    // one-shot
    HITS.store(0, SeqCst);
    check(timer.start_sync(3, 0) == Ok(Done::Executed), "one-shot");
    check(
        timer.reset_sync() == Err(TimerError::NotPeriodic),
        "one-shot cannot be reset",
    );
    thread::sleep(10);
    check(
        HITS.load(SeqCst) == 1 && !timer.is_active(),
        "one-shot fired",
    );
    check(
        CALLER_IS_HOST.load(SeqCst) == 1,
        "callback runs in a host task",
    );
    check(
        timer.timestamp() > 0 && host.time_now() >= timer.timestamp(),
        "timestamp",
    );

    // asynchronous commands take effect in the tick task
    HITS.store(0, SeqCst);
    check(timer.start_or_reset(5, 5).is_ok(), "start_or_reset");
    thread::sleep(18);
    check(
        timer.is_active() && HITS.load(SeqCst) >= 2,
        "periodic fires",
    );
    check(
        timer.set_period(20).is_ok() && timer.reset().is_ok(),
        "set_period and reset",
    );
    check(timer.restart(200, 0).is_ok(), "restart");
    thread::sleep(3);
    check(
        timer.is_active() && timer.period() == 0 && timer.remaining() > 150,
        "restarted",
    );
    check(
        timer.restart_sync(200, 40) == Ok(Done::Executed) && timer.period() == 40,
        "restart_sync",
    );
    check(timer.stop().is_ok(), "stop");
    thread::sleep(3);
    check(!timer.is_active() && host.is_empty(), "stopped");

    // shutdown: the host's tasks exit
    check(timer.start_sync(100, 100) == Ok(Done::Executed), "start");
    check(host.shutdown().is_ok(), "shutdown");
    thread::sleep(10);
    check(!timer.is_active(), "shutdown stops the timers");
    check(
        timer.start_sync(1, 0) == Err(TimerError::NotReady),
        "no commands after shutdown",
    );
}
