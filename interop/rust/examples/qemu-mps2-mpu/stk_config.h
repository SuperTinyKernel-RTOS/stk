#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

#include "device.h"
#define _STK_ARCH_ARM_CORTEX_M

// STK_MPU and STK_MPU_STACK_GUARD are set by the cargo features
#define STK_MPU_TASK_REGIONS      (4U) // up to 3 regions of the task and the stack guard
#define STK_USE_MEMMANAGE_HANDLER (1)  // EventOverrider::on_exception

// ARMv7-M with the stack guard: every stack is a power of two, the minimum of FPU builds (96 words) is not
#if defined(__ARM_FP)
    #define STK_STACK_SIZE_MIN (128U)
#endif

#endif
