//! Per-task thread-local storage (`stk::hw::GetTls` / `SetTls`, feature `tls`).
//!
//! STK provides one pointer-sized slot per task. Here it holds a reference to a [`Local`], which carries its
//! type, so that code expecting another type gets `None` instead of a wrong reference.
//!
//! ```ignore
//! struct Context { errors: AtomicU32 }
//! static MINE: Context = Context { errors: AtomicU32::new(0) };
//! static SLOT: Local = Local::new(&MINE);
//!
//! stk::tls::set(&SLOT);                        // in the task which owns it
//! let ctx = stk::tls::get::<Context>();        // anywhere further down the call chain
//! ```
//!
//! Without an MPU-aware setup STK supports the memory-based slot in privileged tasks only. In a dynamic kernel a
//! task added into a previously used kernel slot may see the value of its predecessor until it calls [`set`].
use crate::ffi;
use core::any::Any;

/// A value which can be made current for a task.
pub struct Local {
    value: &'static (dyn Any + Send + Sync),
}

impl Local {
    pub const fn new(value: &'static (dyn Any + Send + Sync)) -> Self {
        Self { value }
    }
}

/// Makes `local` current for the calling task. `false` outside of a task (ISR, kernel not running).
pub fn set(local: &'static Local) -> bool {
    // SAFETY: the slot only ever holds 0 or a &'static Local
    unsafe { ffi::stk_rs_tls_set(local as *const Local as usize) }
}

/// Empties the slot of the calling task.
pub fn clear() -> bool {
    // SAFETY: as above
    unsafe { ffi::stk_rs_tls_set(0) }
}

/// The value of the calling task, if one of type `T` is set.
pub fn get<T: Any>() -> Option<&'static T> {
    // SAFETY: plain read
    let slot = unsafe { ffi::stk_rs_tls_get() } as *const Local;
    // SAFETY: the slot holds 0 or a &'static Local, written by `set`
    let local: &'static Local = unsafe { slot.as_ref() }?;
    local.value.downcast_ref::<T>()
}
