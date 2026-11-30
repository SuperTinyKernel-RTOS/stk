/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

// Tests of the global operator new / delete replacement of stk_memory_allocator.h (STK_MEMORY_OVERRIDE_NEW_DELETE=1).
//
// WARNING: the replacement operators are emitted (weak) by every translation unit which includes the header with the
// macro enabled, and they replace the global operators of the WHOLE test executable: after this file is linked in,
// every plain "new" of the test suite (std::function, ...) is served by memory::MemoryAllocator, i.e. by the test
// backend defined in stktest_memory.cpp (malloc based, which does not use "new" itself). Keep the file out of the
// build if that is not wanted: nothing else depends on it.

#include <new> // placement new
#include <string.h> // memset
#include <stddef.h>

// fix placement new overridden by CppUTest
#undef CPPUTEST_USE_MEM_LEAK_DETECTION
#define CPPUTEST_USE_MEM_LEAK_DETECTION 0

#undef  STK_MEMORY_OVERRIDE_NEW_DELETE
#define STK_MEMORY_OVERRIDE_NEW_DELETE (1)

#include "stktest.h"
#include <memory/stk_memory.h>
#include "stktest_memory_backend.h"

#if STK_MEMORY_HAS_HEAP

namespace stk {
namespace test {

TEST_GROUP(MemoryNewDelete)
{
    void setup()
    {
        std::set_new_handler(nullptr);
        g_MemBackend.Reset();
    }

    void teardown()
    {
        std::set_new_handler(nullptr);
        g_MemBackend.Reset();

        CHECK_EQUAL(0, test::g_CriticalSectionState);
    }
};

#define ND_EQ(expected, actual) CHECK_EQUAL((unsigned long)(expected), (unsigned long)(actual))

static uintptr_t NdAddr(const void *p) { return reinterpret_cast<uintptr_t>(p); }

// new_handler which makes the next attempt succeed after being called 3 times
static int g_HandlerCalls = 0;
static void NdHandler()
{
    if (++g_HandlerCalls == 3)
        g_MemBackend.fail_alloc = false;
}

// ---------------------------------------------------------------------------- //
// detail::NewImpl / detail::DeleteImpl
// ---------------------------------------------------------------------------- //

TEST(MemoryNewDelete, NewImpl_Default)
{
    const size_t base = g_MemBackend.outstanding;

    void *p = memory::detail::NewImpl(24, 0, true);
    CHECK_TRUE(p != NULL);
    ND_EQ(1, g_MemBackend.alloc_calls);
    ND_EQ(24, g_MemBackend.last_size);
    ND_EQ(base + 1, g_MemBackend.outstanding);

    memory::detail::DeleteImpl(p, false);
    ND_EQ(1, g_MemBackend.free_calls);
    ND_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryNewDelete, NewImpl_ZeroSizeIsServedAsOne)
{
    void *p = memory::detail::NewImpl(0, 0, true);
    CHECK_TRUE(p != NULL); // unique, non-null as the standard requires
    ND_EQ(1, g_MemBackend.last_size);

    memory::detail::DeleteImpl(p, false);
}

TEST(MemoryNewDelete, NewImpl_Aligned)
{
    const size_t base = g_MemBackend.outstanding;

    void *p = memory::detail::NewImpl(100, 64, true);
    CHECK_TRUE(p != NULL);
    ND_EQ(0, NdAddr(p) % 64);
    memset(p, 0x77, 100);

    // an over-aligned block is released with the aligned flavor only
    memory::detail::DeleteImpl(p, true);
    ND_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryNewDelete, NewImpl_NothrowFailureReturnsNull)
{
    g_MemBackend.fail_alloc = true;

    CHECK_TRUE(memory::detail::NewImpl(16, 0, false) == NULL);
    CHECK_TRUE(memory::detail::NewImpl(16, 32, false) == NULL);
}

TEST(MemoryNewDelete, NewImpl_NewHandlerIsCalledAndAllocationRetried)
{
    const size_t base = g_MemBackend.outstanding;

    g_HandlerCalls = 0;
    g_MemBackend.fail_alloc = true;
    std::set_new_handler(NdHandler);

    // 1st attempt + one retry after each of the 3 handler calls (the handler "frees memory" at the third)
    void *p = memory::detail::NewImpl(16, 0, false);
    CHECK_TRUE(p != NULL);
    CHECK_EQUAL(3, g_HandlerCalls);
    ND_EQ(4, g_MemBackend.alloc_calls);

    memory::detail::DeleteImpl(p, false);
    ND_EQ(base, g_MemBackend.outstanding);
}

#if STK_MEMORY_NEW_HAS_EXCEPTIONS
TEST(MemoryNewDelete, NewImpl_ThrowingFailureThrowsBadAlloc)
{
    g_MemBackend.fail_alloc = true;

    bool caught = false;
    try
    {
        void *p = memory::detail::NewImpl(16, 0, true);
        STK_UNUSED(p);
    }
    catch (const std::bad_alloc &)
    {
        caught = true;
    }

    CHECK_TRUE(caught);
}
#endif

// ---------------------------------------------------------------------------- //
// The replaced operators
// ---------------------------------------------------------------------------- //

TEST(MemoryNewDelete, OperatorsAreRouted)
{
    // if this fails the linker preferred the operators of the C++ runtime: check the link order
    const size_t base = g_MemBackend.outstanding;

    void *p = ::operator new(40);
    CHECK_TRUE(p != NULL);
    ND_EQ(1, g_MemBackend.alloc_calls);
    ND_EQ(40, g_MemBackend.last_size);

    ::operator delete(p);
    ND_EQ(1, g_MemBackend.free_calls);
    ND_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryNewDelete, Operators_Array)
{
    const size_t base = g_MemBackend.outstanding;

    void *p = ::operator new[](64);
    CHECK_TRUE(p != NULL);
    ND_EQ(64, g_MemBackend.last_size);

    ::operator delete[](p);
    ND_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryNewDelete, Operators_Nothrow)
{
    const size_t base = g_MemBackend.outstanding;

    void *a = ::operator new(16, std::nothrow);
    void *b = ::operator new[](16, std::nothrow);
    CHECK_TRUE(a != NULL && b != NULL);
    ND_EQ(base + 2, g_MemBackend.outstanding);

    ::operator delete(a, std::nothrow);
    ::operator delete[](b, std::nothrow);
    ND_EQ(base, g_MemBackend.outstanding);

    // failure is reported by nullptr, not by an exception
    g_MemBackend.fail_alloc = true;
    CHECK_TRUE(::operator new(16, std::nothrow) == NULL);
    CHECK_TRUE(::operator new[](16, std::nothrow) == NULL);
}

#if __cplusplus >= 201402L
TEST(MemoryNewDelete, Operators_Sized)
{
    const size_t base = g_MemBackend.outstanding;

    void *a = ::operator new(24);
    void *b = ::operator new[](24);
    CHECK_TRUE(a != NULL && b != NULL);

    // the size is not needed by the allocator
    ::operator delete(a, static_cast<std::size_t>(24));
    ::operator delete[](b, static_cast<std::size_t>(24));

    ND_EQ(base, g_MemBackend.outstanding);
}
#endif

#if defined(__cpp_aligned_new)
TEST(MemoryNewDelete, Operators_Aligned)
{
    const size_t base = g_MemBackend.outstanding;
    const std::align_val_t al = static_cast<std::align_val_t>(64);

    void *a = ::operator new(100, al);
    void *b = ::operator new[](100, al);
    void *c = ::operator new(100, al, std::nothrow);
    void *d = ::operator new[](100, al, std::nothrow);

    CHECK_TRUE(a != NULL && b != NULL && c != NULL && d != NULL);
    ND_EQ(0, NdAddr(a) % 64);
    ND_EQ(0, NdAddr(b) % 64);
    ND_EQ(0, NdAddr(c) % 64);
    ND_EQ(0, NdAddr(d) % 64);
    ND_EQ(base + 4, g_MemBackend.outstanding);

    ::operator delete(a, al);
    ::operator delete[](b, al);
    ::operator delete(c, al, std::nothrow);
    ::operator delete[](d, al, std::nothrow);
    ND_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryNewDelete, Operators_AlignedSizedDelete)
{
    const size_t base = g_MemBackend.outstanding;
    const std::align_val_t al = static_cast<std::align_val_t>(32);

    void *a = ::operator new(48, al);
    void *b = ::operator new[](48, al);
    CHECK_TRUE(a != NULL && b != NULL);

    ::operator delete(a, static_cast<std::size_t>(48), al);
    ::operator delete[](b, static_cast<std::size_t>(48), al);

    ND_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryNewDelete, Operators_AlignedNothrowFailure)
{
    const std::align_val_t al = static_cast<std::align_val_t>(64);

    g_MemBackend.fail_alloc = true;

    CHECK_TRUE(::operator new(100, al, std::nothrow) == NULL);
    CHECK_TRUE(::operator new[](100, al, std::nothrow) == NULL);
}
#endif // __cpp_aligned_new

TEST(MemoryNewDelete, NewExpression)
{
    const size_t base = g_MemBackend.outstanding;

    // plain C++ allocation goes through the allocator as well
    int *volatile p = new int(5); // volatile: the compiler must not elide the allocation
    CHECK_EQUAL(5, *p);
    ND_EQ(base + 1, g_MemBackend.outstanding);

    delete p;
    ND_EQ(base, g_MemBackend.outstanding);

    int *volatile arr = new int[4];
    arr[3] = 1;
    ND_EQ(base + 1, g_MemBackend.outstanding);

    delete[] arr;
    ND_EQ(base, g_MemBackend.outstanding);
}

} // namespace test
} // namespace stk

#endif // STK_MEMORY_HAS_HEAP
