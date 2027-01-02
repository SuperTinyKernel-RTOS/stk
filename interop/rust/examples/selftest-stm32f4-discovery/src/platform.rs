//! STM32F4-Discovery side of the self-test.
//!
//! The result is shown on the LEDs: orange while running, then green (all tests
//! passed) or red (a check failed, a panic or a HardFault). With a debugger
//! attached, or with the `qemu` feature, the log and the exit code are also sent
//! out by semihosting.

use core::arch::asm;
use core::fmt;
use core::ptr::read_volatile;
use core::sync::atomic::{AtomicBool, Ordering::Relaxed};

#[allow(dead_code)]
#[path = "../../blinky-stm32f4-discovery/src/board.rs"]
mod board;

use board::Led;

/// HSI, the clock after reset.
pub const CORE_CLOCK: u32 = 16_000_000;

/// `bkpt` without a debugger is a HardFault, so semihosting is used only with one.
static DEBUGGER: AtomicBool = AtomicBool::new(false);

/// Call first, while still privileged.
pub fn init() {
    const DHCSR: *const u32 = 0xE000_EDF0 as *const u32;
    const C_DEBUGEN: u32 = 1;
    // SAFETY: a read of the debug status register; unprivileged code may not do
    // it, hence the cached flag
    let attached = unsafe { read_volatile(DHCSR) } & C_DEBUGEN != 0;
    DEBUGGER.store(attached || cfg!(feature = "qemu"), Relaxed);
    board::init();
    board::switch_on_exclusive(Led::Orange);
}

unsafe fn call(op: u32, arg: *const u8) {
    // SAFETY: semihosting trap, handled by the debugger
    unsafe { asm!("bkpt 0xab", inout("r0") op => _, in("r1") arg, options(nostack)) }
}

pub struct Out;

impl fmt::Write for Out {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        if !DEBUGGER.load(Relaxed) {
            return Ok(());
        }
        // strings, not bytes: every trap halts the core for a probe round trip
        for chunk in s.as_bytes().chunks(31) {
            let mut text = [0u8; 32];
            text[..chunk.len()].copy_from_slice(chunk);
            // SAFETY: SYS_WRITE0 reads up to the terminating zero
            unsafe { call(0x04, text.as_ptr()) };
        }
        Ok(())
    }
}

#[macro_export]
macro_rules! println {
    ($($t:tt)*) => {{
        use core::fmt::Write as _;
        let _ = writeln!($crate::platform::Out, $($t)*);
    }};
}

/// Shows the result and ends the debug session, if there is one.
pub fn exit(code: u32) -> ! {
    board::switch_on_exclusive(if code == 0 { Led::Green } else { Led::Red });
    if DEBUGGER.load(Relaxed) {
        // SYS_EXIT, the one every host knows, passes a reason and not a status:
        // ApplicationExit is success, RunTimeErrorUnknown is failure
        let reason: usize = if code == 0 { 0x2_0026 } else { 0x2_0023 };
        // SAFETY: the reason is passed by value, no memory is read
        unsafe { call(0x18, reason as *const u8) };
    }
    loop {
        core::hint::spin_loop();
    }
}

#[cortex_m_rt::exception]
unsafe fn HardFault(_frame: &cortex_m_rt::ExceptionFrame) -> ! {
    exit(4)
}
