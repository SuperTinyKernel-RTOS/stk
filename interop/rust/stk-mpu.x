/* Memory sections of STK with the MPU (cargo feature `mpu`), for firmware based on cortex-m-rt.
 * Add "INCLUDE stk-mpu.x" to memory.x (works with LLD and GNU ld) and call stk::mpu::init_memory() first in main.
 *
 * Every section fills a window which is a power of two and aligned to its size, so that one MPU region covers
 * exactly it (ARMv7-M requires this). Other sizes: -C link-arg=--defsym=STK_MPU_SHARED_RAM_WINDOW=0x2000
 */
__stk_mpu_shared_code_window = DEFINED(STK_MPU_SHARED_CODE_WINDOW) ? STK_MPU_SHARED_CODE_WINDOW : 0x2000;
__stk_mpu_kernel_code_window = DEFINED(STK_MPU_KERNEL_CODE_WINDOW) ? STK_MPU_KERNEL_CODE_WINDOW : 0x1000;
__stk_mpu_shared_ram_window  = DEFINED(STK_MPU_SHARED_RAM_WINDOW)  ? STK_MPU_SHARED_RAM_WINDOW  : 0x4000;
__stk_mpu_kernel_ram_window  = DEFINED(STK_MPU_KERNEL_RAM_WINDOW)  ? STK_MPU_KERNEL_RAM_WINDOW  : 0x1000;

SECTIONS
{
    .stk_mpu_shared_code : ALIGN(__stk_mpu_shared_code_window)
    {
        __stk_mpu_shared_code_start = .;
        KEEP(*(.stk_mpu_shared_code .stk_mpu_shared_code.*));
        __stk_mpu_shared_code_used = .;
        . = ALIGN(__stk_mpu_shared_code_window);
        __stk_mpu_shared_code_end = .;
    } > FLASH

    .stk_mpu_kernel_code : ALIGN(__stk_mpu_kernel_code_window)
    {
        __stk_mpu_kernel_code_start = .;
        *(.stk_mpu_kernel_code .stk_mpu_kernel_code.*);
        __stk_mpu_kernel_code_used = .;
        . = ALIGN(__stk_mpu_kernel_code_window);
        __stk_mpu_kernel_code_end = .;
    } > FLASH
} INSERT AFTER .rodata;

/* RAM: after everything which cortex-m-rt initializes, before the heap (__sheap) */
SECTIONS
{
    .stk_mpu_shared_data : ALIGN(__stk_mpu_shared_ram_window)
    {
        __stk_mpu_shared_data_start = .;
        *(.stk_mpu_shared_data .stk_mpu_shared_data.*);
        . = ALIGN(4);
        __stk_mpu_shared_data_raw_end = .;
        __stk_mpu_shared_bss_start = .;
        *(.stk_mpu_shared_bss .stk_mpu_shared_bss.*);
        . = ALIGN(4);
        __stk_mpu_shared_bss_end = .;
        . = ALIGN(__stk_mpu_shared_ram_window);
        __stk_mpu_shared_data_end = .;
    } > RAM AT > FLASH

    .stk_mpu_kernel_data : ALIGN(__stk_mpu_kernel_ram_window)
    {
        __stk_mpu_kernel_data_start = .;
        *(.stk_mpu_kernel_data .stk_mpu_kernel_data.*);
        . = ALIGN(4);
        __stk_mpu_kernel_data_raw_end = .;
        __stk_mpu_kernel_bss_start = .;
        *(.stk_mpu_kernel_bss .stk_mpu_kernel_bss.*);
        . = ALIGN(4);
        __stk_mpu_kernel_bss_end = .;
        . = ALIGN(__stk_mpu_kernel_ram_window);
        __stk_mpu_kernel_data_end = .;
    } > RAM AT > FLASH
} INSERT AFTER .uninit;

__stk_mpu_shared_data_load = LOADADDR(.stk_mpu_shared_data);
__stk_mpu_kernel_data_load = LOADADDR(.stk_mpu_kernel_data);
ASSERT(__stk_mpu_shared_code_used - __stk_mpu_shared_code_start <= __stk_mpu_shared_code_window, "STK: .stk_mpu_shared_code does not fit into its MPU window")
ASSERT(__stk_mpu_kernel_code_used - __stk_mpu_kernel_code_start <= __stk_mpu_kernel_code_window, "STK: .stk_mpu_kernel_code does not fit into its MPU window")
ASSERT(__stk_mpu_shared_bss_end - __stk_mpu_shared_data_start <= __stk_mpu_shared_ram_window, "STK: .stk_mpu_shared_data does not fit into its MPU window")
ASSERT(__stk_mpu_kernel_bss_end - __stk_mpu_kernel_data_start <= __stk_mpu_kernel_ram_window, "STK: .stk_mpu_kernel_data does not fit into its MPU window")
