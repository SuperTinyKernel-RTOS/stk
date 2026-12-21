/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STK_SYNC_CS_H_
#define STK_SYNC_CS_H_

#include "stk_helper.h"

/*! \file  stk_sync_cs.h
    \brief Implementation of synchronization primitive: stk::sync::ScopedCriticalSection.
*/

namespace stk {
namespace sync {

/*! \class ScopedCriticalSection
    \brief RAII-style low-level synchronization primitive for atomic code execution.
           Used as building brick for other stk::sync classes, consider using
           hw::CriticalSection::ScopedLock implementation instead.

    Disables interrupts on caller's CPU core and guards from access by another CPU
    core in case of multi-core system. Enters a critical section upon construction
    and exits automatically when the object goes out of scope.

    \code
    // Example: Protecting a global shared variable
    uint32_t g_SharedCounter = 0;

    void IncrementCounter() {
        {                                                // code execution scope starts here
            stk::sync::ScopedCriticalSection cs_;        // critical section starts here
            g_SharedCounter++;                           // atomic update
        }                                                // critical section ends here (RAII)
    }
    \endcode

    \note  Global Impact: Use with extreme care. This primitive has a global effect
           on the system by preventing preemption. Long-running code inside a critical
           section will increase interrupt latency and may cause other tasks to miss
           their deadlines.
    \note  Unlike higher-level synchronization primitives, this is always available
           and does not depend on the \a KERNEL_SYNC configuration.
    \note  ISR-safe, the only safe primitive along with hw::CriticalSection for guarding
           code which can be accessed by ISR or another CPU core.
    \see   hw::CriticalSection, ConditionVariable::WaitEx()
*/
class ScopedCriticalSection
#ifndef _STK_UNDER_TEST
    final
#endif
{
    friend class Event;
    template <typename T> friend class EventFlagsT;
    friend class Mutex;
    friend class FastMutex;
    friend class RWMutex;
    template <typename T> friend class SemaphoreT;
    friend class Pipe;
    template <typename T, size_t N> friend class PipeT;

public:
    /*! \brief Enters critical section.
    */
    __stk_forceinline explicit ScopedCriticalSection() : m_ses(hw::CriticalSection::DEFAULT_SESSION)
    {
        Lock();
    }

    /*! \brief Exits critical section.
        \note  MISRA deviation: [STK-DEV-005] Rule 10-3-2.
    */
    __stk_forceinline STK_VIRT_DTOR ~ScopedCriticalSection()
    {
        Unlock();
    }

    /*! \brief   Get the session token of the held critical section.
        \details The token is handed to the kernel by the blocking calls (see IKernelService::Wait()), which
                 exit the critical section for the time the task is suspended and re-enter it on wake. Having
                 a ScopedCriticalSection instance in hand is the proof that the section is held, which is the
                 contract of those calls.
    */
    __stk_forceinline hw::CriticalSection::Session GetSession() const
    {
        return m_ses;
    }

protected:
    STK_NONCOPYABLE_CLASS(ScopedCriticalSection);

    __stk_forceinline void Lock()
    {
        m_ses = hw::CriticalSection::Enter(m_ses);
    }

    __stk_forceinline void Unlock()
    {
        hw::CriticalSection::Exit(m_ses);
    }

    hw::CriticalSection::Session m_ses; //!< current session of hw::CriticalSection
};

} // namespace sync
} // namespace stk

#endif /* STK_SYNC_CS_H_ */
