// Minimal CMSIS device header of the Arm MPS2 boards (AN385: Cortex-M3, AN386: Cortex-M4) emulated by QEMU.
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
    SVCall_IRQn         = -5,
    DebugMonitor_IRQn   = -4,
    PendSV_IRQn         = -2,
    SysTick_IRQn        = -1
} IRQn_Type;

#define __MPU_PRESENT          1U
#define __VTOR_PRESENT         1U
#define __NVIC_PRIO_BITS       3U
#define __Vendor_SysTickConfig 0U

#if defined(__ARM_ARCH_7EM__)
#if defined(__ARM_FP)
#define __FPU_PRESENT 1U
#endif
#include <core_cm4.h>
#elif defined(__ARM_ARCH_6M__)
#include <core_cm0.h> // core_cm0plus.h of CMSIS 5 does not compile with the STK port
#else
#include <core_cm3.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif
extern uint32_t SystemCoreClock;
#ifdef __cplusplus
}
#endif

#endif
