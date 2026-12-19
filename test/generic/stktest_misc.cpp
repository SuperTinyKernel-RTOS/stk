/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#include "stktest.h"

namespace stk {
namespace test {

// ============================================================================ //
// =============================== Basic ====================================== //
// ============================================================================ //

TEST_GROUP(Basic)
{
    void setup() {}
    void teardown() {}
};

TEST(Basic, MinMax)
{
    static_assert(stk::Min(10, 20) == 10, "Min failed at compile time");
    static_assert(stk::Max(10, 20) == 20, "Max failed at compile time");

    // basic & symmetry
    CHECK_EQUAL(1, stk::Min(1, 2));
    CHECK_EQUAL(1, stk::Min(2, 1));

    // negatives
    CHECK_EQUAL(-5, stk::Min(-5, -2));
    CHECK_EQUAL(-2, stk::Max(-5, -2));

    // equality
    CHECK_EQUAL(42, stk::Max(42, 42));

    // boundaries (assuming 32-bit ints)
    CHECK_EQUAL(2147483647, stk::Max(0, 2147483647));

    // support const vars
    {
        const int32_t a = 10;
        const int32_t b = 20;
        CHECK_EQUAL(10, stk::Min(a, b));
    }

    // no duplicate operation
    {
        int32_t x = 1;
        int32_t y = 5;

        // in a macro-based MIN(x++, y), x would become 3, with STK's template-based stk::Min, x should become 2
        int32_t result = stk::Min(x++, y);

        CHECK_EQUAL(1, result); // the value before increment
        CHECK_EQUAL(2, x);      // x should only have been incremented once
        CHECK_EQUAL(5, y);      // y remains untouched
    }
}

TEST(Basic, GetVersion)
{
    const VersionInfo v = stk::GetVersion();

    // numeric fields match the definitions
    CHECK_EQUAL(STK_VERSION_MAJOR, v.major);
    CHECK_EQUAL(STK_VERSION_MINOR, v.minor);
    CHECK_EQUAL(STK_VERSION_PATCH, v.patch);

    // version string and build metadata match the definitions
    STRCMP_EQUAL(STK_VERSION_STRING, v.string);
    STRCMP_EQUAL(STK_VERSION_GIT_HASH, v.git_hash);
    CHECK_EQUAL(static_cast<uint32_t>(STK_VERSION_REVISION), v.revision);

    // packed code matches the definition and is consistent with the returned fields (0x00MMmmpp)
    CHECK_EQUAL(static_cast<uint32_t>(STK_VERSION_CODE), v.code);
    CHECK_EQUAL(static_cast<uint32_t>(STK_VERSION_ENCODE(v.major, v.minor, v.patch)), v.code);
}

TEST(Basic, MemCpy)
{
    alignas(4) uint8_t src[16];
    alignas(4) uint8_t dst[16];

    for (size_t i = 0; i < sizeof(src); i++)
        src[i] = static_cast<uint8_t>(i + 1);

    // fast path: aligned dest, aligned src, size multiple of 4
    MemSet(dst, 0xEE, sizeof(dst));
    MemCpy(dst, src, 8);
    for (size_t i = 0; i < 8; i++)
        CHECK_EQUAL(src[i], dst[i]);
    for (size_t i = 8; i < sizeof(dst); i++) // bytes past the copied range untouched
        CHECK_EQUAL(0xEE, dst[i]);

    // slow path: size not a multiple of 4
    MemSet(dst, 0xEE, sizeof(dst));
    MemCpy(dst, src, 7);
    for (size_t i = 0; i < 7; i++)
        CHECK_EQUAL(src[i], dst[i]);
    for (size_t i = 7; i < sizeof(dst); i++)
        CHECK_EQUAL(0xEE, dst[i]);

    // slow path: misaligned source
    MemSet(dst, 0xEE, sizeof(dst));
    MemCpy(dst, src + 1, 8);
    for (size_t i = 0; i < 8; i++)
        CHECK_EQUAL(src[i + 1], dst[i]);
    CHECK_EQUAL(0xEE, dst[8]);

    // slow path: misaligned destination
    MemSet(dst, 0xEE, sizeof(dst));
    MemCpy(dst + 1, src, 8);
    CHECK_EQUAL(0xEE, dst[0]);
    for (size_t i = 0; i < 8; i++)
        CHECK_EQUAL(src[i], dst[i + 1]);
    CHECK_EQUAL(0xEE, dst[9]);

#ifndef _STK_CUSTOM_MEMCPY
    // no-op cases: nullptr arguments and zero size must not crash or modify memory
    MemSet(dst, 0xEE, sizeof(dst));
    MemCpy(nullptr, src, 4);
    MemCpy(dst, nullptr, 4);
    MemCpy(dst, src, 0);
    for (size_t i = 0; i < sizeof(dst); i++)
        CHECK_EQUAL(0xEE, dst[i]);
#endif
}

TEST(Basic, MemSet)
{
    alignas(4) uint8_t buf[16];

    // fast path: aligned dest, size multiple of 4
    MemSet(buf, 0x00, sizeof(buf));
    MemSet(buf, 0xA5, 8);
    for (size_t i = 0; i < 8; i++)
        CHECK_EQUAL(0xA5, buf[i]);
    for (size_t i = 8; i < sizeof(buf); i++) // bytes past the filled range untouched
        CHECK_EQUAL(0x00, buf[i]);

    // slow path: size not a multiple of 4
    MemSet(buf, 0x00, sizeof(buf));
    MemSet(buf, 0x5A, 7);
    for (size_t i = 0; i < 7; i++)
        CHECK_EQUAL(0x5A, buf[i]);
    for (size_t i = 7; i < sizeof(buf); i++)
        CHECK_EQUAL(0x00, buf[i]);

    // slow path: misaligned destination
    MemSet(buf, 0x00, sizeof(buf));
    MemSet(buf + 1, 0xFF, 8);
    CHECK_EQUAL(0x00, buf[0]);
    for (size_t i = 1; i <= 8; i++)
        CHECK_EQUAL(0xFF, buf[i]);
    CHECK_EQUAL(0x00, buf[9]);

    // fast path pattern replication: the byte value must fill all 4 bytes of every word
    MemSet(buf, 0x12, sizeof(buf));
    for (size_t i = 0; i < sizeof(buf); i++)
        CHECK_EQUAL(0x12, buf[i]);

#ifndef _STK_CUSTOM_MEMSET
    // no-op cases: nullptr and zero size must not crash or modify memory
    MemSet(buf, 0x77, sizeof(buf));
    MemSet(nullptr, 0x00, 4);
    MemSet(buf, 0x00, 0);
    for (size_t i = 0; i < sizeof(buf); i++)
        CHECK_EQUAL(0x77, buf[i]);
#endif
}

TEST(Basic, TIdTraits)
{
    // TId must stay as cheap as a plain word: trivially copyable, standard layout, same size (passed in a register,
    // also required by the TrustZone gateway functions which exchange TId::ValueType only)
    static_assert(std::is_trivially_copyable<TId>::value, "TId must be trivially copyable");
    static_assert(std::is_standard_layout<TId>::value, "TId must be standard layout");
    static_assert(std::is_trivially_destructible<TId>::value, "TId must be trivially destructible");
    static_assert(sizeof(TId) == sizeof(Word), "TId must have the size of Word");
    static_assert(std::is_same<TId::ValueType, Word>::value, "TId::ValueType must be Word");

    // strong type: no implicit conversion from/to an integer
    static_assert(!std::is_convertible<Word, TId>::value, "TId must not be implicitly constructible from Word");
    static_assert(!std::is_convertible<TId, Word>::value, "TId must not be implicitly convertible to Word");

    // usable in constant expressions
    static_assert(TID_NONE.Value == 0U, "TID_NONE must be 0");
    static_assert(TID_NONE == TId(), "default constructed TId must be TID_NONE");
    static_assert(TId(5U) != TId(6U), "different values must differ");
}

TEST(Basic, TIdCompareAndValue)
{
    const TId a(0x1000U), b(0x1000U), c(0x2000U);

    CHECK_TRUE(a == b);
    CHECK_FALSE(a != b);
    CHECK_TRUE(a != c);
    CHECK_FALSE(a == c);

    CHECK_EQUAL(0x1000U, a.Value);
    CHECK_TRUE(TId() == TID_NONE);
    CHECK_TRUE(TId(0U) == TID_NONE);

    // copy and assignment keep the value
    TId d = c;
    CHECK_TRUE(d == c);
    d = a;
    CHECK_TRUE(d == a);
}

TEST(Basic, TIdIsrMarker)
{
    // ISR ids: TID_ISR_N merged with a platform exception number, task ids are never ISR ids
    CHECK_TRUE(IsIsrTid(TID_ISR_N));
    CHECK_TRUE(IsIsrTid(MakeIsrTid(0U)));
    CHECK_TRUE(IsIsrTid(MakeIsrTid(11U)));
    CHECK_TRUE(IsIsrTid(MakeIsrTid(0x800U | 5U)));

    CHECK_TRUE(MakeIsrTid(11U).Value == (TID_ISR_N.Value | 11U));
    CHECK_FALSE(MakeIsrTid(11U) == MakeIsrTid(12U));

    CHECK_FALSE(IsIsrTid(TID_NONE));
    CHECK_FALSE(IsIsrTid(TId(0x20000000U)));
    CHECK_FALSE(IsIsrTid(TId(1U)));
}

TEST(Basic, ISwitchStrategyStub)
{
    sched::SwitchStrategyRR ss;

    // these are just stubs for interface noop functions to achieve 100% coverage, providing nullptr
    // for ITasks should be noop too
    ss.OnTaskDeadlineMissed<IKernelTask>(nullptr);
    ss.OnTaskWeightChange<IKernelTask>(nullptr, NO_WEIGHT);
}

// ============================================================================ //
// ============================= UserTask ===================================== //
// ============================================================================ //

TEST_GROUP(UserTask)
{
    void setup() {}
    void teardown() {}
};

TEST(UserTask, GetStackSize)
{
    TaskMock<ACCESS_USER> task;
    TaskMockW<1, ACCESS_USER> taskw;

    CHECK_EQUAL(TaskMock<ACCESS_USER>::STACK_SIZE, task.GetStackSize());
    CHECK_EQUAL(TaskMock<ACCESS_USER>::STACK_SIZE, taskw.GetStackSize());
}

TEST(UserTask, GetStackSpace)
{
    Kernel<KERNEL_STATIC, 1, sched::SwitchStrategyRR, PlatformTestMock> kernel;
    TaskMock<ACCESS_USER> task;

    // not initialized with STK_STACK_MEMORY_FILLER
    CHECK_EQUAL(0, task.GetStackSpace());

    kernel.Initialize();
    kernel.AddTask(&task);
    kernel.Start();

    size_t space = task.GetStackSpace();

    // initialized with STK_STACK_MEMORY_FILLER, all free
    CHECK_EQUAL(TaskMock<ACCESS_USER>::STACK_SIZE, space);

    // write something to bottom
    Word *stack_mem = const_cast<Word *>(task.GetStack());
    stack_mem[task.GetStackSize() - 1] = 0x12345678;
    stack_mem[task.GetStackSize() - 2] = 0x12345678;

    space = task.GetStackSpace();

    // consumed 1 Word
    CHECK_EQUAL(TaskMock<ACCESS_USER>::STACK_SIZE - 2, space);
}

TEST(UserTask, GetWeight)
{
    TaskMock<ACCESS_USER> task;
    TaskMockW<10, ACCESS_USER> taskw;

    // TaskMock inherits Task and Task does not support weights (1)
    CHECK_EQUAL(1, task.GetWeight());

    // TaskMockW supports weights as it inherits TaskW
    CHECK_EQUAL(10, taskw.GetWeight());
}

TEST(UserTask, GetIdAndName)
{
    TaskMock<ACCESS_USER> task;
    TaskMockW<1, ACCESS_USER> taskw;

    CHECK_EQUAL(TId(hw::PtrToWord(&task)), stk::GetTidFromUserTask(&task));
    CHECK_EQUAL(TId(hw::PtrToWord(&taskw)), stk::GetTidFromUserTask(&taskw));

    CHECK_EQUAL(&task, stk::GetUserTaskFromTid(stk::GetTidFromUserTask(&task)));
    CHECK_EQUAL(&taskw, stk::GetUserTaskFromTid(stk::GetTidFromUserTask(&taskw)));

    // expect NULL name by default
    CHECK_EQUAL((const char *)NULL, task.GetTraceName());
    CHECK_EQUAL((const char *)NULL, taskw.GetTraceName());
}

#if STK_TZ_SECURE
TEST(UserTask, NonTZ_GetSecureStackMemory)
{
    TaskMock<ACCESS_USER> task;

    // non-TrustZone task shall not provide anything than null
    CHECK_TRUE(nullptr == task.GetSecureStackMemory());
}
#endif

#if STK_MPU
TEST(UserTask, MPU_GetMpuRegions)
{
    TaskMock<ACCESS_USER> task;

    // by default Mpu configuration is not provided by the task
    CHECK_TRUE(nullptr == task.GetMpuRegions());
}
#endif

// ============================================================================ //
// ======================= StackMemoryWrapper ================================= //
// ============================================================================ //

TEST_GROUP(StackMemoryWrapper)
{
    void setup() {}
    void teardown() {}
};

TEST(StackMemoryWrapper, GetStack)
{
    StackMemoryWrapper<STACK_SIZE_MIN>::MemoryType memory;
    StackMemoryWrapper<STACK_SIZE_MIN> wrapper(&memory);

    CHECK_TRUE(NULL != wrapper.GetStack());
    CHECK_EQUAL((Word *)&memory, wrapper.GetStack());
}

TEST(StackMemoryWrapper, GetStackSize)
{
    StackMemoryWrapper<STACK_SIZE_MIN>::MemoryType memory;
    StackMemoryWrapper<STACK_SIZE_MIN> wrapper(&memory);

    CHECK_EQUAL(STACK_SIZE_MIN, wrapper.GetStackSize());
    CHECK_EQUAL(sizeof(memory) / sizeof(Word), wrapper.GetStackSize());
}

TEST_GROUP(DList)
{
    void setup() {}
    void teardown() {}

    struct ListEntry : public stk::detail::DListEntry<ListEntry, true>
    {
        int32_t m_id;
        ListEntry(int32_t id) : m_id(id) {}
    };

    typedef stk::detail::DListHead<ListEntry, true> ListHead;
};

TEST(DList, Empty)
{
    ListHead list;

    CHECK_EQUAL_ZERO(list.GetSize());
    CHECK_TRUE(list.IsEmpty());
    CHECK_TRUE(NULL == list.GetFirst());
    CHECK_TRUE(NULL == list.GetLast());

    list.Clear();
}

TEST(DList, LinkFront)
{
    ListHead list;
    ListEntry e1(1), e2(2), e3(3);

    list.LinkFront(e1);
    CHECK_EQUAL(&e1, list.GetFirst());
    CHECK_EQUAL(&e1, list.GetLast());
    CHECK_EQUAL(&list, e1.GetHead());

    list.LinkFront(e2);
    CHECK_EQUAL(&e2, list.GetFirst());
    CHECK_EQUAL(&e1, list.GetLast());

    list.LinkFront(e3);
    CHECK_EQUAL(&e3, list.GetFirst());
    CHECK_EQUAL(&e1, list.GetLast());

    CHECK_EQUAL(3, list.GetSize());
}

TEST(DList, LinkBack)
{
    ListHead list;
    ListEntry e1(1), e2(2), e3(3);

    list.LinkBack(e1);
    CHECK_EQUAL(&e1, list.GetFirst());
    CHECK_EQUAL(&e1, list.GetLast());
    CHECK_EQUAL(&list, e1.GetHead());

    list.LinkBack(e2);
    CHECK_EQUAL(&e1, list.GetFirst());
    CHECK_EQUAL(&e2, list.GetLast());

    list.LinkBack(e3);
    CHECK_EQUAL(&e1, list.GetFirst());
    CHECK_EQUAL(&e3, list.GetLast());

    CHECK_EQUAL(3, list.GetSize());
}

TEST(DList, PopFront)
{
    ListHead list;
    ListEntry e1(1), e2(2), e3(3);

    list.LinkBack(e1);
    list.LinkBack(e2);
    list.LinkBack(e3);

    list.PopFront();

    CHECK_EQUAL(&e2, list.GetFirst());
    CHECK_EQUAL(&e3, list.GetLast());

    list.PopFront();

    CHECK_EQUAL(&e3, list.GetFirst());
    CHECK_EQUAL(&e3, list.GetLast());

    list.PopFront();

    CHECK_EQUAL_ZERO(list.GetSize());
    CHECK_TRUE(list.IsEmpty());
    CHECK_TRUE(NULL == list.GetFirst());
    CHECK_TRUE(NULL == list.GetLast());
}

TEST(DList, PopBack)
{
    ListHead list;
    ListEntry e1(1), e2(2), e3(3);

    list.LinkBack(e1);
    list.LinkBack(e2);
    list.LinkBack(e3);

    list.PopBack();

    CHECK_EQUAL(&e1, list.GetFirst());
    CHECK_EQUAL(&e2, list.GetLast());

    list.PopBack();

    CHECK_EQUAL(&e1, list.GetFirst());
    CHECK_EQUAL(&e1, list.GetLast());

    list.PopBack();

    CHECK_EQUAL_ZERO(list.GetSize());
    CHECK_TRUE(list.IsEmpty());
    CHECK_TRUE(NULL == list.GetFirst());
    CHECK_TRUE(NULL == list.GetLast());
}

TEST(DList, Clear)
{
    ListHead list;
    ListEntry e1(1), e2(2), e3(3);

    list.LinkBack(e1);
    list.LinkBack(e2);
    list.LinkBack(e3);

    list.Clear();

    CHECK_EQUAL_ZERO(list.GetSize());
    CHECK_TRUE(list.IsEmpty());
    CHECK_TRUE(NULL == list.GetFirst());
    CHECK_TRUE(NULL == list.GetLast());
}

TEST(DList, Iteration)
{
    ListHead list;
    ListEntry e1(1), e2(2), e3(3);

    list.LinkBack(e1);
    list.LinkBack(e2);
    list.LinkBack(e3);

    ListHead::DLEntryType *itr = list.GetFirst();
    CHECK_EQUAL(&e1, itr);

    itr = itr->GetNext();
    CHECK_EQUAL(&e2, itr);

    itr = itr->GetNext();
    CHECK_EQUAL(&e3, itr);

    itr = itr->GetNext();
    CHECK_EQUAL(&e1, itr);
}

TEST(DList, Relink)
{
    ListHead list;
    ListEntry e1(1), e2(2), e3(3);

    list.LinkBack(e1);
    list.LinkBack(e2);
    list.LinkBack(e3);

    ListHead list2;
    list.RelinkTo(list2);

    CHECK_EQUAL_ZERO(list.GetSize());
    CHECK_TRUE(list.IsEmpty());
    CHECK_TRUE(NULL == list.GetFirst());
    CHECK_TRUE(NULL == list.GetLast());

    CHECK_EQUAL(3, list2.GetSize());
    CHECK_EQUAL(&list2, e1.GetHead());
    CHECK_EQUAL(&list2, e2.GetHead());
    CHECK_EQUAL(&list2, e3.GetHead());
}

// Link() with prev == last and next == first: the generic (non fast-path) insertion of an entry between the last
// and the first entry of the ring, which must append the entry after the last one (LinkBack() and LinkFront()
// never get here, they are served by the fast paths or by prev == NULL).
TEST(DList, LinkBetweenLastAndFirst)
{
    ListHead list;
    ListEntry e1(1), e2(2), e3(3), e4(4);

    list.LinkBack(e1);
    list.LinkBack(e2);
    list.LinkBack(e3);

    list.Link(&e4, list.GetFirst(), list.GetLast());

    CHECK_EQUAL(4, list.GetSize());
    CHECK_EQUAL(&list, e4.GetHead());
    CHECK_EQUAL(&e1, list.GetFirst());
    CHECK_EQUAL(&e4, list.GetLast());

    // ring must be intact in both directions
    CHECK_EQUAL(&e2, e1.GetNext());
    CHECK_EQUAL(&e3, e2.GetNext());
    CHECK_EQUAL(&e4, e3.GetNext());
    CHECK_EQUAL(&e1, e4.GetNext());

    CHECK_EQUAL(&e4, e1.GetPrev());
    CHECK_EQUAL(&e1, e2.GetPrev());
    CHECK_EQUAL(&e2, e3.GetPrev());
    CHECK_EQUAL(&e3, e4.GetPrev());

    // order is preserved when the list is drained
    CHECK_EQUAL(&e1, list.PopFront());
    CHECK_EQUAL(&e2, list.PopFront());
    CHECK_EQUAL(&e3, list.PopFront());
    CHECK_EQUAL(&e4, list.PopFront());
    CHECK_TRUE(list.IsEmpty());
}

// Same as above for a ring made of a single entry, where first == last and the entry points to itself.
TEST(DList, LinkBetweenLastAndFirstSingle)
{
    ListHead list;
    ListEntry e1(1), e2(2);

    list.LinkBack(e1);

    list.Link(&e2, list.GetFirst(), list.GetLast());

    CHECK_EQUAL(2, list.GetSize());
    CHECK_EQUAL(&list, e2.GetHead());
    CHECK_EQUAL(&e1, list.GetFirst());
    CHECK_EQUAL(&e2, list.GetLast());

    CHECK_EQUAL(&e2, e1.GetNext());
    CHECK_EQUAL(&e1, e2.GetNext());
    CHECK_EQUAL(&e2, e1.GetPrev());
    CHECK_EQUAL(&e1, e2.GetPrev());

    CHECK_EQUAL(&e1, list.PopFront());
    CHECK_EQUAL(&e2, list.PopFront());
    CHECK_TRUE(list.IsEmpty());
}

// ============================================================================ //
// ========================== PriorityBitmapTraits ========================== //
// ============================================================================ //

// Sets the given bits (ascending order), checks that the highest one is reported after every Set(),
// then clears them from the top and checks that the highest falls back to the previous one.
template <class BitmapT>
static void CheckBitmapTraits(const uint32_t *bits, uint32_t count)
{
    typedef sched::PriorityBitmapTraits<BitmapT> Traits;

    BitmapT bitmap = BitmapT();
    CHECK_TRUE(Traits::IsEmpty(bitmap));

    for (uint32_t i = 0; i < count; i++)
    {
        Traits::Set(bitmap, bits[i]);
        CHECK_TRUE(Traits::IsSet(bitmap, bits[i]));
        CHECK_EQUAL(bits[i], Traits::HighestSet(bitmap));
    }

    CHECK_FALSE(Traits::IsEmpty(bitmap));
    CHECK_FALSE(Traits::IsSet(bitmap, 1)); // never set

    for (uint32_t i = count - 1U; i > 0U; i--)
    {
        Traits::Clear(bitmap, bits[i]);
        CHECK_FALSE(Traits::IsSet(bitmap, bits[i]));
        CHECK_EQUAL(bits[i - 1U], Traits::HighestSet(bitmap));
    }

    Traits::Clear(bitmap, bits[0]);
    CHECK_TRUE(Traits::IsEmpty(bitmap));
}

// Every bit of a PriorityBitmap<BITS>: a lone bit toggles IsEmpty() (exercises the summary bit of every word),
// then all bits are set one by one and cleared from the top while HighestSet() follows.
template <uint32_t BITS>
static void CheckEveryBit()
{
    typedef sched::PriorityBitmapTraits< sched::PriorityBitmap<BITS> > Traits;

    sched::PriorityBitmap<BITS> bitmap;
    CHECK_EQUAL(BITS, static_cast<uint32_t>(Traits::CAPACITY));

    for (uint32_t i = 0; i < BITS; i++)
    {
        Traits::Set(bitmap, i);
        CHECK_FALSE(Traits::IsEmpty(bitmap));
        CHECK_EQUAL(i, Traits::HighestSet(bitmap));
        Traits::Clear(bitmap, i);
        CHECK_TRUE(Traits::IsEmpty(bitmap));
    }

    for (uint32_t i = 0; i < BITS; i++)
    {
        Traits::Set(bitmap, i);
        CHECK_TRUE(Traits::IsSet(bitmap, i));
        CHECK_EQUAL(i, Traits::HighestSet(bitmap));
    }

    for (uint32_t i = BITS - 1U; i > 0U; i--)
    {
        Traits::Clear(bitmap, i);
        CHECK_FALSE(Traits::IsSet(bitmap, i));
        CHECK_EQUAL(i - 1U, Traits::HighestSet(bitmap));
    }

    Traits::Clear(bitmap, 0);
    CHECK_TRUE(Traits::IsEmpty(bitmap));
}

template <uint16_t MAX_PRIORITIES>
static uint32_t SelectedCapacity()
{
    return static_cast<uint32_t>(sched::PriorityBitmapTraits<typename sched::ReadyBitmapSelect<MAX_PRIORITIES>::Type>::CAPACITY);
}

TEST_GROUP(PriorityBitmapTraits)
{
    void setup() {}
    void teardown() {}
};

TEST(PriorityBitmapTraits, Native32)
{
    const uint32_t bits[] = { 0, 7, 31 };
    CheckBitmapTraits<uint32_t>(bits, STK_STATIC_ARRAY_SIZE(bits));
}

TEST(PriorityBitmapTraits, Native64)
{
    const uint32_t bits[] = { 0, 31, 32, 63 }; // crosses the 32-bit halves
    CheckBitmapTraits<uint64_t>(bits, STK_STATIC_ARRAY_SIZE(bits));
}

TEST(PriorityBitmapTraits, MultiWord)
{
    const uint32_t bits[] = { 0, 31, 32, 64, 127 }; // word boundaries, summary word updates
    CheckBitmapTraits< sched::PriorityBitmap<128> >(bits, STK_STATIC_ARRAY_SIZE(bits));
}

TEST(PriorityBitmapTraits, EveryBitUpToMaxSize)
{
    CheckEveryBit<32>();   // minimum
    CheckEveryBit<96>();
    CheckEveryBit<544>();  // 17 words, not a power of two
    CheckEveryBit<1024>(); // maximum: 32 words, all 32 summary bits
}

TEST(PriorityBitmapTraits, DefaultTypeMatchesPriorityCount)
{
    CHECK_EQUAL(32U,  SelectedCapacity<32>());
    CHECK_EQUAL(64U,  SelectedCapacity<33>());
    CHECK_EQUAL(64U,  SelectedCapacity<64>());
    CHECK_EQUAL(96U,  SelectedCapacity<65>());
    CHECK_EQUAL(128U, SelectedCapacity<100>());
    CHECK_EQUAL(256U, SelectedCapacity<256>());
    CHECK_EQUAL(1024U, SelectedCapacity<1024>());
}

// ============================================================================ //
// ====================== CountLeadingZeros/CountTrailingZeros ================ //
// ============================================================================ //

// Naive loop-based references, independent of the compiler builtins/intrinsics used by the implementation.
template <typename T>
static uint32_t RefCountLeadingZeros(T value)
{
    const uint32_t bits = static_cast<uint32_t>(sizeof(T) * 8U);
    uint32_t n = 0U;

    for (int32_t i = static_cast<int32_t>(bits) - 1; i >= 0; --i)
    {
        if (((static_cast<uint64_t>(value) >> static_cast<uint32_t>(i)) & 1ULL) != 0ULL)
            break;
        ++n;
    }

    return n;
}

template <typename T>
static uint32_t RefCountTrailingZeros(T value)
{
    const uint32_t bits = static_cast<uint32_t>(sizeof(T) * 8U);
    uint32_t n = 0U;

    for (uint32_t i = 0U; i < bits; ++i)
    {
        if (((static_cast<uint64_t>(value) >> i) & 1ULL) != 0ULL)
            break;
        ++n;
    }

    return n;
}

// Single bit at every position: CLZ = (bits - 1 - i), CTZ = i.
template <typename T>
static void CheckEverySingleBit()
{
    const uint32_t bits = static_cast<uint32_t>(sizeof(T) * 8U);

    for (uint32_t i = 0U; i < bits; ++i)
    {
        const T v = static_cast<T>(static_cast<T>(1U) << i);

        CHECK_EQUAL(bits - 1U - i, stk::CountLeadingZeros(v));
        CHECK_EQUAL(i, stk::CountTrailingZeros(v));
    }
}

// All bits from position i upward set (CLZ = bits - 1 - top bit, CTZ = i) and all bits up to position i set
// (CTZ = 0, CLZ = bits - 1 - i): exercises values where more than one bit is set.
template <typename T>
static void CheckBitRuns()
{
    const uint32_t bits = static_cast<uint32_t>(sizeof(T) * 8U);
    const T all = static_cast<T>(~static_cast<T>(0U));

    for (uint32_t i = 0U; i < bits; ++i)
    {
        const T high_run = static_cast<T>(all << i);                   // bits [i .. top]
        const T low_run  = static_cast<T>(all >> (bits - 1U - i));     // bits [0 .. i]

        CHECK_EQUAL(0U, stk::CountLeadingZeros(high_run));
        CHECK_EQUAL(i,  stk::CountTrailingZeros(high_run));

        CHECK_EQUAL(bits - 1U - i, stk::CountLeadingZeros(low_run));
        CHECK_EQUAL(0U,            stk::CountTrailingZeros(low_run));
    }
}

// Value with exactly two bits set (lo < hi): CLZ is defined by hi, CTZ by lo. Covers all pairs, which includes pairs
// that straddle the 16/32-bit halves handled separately by the 32-bit-host and fallback implementations.
template <typename T>
static void CheckBitPairs()
{
    const uint32_t bits = static_cast<uint32_t>(sizeof(T) * 8U);

    for (uint32_t lo = 0U; lo < bits; ++lo)
    {
        for (uint32_t hi = lo + 1U; hi < bits; ++hi)
        {
            const T v = static_cast<T>((static_cast<T>(1U) << lo) | (static_cast<T>(1U) << hi));

            CHECK_EQUAL(bits - 1U - hi, stk::CountLeadingZeros(v));
            CHECK_EQUAL(lo,             stk::CountTrailingZeros(v));
        }
    }
}

// Compare with the naive references for every value of a narrow type.
template <typename T>
static void CheckExhaustive()
{
    const uint32_t count = 1U << (sizeof(T) * 8U);

    for (uint32_t i = 1U; i < count; ++i)
    {
        const T v = static_cast<T>(i);

        CHECK_EQUAL(RefCountLeadingZeros(v),  stk::CountLeadingZeros(v));
        CHECK_EQUAL(RefCountTrailingZeros(v), stk::CountTrailingZeros(v));
    }
}

// Compare with the naive references for a deterministic pseudo-random spread of values, each additionally masked
// to a random width so that every possible leading/trailing zero count is hit many times.
template <typename T>
static void CheckPseudoRandom()
{
    const uint32_t bits = static_cast<uint32_t>(sizeof(T) * 8U);
    uint64_t state = 0x9E3779B97F4A7C15ULL;

    for (uint32_t n = 0U; n < 20000U; ++n)
    {
        // xorshift64*
        state ^= state >> 12U;
        state ^= state << 25U;
        state ^= state >> 27U;
        const uint64_t r = state * 0x2545F4914F6CDD1DULL;

        const uint32_t drop_hi = static_cast<uint32_t>(r >> 58U) % bits; // 0..bits-1 high bits cleared
        const uint32_t drop_lo = static_cast<uint32_t>(r >> 52U) % bits; // 0..bits-1 low bits cleared

        T v = static_cast<T>(r);
        v = static_cast<T>(static_cast<T>(v << drop_hi) >> drop_hi);     // clear the top drop_hi bits
        v = static_cast<T>(static_cast<T>(v >> drop_lo) << drop_lo);     // clear the bottom drop_lo bits

        if (v == static_cast<T>(0U))
            v = static_cast<T>(static_cast<T>(1U) << drop_lo);           // CLZ/CTZ require a non-zero value

        CHECK_EQUAL(RefCountLeadingZeros(v),  stk::CountLeadingZeros(v));
        CHECK_EQUAL(RefCountTrailingZeros(v), stk::CountTrailingZeros(v));
    }
}

TEST_GROUP(CountZeros)
{
    void setup() {}
    void teardown() {}
};

TEST(CountZeros, KnownValues8)
{
    CHECK_EQUAL(7U, stk::CountLeadingZeros(static_cast<uint8_t>(0x01U)));
    CHECK_EQUAL(0U, stk::CountLeadingZeros(static_cast<uint8_t>(0x80U)));
    CHECK_EQUAL(0U, stk::CountLeadingZeros(static_cast<uint8_t>(0xFFU)));
    CHECK_EQUAL(4U, stk::CountLeadingZeros(static_cast<uint8_t>(0x0FU)));

    CHECK_EQUAL(0U, stk::CountTrailingZeros(static_cast<uint8_t>(0x01U)));
    CHECK_EQUAL(7U, stk::CountTrailingZeros(static_cast<uint8_t>(0x80U)));
    CHECK_EQUAL(0U, stk::CountTrailingZeros(static_cast<uint8_t>(0xFFU)));
    CHECK_EQUAL(4U, stk::CountTrailingZeros(static_cast<uint8_t>(0xF0U)));
}

TEST(CountZeros, KnownValues16)
{
    CHECK_EQUAL(15U, stk::CountLeadingZeros(static_cast<uint16_t>(0x0001U)));
    CHECK_EQUAL(0U,  stk::CountLeadingZeros(static_cast<uint16_t>(0x8000U)));
    CHECK_EQUAL(8U,  stk::CountLeadingZeros(static_cast<uint16_t>(0x00FFU)));

    CHECK_EQUAL(0U,  stk::CountTrailingZeros(static_cast<uint16_t>(0x0001U)));
    CHECK_EQUAL(15U, stk::CountTrailingZeros(static_cast<uint16_t>(0x8000U)));
    CHECK_EQUAL(8U,  stk::CountTrailingZeros(static_cast<uint16_t>(0xFF00U)));
}

TEST(CountZeros, KnownValues32)
{
    CHECK_EQUAL(31U, stk::CountLeadingZeros(static_cast<uint32_t>(0x00000001UL)));
    CHECK_EQUAL(0U,  stk::CountLeadingZeros(static_cast<uint32_t>(0x80000000UL)));
    CHECK_EQUAL(16U, stk::CountLeadingZeros(static_cast<uint32_t>(0x0000FFFFUL)));
    CHECK_EQUAL(4U,  stk::CountLeadingZeros(static_cast<uint32_t>(0x0FFFFFFFUL)));

    CHECK_EQUAL(0U,  stk::CountTrailingZeros(static_cast<uint32_t>(0x00000001UL)));
    CHECK_EQUAL(31U, stk::CountTrailingZeros(static_cast<uint32_t>(0x80000000UL)));
    CHECK_EQUAL(16U, stk::CountTrailingZeros(static_cast<uint32_t>(0xFFFF0000UL)));
    CHECK_EQUAL(28U, stk::CountTrailingZeros(static_cast<uint32_t>(0xF0000000UL)));
}

TEST(CountZeros, KnownValues64)
{
    CHECK_EQUAL(63U, stk::CountLeadingZeros(static_cast<uint64_t>(0x0000000000000001ULL)));
    CHECK_EQUAL(0U,  stk::CountLeadingZeros(static_cast<uint64_t>(0x8000000000000000ULL)));
    CHECK_EQUAL(32U, stk::CountLeadingZeros(static_cast<uint64_t>(0x00000000FFFFFFFFULL)));
    CHECK_EQUAL(31U, stk::CountLeadingZeros(static_cast<uint64_t>(0x0000000100000000ULL)));

    CHECK_EQUAL(0U,  stk::CountTrailingZeros(static_cast<uint64_t>(0x0000000000000001ULL)));
    CHECK_EQUAL(63U, stk::CountTrailingZeros(static_cast<uint64_t>(0x8000000000000000ULL)));
    CHECK_EQUAL(32U, stk::CountTrailingZeros(static_cast<uint64_t>(0x0000000100000000ULL)));
    CHECK_EQUAL(31U, stk::CountTrailingZeros(static_cast<uint64_t>(0x0000000080000000ULL)));
}

// Regression: the portable 64-bit CountLeadingZeros fallback once used thresholds with the low 32 bits zeroed
// (0x0FFFFFFF00000000, ...) for the last three steps, which returned 3 for this value instead of 4.
TEST(CountZeros, Clz64LowerHalfSetRegression)
{
    CHECK_EQUAL(4U, stk::CountLeadingZeros(static_cast<uint64_t>(0x0FFFFFFFF0000001ULL)));
    CHECK_EQUAL(2U, stk::CountLeadingZeros(static_cast<uint64_t>(0x3FFFFFFFFFFFFFFFULL)));
    CHECK_EQUAL(1U, stk::CountLeadingZeros(static_cast<uint64_t>(0x7FFFFFFF12345678ULL)));
    CHECK_EQUAL(3U, stk::CountLeadingZeros(static_cast<uint64_t>(0x1FFFFFFF00000001ULL)));
    CHECK_EQUAL(0U, stk::CountLeadingZeros(static_cast<uint64_t>(0xFFFFFFFFFFFFFFFFULL)));
}

TEST(CountZeros, ReturnTypes)
{
    static_assert(std::is_same<decltype(stk::CountLeadingZeros(static_cast<uint32_t>(1U))), uint32_t>::value,
        "CountLeadingZeros must return uint32_t");
    static_assert(std::is_same<decltype(stk::CountTrailingZeros(static_cast<uint32_t>(1U))), uint8_t>::value,
        "CountTrailingZeros must return uint8_t");
}

TEST(CountZeros, SingleBit)
{
    CheckEverySingleBit<uint8_t>();
    CheckEverySingleBit<uint16_t>();
    CheckEverySingleBit<uint32_t>();
    CheckEverySingleBit<uint64_t>();
    CheckEverySingleBit<unsigned int>();
    CheckEverySingleBit<unsigned long>();
    CheckEverySingleBit<unsigned long long>();
    CheckEverySingleBit<size_t>();
}

TEST(CountZeros, BitRuns)
{
    CheckBitRuns<uint8_t>();
    CheckBitRuns<uint16_t>();
    CheckBitRuns<uint32_t>();
    CheckBitRuns<uint64_t>();
}

TEST(CountZeros, BitPairs)
{
    CheckBitPairs<uint8_t>();
    CheckBitPairs<uint16_t>();
    CheckBitPairs<uint32_t>();
    CheckBitPairs<uint64_t>();
}

TEST(CountZeros, ExhaustiveNarrowTypes)
{
    CheckExhaustive<uint8_t>();
    CheckExhaustive<uint16_t>();
}

TEST(CountZeros, PseudoRandomWideTypes)
{
    CheckPseudoRandom<uint32_t>();
    CheckPseudoRandom<uint64_t>();
}

// Used by the scheduler (UpdateTaskState) and the priority bitmap: the highest set bit index is (bits-1) - CLZ and
// the lowest set bit index is CTZ, so for a single-bit value both must agree.
TEST(CountZeros, ClzCtzConsistency)
{
    for (uint32_t i = 0U; i < 64U; ++i)
    {
        const uint64_t v = (1ULL << i);

        CHECK_EQUAL(63U - stk::CountLeadingZeros(v), static_cast<uint32_t>(stk::CountTrailingZeros(v)));
    }
}

// note: the zero-input STK_ASSERT is not tested: both functions are noexcept, so the TestAssertPassed exception
//       thrown by the test assert handler would terminate the process, and with rethrow disabled the call would
//       reach __builtin_clz(0)/__builtin_ctz(0) which is undefined behaviour.

} // namespace stk
} // namespace test
