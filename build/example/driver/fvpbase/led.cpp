/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

 #include <stdio.h>
#include <stdint.h>
#include "../led.h"

using namespace bsp;

// ---------------------------------------------------------------------------
namespace {
// ---------------------------------------------------------------------------

// Versatile Express SYS_LED register address on Arm FVP Base (bits [7:0] map to S6LED0..7)
constexpr uintptr_t FVP_SYSREGS_BASE = 0x9C010000ULL;
constexpr uintptr_t FVP_SYS_LED_ADDR = FVP_SYSREGS_BASE + 0x08UL; // SYS_LED_REG
constexpr uint32_t  FVP_LED_INVALID  = 0xFFFFFFFFU;

volatile uint32_t *const SYS_LED_REG = reinterpret_cast<volatile uint32_t *>(FVP_SYS_LED_ADDR);

uint32_t s_LedShadow = 0U;

uint32_t Led_GetMask(Led::Id led)
{
    /*
        FVP Label  SYS_LED Bit   Physical VE LED  Color
        S6LED0     Bit 0 (0x01)  D14              Red
        S6LED1     Bit 1 (0x02)  D15              Yellow
        S6LED2     Bit 2 (0x04)  D16              Orange
        S6LED3     Bit 3 (0x08)  D17              Green
        S6LED4     Bit 4 (0x10)  D18              Red
        S6LED5     Bit 5 (0x20)  D19              Orange
        S6LED6     Bit 6 (0x40)  D20              Yellow
        S6LED7     Bit 7 (0x80)  D21              Green
    */
    switch (led)
    {
    case Led::RED:    return 0x01;
    case Led::ORANGE: return 0x04;
    case Led::GREEN:  return 0x08;
    case Led::BLUE:   return 0x02; // replace with yellow
    default:
        return FVP_LED_INVALID;
    }
}

void Led_WriteRegister(uint32_t value)
{
    (*SYS_LED_REG) = (value & 0xFFU); // 32-bit MMIO write (STR Wn)
}

// ---------------------------------------------------------------------------
} // namespace
// ---------------------------------------------------------------------------

void Led::Init(Id led, bool init_state)
{
    const uint32_t mask = Led_GetMask(led);

    if (FVP_LED_INVALID != mask)
    {
        Set(led, init_state);
    }
}

void Led::Set(Id led, bool state)
{
    const uint32_t mask = Led_GetMask(led);

    if (FVP_LED_INVALID != mask)
    {
        if (state)
        {
            s_LedShadow |= mask;
        }
        else
        {
            s_LedShadow &= ~mask;
        }

        Led_WriteRegister(s_LedShadow);
    }
}
