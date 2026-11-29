# Raspberry Pi RP2040/RP2350 target for SuperTinyKernel (STK)

Build settings, linker scripts and MPU start-up code for building STK applications on Raspberry Pi RP2040 (Cortex-M0+),
RP2350 (Cortex-M33, Hazard3 RISC-V) with the Pico SDK. It is the `deps/target/rpi` dependency of the STK repository.

Unlike the STM32 target, this directory has no start-up code, vector tables, exception handlers or C library back-end:
the **Pico SDK provides all of them** (`crt0`, vectors, `pico_stdlib`, CMSIS stub `cmsis_core`) and is vendored in the
repository. What lives here is the glue that makes the SDK build STK, plus the linker scripts and the MPU data
initialization which the SDK knows nothing about. SDK-level STK back-ends (`pico_async_context`, `pico_cyw43_arch`,
`pico_lwip`) are a separate component: see `deps/port/rpi`.

## Layout

```
rpi/
├── ProjectInclude.cmake       platform selection, CPU family, _STK_DEVICE_INC, interrupt handler names
├── ProjectIncludeLib.cmake    link-time part: cmsis_core + pico_stdlib
├── boards/
│   └── pico2_w/
│       ├── include/pico/config_autogen.h   board configuration header (PICO_CONFIG_HEADER_FILES, pico2_w)
│       ├── memmap_default.ld               SDK default layout (no STK sections)
│       ├── memmap_mpu.ld                   Arm, MPU regions (single image)
│       ├── memmap_mpu_riscv.ld             RISC-V Hazard3, PMP regions (single image)
│       ├── memmap_tz_sc.ld                 Arm TrustZone, Secure image
│       ├── memmap_tz_ns.ld                 Arm TrustZone, Non-Secure image
│       ├── pico_flash_region.ld            FLASH region of the single-image scripts
│       ├── pico_flash_region_tz_sc.ld      FLASH, FLASH_NSC, FLASH_NS regions (Secure)
│       └── pico_flash_region_tz_ns.ld      FLASH_NS region (Non-Secure)
└── src/
    └── mpu/
        └── stk_pico_mpu_init.c   FLASH->RAM copy / zero-fill of the STK MPU sections
```

## Build integration

| File | What it does |
|---|---|
| `ProjectInclude.cmake` | Included by the top-level `CMakeLists.txt` right after `pico_sdk_init()` when `-DVENDOR_RPI=ON`. Maps `PICO_PLATFORM` to the CPU family (`ARM` or `RISCV`), sets `_STK_DEVICE_INC` and the names of the SDK interrupt handlers STK takes over |
| `ProjectIncludeLib.cmake` | Included by `build/cmake/MakeExecutable.cmake` (same role as `ProjectIncludeLib.cmake` of the STM32 target). Appends `cmsis_core` (Arm only) and `pico_stdlib` to `TARGET_LIBS` |

Options:

| Option | Default | Meaning |
|---|---|---|
| `PICO_PLATFORM` | `rp2350-arm-s` | `rp2350-arm-s`, `rp2040` or `rp2350-riscv` (required, the configuration fails without it) |
| `PICO_BOARD` | `pico2_w` | board, see `boards/include/boards` of the Pico SDK |
| `PICO_NO_PICOTOOL` | `1` (set by the top-level) | use `0` to let the SDK fetch/build picotool for UF2 output |

Selected by `ProjectInclude.cmake` for the scheduler port:

| Platform | `_STK_DEVICE_INC` | `STK_SYSTICK_HANDLER` | `STK_PENDSV_HANDLER` | `STK_SVC_HANDLER` | Other |
|---|---|---|---|---|---|
| `rp2040` | `RP2040.h` | `isr_systick` | `isr_pendsv` | `isr_svcall` | `STK_MEMMANAGE_HANDLER=isr_memmanage`, `STK_HARDFAULT_HANDLER=isr_hardfault` |
| `rp2350-arm-s` | `RP2350.h` | `isr_systick` | `isr_pendsv` | `isr_svcall` | same as above |
| `rp2350-riscv` | `risc-v/encoding.h` | `isr_riscv_machine_timer` | – | `isr_riscv_machine_exception` | `STK_MSI_HANDLER=isr_riscv_machine_soft_irq` |

`pico_stdlib` is a set of INTERFACE libraries and must follow the STK library on the link line; `cmsis_core` provides
`SystemCoreClock`, which the Arm scheduler port reads.

> **RISC-V.** `rp2350-riscv` configures with a warning: the Hazard3 port needs a hand-written `stk_config.h` (see
> `stk/include/arch/risc-v/README.md`), this configuration is not covered by the CMake examples.

## Linker scripts

The Pico SDK selects its linker script with `pico_set_linker_script()`. The scripts here are based on the SDK's RP2350
memory map (`memmap_default.ld`) and add the sections and boundary symbols STK needs for MPU/PMP task isolation and for a
TrustZone Secure / Non-Secure split. Pick **one** layout per firmware image (for TrustZone build two images, one linked
with each script). Each `memmap_*.ld` `INCLUDE`s its matching `pico_flash_region*.ld`, so keep the files together in the
same directory.

| Script | Flash region file | Use for |
|---|---|---|
| `memmap_default.ld` | `pico_flash_region.ld` | Reference: the SDK layout without STK sections. `FLASH` = 4 MB at `0x10000000`, `RAM` = 512 KB at `0x20000000` |
| `memmap_mpu.ld` | `pico_flash_region.ld` | Single-image Arm build, MPU-sandboxed tasks, no TrustZone. Same memory map as above |
| `memmap_mpu_riscv.ld` | `pico_flash_region.ld` | Single-image RISC-V Hazard3 build, PMP-sandboxed tasks. Same memory map as above |
| `memmap_tz_sc.ld` | `pico_flash_region_tz_sc.ld` | TrustZone **Secure** image. `FLASH` = 2 MB, `FLASH_NSC` = 4 KB at `0x10200000`, `RAM_S` = 256 KB |
| `memmap_tz_ns.ld` | `pico_flash_region_tz_ns.ld` | TrustZone **Non-Secure** image. `FLASH_NS` = 2044 KB at `0x10201000`, `RAM_NS` = 248 KB at `0x20040000`, NS stacks in `SCRATCH_X`/`SCRATCH_Y` at the top of RAM |

All scripts keep the SDK's `SCRATCH_X`/`SCRATCH_Y` stacks (4 KB each). The flash layouts assume a **4 MB** RP2350 flash;
adjust the `LENGTH` values in the `pico_flash_region*.ld` files for other sizes. The scripts live under
`boards/<board>/`; add a sibling folder for another board with a different flash size.

### MPU sections (Arm: `memmap_mpu.ld`, `memmap_tz_sc.ld`, `memmap_tz_ns.ld`)

Gather the memory shared by MPU-sandboxed tasks into contiguous blocks, so each can be covered by a single ARMv8-M MPU
region. Application code does not name the sections: place data into them with the STK macros; the linker exports the
boundary symbols that STK's static MPU table (`OnConfigureMpu()`) or per-task regions (`GetMpuRegions()`) consume.

| Macro | Section | Exported symbols |
|---|---|---|
| `STK_MPU_SHARED_CODE_SECTION` | `.stk_mpu_shared_code` (flash, XIP, RX) | `__stk_mpu_shared_code_start` / `_end` |
| – | RAM-resident code inside `.data` | `__stk_mpu_ram_text_start` / `_end` |
| `STK_MPU_SHARED_DATA_SECTION` | `.stk_mpu_shared_data` (RAM, loaded from flash) | `__stk_mpu_shared_data_start` / `_end`, `__stk_mpu_shared_data_source__` |
| `STK_MPU_SHARED_BSS_SECTION` | `.stk_mpu_shared_bss` (RAM, `NOLOAD`) | `__stk_mpu_shared_bss_start` / `_end` |

`.stk_mpu_shared_data` and `.stk_mpu_shared_bss` sit back-to-back so they form one RW, execute-never region. Region
bases and ends are aligned to 32 bytes, as the ARMv8-M MPU requires.

### PMP windows: `memmap_mpu_riscv.ld`

RISC-V PMP regions used by STK are NAPOT only (power-of-two size, base aligned to the size), so unlike the Arm script
every window is padded to a fixed, tunable power-of-two size and aligned to it: one window is one PMP entry, and the
unused tail is inert padding still covered by the region. Symbol names and window semantics match `stk-mpu.ld` (QEMU
RISC-V); the RP2350 adds the RAM-text window.

| Region | Memory | Access (priv/user) | Default window | Tune with |
|---|---|---|---|---|
| user ROM block (`.text`, `.rodata`, shared code inside) | flash | RX / RX | 512 KiB | `STK_MPU_ROM_WINDOW` |
| `.stk_mpu_shared_code` (inside the user ROM block) | flash | RX / RX | 8 KiB | `STK_MPU_SHARED_CODE_WINDOW` |
| `.stk_mpu_kernel_code` (pinned right after the user ROM block) | flash | RX / – | 2 KiB | `STK_MPU_KERNEL_CODE_WINDOW` |
| RAM text and its `.rodata` (in `.data`) | RAM | RX / RX | 8 KiB | `STK_MPU_RAM_TEXT_WINDOW` |
| `.stk_mpu_shared_data` + `_bss` | RAM | RW / RW, no exec | 4 KiB | `STK_MPU_SHARED_RAM_WINDOW` |
| `.stk_mpu_kernel_data` + `_bss` | RAM | RW / –, no exec | 8 KiB | `STK_MPU_KERNEL_RAM_WINDOW` |

Each window must equal the size given to its PMP entry in `OnConfigureMpu()` (use `end - start`, never the content
size). Power-of-two, alignment and overflow are checked at link time; re-tune to the smallest power of two that fits,
using the map file. Additional symbols: `__stk_mpu_user_rom_start` / `_end`, `__stk_mpu_kernel_code_start` / `_end`,
`__stk_mpu_kernel_data_start` / `_end`, `__stk_mpu_kernel_data_source__`, `__stk_mpu_kernel_bss_start` / `_end`. The data
and bss halves of a window share one PMP entry: `[__stk_mpu_xxx_data_start, __stk_mpu_xxx_bss_end)`.

Because the kernel code window is pinned after the user ROM block, the binary is padded up to the ROM window size: keep
`STK_MPU_ROM_WINDOW` as small as the firmware allows.

Options (`--defsym`):

```
-Xlinker --defsym=STK_MPU_ROM_WINDOW=0x20000
```

> **Order matters.** GNU ld applies options in command-line order, so `--defsym` must come **before** the linker script
> (`-T` / `pico_set_linker_script()`), otherwise it is silently ignored.

### TrustZone notes

- The MPU sections are a mechanism **separate from TrustZone**: the MPU isolates tasks from each other *within* a world,
  while the SAU separates the Secure world from the Non-Secure one. The Secure and Non-Secure images each have their own,
  non-overlapping `stk_mpu_*` sections (in `FLASH` / `RAM_S` and in `FLASH_NS` / `RAM_NS` respectively).
- `memmap_tz_sc.ld` exports the SAU boundary symbols (`__sgstubs_start/_end`, `__nsc_start/_end`,
  `__ns_flash_start/_end`, `__ns_ram_start/_end`, `__ns_scratch_start/_end`) used by the application to program the SAU
  before branching into the Non-Secure image. `.gnu.sgstubs` (the auto-generated `cmse_nonsecure_entry` veneers, built
  with `-mcmse`) is placed in `FLASH_NSC`.
- `FLASH_NSC` must be a **power-of-two length** and 256-byte aligned to satisfy SAU constraints: do not change its 4 KB
  size to a non-power-of-2.
- `__ns_flash_start` is the `ORIGIN` of `FLASH_NS` in the Non-Secure image: keep `pico_flash_region_tz_sc.ld` and
  `pico_flash_region_tz_ns.ld` consistent.
- `__ns_scratch_start/_end` are hardcoded in `memmap_tz_sc.ld` (it does not include the NS flash region file) and
  mirrored in `memmap_tz_ns.ld`; keep both, and the `SCRATCH_X`/`SCRATCH_Y` origins, in sync by hand.
- Vector tables are aligned to 128 bytes in both TrustZone scripts.

## MPU data initialization: `stk_pico_mpu_init.c`

The Pico SDK's runtime does not know the `.stk_mpu_*_data` / `.stk_mpu_*_bss` sections, so their FLASH->RAM copy and
zero-fill has to be done by the application. `src/mpu/stk_pico_mpu_init.c` does it for the shared window
(`__stk_mpu_shared_data_*` / `__stk_mpu_shared_bss_*`) and, on RISC-V, for the kernel window as well
(`__stk_mpu_kernel_data_*` / `__stk_mpu_kernel_bss_*`), where the driver keeps its state (e.g. `g_StkLastPanicId`,
`s_StkPlatformContext`). Add the file to the application when it is linked with one of the MPU/PMP/TrustZone scripts.

It must run before any C++ static constructor, otherwise globals living in those sections would be constructed on top of
uninitialized memory. The function is registered with `PICO_RUNTIME_INIT_FUNC(stk_init_mpu_memory, "00100")`, which puts
it into the SDK's `preinit_array` that the runtime runs before `init_array`. The alternative, kept in the file as a
comment, is `__attribute__((constructor(101)))`: 101 is the highest priority available to user code.

The Arm scripts have no kernel data window, so only the shared window is initialized there.

## Requirements

- Pico SDK (vendored in the repository) and `-DVENDOR_RPI=ON` at the top level.
- `PICO_PLATFORM` set (`rp2350-arm-s` by default).
- A script of this directory only for MPU/PMP/TrustZone builds; otherwise the SDK's default linker script is used (always the case on RP2040, which has no script here).
