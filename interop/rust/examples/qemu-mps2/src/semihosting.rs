use core::arch::asm;
use core::fmt;

unsafe fn call(op: u32, arg: *const u8) {
    // SAFETY: semihosting trap, handled by the debugger/emulator
    unsafe { asm!("bkpt 0xab", inout("r0") op => _, in("r1") arg, options(nostack)) }
}

/// The core clock of the mps2-an385.
pub const CORE_CLOCK: u32 = 25_000_000;

pub fn init() {}

pub struct Out;

impl fmt::Write for Out {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        for b in s.bytes() {
            // SAFETY: SYS_WRITEC reads one byte
            unsafe { call(0x03, &b) };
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

pub fn exit(code: u32) -> ! {
    let block = [0x2_0026u32, code];
    loop {
        // SAFETY: SYS_EXIT_EXTENDED reads two words
        unsafe { call(0x20, block.as_ptr().cast()) };
    }
}
