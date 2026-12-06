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
| `CMAKE_BUILD_TYPE=Release` | `-Ofast` with LTO |
| `CMAKE_BUILD_TYPE=Release` and `ENABLE_SMALL=ON` | `-Os` with LTO |
| `CMAKE_BUILD_TYPE=Debug` | `-O0` |

STM32 files and the third-party kernels are fetched during configuration if missing. To change the version of an
already fetched kernel, run `deps/scripts/fetch_<name>.py --revision <rev>`.

Results are printed over semihosting, set the channel with `STK_STM32FX_TRACE`.
