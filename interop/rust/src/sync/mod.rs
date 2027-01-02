//! Synchronization primitives (`stk::sync`). Place each into a [`crate::Static`].
mod spinlock;
pub use spinlock::{SpinLock, SpinLockGuard};

#[cfg(feature = "sync")]
mod barrier;
#[cfg(feature = "sync")]
mod fastmutex;
#[cfg(feature = "sync")]
mod mutex;
#[cfg(feature = "sync")]
mod pipe;
#[cfg(feature = "sync")]
mod queue;
#[cfg(feature = "sync")]
mod reentrant;
#[cfg(feature = "sync")]
mod rwlock;
#[cfg(feature = "sync")]
mod signal;
#[cfg(feature = "sync")]
mod unfair;

#[cfg(feature = "sync")]
pub use barrier::Barrier;
#[cfg(feature = "sync")]
pub use fastmutex::{FastMutex, FastMutexGuard};
#[cfg(feature = "sync")]
pub use mutex::{Condvar, CondvarGuard, Mutex, MutexGuard};
#[cfg(feature = "sync")]
pub use pipe::Pipe;
#[cfg(feature = "sync")]
pub use queue::Queue;
#[cfg(feature = "sync")]
pub use reentrant::{ReentrantSpinLock, ReentrantSpinLockGuard};
#[cfg(feature = "sync")]
pub use rwlock::{ReadGuard, RwLock, WriteGuard};
#[cfg(feature = "sync")]
pub use signal::{Event, EventFlags, FlagsOptions, Semaphore, SyncContext};
#[cfg(feature = "sync")]
pub use unfair::{UnfairFastMutex, UnfairFastMutexGuard, UnfairMutex, UnfairMutexGuard};
