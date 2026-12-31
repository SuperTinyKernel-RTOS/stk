//! The four user LEDs of the STM32F4-Discovery: LD3..LD6 on PD12..PD15.

use core::ptr::{read_volatile, write_volatile};

const RCC_AHB1ENR: *mut u32 = 0x4002_3830 as *mut u32;
const GPIOD_MODER: *mut u32 = 0x4002_0C00 as *mut u32;
const GPIOD_BSRR: *mut u32 = 0x4002_0C18 as *mut u32;

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Led {
    Green = 12,
    Orange = 13,
    Red = 14,
    Blue = 15,
}

/// Configures PD12..PD15 as push-pull outputs, all off. Call once, before the kernel starts.
pub fn init() {
    // SAFETY: STM32F407 registers; nothing else runs yet, so read-modify-write is not interrupted
    unsafe {
        write_volatile(RCC_AHB1ENR, read_volatile(RCC_AHB1ENR) | (1 << 3)); // GPIOD clock
        let _ = read_volatile(RCC_AHB1ENR); // the clock needs a moment before the port is accessed
        let moder = read_volatile(GPIOD_MODER) & !0xFF00_0000;
        write_volatile(GPIOD_MODER, moder | 0x5500_0000); // general purpose output
        write_volatile(GPIOD_BSRR, 0xF000_0000);
    }
}

/// Lights `led` and switches the other three off in one atomic register write.
pub fn switch_on_exclusive(led: Led) {
    let on = 1u32 << led as u32;
    let off = (0xF000 & !on) << 16;
    // SAFETY: BSRR is write-only and changes only the addressed pins
    unsafe { write_volatile(GPIOD_BSRR, on | off) };
}

/// Lights all four LEDs (fault indication).
pub fn all_on() {
    // SAFETY: as above
    unsafe { write_volatile(GPIOD_BSRR, 0x0000_F000) };
}
