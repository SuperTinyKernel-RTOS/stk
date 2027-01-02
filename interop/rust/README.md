# STK Rust interface

`no_std` crate `stk` over the native C++ API of SuperTinyKernel. It does not go through `interop/c`.

## Layout

| Path | Content |
|---|---|
| `src/` | Safe Rust API |
| `cpp/stk_rs.cpp` | One-to-one `extern "C"` calls into the C++ objects (Rust cannot call C++ directly) |
| `cpp/stk_rs_types.h` | `ITask` / `Timer` subclasses and template instantiations used from Rust |
| `cpp/stk_rs_layout.cpp` | Lets `build.rs` read `sizeof` of the C++ objects, so Rust allocates exactly that |
| `build.rs` | Compiles STK, the port of the target and the glue (`cc` crate) |
| `examples/qemu-mps2/` | Self-testing firmware for QEMU |
| `examples/qemu-mps2-priority/` | Run-time weights and time slices (`pt32_ts`, `fp32`, `swrr`), self-testing on QEMU |
| `examples/blinky-stm32f4-discovery/` | Blinky for the STM32F4-Discovery board |
| `examples/selftest-stm32f4-discovery/` | The self-test on the STM32F4-Discovery, board or emulator |
| `examples/qemu-mps2-hrt/` | Hard real-time tasks, self-testing on QEMU |
| `examples/qemu-mps2-external-tick/` | Tickless with an application-owned timer, self-testing on QEMU |
| `examples/qemu-mps2-mpu/` | MPU: unprivileged tasks, per-task regions and stack guard, self-testing on QEMU |

## Using it

```toml
# Cargo.toml
[dependencies]
stk = { path = "path/to/stk/interop/rust", features = ["dynamic"] }

# .cargo/config.toml
[env]
STK_CONFIG_DIR = { value = ".", relative = true }   # directory of your stk_config.h
STK_MAX_TASKS = "8"
```

`stk_config.h` is the same file a C++ project uses: it selects the architecture and includes the CMSIS device
header. Your firmware also provides `SystemCoreClock`. A C++ cross compiler with its standard headers is needed
(for example `arm-none-eabi-g++`).

With `cortex-m-rt` add `-C link-arg=-Tstk-cortex-m-rt.x` to the rustflags (after `-Tlink.x`). Without it the STK
handlers are never installed. With your own vector table use `SysTick_Handler`, `PendSV_Handler`, `SVC_Handler`.

```rust
static COUNTER: Static<Mutex<u32>> = Static::new();
static BLINK: Static<Task<256>> = Static::new();

fn blink(counter: &'static Mutex<u32>) {
    loop {
        *counter.lock() += 1;
        thread::sleep_ms(500);
    }
}

let counter = COUNTER.init(0);
let kernel = Kernel::take().unwrap();
kernel.initialize(1000); // tick in microseconds
kernel.add_task(BLINK.spawn_with(Access::Privileged, blink, counter)).unwrap();
kernel.start();
```

## Configuration

| Cargo feature | Effect |
|---|---|
| `dynamic` | `KERNEL_DYNAMIC` instead of `KERNEL_STATIC`: tasks may return and be added at runtime |
| `sync` (default) | `KERNEL_SYNC`: synchronization, memory, timers |
| `hrt` | `KERNEL_HRT`: periodic tasks with deadlines, see [Hard real-time](#hard-real-time) |
| `tls` | `STK_TLS=1`: `stk::tls` |
| `external-tick` | `STK_EXTERNAL_TICK=1`: your timer drives the kernel, see below |
| `tickless` | `KERNEL_TICKLESS`, needs `STK_TICKLESS_IDLE 1` in `stk_config.h`; STK does not allow it with `hrt` |
| `timeslice` | `KERNEL_TIMESLICE`, needs `STK_STRATEGY=pt32_ts` |
| `telemetry` | `KERNEL_TELEMETRY`: `Kernel::task_state` |
| `mpu` | `STK_MPU=1`: `stk::mpu`, see [MPU](#mpu) |
| `mpu-stack-guard` | `STK_MPU_STACK_GUARD=1`: `stk::mpu::Task`, implies `mpu` |

| Environment | Meaning (default) |
|---|---|
| `STK_CONFIG_DIR` | Directory of `stk_config.h` (required) |
| `STK_MAX_TASKS` | Kernel task slots (8). A `TimerHost` uses `timer::HOST_TASKS` of them |
| `STK_STRATEGY` | `rr` (default), `swrr`, `fp32`, `fp64`, `rm`, `dm`, `edf`, `pt32`, `pt32_ts` |
| `STK_INCLUDE_DIRS` | Extra include directories (CMSIS, vendor headers), separated by `;` (or as in `PATH`) |
| `STK_ROOT` | STK sources (`../..`) |

## Task exit

With the feature `dynamic`, `set_exit_handler` is called when the kernel removes a task (`ITask::OnExit`), which
can be used to build a join:

```rust
fn on_exit(done: &'static Static<Semaphore>) { done.get().unwrap().release(); }

kernel.set_exit_handler(task, on_exit, &DONE);             // before add_task
kernel.add_task(task)?;
```

The handler usually runs in the tick interrupt, so it must not block.

## Platform events

`kernel::EventOverrider` is the Rust form of `IPlatform::IEventOverrider`. Implement it for your own type and
register one `static` instance:

```rust
use core::sync::atomic::{AtomicU32, Ordering};
use stk::kernel::EventOverrider;
use stk::Ticks;

struct Power {
    idle_calls: AtomicU32,
}

impl EventOverrider for Power {
    // all tasks are waiting
    fn on_sleep(&self, _ticks: Ticks) -> bool {
        self.idle_calls.fetch_add(1, Ordering::Relaxed);
        false // let STK execute WFI; return true if you have put the CPU to sleep yourself
    }

    // `hrt` only: a task missed its deadline
    fn on_hard_fault(&self) -> bool {
        // bring the outputs of your board to a safe state here
        false // STK panics; return true if you have handled the fault
    }
}

static POWER: Power = Power { idle_calls: AtomicU32::new(0) };

// after kernel.initialize(..) and before kernel.start()
kernel.set_event_overrider(&POWER);
```

Both methods return `false` by default, so implement only what you need. Neither runs in a task: do not block,
sleep or lock a mutex in them. `on_sleep` runs on the small stack of the idle context (raise
`STK_SLEEP_TRAP_STACK_SIZE` in `stk_config.h` if it does more than this), `on_hard_fault` in the tick interrupt.

## MPU

Arm Cortex-M with an MPU (ARMv7-M, ARMv8-M). The features `mpu` and `mpu-stack-guard` set `STK_MPU` and
`STK_MPU_STACK_GUARD`; do not define them in `stk_config.h`.

```
# memory.x (works with LLD and GNU ld), in addition to -Tlink.x and -Tstk-cortex-m-rt.x
INCLUDE stk-mpu.x
```

```rust
#[link_section = ".stk_mpu_shared_bss"] // `#[unsafe(link_section = ...)]` in edition 2024
static DONE: Static<Semaphore> = Static::new();
static SENSOR: Static<mpu::Task> = Static::new();
static TABLE: Static<[Region; 3]> = Static::new();
mpu_stack!(static SENSOR_STACK: 1024);

struct Handler;
impl EventOverrider for Handler {
    fn on_configure_mpu(&self) -> Option<mpu::Config> {
        Some(mpu::Config::new(TABLE.get()?).privileged_default_map().clear_on_init())
    }
}
static HANDLER: Handler = Handler;

unsafe { mpu::init_memory() }; // first thing in main
TABLE.init([                   // ARMv7-M, adjust to the memory of the part
    Region::new(core::ptr::null(), 4 << 20, Permission::PrivRoUserRo).executable(),
    Region::new(0x2000_0000 as *const u8, 4 << 20, Permission::PrivRwUserRo),
    Section::SharedData.region(Permission::Full),
]);
let kernel = Kernel::take().unwrap();
kernel.initialize(1000);
kernel.set_event_overrider(&HANDLER);
kernel.add_task(SENSOR.spawn(&SENSOR_STACK, &[], Access::User, sensor)).unwrap();
kernel.start();
```

| C++ | Rust |
|---|---|
| `IEventOverrider::OnConfigureMpu`, `MpuConfig` | `EventOverrider::on_configure_mpu`, `mpu::Config` |
| `MpuRegionConfig` | `mpu::Region`, `mpu::Permission`, `MemType`, `Share` |
| `ITask::GetMpuRegions`, `Task<N, ACCESS_USER>` with the guard | `mpu::Task`, `mpu_stack!` |
| `STK_MPU_SHARED_DATA_SECTION`, ... | `#[link_section]`, `mpu::Section` |
| `IEventOverrider::OnException` | `EventOverrider::on_exception` |

What an `Access::User` task needs access to:

- Code and constants (flash), including STK's shared code window.
- The shared data window (`Section::SharedData`): STK's service proxy, and every `stk::sync` object, pool, timer
  and `Static` the task uses.
- Its stack. `mpu::Task` gets it from the guard region. A plain `task::Task` has no regions of its own, so a
  global region must cover it (the example puts such a task into the shared window).
- Its task object, to read. On ARMv7-M a "privileged read/write, user read only" region over the RAM does that and
  protects the function pointers in it. ARMv8-M has no such permission and forbids overlapping regions: put the
  task objects into the shared window.

Notes:

- `Kernel` methods are for privileged code; a user task which calls one faults. `thread::*` and `stk::sync` work in
  both modes. A panic in a user task runs your panic handler unprivileged.
- `on_exception` needs `STK_USE_MEMMANAGE_HANDLER 1` in `stk_config.h` (`stk-cortex-m-rt.x` then binds the
  vector). Its task id is meaningful with `mpu-stack-guard` only.
- Without an event overrider returning a configuration the MPU stays off.
- `STK_MPU_TASK_REGIONS` (2) counts the guard: set 4 or more to give a task more than one region.
- ARMv7-M with FPU and `mpu-stack-guard`: set `STK_STACK_SIZE_MIN` to 128, stacks must be powers of two.
- User tasks need more stack than privileged ones, above all in unoptimized builds, and so may the tasks of a
  `TimerHost` (`timer::Config`).
- Window sizes of `stk-mpu.x`: `-C link-arg=--defsym=STK_MPU_SHARED_RAM_WINDOW=0x2000` and the like.
- Not supported: RISC-V (PMP), TrustZone. `hrt`, `tickless` and task exit (`dynamic`) are not tested with the MPU.

## Hard real-time

With the feature `hrt` every task is periodic. Times are in ticks.

```rust
kernel.set_deadline_handler(task, on_missed);              // optional, fn(Ticks)
kernel.add_task_hrt(task, period, deadline, start_delay)?; // instead of add_task
```

- A task runs an endless loop and ends each job with `thread::yield_now()`.
- A job which is active for more than `deadline` ticks fails the system: the task's handler runs, then
  `EventOverrider::on_hard_fault`; if that returns `false`, STK panics.
- Tasks must not block. `thread::sleep` and `sleep_until` do nothing and return `false`.
- Software timers work in polled mode only.
- `STK_STRATEGY` is `rr`, `rm`, `dm` or `edf` (the last three need `hrt`); weighted strategies, `tickless` and
  `timeslice` are rejected by the build.
- With `rm` and `dm`, `kernel.schedulability::<N>()` analyses the task set before `start`.

`examples/qemu-mps2-hrt` shows all of it and tests itself in QEMU.

## Several cores (AMP)

Each core runs its own kernel with its own tasks. Say so in `stk_config.h`:

```c
#define STK_ARCH_CPU_COUNT    2
#define STK_ARCH_GET_CPU_ID() (*(volatile uint32_t *)0xD0000000) // SIO CPUID of RP2040 and RP2350
```

Then every core calls `Kernel::take`, `initialize`, adds its tasks and calls `start`. Releasing the other cores
from reset is the application's job. `kernel::CPU_COUNT` and `thread::cpu_id` tell where code runs.

- A task belongs to the first core which adds it: another core gets `AddError::Duplicate`.
- A `Kernel` value stands for the kernel of the core which uses it, and `TaskId` operations such as `wake` and
  `set_weight` work on the tasks of the calling core only.
- `stk::sync` objects, queues, pools and `thread::critical_section` work across cores.
  `thread::with_scheduler_locked` holds back the tasks of the calling core only.
- **Timeouts:** STK keeps the timeouts of an object in one kernel. While a task waits on it with a timeout, a
  wait of another core on the same object panics. Let all waiters of an object be on one core (a queue from one
  core to another is fine), or wait without a timeout on both.
- Settings (features, `STK_STRATEGY`, `STK_MAX_TASKS`) are the same for all kernels.
- The core which is woken switches to the task at its next tick.
- Make the first allocation of a `memory::Heap` before the other cores start.

`examples/qemu-mps2-amp` runs two kernels on the two Cortex-M33 cores of the QEMU `mps2-an521` and tests itself.
Not tested: real hardware, RISC-V, and AMP together with `mpu`, `hrt`, `tickless` or `dynamic`.

## API

| C++ | Rust |
|---|---|
| `Kernel<>` | `kernel::Kernel` |
| `ITask`, stack | `task::Task<WORDS>`, `task::TaskRef` |
| `GetWeight`, `SetWeight` (run time) | `TaskId::weight`, `TaskId::set_weight` (`swrr`, `fp32`, `fp64`, `pt32`, `pt32_ts`) |
| one `Kernel` per core, `STK_ARCH_CPU_COUNT` | `Kernel::take` on each core, `kernel::CPU_COUNT`, `thread::cpu_id` |
| `IKernel::EnumerateTasks` | `Kernel::tasks::<N>()`, giving `kernel::TaskInfo` |
| `SetTimeSlice` | `TaskId::set_time_slice` (feature `timeslice`) |
| `SwitchStrategyPT32::MakeWeight` | `task::preemption_weight` |
| `stk::Sleep`, `Yield`, `GetTicks`, critical section, scheduler lock, `HiResClock` | `thread::*` |
| `hw::IsInsideISR`, `hw::IsPrivilegedContext` | `thread::is_in_isr`, `thread::is_privileged` |
| `sync::Mutex`, `ConditionVariable` | `sync::Mutex<T>`, `sync::Condvar` |
| `sync::Semaphore`, `Event`, `EventFlags` | same names |
| `sync::MessageQueue`, `RWMutex`, `hw::SpinLock` | `sync::Queue<T, N>`, `RwLock<T>`, `SpinLock<T>` |
| `MessageQueue::PutFront`, `Peek`, `PeekFront` | `Queue::send_front`, `peek` (`T: Copy`) |
| `MessageQueue::Reset`, `GetCapacity`, `GetSpace` | `Queue::reset`, `capacity`, `free_space` |
| `memory::BlockMemoryPool` | `pool::Pool<T, N>` |
| `time::TimerHost` | `timer::TimerHost`, `timer::Timer` |
| `TimerHost::InitializePolled`, `Process` | `TimerHost::start_polled`, `process` |
| `TimerHost::Config` | `timer::Config`, `timer::Stack`, `TimerHost::start_tasks_with` |
| `TimerHost::Start`, `Restart`, `StartOrReset`, `Stop`, `Reset`, `SetPeriod` | `Timer::start`, `restart`, ... |
| `TimerHost::StartSync`, ..., `ChangeSync`, `ActivateSync`, `QuerySync` | `Timer::start_sync`, ..., `change_sync`, `activate_sync`, `query` |
| `TimerHost::Shutdown`, `IsHostTid`, `GetSize`, `GetTimeNow` | `TimerHost::shutdown`, `is_host_task`, `len`, `time_now` |
| `IEventOverrider::OnSleep`, `OnHardFault` | `kernel::EventOverrider`, `Kernel::set_event_overrider` |
| `IKernel::AddTask` (periodic), `ITask::OnDeadlineMissed` | `Kernel::add_task_hrt`, `set_deadline_handler` |
| `ITask::OnExit` | `Kernel::set_exit_handler` (`dynamic`) |
| `sched::SchedulabilityCheck` | `Kernel::schedulability::<N>()` (`rm`, `dm`) |
| `EventFlags::Sync`, `SyncContext` | `sync::EventFlags::sync`, `sync::SyncContext` |
| `RWMutex::TryReadLock`, `TryLock` | `sync::RwLock::try_read`, `try_write` |
| `sync::Pipe` | `sync::Pipe<T, N>` |
| `sync::Barrier` | `sync::Barrier` |
| `sync::FastMutex` | `sync::FastMutex<T>` |
| `sync::UnfairMutex`, `UnfairFastMutex` | `sync::UnfairMutex<T>`, `sync::UnfairFastMutex<T>` (both work with `Condvar`) |
| `sync::SpinLock` | `sync::ReentrantSpinLock<T>` |
| `memory::BytePool` | `memory::BytePool<SIZE>`, `memory::ByteBox<T>`, `memory::Heap<SIZE>` (global allocator) |
| `time::PeriodicTrigger` | `time::PeriodicTrigger` |
| `time::Stopwatch` | `time::Stopwatch` |
| `GetTimeNowMs`, `DelayMs` | `thread::time_now_ms`, `thread::delay_ms` |
| `hw::GetTls`, `SetTls` | `tls::Local`, `tls::set`, `tls::get<T>` |
| `IPlatform::ProcessTick()`, `ProcessTick(elapsed)` | `tick::process`, `tick::process_elapsed` |
| `IPlatform::Suspend`, `Resume` | `tick::suspend`, `tick::resume` (with `tickless`) |

Not wrapped: TrustZone.

Notes:

- Pool statistics: `Pool` has `used`, `peak_used` and `alloc_failures`; `BytePool` has `peak_used`,
  `alloc_failures` and `largest_request`.
- `BytePool` also allocates arrays (`alloc_array`) and aligned blocks (`alloc_aligned`, e.g. for DMA). `alloc_value`
  and `alloc_array` accept over-aligned types; the alignment costs extra bytes of the pool.
- With `pt32`, `TaskId::preemption` reads back the priority and threshold of a task.
- `memory::Heap` never blocks and returns null when exhausted. Build with `alloc` in `-Zbuild-std` if you use that.
- `tls` needs `STK_TLS_PREFER_REGISTER 0` on Cortex-M (the default). STK documents its memory-based slot as
  unsupported for unprivileged tasks.
- A polled `TimerHost` runs callbacks inside `process()`, so their run time is part of the caller's.

## Rules enforced by the API

- Kernel objects live in `Static<T>` and are constructed once, in place. The kernel links them into intrusive lists,
  so they must never move.
- `sync::Mutex` and `UnfairMutex` are recursive in C++, `FastMutex` and `UnfairFastMutex` treat recursion as a
  kernel panic. Here a second lock by the owner of any of them is rejected with an error.
- `sync::SpinLock` stays recursive, so `ReentrantSpinLock` gives `&T` only.
- `Heap::new` is `unsafe`: the heap must be a `static`.
- Kernel services used before `Kernel::initialize` panic. Sleeping, yielding, blocking and locking a `Mutex`
  need a running task: before `Kernel::start` they panic too. The same holds for waiting on a `Pipe`,
  `Barrier`, `FastMutex`, `UnfairMutex`, `UnfairFastMutex` or `BytePool`.
- `STK_ASSERT` is always active and becomes a Rust panic.
- `thread::exit` and `Kernel::schedule_task_removal` are `unsafe`: destructors on the task stack do not run.
- Use `panic = "abort"`.

## Overhead

The C++ objects are used directly: no registry, handle table or second object layer. Each operation is one call into
the glue plus a kernel-initialized check.

The glue call can be removed by cross-language LTO: compile C++ with clang (`CXX_<target>=clang++`,
`CXXFLAGS_<target>="-flto=thin ..."`, `AR_<target>=llvm-ar`) and Rust with `-Clinker-plugin-lto` and `lld`. The LLVM
versions must be compatible. LLVM only inlines across the boundary if the target features match; on Cortex-M3 this
needed `-mcpu=cortex-m3` for clang and `-Ctarget-cpu=cortex-m3 -Ctarget-feature=+soft-float` for rustc.
Check with `nm`: inlined `stk_rs_*` functions disappear.

## Your own tick timer

With `external-tick` STK starts no timer and has no `SysTick_Handler`; the vector is yours, and
`stk-cortex-m-rt.x` leaves it alone. Do not define `STK_EXTERNAL_TICK` in `stk_config.h`, the feature does it.

| Features | In your tick interrupt |
|---|---|
| `external-tick` | `tick::process()` once per tick period |
| `external-tick`, `tickless` | `tick::process_elapsed(elapsed)`, then arm the timer for the returned ticks |

The interrupt must have exactly the priority of PendSV (the lowest one). After another interrupt wakes a task, pend
the tick interrupt. Kernel time (`thread::ticks`) advances only when a tick is delivered. See
`examples/qemu-mps2-external-tick` for the whole pattern, including suspension, and the C++ description in
`stk/README.md`.

```sh
cd examples/qemu-mps2-external-tick && cargo run --release   # STK_INCLUDE_DIRS as for the other test
```

## Blinky on STM32F4-Discovery

Rust port of `build/example/blinky` for the STM32F407G-DISC1: the LEDs light one at a time, clockwise, 250 ms each.
All four lit means a panic.

```sh
python3 deps/scripts/fetch_deps.py stm32-f4        # in the STK root: CMSIS headers
cd interop/rust/examples/blinky-stm32f4-discovery
rustup target add thumbv7em-none-eabihf
cargo run --release                                 # needs arm-none-eabi-g++ and probe-rs
```

The core stays on the 16 MHz internal oscillator (the C++ example runs at 168 MHz from the crystal). If you set up
the PLL, update `SystemCoreClock` to match.

It also runs in xPack QEMU Arm 8.2.6-1, with its `bin/` directory on `PATH`. The LED changes are printed; remove
`--nographic` from the runner in `.cargo/config.toml` to see them on a picture of the board.

```sh
rustup target add thumbv7em-none-eabi    # the emulated board has no FPU
cargo qemu                               # runs until you stop it
```

## Self-test on STM32F4-Discovery

Runs the tests of `examples/qemu-mps2` (same sources) on the STM32F407, clocked
by the 16 MHz HSI. Fetch the headers as for Blinky.

```sh
cd interop/rust/examples/selftest-stm32f4-discovery

# on the board (hard-float), flashed through ST-LINK with probe-rs
rustup target add thumbv7em-none-eabihf
cargo run --release

# in xPack QEMU Arm 8.2.6-1, with its bin/ directory on PATH
rustup target add thumbv7em-none-eabi
cargo qemu
```

| LED | Meaning |
|---|---|
| orange | running; if it stays on, a test hangs |
| green | all tests passed |
| red | a check failed, a panic or a HardFault |

With a debugger attached (`cargo run`) the log and the result are also printed.
Without one only the LEDs report.

`cargo qemu` uses `qemu-system-gnuarmeclipse`, which models the board and its
LEDs but no FPU, so it builds for `thumbv7em-none-eabi`. It therefore does not
test FPU context switching. The external tick self-test is not ported to the
board.

## CMake

The root CMake build can build and test all the examples. It only runs `cargo`, which builds STK itself, so the
`ENABLE_*` options and `BUILD_LIB` do not apply: use cargo features and `stk_config.h`.

```sh
python3 deps/scripts/fetch_deps.py stm32-f4
rustup target add thumbv7m-none-eabi thumbv7em-none-eabi thumbv7em-none-eabihf
cmake -B build-rust -DBUILD_RUST=ON -DQEMU_ARM_DOWNLOAD=ON   # on Windows add -G Ninja or -G "MinGW Makefiles"
cmake --build build-rust
ctest --test-dir build-rust --output-on-failure               # the self-tests in QEMU
cmake --build build-rust --target qemu-rust-blinky-stm32f4-emu
```

| Option | Meaning |
|---|---|
| `QEMU_ARM_DOWNLOAD`, `QEMU_ARM_PATH` (environment) | Download xPack QEMU Arm, or where to find it |
| `QEMU_SHOW_GUI` | Show the board window of the emulated Discovery |
| `STK_RUST_PROFILE` | `release` (default) or `dev` |
| `STK_RUST_CMSIS_DIR` | CMSIS core headers for the MPS2 examples |
| `STK_RUST_CARGO_ARGS` | Extra arguments of `cargo build` |

The board binaries are flashed with `cargo run --release` as described above.

## Test

```sh
cd examples/qemu-mps2
export STK_INCLUDE_DIRS=/path/to/CMSIS_5/CMSIS/Core/Include
cargo run --release      # needs qemu-system-arm; ends with PASS
```

Run on QEMU only, not on hardware (Cortex-M3 and M4F; Cortex-M0 library build only). The MPU test ran on
Cortex-M3 and, with adapted configuration, M4F and M33. The self-tests do not cover `tickless`
with an actual idle period or `timeslice`. The RISC-V and Windows ports are selected by `build.rs` but have not been built.
