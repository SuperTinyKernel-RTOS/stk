#ifndef STK_CONFIG_H_
#define STK_CONFIG_H_

#include "device.h"
#define _STK_ARCH_ARM_CORTEX_M

// one kernel per core (AMP)
#define STK_ARCH_CPU_COUNT 2
// CPU_IDENTITY of the SSE-200 subsystem: 0 or 1
#define STK_ARCH_GET_CPU_ID() (*reinterpret_cast<volatile uint32_t *>(0x5001F000UL))

#endif
