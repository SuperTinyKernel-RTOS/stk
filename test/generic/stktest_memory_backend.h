/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STKTEST_MEMORY_BACKEND_H_
#define STKTEST_MEMORY_BACKEND_H_

#include <stddef.h>

namespace stk {
namespace test {

/*! \class MemBackendState
    \brief State and controls of the test backend of memory::MemoryAllocator (malloc/free based), which is defined
           in stktest_memory.cpp and shared by every test file of the suite.
*/
struct MemBackendState
{
    size_t alloc_calls;    //!< number of MemoryAllocator::Weak::Allocate() calls
    size_t free_calls;     //!< number of MemoryAllocator::Weak::Free() calls (nullptr included)
    size_t outstanding;    //!< number of live chunks (successful Allocate() minus non-null Free())
    size_t last_size;      //!< size passed to the last Allocate() call
    size_t stats_capacity; //!< capacity reported by MemoryAllocator::Weak::GetStats()
    bool   fail_alloc;     //!< true: Allocate() fails (returns nullptr)

    //! Reset counters and controls (live chunks are not forgotten: 'outstanding' is kept).
    void Reset()
    {
        alloc_calls    = 0;
        free_calls     = 0;
        last_size      = 0;
        stats_capacity = 0;
        fail_alloc     = false;
    }
};

extern MemBackendState g_MemBackend;

} // namespace test
} // namespace stk

#endif /* STKTEST_MEMORY_BACKEND_H_ */
