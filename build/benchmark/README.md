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
| `BENCHMARK_SYNC` | build the `sync` benchmark (`sync-stk`, `sync-freertos`) instead of `BENCHMARK_ALL` |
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
| `mutex` | `Lock`+`Unlock`, private mutex per task, never blocks | `sync::Mutex` (recursive) | recursive mutex | `TX_MUTEX` (`TX_INHERIT`) |
| `event` | `Set`+`Wait`, private object per task, never blocks | `sync::Event` (auto-reset) | n/a | n/a |
| `eventflags` | `Set`+`Wait` (clear), private object per task, never blocks | `sync::EventFlags` | event group | `TX_EVENT_FLAGS_GROUP` |
| `semaphore` | `Signal`+`Wait`, private object per task, never blocks | `sync::Semaphore` | counting semaphore | `TX_SEMAPHORE` |
| `mutex-shared` | all tasks contend for one mutex, protected counter is verified | `sync::Mutex` | recursive mutex | `TX_MUTEX` |
| `event-handoff` | token ring, every CRC32 needs a wake-up and a task switch | `sync::Event` | n/a | n/a |
| `eventflags-handoff` | same | `sync::EventFlags` | event group | `TX_EVENT_FLAGS_GROUP` |
| `semaphore-handoff` | same | `sync::Semaphore` | counting semaphore | `TX_SEMAPHORE` |

FreeRTOS and ThreadX have no standalone event object, therefore `event` tests are skipped there (`n/a`).
The `*-handoff` tests measure wake-up latency, not the cost of the API: only one task is runnable at a time.
