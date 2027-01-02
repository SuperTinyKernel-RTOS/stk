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
    STK_RS_CONST("CPU_COUNT", STK_ARCH_CPU_COUNT);
    STK_RS_LAYOUT("TASK", stk_rs::Task);
    STK_RS_LAYOUT("HIRES_CLOCK", stk::hw::HiResClock);
    STK_RS_LAYOUT("SPINLOCK", stk::hw::SpinLock);
    STK_RS_LAYOUT("TRIGGER", stk::time::PeriodicTrigger);
#if STK_MPU
    using namespace stk::hw::mpu;
    STK_RS_CONST("MPU_ARMV8M", STK_ARCH_ARMV8_M);
#if defined(STK_USE_MEMMANAGE_HANDLER) && STK_USE_MEMMANAGE_HANDLER
    STK_RS_CONST("MPU_MEMMANAGE", 1);
#else
    STK_RS_CONST("MPU_MEMMANAGE", 0);
#endif
    STK_RS_CONST("MPU_TASK_REGIONS", STK_MPU_TASK_REGIONS);
    STK_RS_CONST("MPU_REGION", sizeof(stk::MpuRegionConfig));
    STK_RS_CONST("MPU_ACCESS_PRIV_RW_USER_NO", ACCESS_PRIV_RW_USER_NO);
    STK_RS_CONST("MPU_ACCESS_FULL", ACCESS_FULL);
    STK_RS_CONST("MPU_ACCESS_PRIV_RO_USER_NO", ACCESS_PRIV_RO_USER_NO);
    STK_RS_CONST("MPU_ACCESS_PRIV_RO_USER_RO", ACCESS_PRIV_RO_USER_RO);
#if !STK_ARCH_ARMV8_M
    STK_RS_CONST("MPU_ACCESS_NONE", ACCESS_HW_NO_ACCESS);
    STK_RS_CONST("MPU_ACCESS_PRIV_RW_USER_RO", ACCESS_PRIV_RW_USER_RO);
#endif
    STK_RS_CONST("MPU_EXEC_ALLOWED", EXEC_ALLOWED);
    STK_RS_CONST("MPU_EXEC_NEVER", EXEC_NEVER);
    STK_RS_CONST("MPU_TYPE_STRONGLY_ORDERED", TYPE_STRONGLY_ORDERED);
    STK_RS_CONST("MPU_TYPE_DEVICE", TYPE_DEVICE);
    STK_RS_CONST("MPU_TYPE_NORMAL_NON_CACHE", TYPE_NORMAL_NON_CACHE);
    STK_RS_CONST("MPU_TYPE_NORMAL_CACHEABLE", TYPE_NORMAL_CACHEABLE);
    STK_RS_CONST("MPU_SHARE_NON", SHARE_NON);
    STK_RS_CONST("MPU_SHARE_OUTER", SHARE_OUTER);
    STK_RS_CONST("MPU_SHARE_INNER", SHARE_INNER);
    STK_RS_CONST("MPU_CFG_PRIVILEGED_BG_MEM", MPU_CFG_PRIVILEGED_BG_MEM);
    STK_RS_CONST("MPU_CFG_IN_FAULTS", MPU_CFG_IN_FAULTS);
    STK_RS_CONST("MPU_CFG_CLEAR_ON_INIT", MPU_CFG_CLEAR_ON_INIT);
#endif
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
    // its task stacks are over-aligned with the MPU stack guard, build.rs generates a matching Rust type
    STK_RS_CONST("TIMER_HOST", sizeof(stk::time::TimerHost));
    STK_RS_CONST("TIMER_HOST_ALIGN", alignof(stk::time::TimerHost));
    STK_RS_CONST("TIMER_HOST_TASKS", stk::time::TimerHost::TASK_COUNT);
#endif
}
