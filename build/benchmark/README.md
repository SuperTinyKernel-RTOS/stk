# Benchmarks

CRC32 workload (`perf`) run for 1000 ms: bare metal (`perf-baremetal`), STK (`perf-stk`), FreeRTOS V11.3.3
(`perf-freertos`) and ThreadX 6.5.2 (`perf-threadx`). Target: STM32F407G-DISC1.

## Build with CMake

From the repository root:

```sh
cmake -B build-bench -DCMAKE_TOOLCHAIN_FILE=build/cmake/toolchain/arm-none-eabi-gcc.cmake \
      -DCMAKE_BUILD_TYPE=Release -DVENDOR_STM32=ON -DTARGET_CPU_FAMILY=STM32F407xx \
      -DBUILD_BENCHMARK=ON -DBENCHMARK_ALL=ON
cmake --build build-bench --parallel
```

Binaries (`.elf`, `.hex`, `.bin`) are in `build-bench/build/benchmark/perf-<name>`.

| Option | Effect |
|---|---|
| `BENCHMARK_BAREMETAL`, `BENCHMARK_STK`, `BENCHMARK_FREERTOS`, `BENCHMARK_THREADX` | build one benchmark instead of `BENCHMARK_ALL` |
| `BENCHMARK_SYNC` | build the `sync` benchmark (`sync-stk`, `sync-freertos`, `sync-threadx`) instead of `BENCHMARK_ALL` |
| `CMAKE_BUILD_TYPE=Release` | `-Ofast` with LTO |
| `CMAKE_BUILD_TYPE=Release` and `ENABLE_SMALL=ON` | `-Os` with LTO |
| `CMAKE_BUILD_TYPE=Debug` | `-O0` |

STM32 files and the third-party kernels are fetched during configuration if missing. To change the version of an
already fetched kernel, run `deps/scripts/fetch_<name>.py --revision <rev>`.

Results are printed over semihosting, set the channel with `STK_STM32FX_TRACE`.

## sync

`sync-stk`, `sync-freertos` and `sync-threadx` measure the cost of synchronization primitives with the same CRC32
metric: the number of CRC32 executions done by 4 tasks in 1000 ms, so the more the better. Every test has its own time
window, the result of each is also shown as a share of `baseline` (CRC32 only, no synchronization) measured in the
same run. Build with `BENCHMARK_SYNC` (or `BENCHMARK_ALL`).

| Test | What it measures | STK | FreeRTOS | ThreadX |
|---|---|---|---|---|
| `baseline` | CRC32 only | | | |
| `mutex` | `Lock`+`Unlock`, private mutex per task, never blocks, fair (hand-off on unlock) | `sync::Mutex` (recursive) | n/a | `TX_MUTEX` (`TX_INHERIT`, recursive) |
| `fastmutex` | same, non-recursive | `sync::FastMutex` | n/a | n/a |
| `unfairmutex` | same, unfair (no hand-off, the unlocker may re-take the lock) | `sync::UnfairMutex` (recursive) | recursive mutex | n/a |
| `unfairfastmutex` | same, unfair and non-recursive | `sync::UnfairFastMutex` | mutex (non-recursive) | n/a |
| `event` | `Set`+`Wait`, private object per task, never blocks | `sync::Event` (auto-reset) | n/a | n/a |
| `eventflags` | `Set`+`Wait` (clear), private object per task, never blocks | `sync::EventFlags` | event group | `TX_EVENT_FLAGS_GROUP` |
| `semaphore` | `Signal`+`Wait`, private object per task, never blocks | `sync::Semaphore` | counting semaphore | `TX_SEMAPHORE` |
| `mutex-shared`, `fastmutex-shared`, `unfairmutex-shared`, `unfairfastmutex-shared` | all tasks contend for one mutex of the kind above, protected counter is verified | as the private tests | as the private tests | as the private tests |
| `event-handoff` | token ring, every CRC32 needs a wake-up and a task switch | `sync::Event` | n/a | n/a |
| `eventflags-handoff` | same | `sync::EventFlags` | event group | `TX_EVENT_FLAGS_GROUP` |
| `semaphore-handoff` | same | `sync::Semaphore` | counting semaphore | `TX_SEMAPHORE` |

Tests without a counterpart are skipped (`n/a`): FreeRTOS has no standalone event object and no mutex with hand-off
(its mutex is unfair), ThreadX has no standalone event object, no unfair mutex and no non-recursive mutex. The
`*-handoff` tests measure wake-up latency, not the cost of the API: only one task is runnable at a time.

## Fair comparison

- `BENCHMARK_NO_CHECKS` (default `ON`) switches off the run-time checks of every kernel, so that none of them pays for
  a check the others do not do: `STK_STACK_GUARD=0` (STK), `configASSERT` as no-op (FreeRTOS, `FreeRTOSConfig.h`),
  `TX_DISABLE_ERROR_CHECKING` and `TX_DISABLE_NOTIFY_CALLBACKS` (ThreadX, `tx_user.h`). Use `-DBENCHMARK_NO_CHECKS=OFF`
  to measure the kernels with their default checks. `STK_ASSERT` is compiled out in every non-Debug build. The Eclipse
  projects define `STK_BENCH_NO_CHECKS=1` and `STK_STACK_GUARD=0` in their settings (edit the symbols to change this).
- `BENCHMARK_PIN_HOT_CODE` (default `ON`, STM32 only) places the CRC32 workload (`Crc32Bench::Process`, the CRC functions and
  the CRC table) in the `.bench_hot` section of the linker script, right after the vector table, so it is at the
  same flash address (`0x08000200`) in every binary. The STM32 runs from flash through the ART accelerator (cache and
  prefetch), so the speed of a loop depends on its address and a kernel which is linked bigger or smaller would
  otherwise move the workload. The kernel code (tick, context switch) still sits at different addresses and shares the
  ART cache with the workload: to see how much the layout matters, link with several offsets
  (`-DBENCHMARK_HOT_OFFSET=0`, `16`, `32`, `48`, ...) and compare the spread of each kernel. The Eclipse projects
  define `STK_BENCH_PIN_HOT=1` and take the section from the same linker script; to shift it add
  `-Xlinker --defsym=BENCH_HOT_OFFSET=<bytes>` to the linker flags, before the `-T` options.
- `BENCHMARK_ALIGN_CODE` (default `16`, bytes, `0` = compiler default) compiles all C/C++ code of every kernel with
  `-falign-functions=N -falign-loops=N`. The ART accelerator reads flash in 16 byte lines, so a function which starts in
  the middle of a line costs extra fetches, and where a function starts differs between kernels. With 16 every function
  of the kernels and of the benchmark starts at a line boundary (the functions left unaligned are the precompiled newlib,
  HAL initialization, startup and trace code, none of which runs in the measurement); assembler code (ThreadX) keeps its
  own alignment. The Eclipse projects pass the same flags in "Other optimization flags" of their release configurations.
  Alignment adds some padding, so the size of the binaries grows a little.
- `sync-stk` convoy statistics (`-D_STK_BENCH_MUTEX_STATS=1`) are off by default: they add work to the STK lock path only.
- `perf-stk` uses round-robin (`RR_NSY`), `sync-stk` fixed-priority (`FP32_NSY`) scheduling; FreeRTOS and ThreadX are
  always priority-based, so `sync` is the closer comparison. Compare `perf` results with this in mind.
