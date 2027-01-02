// Minimal CMSIS device header of the Arm MPS2-AN521 (two Cortex-M33 cores) emulated by QEMU.
#ifndef DEVICE_H_
#define DEVICE_H_

#include <stdint.h>

typedef enum IRQn
{
    NonMaskableInt_IRQn = -14,
    HardFault_IRQn      = -13,
    MemoryManagement_IRQn = -12,
    BusFault_IRQn       = -11,
    UsageFault_IRQn     = -10,
    SecureFault_IRQn    = -9,
    SVCall_IRQn         = -5,
    DebugMonitor_IRQn   = -4,
    PendSV_IRQn         = -2,
    SysTick_IRQn        = -1
} IRQn_Type;

#define __MPU_PRESENT          1U
#define __VTOR_PRESENT         1U
#define __NVIC_PRIO_BITS       3U
#define __Vendor_SysTickConfig 0U
#define __DSP_PRESENT          1U
#define __SAUREGION_PRESENT    1U

#include <core_cm33.h>

#ifdef __cplusplus
extern "C" {
#endif
extern uint32_t SystemCoreClock;
#ifdef __cplusplus
}
#endif

#endif
