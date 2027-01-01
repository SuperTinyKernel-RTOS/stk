// Never linked: build.rs compiles this file to assembly and reads the .ascii "->NAME value" lines (valid for GNU as and the clang integrated assembler).
#include "stk_rs_types.h"

#define STK_RS_CONST(name, value) __asm__ volatile(".ascii \"->" name " %c0\"" : : "i"(static_cast<int>(value)))
#define STK_RS_LAYOUT(name, ...) \
    static_assert(alignof(__VA_ARGS__) <= 8U, "alignment above 8 is not supported"); \
    STK_RS_CONST(name, sizeof(__VA_ARGS__))

void stk_rs_layout_probe()
{
    STK_RS_CONST("STACK_WORDS_MIN", stk::STACK_SIZE_MIN);
    STK_RS_CONST("MAX_TASKS", STK_RS_MAX_TASKS);
    STK_RS_LAYOUT("TASK", stk_rs::Task);
    STK_RS_LAYOUT("HIRES_CLOCK", stk::hw::HiResClock);
    STK_RS_LAYOUT("SPINLOCK", stk::hw::SpinLock);
    STK_RS_LAYOUT("TRIGGER", stk::time::PeriodicTrigger);
#if STK_RS_HAS_SYNC
    STK_RS_LAYOUT("MUTEX", stk::sync::Mutex);
    STK_RS_LAYOUT("SEMAPHORE", stk_rs::Semaphore);
    STK_RS_LAYOUT("EVENT", stk::sync::Event);
    STK_RS_LAYOUT("EVENT_FLAGS", stk_rs::EventFlags);
    STK_RS_LAYOUT("CONDVAR", stk::sync::ConditionVariable);
    STK_RS_LAYOUT("MSG_QUEUE", stk::sync::MessageQueue);
    STK_RS_LAYOUT("RWMUTEX", stk::sync::RWMutex);
    STK_RS_LAYOUT("BLOCK_POOL", stk::memory::BlockMemoryPool);
    STK_RS_LAYOUT("PIPE", stk::sync::Pipe);
    STK_RS_LAYOUT("BARRIER", stk::sync::Barrier);
    STK_RS_LAYOUT("FAST_MUTEX", stk::sync::FastMutex);
    STK_RS_LAYOUT("UNFAIR_MUTEX", stk::sync::UnfairMutex);
    STK_RS_LAYOUT("UNFAIR_FAST_MUTEX", stk::sync::UnfairFastMutex);
    STK_RS_LAYOUT("REENTRANT_SPINLOCK", stk::sync::SpinLock);
    STK_RS_LAYOUT("BYTE_POOL", stk::memory::BytePool);
    STK_RS_CONST("BYTE_POOL_ALIGN", stk::memory::BytePool::BLOCK_ALIGN);
    STK_RS_LAYOUT("SYNC_CONTEXT", stk_rs::EventFlags::SyncContext);
    STK_RS_LAYOUT("TIMER", stk_rs::Timer);
    STK_RS_LAYOUT("TIMER_HOST", stk::time::TimerHost);
    STK_RS_CONST("TIMER_HOST_TASKS", stk::time::TimerHost::TASK_COUNT);
#endif
}
