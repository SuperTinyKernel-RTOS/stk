# 
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
# 
#  Source: https://github.com/SuperTinyKernel-RTOS
# 
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
# 

project(test)

option(TEST_GENERIC    "build test: Generic"                                      ON)
option(TEST_SYSVIEW    "build test: SEGGER SystemView trace (platform-dependent, needs ENABLE_SEGGER_SYSVIEW)" OFF)
option(TEST_SWITCH     "build test: Switch (platform-dependent)"                  OFF)
option(TEST_CHAIN      "build test: Chain (platform-dependent)"                   OFF)
option(TEST_SLEEP      "build test: Sleep (platform-dependent)"                   OFF)
option(TEST_YIELD      "build test: Yield (platform-dependent)"                   OFF)
option(TEST_HRT        "build test: HRT (platform-dependent)"                     OFF)
option(TEST_KERNEL     "build test: Kernel (platform-dependent)"                  OFF)
option(TEST_MUTEX      "build test: sync::Mutex (platform-dependent)"             OFF)
option(TEST_MUTEXPRIO  "build test: sync::Mutex/sync::UnfairMutex priority inheritance (platform-dependent)" OFF)
option(TEST_FASTMUTEX  "build test: sync::FastMutex (platform-dependent)"         OFF)
option(TEST_UNFAIRMUTEX     "build test: sync::UnfairMutex (platform-dependent)"     OFF)
option(TEST_UNFAIRFASTMUTEX "build test: sync::UnfairFastMutex (platform-dependent)" OFF)
option(TEST_SEMAPHORE  "build test: sync::Semaphore (platform-dependent)"         OFF)
option(TEST_EVENT      "build test: sync::Event (platform-dependent)"             OFF)
option(TEST_EVENTFLAGS "build test: sync::EventFlags (platform-dependent)"        OFF)
option(TEST_SPINLOCK   "build test: sync::SpinLock (platform-dependent)"          OFF)
option(TEST_CONDVAR    "build test: sync::ConditionVariable (platform-dependent)" OFF)
option(TEST_PREEMPT    "build test: preemption of the signaling task by a woken task (platform-dependent)" OFF)
option(TEST_PIPE       "build test: sync::Pipe (platform-dependent)"              OFF)
option(TEST_RWMUTEX    "build test: sync::RWMutex (platform-dependent)"           OFF)
option(TEST_MSGQUEUE   "build test: sync::MessageQueue (platform-dependent)"      OFF)
option(TEST_BARRIER    "build test: sync::BARRIER (platform-dependent)"           OFF)
option(TEST_TIMERHOST  "build test: time::TimerHost (platform-dependent)"         OFF)
option(TEST_BLOCKPOOL  "build test: memory::BlockPool (platform-dependent)"       OFF)
option(TEST_BYTEPOOL   "build test: memory::BytePool (platform-dependent)"        OFF)
option(TEST_USERMODE_A "build test: unprivileged tasks (ARM Cortex-A package only)" OFF)
option(TEST_MPU_A      "build test: memory protection (ARM Cortex-A package only, needs ENABLE_MPU, ENABLE_MPU_STACK_GUARD and STK_USE_FAULT_HANDLERS)" OFF)
option(TEST_MPU_R      "build test: memory protection (ARM Cortex-R package only, needs ENABLE_MPU, ENABLE_MPU_STACK_GUARD and STK_USE_FAULT_HANDLERS)" OFF)
option(TEST_MCAS       "build test: MCAS and MCAS4 strategies (MCAS package only, host)" OFF)

if (TEST_GENERIC)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/generic)
endif()

if (TEST_SYSVIEW)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/sysview)
endif()

if (TEST_SWITCH)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/switch)
endif()

if (TEST_CHAIN)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/chain)
endif()

if (TEST_SLEEP)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/sleep)
endif()

if (TEST_YIELD)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/yield)
endif()

if (TEST_HRT)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/hrt)
endif()

if (TEST_KERNEL)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/kernel)
endif()

if (TEST_MUTEX)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/mutex)
endif()

if (TEST_PREEMPT)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/preempt)
endif()

if (TEST_MUTEXPRIO)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/mutexprio)
endif()

if (TEST_FASTMUTEX)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/fastmutex)
endif()

if (TEST_UNFAIRMUTEX)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/unfairmutex)
endif()

if (TEST_UNFAIRFASTMUTEX)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/unfairfastmutex)
endif()

if (TEST_SEMAPHORE)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/semaphore)
endif()

if (TEST_EVENT)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/event)
endif()

if (TEST_EVENTFLAGS)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/eventflags)
endif()

if (TEST_SPINLOCK)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/spinlock)
endif()

if (TEST_CONDVAR)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/condvar)
endif()

if (TEST_PIPE)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/pipe)
endif()

if (TEST_RWMUTEX)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/rwmutex)
endif()

if (TEST_MSGQUEUE)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/msgqueue)
endif()

if (TEST_BARRIER)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/barrier)
endif()

if (TEST_TIMERHOST)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/timerhost)
endif()

if (TEST_BLOCKPOOL)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/blockpool)
endif()

if (TEST_BYTEPOOL)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/bytepool)
endif()

if (TEST_USERMODE_A AND ARM_CORTEX_A)
    add_subdirectory(${STK_TARGET_ARM_CORTEX_A_BRANCH_PATH}/test/usermode ${CMAKE_CURRENT_BINARY_DIR}/usermode-a)
endif()

if (TEST_MPU_A AND ARM_CORTEX_A)
    add_subdirectory(${STK_TARGET_ARM_CORTEX_A_BRANCH_PATH}/test/mpu ${CMAKE_CURRENT_BINARY_DIR}/mpu-a)
endif()

if (TEST_MPU_R AND ARM_CORTEX_R)
    add_subdirectory(${STK_TARGET_ARM_CORTEX_R_BRANCH_PATH}/test/mpu ${CMAKE_CURRENT_BINARY_DIR}/mpu-r)
endif()

if (TEST_MCAS)
    add_subdirectory(${STK_MCAS_BRANCH_PATH}/test/generic ${CMAKE_CURRENT_BINARY_DIR}/mcas)
endif()
