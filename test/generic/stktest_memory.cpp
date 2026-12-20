/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#include <new>        // placement new
#include <string.h>   // memset
#include <functional> // std::function

// fix placement new overridden by CppUTest
#undef CPPUTEST_USE_MEM_LEAK_DETECTION
#define CPPUTEST_USE_MEM_LEAK_DETECTION 0

#include "stktest.h"
#include <memory/stk_memory.h>

#include <stdlib.h> // malloc, free
#include <stddef.h> // max_align_t
#include <stdint.h> // SIZE_MAX
#include <utility>  // std::move

#include "stktest_memory_backend.h"

namespace stk {
namespace test {

MemBackendState g_MemBackend = { 0, 0, 0, 0, 0, false };

} // namespace test
} // namespace stk

// Backend of memory::MemoryAllocator (the test project does not link one): malloc/free with call counters and failure
// injection (see MemBackendState), shared by the whole test suite. Required by the heap-storage constructors of the
// pools and by every MemoryAllocator test.
namespace stk {
namespace memory {

void *MemoryAllocator::Weak::Allocate(size_t size)
{
    test::MemBackendState &b = test::g_MemBackend;

    ++b.alloc_calls;
    b.last_size = size;

    void *ptr = NULL;

    if (!b.fail_alloc)
    {
        ptr = malloc(size);
        if (ptr != NULL)
            ++b.outstanding;
    }

    return ptr;
}

void MemoryAllocator::Weak::Free(void *ptr)
{
    test::MemBackendState &b = test::g_MemBackend;

    ++b.free_calls;

    if (ptr != NULL)
    {
        --b.outstanding;
        free(ptr);
    }
}

MemoryAllocator::Stats MemoryAllocator::Weak::GetStats()
{
    const test::MemBackendState &b = test::g_MemBackend;

    Stats st(b.stats_capacity);
    st.allocated      = b.outstanding;
    st.allocate_count = b.alloc_calls;
    st.free_count     = b.free_calls;
    return st;
}

} // namespace memory
} // namespace stk

namespace stk {
namespace test {

// ============================================================================ //
// ============================ memory::BytePool ============================== //
// ============================================================================ //

TEST_GROUP(MemoryBytePool)
{
    void setup() {}
    void teardown()
    {
        g_TestContext.RethrowAssertException(true);
        g_TestContext.ExpectAssert(false);
        g_TestContext.ExpectPanic(false);
        test::g_PanicValue = KERNEL_PANIC_NONE;
        test::g_InsideISR  = false;

        // every operation must leave the critical section balanced
        CHECK_EQUAL(0, test::g_CriticalSectionState);
    }
};

// compares size_t values (avoids ambiguous CHECK_EQUAL overloads between size_t / int)
#define BP_EQ(expected, actual) CHECK_EQUAL((unsigned long)(expected), (unsigned long)(actual))

// size of the overrun guard word if enabled (mirrors the private BytePool::GUARD_SIZE)
static const size_t BP_GUARD = ((STK_MEMORY_BYTEPOOL_GUARD != 0) ? 4U : 0U);

// payload used by most tests and the pool space one such allocation takes (header + aligned payload + guard)
static const size_t BP_SLOT = 64U;
static const size_t BP_R    = memory::BytePool::RequiredSize(BP_SLOT);

// ---------------------------------------------------------------------------- //
// Test infrastructure
// ---------------------------------------------------------------------------- //

// BytePool blocks inside memory::ConditionVariable (TimedAlloc with a timeout) through IKernelService::Wait(). A fake
// service is installed instead of a kernel: it scripts the outcome of Wait() and executes the actions of "other tasks"
// (Free(), time advance, stealing the memory) from on_wait while the caller is blocked.
struct BpServiceFake : public KernelServiceMock
{
    static const uint32_t SCRIPT_MAX = 4;

    BpServiceFake()
    {
        wait_calls = 0; wake_calls = 0; last_wait_timeout = 0; last_wait_sobj = NULL;
        script_n = 0; script_idx = 0;
        m_ticks = 1000; // away from 0 so a deadline computation bug (deadline == timeout) shows up
    }

    // outcomes of the consecutive Wait() calls (the default is a timeout)
    void Script(EWaitResult r1, EWaitResult r2 = WAIT_RESULT_TIMEOUT, EWaitResult r3 = WAIT_RESULT_TIMEOUT)
    {
        script[0] = r1; script[1] = r2; script[2] = r3;
        script_n = 3; script_idx = 0;
    }

    EWaitResult Wait(ISyncObject *sobj, CriticalSectionSession cs_ses, Timeout timeout) override
    {
        // like the kernel: the critical section of the caller is released while the task is blocked
        const WaitCriticalSectionRelease released(cs_ses);

        ++wait_calls;
        last_wait_timeout = timeout;
        last_wait_sobj    = sobj;

        EWaitResult r = WAIT_RESULT_TIMEOUT;
        if (script_idx < script_n)
            r = script[script_idx++];

        // actions of the other tasks which happen while the caller is blocked
        if (on_wait)
            on_wait(wait_calls);

        return r;
    }

    // with 2+ waiters the choice of the next one is delegated to the kernel (ISyncObject::FindNextWaiter), the base
    // mock returns nullptr there: reduced to FIFO, the first waiter in the list (arrival order)
    IWaitObject *SelectWaiter(IWaitObject::ListHeadType &wlist, EWaitOrder) override
    {
        return detail::DListCast::ListEntryToParent<IWaitObject>(wlist.GetFirst());
    }

    EWaitResult WaitEventFlags(ISyncObject *sobj, CriticalSectionSession cs_ses, Timeout timeout, EventFlagsType flags,
            uint32_t options) override
        {
            STK_UNUSED(flags);
            STK_UNUSED(options);
            return Wait(sobj, cs_ses, timeout);
        }
    
        void WakeSatisfied(ISyncObject *sobj, EventFlagsType flags_word) override
        {
            STK_UNUSED(flags_word);
            Wake(sobj, true);
        }

    TId Wake(ISyncObject *sobj, bool all) override
    {
        IWaitObject::ListHeadType &wlist = GetMutableWaitList(sobj);

        const IWaitObject *const first = detail::DListCast::ListEntryToParent<IWaitObject>(wlist.GetFirst());
        const TId tid = ((first != NULL) ? first->GetTid() : TID_NONE);

        if (all)
            ISyncObject::WakeAll(wlist);
        else
            ISyncObject::WakeOne(wlist, WAIT_ORDER_FIFO);

        ++wake_calls;
        return tid;
    }

    std::function<void(uint32_t)> on_wait; //!< called inside Wait() with the 1-based number of the call
    uint32_t     wake_calls;
    uint32_t     wait_calls;
    Timeout      last_wait_timeout;
    ISyncObject *last_wait_sobj;
    EWaitResult  script[SCRIPT_MAX];
    uint32_t     script_n;
    uint32_t     script_idx;
};

// installs the fake as the kernel service for the scope of a test (declare it before the pool under test)
struct BpFixture
{
    BpFixture() : prev(g_KernelService)
    {
        g_KernelService = &fake;
    }

    ~BpFixture()
    {
        g_KernelService = prev;
    }

    BpServiceFake   fake;
    IKernelService *prev;
};

// asserts are expected (and do not throw): the API call proceeds and reports the failure by its return value
struct BpExpectAssert
{
    BpExpectAssert()
    {
        g_TestContext.ExpectAssert(true);
        g_TestContext.RethrowAssertException(false);
    }

    ~BpExpectAssert()
    {
        g_TestContext.ExpectAssert(false);
        g_TestContext.RethrowAssertException(true);
    }
};

// A blocked task which is not bound to a kernel: it is put into the wait list of the object the pool blocks on (handed
// to Wait() of the fake service), so the number of tasks woken by Free() can be counted. Wake() mimics the real wait
// object: it removes itself from the wait list. (Own name and anonymous namespace: stktest_sync.cpp has a similar stub.)
namespace {

struct BpWaiter final : public IWaitObject
{
    explicit BpWaiter(TId tid) : m_tid(tid), m_sobj(NULL), m_wake_count(0), m_state(STATE_WAIT)
    {}

    TId GetTid() const override { return m_tid; }
    IKernelTask *GetKernelTask() const override { return nullptr; }

    void Wake(bool) override
    {
        ++m_wake_count;
        Detach();
    }

    void WakeDeleted() override
    {
        m_state = STATE_DELETED;
        Detach();
    }

    EState GetState() const override { return m_state; }
    bool Tick(Timeout) override { return false; }

    void Attach(ISyncObject *sobj)
    {
        sobj->AddWaitObject(this);
        m_sobj = sobj;
    }

    void Detach()
    {
        if (m_sobj != NULL)
        {
            m_sobj->RemoveWaitObject(this);
            m_sobj = NULL;
        }
    }

    TId          m_tid;
    ISyncObject *m_sobj;
    uint32_t     m_wake_count;
    EState       m_state;
};

} // namespace

// ---------------------------------------------------------------------------- //
// Construction
// ---------------------------------------------------------------------------- //

TEST(MemoryBytePool, Constants)
{
    // alignment is a power of two not less than 4, the header is max(8, alignment) and keeps payloads aligned
    CHECK_TRUE(memory::BytePool::BLOCK_ALIGN >= 4U);
    CHECK_TRUE((memory::BytePool::BLOCK_ALIGN & (memory::BytePool::BLOCK_ALIGN - 1U)) == 0U);
    CHECK_TRUE(memory::BytePool::HEADER_SIZE >= 8U);
    CHECK_TRUE(memory::BytePool::HEADER_SIZE >= memory::BytePool::BLOCK_ALIGN);
    BP_EQ(0, memory::BytePool::HEADER_SIZE % memory::BytePool::BLOCK_ALIGN);
}

TEST(MemoryBytePool, AlignSize)
{
    const size_t a = memory::BytePool::BLOCK_ALIGN;

    BP_EQ(0,     memory::BytePool::AlignSize(0));
    BP_EQ(a,     memory::BytePool::AlignSize(1));
    BP_EQ(a,     memory::BytePool::AlignSize(a));
    BP_EQ(2 * a, memory::BytePool::AlignSize(a + 1));
    BP_EQ(2 * a, memory::BytePool::AlignSize(2 * a));
}

TEST(MemoryBytePool, RequiredSize)
{
    const size_t h = memory::BytePool::HEADER_SIZE;

    BP_EQ(memory::BytePool::AlignSize(BP_SLOT + BP_GUARD) + h, memory::BytePool::RequiredSize(BP_SLOT));
    CHECK_TRUE(memory::BytePool::RequiredSize(1) >= h + memory::BytePool::BLOCK_ALIGN);
    BP_EQ(0, memory::BytePool::RequiredSize(BP_SLOT) % memory::BytePool::BLOCK_ALIGN);

    // monotonic
    CHECK_TRUE(memory::BytePool::RequiredSize(BP_SLOT + 1) >= memory::BytePool::RequiredSize(BP_SLOT));
}

TEST(MemoryBytePool, ExternalStorage)
{
    BpFixture f;

    alignas(memory::BytePool::BLOCK_ALIGN) uint8_t buf[512];
    memory::BytePool pool(buf, sizeof(buf), "ext");

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(sizeof(buf), pool.GetSize());
    BP_EQ(sizeof(buf) - memory::BytePool::HEADER_SIZE - BP_GUARD, pool.GetMaxRequest());

    const memory::MemoryAllocator::Stats st = pool.GetStats();
    BP_EQ(sizeof(buf), st.capacity);
    BP_EQ(0, st.allocated);

    BP_EQ(0, pool.GetAllocFailCount());
    BP_EQ(0, pool.GetPeakUsedSize());
    BP_EQ(0, pool.GetMaxScanLength());
    CHECK_EQUAL(TID_NONE, pool.GetNextWaiter());
    CHECK_TRUE(pool.GetWaitList().IsEmpty());
}

TEST(MemoryBytePool, ExternalStorage_Misaligned)
{
    BpFixture f;

    alignas(memory::BytePool::BLOCK_ALIGN) uint8_t buf[512 + memory::BytePool::BLOCK_ALIGN];

    // start 1 byte past an aligned address: the head and the tail which do not fit are not used
    uint8_t *const start = buf + 1;
    const size_t   size  = 512;

    memory::BytePool pool(start, size);

    CHECK_TRUE(pool.IsStorageValid());
    CHECK_TRUE(pool.GetSize() <= (size - 1U));
    CHECK_TRUE(pool.GetSize() > (size - 2U * memory::BytePool::BLOCK_ALIGN));
    BP_EQ(0, pool.GetSize() % memory::BytePool::BLOCK_ALIGN);

    // returned payloads are aligned anyway
    void *p = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(p != NULL);
    BP_EQ(0, reinterpret_cast<uintptr_t>(p) % memory::BytePool::BLOCK_ALIGN);
    CHECK_TRUE(pool.Free(p));
}

TEST(MemoryBytePool, ExternalStorage_TooSmall)
{
    BpFixture f;
    BpExpectAssert ea; // storage_size >= MIN_BLOCK_SIZE is an API contract

    uint8_t tiny[4];
    memory::BytePool pool(tiny, sizeof(tiny));

    CHECK_FALSE(pool.IsStorageValid());
    BP_EQ(0, pool.GetSize());
    BP_EQ(0, pool.GetMaxRequest());
    BP_EQ(0, pool.GetStats().capacity);

    // unusable pool: nothing can be allocated or freed
    CHECK_TRUE(pool.TryAlloc(1) == NULL);
    CHECK_FALSE(pool.Free(tiny));

    size_t available = 1, largest = 1, fragments = 1;
    pool.GetInfo(available, largest, fragments);
    BP_EQ(0, available);
    BP_EQ(0, largest);
    BP_EQ(0, fragments);
}

TEST(MemoryBytePool, ExternalStorage_Null)
{
    BpFixture f;
    BpExpectAssert ea; // storage != nullptr is an API contract

    memory::BytePool pool(static_cast<uint8_t *>(NULL), 256);

    CHECK_FALSE(pool.IsStorageValid());
    BP_EQ(0, pool.GetSize());
    CHECK_TRUE(pool.TryAlloc(8) == NULL);
}

#if (SIZE_MAX > 0xFFFFFFFFUL)
// block sizes are 32-bit: an area larger than 4 GB is trimmed to the largest 32-bit multiple of BLOCK_ALIGN (Init())
TEST(MemoryBytePool, ExternalStorage_TrimmedTo32BitLimit)
{
    BpFixture f;

    // the pool touches only the headers it creates, so a small real buffer stands in for a huge area; every block
    // lives at the start of it (the first one and the tail split off by the allocation)
    alignas(memory::BytePool::BLOCK_ALIGN) uint8_t buf[512];

    const size_t limit = (static_cast<size_t>(0xFFFFFFFFUL) & ~(memory::BytePool::BLOCK_ALIGN - 1U));
    const size_t huge  = (static_cast<size_t>(1U) << 32) + 4096U; // does not fit 32 bits

    memory::BytePool pool(buf, huge, "huge");

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(limit, pool.GetSize());
    BP_EQ(limit, pool.GetStats().capacity);
    BP_EQ(limit - memory::BytePool::HEADER_SIZE - BP_GUARD, pool.GetMaxRequest());

    // the trimmed pool works: the block is carved from the start of the area and returned back
    void *p = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(p != NULL);
    CHECK_TRUE(reinterpret_cast<uintptr_t>(p) >= reinterpret_cast<uintptr_t>(buf));
    CHECK_TRUE(reinterpret_cast<uintptr_t>(p) + BP_SLOT <= reinterpret_cast<uintptr_t>(buf) + sizeof(buf));
    BP_EQ(BP_R, pool.GetStats().allocated);

    CHECK_TRUE(pool.Free(p));
    BP_EQ(0, pool.GetStats().allocated);
}

// a size exactly at the limit is not trimmed any further
TEST(MemoryBytePool, ExternalStorage_At32BitLimit)
{
    BpFixture f;

    alignas(memory::BytePool::BLOCK_ALIGN) uint8_t buf[512];

    const size_t limit = (static_cast<size_t>(0xFFFFFFFFUL) & ~(memory::BytePool::BLOCK_ALIGN - 1U));

    memory::BytePool pool(buf, limit, "limit");

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(limit, pool.GetSize());
}
#endif // SIZE_MAX > 0xFFFFFFFF

// the walk over the blocks finds a header which was overwritten (e.g. by an overrun of the preceding payload): the
// corruption is asserted, the allocation stops scanning and fails instead of following a bogus block size
TEST(MemoryBytePool, TryAlloc_CorruptedHeader)
{
    // 0: invalid state, 1: size below the smallest block, 2: size not a multiple of the alignment,
    // 3: size reaching beyond the end of the pool
    for (int kind = 0; kind < 4; ++kind)
    {
        BpFixture f;
        BpExpectAssert ea; // pool metadata is corrupted (asserted)

        alignas(memory::BytePool::BLOCK_ALIGN) uint8_t buf[512];
        memory::BytePool pool(buf, sizeof(buf), "corrupt");

        // one used block followed by the free tail
        void *a = pool.TryAlloc(BP_SLOT);
        CHECK_TRUE(a != NULL);

        // header layout: uint32_t size, uint32_t state (see BytePool::BlockHeader)
        uint8_t *const hdr  = (static_cast<uint8_t *>(a) - memory::BytePool::HEADER_SIZE);
        uint32_t *const tail = reinterpret_cast<uint32_t *>(hdr + reinterpret_cast<const uint32_t *>(hdr)[0]);

        switch (kind)
        {
        case 0: tail[1] = 0xDEADBEEFUL; break;
        case 1: tail[0] = 0U; break;
        case 2: tail[0] = static_cast<uint32_t>(sizeof(buf) - BP_R - 1U); break;
        default: tail[0] = static_cast<uint32_t>(sizeof(buf) * 2U); break;
        }

        // the scan has to cross the corrupted header to find free memory: the allocation fails
        CHECK_TRUE(pool.TryAlloc(BP_SLOT) == NULL);
        BP_EQ(1, pool.GetAllocFailCount());

        // the block in front of the corruption is intact and can still be returned
        CHECK_TRUE(pool.Free(a));
    }
}

// GetInfo() walks the whole pool: a corrupted header is asserted and the walk stops there, the part in front of the
// corruption is still reported, nothing behind it is
TEST(MemoryBytePool, GetInfo_CorruptedHeader)
{
    // 0: invalid state, 1: size below the smallest block, 2: size not a multiple of the alignment,
    // 3: size reaching beyond the end of the pool
    for (int kind = 0; kind < 4; ++kind)
    {
        BpFixture f;
        BpExpectAssert ea; // pool metadata is corrupted (asserted)

        alignas(memory::BytePool::BLOCK_ALIGN) uint8_t buf[512];
        memory::BytePool pool(buf, sizeof(buf), "corrupt");

        // layout: [free hole][used b][free tail]
        void *a = pool.TryAlloc(BP_SLOT);
        void *b = pool.TryAlloc(BP_SLOT);
        CHECK_TRUE(a != NULL && b != NULL);
        CHECK_TRUE(pool.Free(a));

        // sanity: intact pool reports the hole and the tail as two free runs
        {
            size_t available = 0, largest = 0, fragments = 0;
            pool.GetInfo(available, largest, fragments);
            BP_EQ(2, fragments);
        }

        // header layout: uint32_t size, uint32_t state (see BytePool::BlockHeader)
        uint8_t *const hdr_b = (static_cast<uint8_t *>(b) - memory::BytePool::HEADER_SIZE);
        uint32_t *const tail = reinterpret_cast<uint32_t *>(hdr_b + reinterpret_cast<const uint32_t *>(hdr_b)[0]);

        switch (kind)
        {
        case 0: tail[1] = 0xDEADBEEFUL; break;
        case 1: tail[0] = 0U; break;
        case 2: tail[0] = static_cast<uint32_t>(sizeof(buf) - (2U * BP_R) - 1U); break;
        default: tail[0] = static_cast<uint32_t>(sizeof(buf) * 2U); break;
        }

        size_t available = 0, largest = 0, fragments = 0;
        pool.GetInfo(available, largest, fragments);

        // only the hole in front of the used block was accounted before the walk stopped
        const size_t hole = (BP_R - memory::BytePool::HEADER_SIZE - BP_GUARD);
        BP_EQ(hole, available);
        BP_EQ(hole, largest);
        BP_EQ(1, fragments);

        CHECK_TRUE(pool.Free(b));
    }
}

// corruption of the very first header: the walk stops at once and reports nothing
TEST(MemoryBytePool, GetInfo_CorruptedFirstHeader)
{
    BpFixture f;
    BpExpectAssert ea;

    alignas(memory::BytePool::BLOCK_ALIGN) uint8_t buf[512];
    memory::BytePool pool(buf, sizeof(buf), "corrupt");

    void *a = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL);

    uint32_t *const hdr   = (reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(a) - memory::BytePool::HEADER_SIZE));
    const uint32_t  state = hdr[1];

    hdr[1] = 0xDEADBEEFUL;

    size_t available = 1, largest = 1, fragments = 1;
    pool.GetInfo(available, largest, fragments);
    BP_EQ(0, available);
    BP_EQ(0, largest);
    BP_EQ(0, fragments);

    // restore the header so that the block can be returned
    hdr[1] = state;
    CHECK_TRUE(pool.Free(a));
}

TEST(MemoryBytePool, StaticPool)
{
    BpFixture f;

    memory::StaticBytePool<1024> pool("static");

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(1024, pool.GetSize());
    BP_EQ(1024 - memory::BytePool::HEADER_SIZE - BP_GUARD, pool.GetMaxRequest());

    // the embedded storage is aligned
    void *p = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(p != NULL);
    BP_EQ(0, reinterpret_cast<uintptr_t>(p) % memory::BytePool::BLOCK_ALIGN);
    CHECK_TRUE(pool.Free(p));
}

#if STK_MEMORY_HAS_HEAP
TEST(MemoryBytePool, HeapStorage)
{
    BpFixture f;

    memory::BytePool pool(static_cast<size_t>(256), "heap");

    CHECK_TRUE(pool.IsStorageValid());
    CHECK_TRUE(pool.GetSize() <= 256U);
    CHECK_TRUE(pool.GetSize() > (256U - memory::BytePool::BLOCK_ALIGN));

    void *p = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(p != NULL);
    CHECK_TRUE(pool.Free(p));

    // storage is released by the destructor (leaks are reported by the CppUTest leak detector)
}
#endif

// ---------------------------------------------------------------------------- //
// TryAlloc / Free
// ---------------------------------------------------------------------------- //

TEST(MemoryBytePool, TryAlloc_Basic)
{
    BpFixture f;
    memory::StaticBytePool<1024> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);

    CHECK_TRUE(a != NULL);
    CHECK_TRUE(b != NULL);
    CHECK_TRUE(a != b);
    BP_EQ(0, reinterpret_cast<uintptr_t>(a) % memory::BytePool::BLOCK_ALIGN);
    BP_EQ(0, reinterpret_cast<uintptr_t>(b) % memory::BytePool::BLOCK_ALIGN);

    // blocks do not overlap: payloads keep their own contents
    memset(a, 0xAA, BP_SLOT);
    memset(b, 0xBB, BP_SLOT);
    for (size_t i = 0; i < BP_SLOT; ++i)
    {
        CHECK_EQUAL(0xAA, static_cast<uint8_t *>(a)[i]);
        CHECK_EQUAL(0xBB, static_cast<uint8_t *>(b)[i]);
    }

    // consumption includes headers
    BP_EQ(2 * BP_R, pool.GetStats().allocated);

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
    BP_EQ(0, pool.GetStats().allocated);
}

TEST(MemoryBytePool, TryAlloc_OddSizesAreAligned)
{
    BpFixture f;
    memory::StaticBytePool<1024> pool;

    void *p[5];
    const size_t sizes[5] = { 1, 3, 7, 13, 33 };

    for (int i = 0; i < 5; ++i)
    {
        p[i] = pool.TryAlloc(sizes[i]);
        CHECK_TRUE(p[i] != NULL);
        BP_EQ(0, reinterpret_cast<uintptr_t>(p[i]) % memory::BytePool::BLOCK_ALIGN);

        // the whole requested range is usable
        memset(p[i], 0x5A, sizes[i]);
    }

    for (int i = 0; i < 5; ++i)
        CHECK_TRUE(pool.Free(p[i]));
}

TEST(MemoryBytePool, TryAlloc_ZeroSizeFails)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;

    CHECK_TRUE(pool.TryAlloc(0) == NULL);

    void *p = reinterpret_cast<void *>(0x1);
    CHECK_EQUAL(WAIT_RESULT_FAIL, pool.TimedAllocEx(&p, 0, NO_WAIT));
    CHECK_TRUE(p == NULL);

    // an invalid request is not a pool exhaustion
    BP_EQ(0, pool.GetAllocFailCount());
    BP_EQ(0, f.fake.wait_calls);
}

TEST(MemoryBytePool, TryAlloc_OversizedFails)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;

    CHECK_TRUE(pool.TryAlloc(pool.GetMaxRequest() + 1) == NULL);
    BP_EQ(1, pool.GetAllocFailCount());

    // size_t overflow safety
    CHECK_TRUE(pool.TryAlloc(static_cast<size_t>(~static_cast<size_t>(0))) == NULL);
    BP_EQ(2, pool.GetAllocFailCount());

    void *p = reinterpret_cast<void *>(0x1);
    CHECK_EQUAL(WAIT_RESULT_FAIL, pool.TimedAllocEx(&p, pool.GetMaxRequest() + 1, WAIT_INFINITE));
    CHECK_TRUE(p == NULL);

    // fails immediately, never blocks forever on a request which can not succeed
    BP_EQ(0, f.fake.wait_calls);
    BP_EQ(3, pool.GetAllocFailCount());
}

TEST(MemoryBytePool, TryAlloc_MaxRequest)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;

    void *p = pool.TryAlloc(pool.GetMaxRequest());
    CHECK_TRUE(p != NULL);

    // the pool is fully consumed by a single block
    BP_EQ(pool.GetSize(), pool.GetStats().allocated);
    CHECK_TRUE(pool.TryAlloc(1) == NULL);

    // the whole payload is usable
    memset(p, 0x33, pool.GetMaxRequest());

    CHECK_TRUE(pool.Free(p));

    // and can be repeated
    p = pool.TryAlloc(pool.GetMaxRequest());
    CHECK_TRUE(p != NULL);
    CHECK_TRUE(pool.Free(p));
}

TEST(MemoryBytePool, TryAlloc_Exhaustion)
{
    BpFixture f;
    memory::StaticBytePool<4 * BP_R> pool;

    void *p[4];
    for (int i = 0; i < 4; ++i)
    {
        p[i] = pool.TryAlloc(BP_SLOT);
        CHECK_TRUE(p[i] != NULL);
    }

    BP_EQ(4 * BP_R, pool.GetPeakUsedSize());

    // out of memory
    CHECK_TRUE(pool.TryAlloc(BP_SLOT) == NULL);
    BP_EQ(1, pool.GetAllocFailCount());

    void *out = reinterpret_cast<void *>(0x1);
    CHECK_EQUAL(WAIT_RESULT_TIMEOUT, pool.TimedAllocEx(&out, BP_SLOT, NO_WAIT));
    CHECK_TRUE(out == NULL);
    BP_EQ(2, pool.GetAllocFailCount());

    // NO_WAIT never blocks
    BP_EQ(0, f.fake.wait_calls);

    for (int i = 0; i < 4; ++i)
        CHECK_TRUE(pool.Free(p[i]));

    // a failed request must not change the peak
    BP_EQ(4 * BP_R, pool.GetPeakUsedSize());
}

TEST(MemoryBytePool, Free_Nullptr)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;

    CHECK_FALSE(pool.Free(NULL));
}

TEST(MemoryBytePool, Free_ReusesFirstFreeBlock)
{
    BpFixture f;
    memory::StaticBytePool<1024> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);

    CHECK_TRUE(pool.Free(a));

    // the hole at the start is found again
    void *c = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(c == a);

    CHECK_TRUE(pool.Free(b));
    CHECK_TRUE(pool.Free(c));
}

TEST(MemoryBytePool, Free_DoubleFree)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;

    void *p = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(p != NULL);
    CHECK_TRUE(pool.Free(p));

    {
        BpExpectAssert ea;
        CHECK_FALSE(pool.Free(p)); // the block is not in use
    }

    // the pool is intact
    BP_EQ(0, pool.GetStats().allocated);
    p = pool.TryAlloc(pool.GetMaxRequest());
    CHECK_TRUE(p != NULL);
    CHECK_TRUE(pool.Free(p));
}

TEST(MemoryBytePool, Free_ForeignPointer)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;
    BpExpectAssert ea;

    uint8_t outside[32];

    // does not belong to the pool (lies outside of its range)
    CHECK_FALSE(pool.Free(outside));

    // inside the pool but before the first payload
    void *p = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(p != NULL);
    CHECK_FALSE(pool.Free(static_cast<uint8_t *>(p) - memory::BytePool::HEADER_SIZE));

    // misaligned payload address
    CHECK_FALSE(pool.Free(static_cast<uint8_t *>(p) + 1));

    // the real block is still alive and freeable
    BP_EQ(BP_R, pool.GetStats().allocated);
    CHECK_TRUE(pool.Free(p));
}

TEST(MemoryBytePool, Free_NotBlockStart)
{
    BpFixture f;
    memory::StaticBytePool<512> pool;
    BpExpectAssert ea;

    // the address of a free block's payload (state is FREE, not USED) is not accepted
    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);
    CHECK_TRUE(pool.Free(b));

    CHECK_FALSE(pool.Free(b));

    CHECK_TRUE(pool.Free(a));
}

#if STK_MEMORY_BYTEPOOL_GUARD
TEST(MemoryBytePool, Free_GuardOverrun)
{
    BpFixture f;
    memory::StaticBytePool<512> pool;

    void *p = pool.TryAlloc(16);
    CHECK_TRUE(p != NULL);

    // overwrite the guard word which follows the aligned payload
    uint32_t *const guard = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(p) + memory::BytePool::AlignSize(16 + BP_GUARD) - sizeof(uint32_t));
    const uint32_t saved = *guard;
    *guard = 0xDEADBEEFU;

    {
        BpExpectAssert ea;
        CHECK_FALSE(pool.Free(p)); // overrun reported, the block is kept
    }

    // restore the guard to release the block and finish cleanly
    *guard = saved;
    CHECK_TRUE(pool.Free(p));
}
#endif

// ---------------------------------------------------------------------------- //
// Split / coalescing / fragmentation
// ---------------------------------------------------------------------------- //

TEST(MemoryBytePool, Split_RemainderStaysFree)
{
    BpFixture f;
    memory::StaticBytePool<512> pool;

    void *p = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(p != NULL);

    size_t available = 0, largest = 0, fragments = 0;
    pool.GetInfo(available, largest, fragments);

    BP_EQ(1, fragments);
    BP_EQ(512 - BP_R - memory::BytePool::HEADER_SIZE - BP_GUARD, largest);
    BP_EQ(largest, available);

    CHECK_TRUE(pool.Free(p));
}

TEST(MemoryBytePool, Split_SkippedIfRemainderTooSmall)
{
    BpFixture f;

    // the remainder is a bare header: too small for a block of its own (header + min payload),
    // so the allocation takes the whole block
    const size_t total = BP_R + memory::BytePool::HEADER_SIZE;

    alignas(memory::BytePool::BLOCK_ALIGN) uint8_t buf[BP_R + memory::BytePool::HEADER_SIZE];
    memory::BytePool pool(buf, sizeof(buf));

    BP_EQ(total, pool.GetSize());

    void *p = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(p != NULL);
    BP_EQ(total, pool.GetStats().allocated);

    size_t available = 1, largest = 1, fragments = 1;
    pool.GetInfo(available, largest, fragments);
    BP_EQ(0, available);
    BP_EQ(0, largest);
    BP_EQ(0, fragments);

    CHECK_TRUE(pool.Free(p));

    // the whole block comes back
    pool.GetInfo(available, largest, fragments);
    BP_EQ(1, fragments);
    BP_EQ(pool.GetMaxRequest(), largest);
}

TEST(MemoryBytePool, Coalesce_AnyFreeOrder)
{
    // all 6 orders in which 3 adjacent blocks can be returned must end with one free block of the full size
    static const int orders[6][3] = { {0,1,2}, {0,2,1}, {1,0,2}, {1,2,0}, {2,0,1}, {2,1,0} };

    for (int o = 0; o < 6; ++o)
    {
        BpFixture f;
        memory::StaticBytePool<3 * BP_R> pool;

        void *p[3];
        for (int i = 0; i < 3; ++i)
        {
            p[i] = pool.TryAlloc(BP_SLOT);
            CHECK_TRUE(p[i] != NULL);
        }
        CHECK_TRUE(pool.TryAlloc(1) == NULL); // full

        for (int i = 0; i < 3; ++i)
            CHECK_TRUE(pool.Free(p[orders[o][i]]));

        size_t available = 0, largest = 0, fragments = 0;
        pool.GetInfo(available, largest, fragments);
        BP_EQ(1, fragments);
        BP_EQ(pool.GetMaxRequest(), largest);

        // the lazily merged run is allocated as a single block
        void *big = pool.TryAlloc(pool.GetMaxRequest());
        CHECK_TRUE(big != NULL);
        CHECK_TRUE(big == p[0]);
        CHECK_TRUE(pool.Free(big));
    }
}

TEST(MemoryBytePool, Fragmentation_Info)
{
    BpFixture f;
    memory::StaticBytePool<4 * BP_R> pool;

    void *p[4];
    for (int i = 0; i < 4; ++i)
        p[i] = pool.TryAlloc(BP_SLOT);

    // free blocks 1 and 3: two separate holes
    CHECK_TRUE(pool.Free(p[1]));
    CHECK_TRUE(pool.Free(p[3]));

    size_t available = 0, largest = 0, fragments = 0;
    pool.GetInfo(available, largest, fragments);

    const size_t hole = BP_R - memory::BytePool::HEADER_SIZE - BP_GUARD;
    BP_EQ(2, fragments);
    BP_EQ(hole, largest);
    BP_EQ(2 * hole, available);

    // external fragmentation: 2 holes could hold 2 blocks, but not a single bigger one
    CHECK_TRUE(pool.TryAlloc(BP_SLOT + memory::BytePool::BLOCK_ALIGN * 8) == NULL);
    BP_EQ(1, pool.GetAllocFailCount());

    // freeing the block between them merges everything into one fragment
    CHECK_TRUE(pool.Free(p[2]));
    pool.GetInfo(available, largest, fragments);
    BP_EQ(1, fragments);
    BP_EQ(3 * BP_R - memory::BytePool::HEADER_SIZE - BP_GUARD, largest);

    CHECK_TRUE(pool.Free(p[0]));
    pool.GetInfo(available, largest, fragments);
    BP_EQ(1, fragments);
    BP_EQ(pool.GetMaxRequest(), largest);
}

TEST(MemoryBytePool, Coalesce_FailedScanLeavesPoolCoalesced)
{
    BpFixture f;
    memory::StaticBytePool<4 * BP_R> pool;

    void *p[4];
    for (int i = 0; i < 4; ++i)
        p[i] = pool.TryAlloc(BP_SLOT);

    // 0 and 1 are free but not merged yet: Free() merges forward only, merging with the preceding
    // block is done by the next scan (0 was freed first, so it does not see 1 as free)
    CHECK_TRUE(pool.Free(p[0]));
    CHECK_TRUE(pool.Free(p[1]));

    // a request which does not fit anywhere: the scan merges the free run on the way
    CHECK_TRUE(pool.TryAlloc(3 * BP_R) == NULL);

    // the merged run satisfies a request bigger than any single former block
    void *big = pool.TryAlloc(2 * BP_R - memory::BytePool::HEADER_SIZE - BP_GUARD);
    CHECK_TRUE(big == p[0]);

    CHECK_TRUE(pool.Free(big));
    CHECK_TRUE(pool.Free(p[2]));
    CHECK_TRUE(pool.Free(p[3]));
}

// ---------------------------------------------------------------------------- //
// Statistics
// ---------------------------------------------------------------------------- //

TEST(MemoryBytePool, Stats_AllocatedAndPeak)
{
    BpFixture f;
    memory::StaticBytePool<1024> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(2 * BP_SLOT);

    const size_t rb = memory::BytePool::RequiredSize(2 * BP_SLOT);

    BP_EQ(BP_R + rb, pool.GetStats().allocated);
    BP_EQ(BP_R + rb, pool.GetPeakUsedSize());
    BP_EQ(1024, pool.GetStats().capacity);

    CHECK_TRUE(pool.Free(b));
    BP_EQ(BP_R, pool.GetStats().allocated);
    BP_EQ(BP_R + rb, pool.GetPeakUsedSize()); // watermark does not drop

    CHECK_TRUE(pool.Free(a));
    BP_EQ(0, pool.GetStats().allocated);
    BP_EQ(BP_R + rb, pool.GetPeakUsedSize());
}

TEST(MemoryBytePool, Stats_ScanLength)
{
    BpFixture f;
    memory::StaticBytePool<1024> pool;

    // the first allocation inspects exactly the initial single free block
    void *a = pool.TryAlloc(BP_SLOT);
    BP_EQ(1, pool.GetMaxScanLength());

    void *b = pool.TryAlloc(BP_SLOT);
#if STK_MEMORY_BYTEPOOL_NEXT_FIT
    // the search starts at the rover, right behind the first block
    BP_EQ(1, pool.GetMaxScanLength());
#else
    // first-fit walks over the first (used) block, then finds the remainder
    BP_EQ(2, pool.GetMaxScanLength());
#endif
    const size_t scan = pool.GetMaxScanLength();

    // the watermark never decreases
    CHECK_TRUE(pool.Free(a));
    void *c = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(c == a);
    BP_EQ(scan, pool.GetMaxScanLength());

    CHECK_TRUE(pool.Free(b));
    CHECK_TRUE(pool.Free(c));
}

// ---------------------------------------------------------------------------- //
// Blocking allocation
// ---------------------------------------------------------------------------- //

TEST(MemoryBytePool, TimedAllocEx_NullBlockFails)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;
    BpExpectAssert ea; // the output pointer must be valid

    CHECK_EQUAL(WAIT_RESULT_FAIL, pool.TimedAllocEx(NULL, BP_SLOT, NO_WAIT));
}

TEST(MemoryBytePool, TimedAllocEx_ImmediateSuccessDoesNotWait)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;

    void *p = NULL;
    CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&p, BP_SLOT, WAIT_INFINITE));
    CHECK_TRUE(p != NULL);
    BP_EQ(0, f.fake.wait_calls);

    void *q = pool.TimedAlloc(8, 10);
    CHECK_TRUE(q != NULL);
    void *r = pool.Alloc(8);
    CHECK_TRUE(r != NULL);

    // blocking variants find the memory immediately and never involve the kernel wait
    BP_EQ(0, f.fake.wait_calls);

    CHECK_TRUE(pool.Free(p));
    CHECK_TRUE(pool.Free(q));
    CHECK_TRUE(pool.Free(r));
}

TEST(MemoryBytePool, TimedAllocEx_InsideISR)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;

    // non-blocking calls are ISR-safe
    {
        ScopedInsideISR isr;

        void *p = pool.TryAlloc(BP_SLOT);
        CHECK_TRUE(p != NULL);
        CHECK_TRUE(pool.Free(p));

        void *out = NULL;
        CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&out, BP_SLOT, NO_WAIT));
        CHECK_TRUE(out != NULL);
        CHECK_TRUE(pool.Free(out));
    }

    // a blocking call inside an ISR violates the API contract
    {
        BpExpectAssert ea;
        ScopedInsideISR isr;

        void *out = NULL;
        CHECK_EQUAL(WAIT_RESULT_FAIL, pool.TimedAllocEx(&out, BP_SLOT, 10));
        CHECK_TRUE(out == NULL);
        BP_EQ(0, f.fake.wait_calls);
    }
}

TEST(MemoryBytePool, TimedAllocEx_WakedByFree)
{
    BpFixture f;
    memory::StaticBytePool<2 * BP_R> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);

    // another task returns a block while the caller is blocked
    bool freed = false;
    f.fake.Script(WAIT_RESULT_SIGNAL);
    f.fake.on_wait = [&](uint32_t) { freed = pool.Free(a); };

    void *p = NULL;
    CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&p, BP_SLOT, 10));

    CHECK_TRUE(freed);
    CHECK_TRUE(p == a);
    BP_EQ(1, f.fake.wait_calls);
    BP_EQ(10, f.fake.last_wait_timeout);
    CHECK_TRUE(f.fake.last_wait_sobj != NULL);

    // satisfied after waiting: not a failure
    BP_EQ(0, pool.GetAllocFailCount());

    CHECK_TRUE(pool.Free(p));
    CHECK_TRUE(pool.Free(b));
}

// every Free() wakes all waiters: their requests differ in size, so each one must re-check its own
TEST(MemoryBytePool, Free_WakesAllWaiters)
{
    BpFixture f;
    BpWaiter w1(TId(1)), w2(TId(2)); // declared before the pool: they must outlive it
    memory::StaticBytePool<2 * BP_R> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);

    f.fake.Script(WAIT_RESULT_SIGNAL);
    f.fake.on_wait = [&](uint32_t)
    {
        // two more tasks are blocked besides the caller, then a block is returned
        w1.Attach(f.fake.last_wait_sobj);
        w2.Attach(f.fake.last_wait_sobj);
        STK_UNUSED(pool.Free(a));
    };

    void *p = NULL;
    CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&p, BP_SLOT, 10));
    CHECK_TRUE(p == a);

    BP_EQ(1, w1.m_wake_count);
    BP_EQ(1, w2.m_wake_count);
    BP_EQ(0, pool.GetWaitList().GetSize());
    CHECK_EQUAL(TID_NONE, pool.GetNextWaiter());

    CHECK_TRUE(pool.Free(p));
    CHECK_TRUE(pool.Free(b));
}

TEST(MemoryBytePool, TimedAllocEx_Timeout)
{
    BpFixture f;
    memory::StaticBytePool<2 * BP_R> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);

    f.fake.Script(WAIT_RESULT_TIMEOUT);
    f.fake.on_wait = [&](uint32_t) { f.fake.m_ticks += 10; };

    void *p = reinterpret_cast<void *>(0x1);
    CHECK_EQUAL(WAIT_RESULT_TIMEOUT, pool.TimedAllocEx(&p, BP_SLOT, 10));
    CHECK_TRUE(p == NULL);

    BP_EQ(1, f.fake.wait_calls);
    BP_EQ(10, f.fake.last_wait_timeout);
    BP_EQ(1, pool.GetAllocFailCount()); // a timeout is a failed allocation

    // the bool-like variant collapses the outcome into nullptr
    f.fake.Script(WAIT_RESULT_TIMEOUT);
    CHECK_TRUE(pool.TimedAlloc(BP_SLOT, 10) == NULL);
    BP_EQ(2, pool.GetAllocFailCount());

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
}

TEST(MemoryBytePool, TimedAllocEx_MemoryFreedAtTimeoutIsHonored)
{
    BpFixture f;
    memory::StaticBytePool<2 * BP_R> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);

    // the block is returned at the very moment the wait times out: the allocation still succeeds
    f.fake.Script(WAIT_RESULT_TIMEOUT);
    f.fake.on_wait = [&](uint32_t) { f.fake.m_ticks += 10; STK_UNUSED(pool.Free(a)); };

    void *p = NULL;
    CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&p, BP_SLOT, 10));
    CHECK_TRUE(p == a);
    BP_EQ(0, pool.GetAllocFailCount());

    CHECK_TRUE(pool.Free(p));
    CHECK_TRUE(pool.Free(b));
}

TEST(MemoryBytePool, TimedAllocEx_StolenWakeupKeepsDeadline)
{
    BpFixture f;
    memory::StaticBytePool<2 * BP_R> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);

    // 1st wake-up: the memory was taken by someone else (nothing is free), 10 ticks passed;
    // 2nd wake-up: the memory is there
    f.fake.Script(WAIT_RESULT_SIGNAL, WAIT_RESULT_SIGNAL);
    f.fake.on_wait = [&](uint32_t n)
    {
        f.fake.m_ticks += 10;

        if (n == 2)
            STK_UNUSED(pool.Free(a));
    };

    void *p = NULL;
    CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&p, BP_SLOT, 100));
    CHECK_TRUE(p == a);

    BP_EQ(2, f.fake.wait_calls);

    // the timeout is a total budget: the second wait gets what is left of it, it is not restarted
    BP_EQ(90, f.fake.last_wait_timeout);

    CHECK_TRUE(pool.Free(p));
    CHECK_TRUE(pool.Free(b));
}

TEST(MemoryBytePool, TimedAllocEx_BudgetSpentAfterWakeup)
{
    BpFixture f;
    memory::StaticBytePool<2 * BP_R> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);

    // woken by a signal, but the memory is gone and the whole budget has elapsed: no second wait is started
    f.fake.Script(WAIT_RESULT_SIGNAL, WAIT_RESULT_SIGNAL);
    f.fake.on_wait = [&](uint32_t) { f.fake.m_ticks += 10; };

    void *p = reinterpret_cast<void *>(0x1);
    CHECK_EQUAL(WAIT_RESULT_TIMEOUT, pool.TimedAllocEx(&p, BP_SLOT, 10));
    CHECK_TRUE(p == NULL);
    BP_EQ(1, f.fake.wait_calls);
    BP_EQ(1, pool.GetAllocFailCount());

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
}

static void BytePoolWaitOutcomeIsReported(EWaitResult outcome)
{
    BpFixture f;
    memory::StaticBytePool<2 * BP_R> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);

    f.fake.Script(outcome);

    void *p = reinterpret_cast<void *>(0x1);
    CHECK_EQUAL(outcome, pool.TimedAllocEx(&p, BP_SLOT, 50));
    CHECK_TRUE(p == NULL);
    BP_EQ(1, f.fake.wait_calls);

    // cancellation, deletion and kernel failures are not memory exhaustion
    BP_EQ(0, pool.GetAllocFailCount());

    f.fake.Script(outcome);
    CHECK_TRUE(pool.TimedAlloc(BP_SLOT, 50) == NULL);

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
}

TEST(MemoryBytePool, TimedAllocEx_Canceled) { BytePoolWaitOutcomeIsReported(WAIT_RESULT_CANCELED); }
TEST(MemoryBytePool, TimedAllocEx_Deleted)  { BytePoolWaitOutcomeIsReported(WAIT_RESULT_DELETED); }
TEST(MemoryBytePool, TimedAllocEx_KernelFail) { BytePoolWaitOutcomeIsReported(WAIT_RESULT_FAIL); }

TEST(MemoryBytePool, Alloc_WaitsInfinitely)
{
    BpFixture f;
    memory::StaticBytePool<2 * BP_R> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);

    f.fake.Script(WAIT_RESULT_SIGNAL);
    f.fake.on_wait = [&](uint32_t) { STK_UNUSED(pool.Free(b)); };

    void *p = pool.Alloc(BP_SLOT);
    CHECK_TRUE(p == b);
    BP_EQ(1, f.fake.wait_calls);
    CHECK_EQUAL(WAIT_INFINITE, f.fake.last_wait_timeout);

    // Alloc() returns nullptr if the wait is canceled
    f.fake.on_wait = nullptr;
    f.fake.Script(WAIT_RESULT_CANCELED);
    CHECK_TRUE(pool.Alloc(BP_SLOT) == NULL);

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(p));
}

TEST(MemoryBytePool, Alloc_WaitsForFragmentedMemory)
{
    BpFixture f;
    memory::StaticBytePool<3 * BP_R> pool;

    void *p[3];
    for (int i = 0; i < 3; ++i)
        p[i] = pool.TryAlloc(BP_SLOT);

    // blocks 0 and 2 are free, block 1 is in use: a 2-block request must keep waiting
    CHECK_TRUE(pool.Free(p[0]));
    CHECK_TRUE(pool.Free(p[2]));

    const size_t big = 2 * BP_R - memory::BytePool::HEADER_SIZE - BP_GUARD;

    // 1st wake-up: still fragmented, 2nd wake-up: the block between the holes is released
    f.fake.Script(WAIT_RESULT_SIGNAL, WAIT_RESULT_SIGNAL);
    f.fake.on_wait = [&](uint32_t n)
    {
        if (n == 2)
            STK_UNUSED(pool.Free(p[1]));
    };

    void *out = pool.TimedAlloc(big, WAIT_INFINITE);
    CHECK_TRUE(out != NULL);
    BP_EQ(2, f.fake.wait_calls);

    CHECK_TRUE(pool.Free(out));
}

// ---------------------------------------------------------------------------- //
// Typed helpers
// ---------------------------------------------------------------------------- //

TEST(MemoryBytePool, TypedAlloc)
{
    BpFixture f;
    memory::StaticBytePool<512> pool;

    uint32_t *a = pool.TryAllocT<uint32_t>();
    CHECK_TRUE(a != NULL);
    BP_EQ(0, reinterpret_cast<uintptr_t>(a) % alignof(uint32_t));

    uint16_t *b = pool.TimedAllocT<uint16_t>(NO_WAIT);
    CHECK_TRUE(b != NULL);

    uint8_t *c = pool.AllocT<uint8_t>();
    CHECK_TRUE(c != NULL);

    *a = 0xA5A5A5A5U;
    *b = 0x1234;
    *c = 0x77;
    CHECK_TRUE(*a == 0xA5A5A5A5U);
    CHECK_TRUE(*b == 0x1234);
    CHECK_TRUE(*c == 0x77);

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
    CHECK_TRUE(pool.Free(c));
}

#if STK_MEMORY_PLACEMENT_NEW

namespace {

struct BpObj
{
    static int ctor_count;
    static int dtor_count;
    static int last_arg;

    explicit BpObj(int v = 0) : value(v), pad(0) { ++ctor_count; last_arg = v; }
    ~BpObj() { ++dtor_count; }

    int value;
    int pad;
};

int BpObj::ctor_count = 0;
int BpObj::dtor_count = 0;
int BpObj::last_arg   = 0;

} // namespace

TEST(MemoryBytePool, NewT_DeleteT)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;

    BpObj::ctor_count = BpObj::dtor_count = 0;

    BpObj *o = pool.TryNewT<BpObj>(42);
    CHECK_TRUE(o != NULL);
    CHECK_EQUAL(1, BpObj::ctor_count);
    CHECK_EQUAL(42, o->value);
    BP_EQ(memory::BytePool::RequiredSize(sizeof(BpObj)), pool.GetStats().allocated);

    pool.DeleteT(o);
    CHECK_EQUAL(1, BpObj::dtor_count);
    BP_EQ(0, pool.GetStats().allocated);

    // blocking flavours
    o = pool.NewT<BpObj>(7);
    CHECK_TRUE(o != NULL);
    CHECK_EQUAL(7, o->value);
    pool.DeleteT(o);

    o = pool.TimedNewT<BpObj>(NO_WAIT, 9);
    CHECK_TRUE(o != NULL);
    CHECK_EQUAL(9, o->value);
    pool.DeleteT(o);

    CHECK_EQUAL(3, BpObj::ctor_count);
    CHECK_EQUAL(3, BpObj::dtor_count);
    BP_EQ(0, pool.GetStats().allocated);
}

TEST(MemoryBytePool, DeleteT_NullptrIsNoop)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;

    BpObj::ctor_count = BpObj::dtor_count = 0;

    pool.DeleteT(static_cast<BpObj *>(NULL));

    CHECK_EQUAL(0, BpObj::dtor_count);
}

TEST(MemoryBytePool, TryNewT_FailsWhenFull)
{
    BpFixture f;
    memory::StaticBytePool<2 * BP_R> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);

    BpObj::ctor_count = BpObj::dtor_count = 0;

    // no memory: no object is constructed
    CHECK_TRUE(pool.TryNewT<BpObj>(1) == NULL);
    CHECK_EQUAL(0, BpObj::ctor_count);

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
}

TEST(MemoryBytePool, TryMakeT_AutoFree)
{
    BpFixture f;
    memory::StaticBytePool<256> pool;

    BpObj::ctor_count = BpObj::dtor_count = 0;

    {
        auto p = pool.TryMakeT<BpObj>(5);
        CHECK_EQUAL(1, BpObj::ctor_count);
        CHECK_EQUAL(5, BpObj::last_arg);
        BP_EQ(memory::BytePool::RequiredSize(sizeof(BpObj)), pool.GetStats().allocated);
        CHECK_EQUAL(0, BpObj::dtor_count);
    }

    // destroyed and returned to the pool at the end of the scope
    CHECK_EQUAL(1, BpObj::dtor_count);
    BP_EQ(0, pool.GetStats().allocated);

    {
        auto p = pool.MakeT<BpObj>(6);
        CHECK_EQUAL(2, BpObj::ctor_count);
        CHECK_EQUAL(6, BpObj::last_arg);
    }

    CHECK_EQUAL(2, BpObj::dtor_count);
    BP_EQ(0, pool.GetStats().allocated);
}

TEST(MemoryBytePool, TryMakeT_FailureOwnsNothing)
{
    BpFixture f;
    memory::StaticBytePool<2 * BP_R> pool;

    void *a = pool.TryAlloc(BP_SLOT);
    void *b = pool.TryAlloc(BP_SLOT);
    CHECK_TRUE(a != NULL && b != NULL);

    BpObj::ctor_count = BpObj::dtor_count = 0;

    {
        auto p = pool.TryMakeT<BpObj>(1);
        CHECK_EQUAL(0, BpObj::ctor_count);
    }

    // nothing was constructed, nothing destroyed, nothing freed
    CHECK_EQUAL(0, BpObj::dtor_count);
    BP_EQ(2 * BP_R, pool.GetStats().allocated);

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
}

#endif // STK_MEMORY_PLACEMENT_NEW

// ---------------------------------------------------------------------------- //
// Stress
// ---------------------------------------------------------------------------- //

TEST(MemoryBytePool, Stress_RandomAllocFree)
{
    BpFixture f;
    memory::StaticBytePool<2048> pool;

    static const int SLOTS = 32;

    struct Slot { uint8_t *ptr; size_t size; uint8_t tag; };
    Slot slots[SLOTS];
    memset(slots, 0, sizeof(slots));

    uint32_t seed = 12345U;
    #define BP_RAND() (seed = (seed * 1103515245U + 12345U), (seed >> 16) & 0x7FFFU)

    for (int iter = 0; iter < 4000; ++iter)
    {
        Slot &s = slots[BP_RAND() % SLOTS];

        if (s.ptr == NULL)
        {
            s.size = 1U + (BP_RAND() % 96U);
            s.ptr  = static_cast<uint8_t *>(pool.TryAlloc(s.size));

            if (s.ptr != NULL)
            {
                BP_EQ(0, reinterpret_cast<uintptr_t>(s.ptr) % memory::BytePool::BLOCK_ALIGN);

                s.tag = static_cast<uint8_t>(1U + (BP_RAND() % 250U));
                memset(s.ptr, s.tag, s.size);
            }
        }
        else
        {
            // contents survived all the allocations and frees around the block
            for (size_t i = 0; i < s.size; ++i)
                CHECK_EQUAL(s.tag, s.ptr[i]);

            CHECK_TRUE(pool.Free(s.ptr));
            s.ptr = NULL;
        }
    }

    #undef BP_RAND

    // statistics are consistent with the live blocks: a block can be larger than RequiredSize() of its request,
    // because a free block whose remainder is too small to split (less than header + min payload) is taken whole;
    // the surplus is therefore less than HEADER_SIZE per block
    size_t used = 0, live = 0;
    for (int i = 0; i < SLOTS; ++i)
    {
        if (slots[i].ptr != NULL)
        {
            used += memory::BytePool::RequiredSize(slots[i].size);
            ++live;
        }
    }
    const size_t allocated = pool.GetStats().allocated;
    CHECK_TRUE(allocated >= used);
    CHECK_TRUE(allocated <= (used + (live * memory::BytePool::HEADER_SIZE)));
    CHECK_TRUE(pool.GetPeakUsedSize() >= allocated);

    for (int i = 0; i < SLOTS; ++i)
    {
        if (slots[i].ptr != NULL)
            CHECK_TRUE(pool.Free(slots[i].ptr));
    }

    // everything is back as one piece, no memory was lost to fragmentation or lost headers
    BP_EQ(0, pool.GetStats().allocated);

    size_t available = 0, largest = 0, fragments = 0;
    pool.GetInfo(available, largest, fragments);
    BP_EQ(1, fragments);
    BP_EQ(pool.GetMaxRequest(), largest);
    BP_EQ(pool.GetMaxRequest(), available);

    void *all = pool.TryAlloc(pool.GetMaxRequest());
    CHECK_TRUE(all != NULL);
    CHECK_TRUE(pool.Free(all));
}

// ============================================================================ //
// ========================== memory::BlockMemoryPool ========================= //
// ============================================================================ //

// The harness of the BytePool group is reused as is (BpFixture / BpServiceFake: scripted kernel wait, BpExpectAssert:
// asserts do not throw, BpObj: object with counted constructor / destructor). The logic paths mirror the BytePool tests
// where the pools behave alike (construction, invalid storage, exhaustion, Free() validation, blocking allocation,
// typed helpers, statistics, stress); the differences are tested separately: fixed block size and alignment, free-list
// order (ascending first, then LIFO), capacity trimming, Free() waking a single waiter and the weaker double-free check.

TEST_GROUP(MemoryBlockPool)
{
    void setup() {}
    void teardown()
    {
        g_TestContext.RethrowAssertException(true);
        g_TestContext.ExpectAssert(false);
        g_TestContext.ExpectPanic(false);
        test::g_PanicValue = KERNEL_PANIC_NONE;
        test::g_InsideISR  = false;

        // every operation must leave the critical section balanced
        CHECK_EQUAL(0, test::g_CriticalSectionState);
    }
};

typedef memory::BlockMemoryPool BlockPool;

// block used by most tests: requested size, number of blocks and the real (aligned) block size
static const size_t BK_RAW   = 24U;
static const size_t BK_N     = 4U;
static const size_t BK_BLOCK = BlockPool::AlignBlockSize(BK_RAW);

// buffer for an external-storage pool of BK_N blocks (the bitmap of STK_MEMORY_BLOCKPOOL_BITMAP builds is included)
#define BK_BUF(name) alignas(BlockPool::ALIGN_DEFAULT) uint8_t name[BlockPool::RequiredStorageSize(BK_N, BK_RAW)]

static uintptr_t BkAddr(const void *p) { return reinterpret_cast<uintptr_t>(p); }

// ---------------------------------------------------------------------------- //
// Construction
// ---------------------------------------------------------------------------- //

TEST(MemoryBlockPool, Constants)
{
    const size_t a = BlockPool::ALIGN_DEFAULT;

    CHECK_TRUE(a >= sizeof(void *));
    CHECK_TRUE((a & (a - 1U)) == 0U);
    CHECK_TRUE(BlockPool::CAPACITY_MAX > 0U);
}

TEST(MemoryBlockPool, AlignBlockSize)
{
    const size_t a = BlockPool::ALIGN_DEFAULT;

    // never below the alignment: the free-list link must fit into every free block
    BP_EQ(a,     BlockPool::AlignBlockSize(1));
    BP_EQ(a,     BlockPool::AlignBlockSize(a));
    BP_EQ(2 * a, BlockPool::AlignBlockSize(a + 1));
    BP_EQ(2 * a, BlockPool::AlignBlockSize(2 * a));

    // explicit alignment
    BP_EQ(32, BlockPool::AlignBlockSize(1, 32));
    BP_EQ(32, BlockPool::AlignBlockSize(32, 32));
    BP_EQ(64, BlockPool::AlignBlockSize(33, 32));
}

TEST(MemoryBlockPool, RequiredStorageSize)
{
    BP_EQ(BK_N * BK_BLOCK + BlockPool::BitmapBytes(BK_N), BlockPool::RequiredStorageSize(BK_N, BK_RAW));
    BP_EQ(BK_N * 64 + BlockPool::BitmapBytes(BK_N),       BlockPool::RequiredStorageSize(BK_N, 33, 32));

    // bitmap: one bit per block, rounded up to a byte (0 if STK_MEMORY_BLOCKPOOL_BITMAP is off)
    CHECK_TRUE((BlockPool::BitmapBytes(9) == 0U) || (BlockPool::BitmapBytes(9) == 2U));
    CHECK_TRUE((BlockPool::BitmapBytes(8) == 0U) || (BlockPool::BitmapBytes(8) == 1U));
}

TEST(MemoryBlockPool, ExternalStorage)
{
    BpFixture f;

    BK_BUF(buf);
    BlockPool pool(BK_N, BK_RAW, buf, sizeof(buf), "ext");

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(BK_N, pool.GetCapacity());
    BP_EQ(BK_BLOCK, pool.GetBlockSize());
    BP_EQ(BlockPool::ALIGN_DEFAULT, pool.GetBlockAlignment());

    BP_EQ(0, pool.GetUsedCount());
    BP_EQ(BK_N, pool.GetFreeCount());
    CHECK_TRUE(pool.IsEmpty());
    CHECK_FALSE(pool.IsFull());

    BP_EQ(0, pool.GetPeakUsedCount());
    BP_EQ(0, pool.GetAllocFailCount());
    CHECK_EQUAL(TID_NONE, pool.GetNextWaiter());
    CHECK_TRUE(pool.GetWaitList().IsEmpty());

    const memory::MemoryAllocator::Stats st = pool.GetStats();
    BP_EQ(BK_N * BK_BLOCK, st.capacity);
    BP_EQ(0, st.allocated);
}

TEST(MemoryBlockPool, ExternalStorage_Misaligned)
{
    BpFixture f;

    alignas(BlockPool::ALIGN_DEFAULT) uint8_t buf[BlockPool::RequiredStorageSize(BK_N, BK_RAW) + BlockPool::ALIGN_DEFAULT];

    // 1 byte past an aligned address: the unaligned head is skipped, the rest still holds every block
    uint8_t *const start = buf + 1;
    const size_t   size  = BlockPool::RequiredStorageSize(BK_N, BK_RAW) + BlockPool::ALIGN_DEFAULT - 1U;

    BlockPool pool(BK_N, BK_RAW, start, size);

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(BK_N, pool.GetCapacity());

    void *p[BK_N];
    for (size_t i = 0; i < BK_N; ++i)
    {
        p[i] = pool.TryAlloc();
        CHECK_TRUE(p[i] != NULL);
        BP_EQ(0, BkAddr(p[i]) % BlockPool::ALIGN_DEFAULT);
        CHECK_TRUE(BkAddr(p[i]) >= BkAddr(start));
        CHECK_TRUE(BkAddr(p[i]) + BK_BLOCK <= BkAddr(start) + size);
    }

    for (size_t i = 0; i < BK_N; ++i)
        CHECK_TRUE(pool.Free(p[i]));
}

TEST(MemoryBlockPool, ExternalStorage_CapacityTrimmed)
{
    BpFixture f;
    BpExpectAssert ea; // the buffer must hold the requested capacity (asserted, trimmed in release builds)

    // storage for 2 blocks only
    alignas(BlockPool::ALIGN_DEFAULT) uint8_t buf[BlockPool::RequiredStorageSize(2, BK_RAW)];
    BlockPool pool(BK_N, BK_RAW, buf, sizeof(buf));

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(2, pool.GetCapacity());
    BP_EQ(2, pool.GetFreeCount());
    BP_EQ(2 * BK_BLOCK, pool.GetStats().capacity);

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);
    CHECK_TRUE(pool.TryAlloc() == NULL);

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
}

// storage larger than requested: the capacity is clamped to the requested number of blocks (Setup(): n > requested),
// the surplus bytes are left unused and the contract assert is not raised (n == requested after the clamp)
TEST(MemoryBlockPool, ExternalStorage_OversizedBuffer_ClampedToRequested)
{
    BpFixture f;

    const size_t extra = 3U;
    alignas(BlockPool::ALIGN_DEFAULT) uint8_t buf[BlockPool::RequiredStorageSize(BK_N + extra, BK_RAW)];
    BlockPool pool(BK_N, BK_RAW, buf, sizeof(buf));

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(BK_N, pool.GetCapacity());
    BP_EQ(BK_N, pool.GetFreeCount());
    BP_EQ(BK_N * BK_BLOCK, pool.GetStats().capacity);

    // exactly the requested number of blocks can be allocated, all within the buffer
    void *p[BK_N];
    for (size_t i = 0; i < BK_N; ++i)
    {
        p[i] = pool.TryAlloc();
        CHECK_TRUE(p[i] != NULL);
        CHECK_TRUE(BkAddr(p[i]) >= BkAddr(buf));
        CHECK_TRUE(BkAddr(p[i]) + BK_BLOCK <= BkAddr(buf) + sizeof(buf));
    }
    CHECK_TRUE(pool.TryAlloc() == NULL);
    BP_EQ(1, pool.GetAllocFailCount());

    for (size_t i = 0; i < BK_N; ++i)
        CHECK_TRUE(pool.Free(p[i]));

    BP_EQ(BK_N, pool.GetFreeCount());
}

// misaligned and oversized at the same time: clamped to the requested blocks after the head is skipped
TEST(MemoryBlockPool, ExternalStorage_OversizedBuffer_Misaligned)
{
    BpFixture f;

    alignas(BlockPool::ALIGN_DEFAULT) uint8_t buf[BlockPool::RequiredStorageSize(BK_N * 2U, BK_RAW) + BlockPool::ALIGN_DEFAULT];
    uint8_t *const start = buf + 1;
    const size_t   size  = sizeof(buf) - 1U;

    BlockPool pool(BK_N, BK_RAW, start, size);

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(BK_N, pool.GetCapacity());

    void *p[BK_N];
    for (size_t i = 0; i < BK_N; ++i)
    {
        p[i] = pool.TryAlloc();
        CHECK_TRUE(p[i] != NULL);
        BP_EQ(0, BkAddr(p[i]) % BlockPool::ALIGN_DEFAULT);
    }
    CHECK_TRUE(pool.TryAlloc() == NULL);

    // return the blocks: the pool must not be destroyed with outstanding allocations
    for (size_t i = 0; i < BK_N; ++i)
        CHECK_TRUE(pool.Free(p[i]));

    BP_EQ(BK_N, pool.GetFreeCount());
}

#if STK_MEMORY_BLOCKPOOL_BITMAP
// the blocks alone fit but the bitmap does not: the capacity is reduced until blocks + bitmap fit into the storage
// (Setup(): the while loop). Only possible if the pool has a bitmap (STK_MEMORY_BLOCKPOOL_BITMAP), otherwise
// blocks are the only consumer of the storage and the loop is never entered.
TEST(MemoryBlockPool, ExternalStorage_CapacityTrimmed_BitmapDoesNotFit)
{
    BpFixture f;
    BpExpectAssert ea; // the buffer must hold the requested capacity including the bitmap (asserted, trimmed in release builds)

    // room for BK_N blocks and not a single byte for the bitmap
    alignas(BlockPool::ALIGN_DEFAULT) uint8_t buf[BK_N * BK_BLOCK];
    BlockPool pool(BK_N, BK_RAW, buf, sizeof(buf));

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(BK_N - 1U, pool.GetCapacity());
    BP_EQ(BK_N - 1U, pool.GetFreeCount());
    BP_EQ((BK_N - 1U) * BK_BLOCK, pool.GetStats().capacity);

    // the trimmed pool is fully usable and the bitmap does not overlap the last block
    void *p[BK_N - 1U];
    for (size_t i = 0; i < (BK_N - 1U); ++i)
    {
        p[i] = pool.TryAlloc();
        CHECK_TRUE(p[i] != NULL);
        CHECK_TRUE(BkAddr(p[i]) + BK_BLOCK + BlockPool::BitmapBytes(BK_N - 1U) <= BkAddr(buf) + sizeof(buf));
    }
    CHECK_TRUE(pool.TryAlloc() == NULL);

    for (size_t i = 0; i < (BK_N - 1U); ++i)
        CHECK_TRUE(pool.Free(p[i]));
}

// the bitmap is only partially covered by the storage (1 byte of 2): still one block is given up
TEST(MemoryBlockPool, ExternalStorage_CapacityTrimmed_BitmapPartiallyFits)
{
    BpFixture f;
    BpExpectAssert ea;

    const size_t n = 16U; // 2 bitmap bytes

    alignas(BlockPool::ALIGN_DEFAULT) uint8_t buf[BlockPool::RequiredStorageSize(n, BK_RAW)];
    BlockPool pool(n, BK_RAW, buf, (n * BK_BLOCK) + 1U);

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(n - 1U, pool.GetCapacity());
    BP_EQ((n - 1U) * BK_BLOCK, pool.GetStats().capacity);

    void *p[16];
    for (size_t i = 0; i < (n - 1U); ++i)
    {
        p[i] = pool.TryAlloc();
        CHECK_TRUE(p[i] != NULL);
    }
    CHECK_TRUE(pool.TryAlloc() == NULL);

    for (size_t i = 0; i < (n - 1U); ++i)
        CHECK_TRUE(pool.Free(p[i]));

    BP_EQ(n - 1U, pool.GetFreeCount());
}

// same with a misaligned start: the head bytes skipped to align the first block are not usable, what is left holds
// exactly BK_N blocks and no bitmap, so one block is given up
TEST(MemoryBlockPool, ExternalStorage_CapacityTrimmed_BitmapDoesNotFit_Misaligned)
{
    BpFixture f;
    BpExpectAssert ea; // the buffer must hold the requested capacity including the bitmap (asserted, trimmed in release builds)

    alignas(BlockPool::ALIGN_DEFAULT) uint8_t buf[(BK_N * BK_BLOCK) + BlockPool::ALIGN_DEFAULT];

    // 1 byte past an aligned address: ALIGN_DEFAULT - 1 head bytes are skipped, BK_N * BK_BLOCK bytes remain
    uint8_t *const start = buf + 1;
    const size_t   size  = ((BK_N * BK_BLOCK) + BlockPool::ALIGN_DEFAULT - 1U);

    BlockPool pool(BK_N, BK_RAW, start, size);

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(BK_N - 1U, pool.GetCapacity());

    void *p[BK_N - 1U];
    for (size_t i = 0; i < (BK_N - 1U); ++i)
    {
        p[i] = pool.TryAlloc();
        CHECK_TRUE(p[i] != NULL);
        BP_EQ(0, BkAddr(p[i]) % BlockPool::ALIGN_DEFAULT);
        CHECK_TRUE(BkAddr(p[i]) >= BkAddr(start));
        CHECK_TRUE(BkAddr(p[i]) + BK_BLOCK + BlockPool::BitmapBytes(BK_N - 1U) <= BkAddr(start) + size);
    }
    CHECK_TRUE(pool.TryAlloc() == NULL);

    for (size_t i = 0; i < (BK_N - 1U); ++i)
        CHECK_TRUE(pool.Free(p[i]));
}

// the bitmap does not fit and nothing is left after giving up blocks: the pool is invalid (n reaches 0)
TEST(MemoryBlockPool, ExternalStorage_CapacityTrimmed_BitmapLeavesNoBlock)
{
    BpFixture f;
    BpExpectAssert ea;

    // exactly one block: with the bitmap it does not fit any more
    alignas(BlockPool::ALIGN_DEFAULT) uint8_t buf[BK_BLOCK];
    BlockPool pool(1U, BK_RAW, buf, sizeof(buf));

    CHECK_FALSE(pool.IsStorageValid());
    BP_EQ(0, pool.GetCapacity());
    BP_EQ(0, pool.GetStats().capacity);
    CHECK_TRUE(pool.TryAlloc() == NULL);
}
#endif // STK_MEMORY_BLOCKPOOL_BITMAP

TEST(MemoryBlockPool, ExternalStorage_TooSmallForOneBlock)
{
    BpFixture f;
    BpExpectAssert ea;

    alignas(BlockPool::ALIGN_DEFAULT) uint8_t buf[BK_BLOCK];
    BlockPool pool(BK_N, BK_RAW, buf, BK_BLOCK - 1U);

    CHECK_FALSE(pool.IsStorageValid());
    BP_EQ(0, pool.GetCapacity());
    BP_EQ(0, pool.GetStats().capacity);

    // unusable pool: nothing can be allocated or freed, and nothing blocks
    CHECK_TRUE(pool.TryAlloc() == NULL);
    CHECK_FALSE(pool.Free(buf));

    void *p = reinterpret_cast<void *>(0x1);
    CHECK_EQUAL(WAIT_RESULT_FAIL, pool.TimedAllocEx(&p, WAIT_INFINITE));
    CHECK_TRUE(p == NULL);
    CHECK_TRUE(pool.Alloc() == NULL);
    BP_EQ(0, f.fake.wait_calls);

    // an invalid pool is not an exhausted one
    BP_EQ(0, pool.GetAllocFailCount());
}

TEST(MemoryBlockPool, ExternalStorage_Null)
{
    BpFixture f;
    BpExpectAssert ea; // storage != nullptr is an API contract

    BlockPool pool(BK_N, BK_RAW, static_cast<uint8_t *>(NULL), 256);

    CHECK_FALSE(pool.IsStorageValid());
    BP_EQ(0, pool.GetCapacity());
    CHECK_TRUE(pool.TryAlloc() == NULL);
}

TEST(MemoryBlockPool, InvalidArguments)
{
    BpFixture f;
    BpExpectAssert ea;

    alignas(BlockPool::ALIGN_DEFAULT) uint8_t buf[256];

    {   // no blocks
        BlockPool pool(0, BK_RAW, buf, sizeof(buf));
        CHECK_FALSE(pool.IsStorageValid());
        CHECK_TRUE(pool.TryAlloc() == NULL);
    }
    {   // zero block size
        BlockPool pool(BK_N, 0, buf, sizeof(buf));
        CHECK_FALSE(pool.IsStorageValid());
        CHECK_TRUE(pool.TryAlloc() == NULL);
    }
    {   // capacity above the limit
        BlockPool pool(BlockPool::CAPACITY_MAX + 1U, BK_RAW, buf, sizeof(buf));
        CHECK_FALSE(pool.IsStorageValid());
        CHECK_TRUE(pool.TryAlloc() == NULL);
    }
    {   // alignment is not a power of two
        BlockPool pool(BK_N, BK_RAW, buf, sizeof(buf), NULL, 12);
        CHECK_FALSE(pool.IsStorageValid());
        CHECK_TRUE(pool.TryAlloc() == NULL);
    }
    {   // alignment is too small for the free-list link
        BlockPool pool(BK_N, BK_RAW, buf, sizeof(buf), NULL, 1);
        CHECK_FALSE(pool.IsStorageValid());
        CHECK_TRUE(pool.TryAlloc() == NULL);
    }
}

TEST(MemoryBlockPool, ExternalStorage_CustomAlignment)
{
    BpFixture f;

    static const size_t ALIGN = 64U;
    alignas(ALIGN) uint8_t buf[BlockPool::RequiredStorageSize(3, BK_RAW, ALIGN)];

    BlockPool pool(3, BK_RAW, buf, sizeof(buf), NULL, ALIGN);

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(ALIGN, pool.GetBlockAlignment());
    BP_EQ(ALIGN, pool.GetBlockSize()); // 24 bytes are rounded up to the alignment
    BP_EQ(3, pool.GetCapacity());

    void *p[3];
    for (int i = 0; i < 3; ++i)
    {
        p[i] = pool.TryAlloc();
        CHECK_TRUE(p[i] != NULL);
        BP_EQ(0, BkAddr(p[i]) % ALIGN);
    }

    for (int i = 0; i < 3; ++i)
        CHECK_TRUE(pool.Free(p[i]));
}

TEST(MemoryBlockPool, StaticPool)
{
    BpFixture f;

    memory::StaticBlockPool<BK_RAW, BK_N> pool("static");

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(BK_N, pool.GetCapacity());
    BP_EQ(BK_BLOCK, pool.GetBlockSize());

    void *p = pool.TryAlloc();
    CHECK_TRUE(p != NULL);
    BP_EQ(0, BkAddr(p) % BlockPool::ALIGN_DEFAULT);
    CHECK_TRUE(pool.Free(p));
}

TEST(MemoryBlockPool, StaticPool_CustomAlignment)
{
    BpFixture f;

    memory::StaticBlockPool<BK_RAW, BK_N, 32> pool;

    BP_EQ(32, pool.GetBlockAlignment());
    BP_EQ(32, pool.GetBlockSize());

    void *p = pool.TryAlloc();
    CHECK_TRUE(p != NULL);
    BP_EQ(0, BkAddr(p) % 32);
    CHECK_TRUE(pool.Free(p));
}

TEST(MemoryBlockPool, WaitOrder)
{
    BpFixture f;

    memory::StaticBlockPool<BK_RAW, BK_N> pool("order", WAIT_ORDER_FIFO);
    CHECK_EQUAL(WAIT_ORDER_FIFO, pool.GetWaitOrder());

    pool.SetWaitOrder(WAIT_ORDER_AUTO);
    CHECK_EQUAL(WAIT_ORDER_AUTO, pool.GetWaitOrder());

    BK_BUF(buf);
    BlockPool ext(BK_N, BK_RAW, buf, sizeof(buf), NULL, BlockPool::ALIGN_DEFAULT, WAIT_ORDER_FIFO);
    CHECK_EQUAL(WAIT_ORDER_FIFO, ext.GetWaitOrder());
}

#if STK_MEMORY_HAS_HEAP
TEST(MemoryBlockPool, HeapStorage)
{
    BpFixture f;

    BlockPool pool(BK_N, BK_RAW, "heap");

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(BK_N, pool.GetCapacity());
    BP_EQ(BK_BLOCK, pool.GetBlockSize());

    void *p = pool.TryAlloc();
    CHECK_TRUE(p != NULL);
    BP_EQ(0, BkAddr(p) % BlockPool::ALIGN_DEFAULT);
    CHECK_TRUE(pool.Free(p));

    // storage is released by the destructor
}

TEST(MemoryBlockPool, HeapStorage_CustomAlignment)
{
    BpFixture f;

    BlockPool pool(BK_N, BK_RAW, "heap", 64);

    CHECK_TRUE(pool.IsStorageValid());
    BP_EQ(64, pool.GetBlockAlignment());

    void *p[BK_N];
    for (size_t i = 0; i < BK_N; ++i)
    {
        p[i] = pool.TryAlloc();
        CHECK_TRUE(p[i] != NULL);
        BP_EQ(0, BkAddr(p[i]) % 64);
    }

    for (size_t i = 0; i < BK_N; ++i)
        CHECK_TRUE(pool.Free(p[i]));
}

TEST(MemoryBlockPool, HeapStorage_InvalidArguments)
{
    BpFixture f;
    BpExpectAssert ea;

    {
        BlockPool pool(0, BK_RAW, "heap");
        CHECK_FALSE(pool.IsStorageValid());
        CHECK_TRUE(pool.TryAlloc() == NULL);
    }
    {
        BlockPool pool(BK_N, 0, "heap");
        CHECK_FALSE(pool.IsStorageValid());
    }
    {
        // capacity * block size would wrap around: refused without trying to allocate
        BlockPool pool(BlockPool::CAPACITY_MAX, static_cast<size_t>(~static_cast<size_t>(0U)) / 2U, "heap");
        CHECK_FALSE(pool.IsStorageValid());
        CHECK_TRUE(pool.TryAlloc() == NULL);
    }
}
#endif

// ---------------------------------------------------------------------------- //
// TryAlloc / Free
// ---------------------------------------------------------------------------- //

TEST(MemoryBlockPool, TryAlloc_AscendingOrder)
{
    BpFixture f;
    BK_BUF(buf);
    BlockPool pool(BK_N, BK_RAW, buf, sizeof(buf));

    void *p[BK_N];
    for (size_t i = 0; i < BK_N; ++i)
    {
        p[i] = pool.TryAlloc();
        CHECK_TRUE(p[i] != NULL);
        BP_EQ(0, BkAddr(p[i]) % BlockPool::ALIGN_DEFAULT);
    }

    // a fresh pool hands out blocks from the lowest address up, back to back
    for (size_t i = 1; i < BK_N; ++i)
        BP_EQ(BK_BLOCK, BkAddr(p[i]) - BkAddr(p[i - 1]));

    CHECK_TRUE(BkAddr(p[0]) >= BkAddr(buf));

    for (size_t i = 0; i < BK_N; ++i)
        CHECK_TRUE(pool.Free(p[i]));
}

TEST(MemoryBlockPool, TryAlloc_BlocksDoNotOverlap)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    uint8_t *p[BK_N];
    for (size_t i = 0; i < BK_N; ++i)
    {
        p[i] = static_cast<uint8_t *>(pool.TryAlloc());
        CHECK_TRUE(p[i] != NULL);

        // the whole requested size is usable
        memset(p[i], static_cast<int>(0x10 + i), BK_RAW);
    }

    for (size_t i = 0; i < BK_N; ++i)
    {
        for (size_t j = 0; j < BK_RAW; ++j)
            CHECK_EQUAL(0x10 + i, p[i][j]);
    }

    for (size_t i = 0; i < BK_N; ++i)
        CHECK_TRUE(pool.Free(p[i]));
}

TEST(MemoryBlockPool, TryAlloc_Exhaustion)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    void *p[BK_N];
    for (size_t i = 0; i < BK_N; ++i)
    {
        CHECK_FALSE(pool.IsFull());
        p[i] = pool.TryAlloc();
        CHECK_TRUE(p[i] != NULL);
        BP_EQ(i + 1, pool.GetUsedCount());
        BP_EQ(BK_N - i - 1, pool.GetFreeCount());
    }

    CHECK_TRUE(pool.IsFull());
    CHECK_FALSE(pool.IsEmpty());
    BP_EQ(BK_N, pool.GetPeakUsedCount());

    // out of blocks
    CHECK_TRUE(pool.TryAlloc() == NULL);
    BP_EQ(1, pool.GetAllocFailCount());

    void *out = reinterpret_cast<void *>(0x1);
    CHECK_EQUAL(WAIT_RESULT_TIMEOUT, pool.TimedAllocEx(&out, NO_WAIT));
    CHECK_TRUE(out == NULL);
    CHECK_TRUE(pool.TimedAlloc(NO_WAIT) == NULL);
    BP_EQ(3, pool.GetAllocFailCount());

    // NO_WAIT never blocks
    BP_EQ(0, f.fake.wait_calls);

    for (size_t i = 0; i < BK_N; ++i)
        CHECK_TRUE(pool.Free(p[i]));

    CHECK_TRUE(pool.IsEmpty());
    BP_EQ(BK_N, pool.GetFreeCount());

    // the watermark and the failure counter are not affected by Free()
    BP_EQ(BK_N, pool.GetPeakUsedCount());
    BP_EQ(3, pool.GetAllocFailCount());
}

TEST(MemoryBlockPool, Free_Nullptr)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    CHECK_FALSE(pool.Free(NULL));
}

TEST(MemoryBlockPool, Free_ReusesLastFreedBlock)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    void *c = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL && c != NULL);

    // the free-list is LIFO: the block returned last is handed out first
    CHECK_TRUE(pool.Free(b));
    CHECK_TRUE(pool.TryAlloc() == b);

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(c));
    CHECK_TRUE(pool.TryAlloc() == c);
    CHECK_TRUE(pool.TryAlloc() == a);

    // (the 4th block was never touched and follows)
    void *d = pool.TryAlloc();
    CHECK_TRUE(d != NULL);

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
    CHECK_TRUE(pool.Free(c));
    CHECK_TRUE(pool.Free(d));
}

TEST(MemoryBlockPool, Free_DoubleFreeOfIdlePool)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    void *p = pool.TryAlloc();
    CHECK_TRUE(p != NULL);
    CHECK_TRUE(pool.Free(p));

    {
        BpExpectAssert ea;
        CHECK_FALSE(pool.Free(p)); // nothing is allocated: definite double-free
    }

    BP_EQ(0, pool.GetUsedCount());
    BP_EQ(BK_N, pool.GetFreeCount());
}

#if STK_MEMORY_BLOCKPOOL_BITMAP || STK_MEMORY_POOL_CHECKS
// detected only if the pool tracks the blocks (bitmap or the O(n) free-list walk), otherwise it corrupts the free-list
TEST(MemoryBlockPool, Free_DoubleFreeWhileOthersAreOutstanding)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);

    CHECK_TRUE(pool.Free(a));

    {
        BpExpectAssert ea;
        CHECK_FALSE(pool.Free(a));
    }

    // the pool is intact: one block is still outstanding
    BP_EQ(1, pool.GetUsedCount());
    CHECK_TRUE(pool.Free(b));
    BP_EQ(0, pool.GetUsedCount());
}
#endif

TEST(MemoryBlockPool, Free_ForeignPointer)
{
    BpFixture f;
    BK_BUF(buf);
    BlockPool pool(BK_N, BK_RAW, buf, sizeof(buf));
    BpExpectAssert ea;

    void *p = pool.TryAlloc();
    CHECK_TRUE(p != NULL);

    uint8_t outside[32];

    // does not belong to the pool
    CHECK_FALSE(pool.Free(outside));

    // right behind the last block (the bitmap, if any, is not a block)
    CHECK_FALSE(pool.Free(static_cast<uint8_t *>(p) + BK_N * BK_BLOCK));

    // before the first block
    CHECK_FALSE(pool.Free(static_cast<uint8_t *>(p) - BK_BLOCK));

    // inside a block, not at its start
    CHECK_FALSE(pool.Free(static_cast<uint8_t *>(p) + 1));
    CHECK_FALSE(pool.Free(static_cast<uint8_t *>(p) + (BK_BLOCK - 1U)));

    // the rejected calls changed nothing
    BP_EQ(1, pool.GetUsedCount());
    CHECK_TRUE(pool.Free(p));
    BP_EQ(0, pool.GetUsedCount());
}

// ---------------------------------------------------------------------------- //
// Statistics
// ---------------------------------------------------------------------------- //

TEST(MemoryBlockPool, Stats_BytesAndCounters)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);

    memory::MemoryAllocator::Stats st = pool.GetStats();
    BP_EQ(BK_N * BK_BLOCK, st.capacity);
    BP_EQ(2 * BK_BLOCK, st.allocated);       // statistics are in bytes
    BP_EQ(2 * BK_BLOCK, st.peak_allocated);
    BP_EQ(2, st.allocate_count);
    BP_EQ(0, st.free_count);
    BP_EQ(2 * BK_BLOCK, st.GetAvailable());

    CHECK_TRUE(pool.Free(b));
    CHECK_TRUE(pool.TryAlloc() == b);
    CHECK_TRUE(pool.Free(b));
    CHECK_TRUE(pool.Free(a));

    st = pool.GetStats();
    BP_EQ(0, st.allocated);
    BP_EQ(2 * BK_BLOCK, st.peak_allocated); // the watermark does not drop
    BP_EQ(3, st.allocate_count);
    BP_EQ(3, st.free_count);
    BP_EQ(BK_N * BK_BLOCK, st.GetAvailable());

    BP_EQ(2, pool.GetPeakUsedCount());
}

// ---------------------------------------------------------------------------- //
// Blocking allocation
// ---------------------------------------------------------------------------- //

TEST(MemoryBlockPool, TimedAllocEx_NullBlockFails)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;
    BpExpectAssert ea; // the output pointer must be valid

    CHECK_EQUAL(WAIT_RESULT_FAIL, pool.TimedAllocEx(NULL, NO_WAIT));
}

TEST(MemoryBlockPool, TimedAllocEx_ImmediateSuccessDoesNotWait)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    void *p = NULL;
    CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&p, WAIT_INFINITE));
    CHECK_TRUE(p != NULL);

    void *q = pool.TimedAlloc(10);
    CHECK_TRUE(q != NULL);
    void *r = pool.Alloc();
    CHECK_TRUE(r != NULL);

    // blocking variants find a block immediately and never involve the kernel wait
    BP_EQ(0, f.fake.wait_calls);

    CHECK_TRUE(pool.Free(p));
    CHECK_TRUE(pool.Free(q));
    CHECK_TRUE(pool.Free(r));
}

TEST(MemoryBlockPool, TimedAllocEx_InsideISR)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    // non-blocking calls are ISR-safe
    {
        ScopedInsideISR isr;

        void *p = pool.TryAlloc();
        CHECK_TRUE(p != NULL);
        CHECK_TRUE(pool.Free(p));

        void *out = NULL;
        CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&out, NO_WAIT));
        CHECK_TRUE(out != NULL);
        CHECK_TRUE(pool.Free(out));
    }

    // a blocking call inside an ISR violates the API contract
    {
        BpExpectAssert ea;
        ScopedInsideISR isr;

        void *out = NULL;
        CHECK_EQUAL(WAIT_RESULT_FAIL, pool.TimedAllocEx(&out, 10));
        CHECK_TRUE(out == NULL);
        BP_EQ(0, f.fake.wait_calls);
        BP_EQ(0, pool.GetUsedCount());
    }
}

TEST(MemoryBlockPool, TimedAllocEx_WakedByFree)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, 2> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);

    // another task returns a block while the caller is blocked
    bool freed = false;
    f.fake.Script(WAIT_RESULT_SIGNAL);
    f.fake.on_wait = [&](uint32_t) { freed = pool.Free(a); };

    void *p = NULL;
    CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&p, 10));

    CHECK_TRUE(freed);
    CHECK_TRUE(p == a);
    BP_EQ(1, f.fake.wait_calls);
    BP_EQ(10, f.fake.last_wait_timeout);
    CHECK_TRUE(f.fake.last_wait_sobj != NULL);
    BP_EQ(0, pool.GetAllocFailCount()); // satisfied after waiting: not a failure

    CHECK_TRUE(pool.Free(p));
    CHECK_TRUE(pool.Free(b));
}

// Free() hands one block back, so exactly one waiter is woken: the first in arrival order (WAIT_ORDER_FIFO)
TEST(MemoryBlockPool, Free_WakesExactlyOneWaiter)
{
    BpFixture f;
    BpWaiter w1(TId(1)), w2(TId(2)); // declared before the pool: they must outlive it
    memory::StaticBlockPool<BK_RAW, 1> pool("fifo", WAIT_ORDER_FIFO);

    void *a = pool.TryAlloc();
    CHECK_TRUE(a != NULL);

    f.fake.Script(WAIT_RESULT_SIGNAL);
    f.fake.on_wait = [&](uint32_t)
    {
        // two more tasks are blocked besides the caller, then the block is returned
        w1.Attach(f.fake.last_wait_sobj);
        w2.Attach(f.fake.last_wait_sobj);
        STK_UNUSED(pool.Free(a));
    };

    void *p = NULL;
    CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&p, 10));
    CHECK_TRUE(p == a);

    BP_EQ(1, w1.m_wake_count);
    BP_EQ(0, w2.m_wake_count);

    // the second waiter is still blocked and is the next one to be served
    BP_EQ(1, pool.GetWaitList().GetSize());
    CHECK_EQUAL(TId(2), pool.GetNextWaiter());

    w2.Detach(); // not a kernel task: leave the wait list before the pool goes away

    CHECK_TRUE(pool.Free(p));
}

TEST(MemoryBlockPool, TimedAllocEx_Timeout)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, 2> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);

    f.fake.Script(WAIT_RESULT_TIMEOUT);
    f.fake.on_wait = [&](uint32_t) { f.fake.m_ticks += 10; };

    void *p = reinterpret_cast<void *>(0x1);
    CHECK_EQUAL(WAIT_RESULT_TIMEOUT, pool.TimedAllocEx(&p, 10));
    CHECK_TRUE(p == NULL);

    BP_EQ(1, f.fake.wait_calls);
    BP_EQ(10, f.fake.last_wait_timeout);
    BP_EQ(1, pool.GetAllocFailCount()); // a timeout is a failed allocation

    // the pointer-returning variant collapses the outcome into nullptr
    f.fake.Script(WAIT_RESULT_TIMEOUT);
    CHECK_TRUE(pool.TimedAlloc(10) == NULL);
    BP_EQ(2, pool.GetAllocFailCount());

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
}

TEST(MemoryBlockPool, TimedAllocEx_BlockFreedAtTimeoutIsHonored)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, 2> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);

    // the block is returned at the very moment the wait times out: the allocation still succeeds
    f.fake.Script(WAIT_RESULT_TIMEOUT);
    f.fake.on_wait = [&](uint32_t) { f.fake.m_ticks += 10; STK_UNUSED(pool.Free(a)); };

    void *p = NULL;
    CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&p, 10));
    CHECK_TRUE(p == a);
    BP_EQ(0, pool.GetAllocFailCount());

    CHECK_TRUE(pool.Free(p));
    CHECK_TRUE(pool.Free(b));
}

TEST(MemoryBlockPool, TimedAllocEx_StolenWakeupKeepsDeadline)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, 2> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);

    // 1st wake-up: the block was taken by someone else (nothing is free), 10 ticks passed;
    // 2nd wake-up: a block is there
    f.fake.Script(WAIT_RESULT_SIGNAL, WAIT_RESULT_SIGNAL);
    f.fake.on_wait = [&](uint32_t n)
    {
        f.fake.m_ticks += 10;

        if (n == 2)
            STK_UNUSED(pool.Free(a));
    };

    void *p = NULL;
    CHECK_EQUAL(WAIT_RESULT_SIGNAL, pool.TimedAllocEx(&p, 100));
    CHECK_TRUE(p == a);

    BP_EQ(2, f.fake.wait_calls);

    // the timeout is a total budget: the second wait gets what is left of it, it is not restarted
    BP_EQ(90, f.fake.last_wait_timeout);

    CHECK_TRUE(pool.Free(p));
    CHECK_TRUE(pool.Free(b));
}

TEST(MemoryBlockPool, TimedAllocEx_BudgetSpentAfterWakeup)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, 2> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);

    // woken by a signal, but the block is gone and the whole budget has elapsed: no second wait is started
    f.fake.Script(WAIT_RESULT_SIGNAL, WAIT_RESULT_SIGNAL);
    f.fake.on_wait = [&](uint32_t) { f.fake.m_ticks += 10; };

    void *p = reinterpret_cast<void *>(0x1);
    CHECK_EQUAL(WAIT_RESULT_TIMEOUT, pool.TimedAllocEx(&p, 10));
    CHECK_TRUE(p == NULL);
    BP_EQ(1, f.fake.wait_calls);
    BP_EQ(1, pool.GetAllocFailCount());

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
}

static void BlockPoolWaitOutcomeIsReported(EWaitResult outcome)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, 2> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);

    f.fake.Script(outcome);

    void *p = reinterpret_cast<void *>(0x1);
    CHECK_EQUAL(outcome, pool.TimedAllocEx(&p, 50));
    CHECK_TRUE(p == NULL);
    BP_EQ(1, f.fake.wait_calls);

    // cancellation, deletion and kernel failures are not pool exhaustion
    BP_EQ(0, pool.GetAllocFailCount());

    f.fake.Script(outcome);
    CHECK_TRUE(pool.TimedAlloc(50) == NULL);

    // nothing was allocated for the failed requests
    BP_EQ(2, pool.GetUsedCount());

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
}

TEST(MemoryBlockPool, TimedAllocEx_Canceled)   { BlockPoolWaitOutcomeIsReported(WAIT_RESULT_CANCELED); }
TEST(MemoryBlockPool, TimedAllocEx_Deleted)    { BlockPoolWaitOutcomeIsReported(WAIT_RESULT_DELETED); }
TEST(MemoryBlockPool, TimedAllocEx_KernelFail) { BlockPoolWaitOutcomeIsReported(WAIT_RESULT_FAIL); }

TEST(MemoryBlockPool, Alloc_WaitsInfinitely)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, 2> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);

    f.fake.Script(WAIT_RESULT_SIGNAL);
    f.fake.on_wait = [&](uint32_t) { STK_UNUSED(pool.Free(b)); };

    void *p = pool.Alloc();
    CHECK_TRUE(p == b);
    BP_EQ(1, f.fake.wait_calls);
    CHECK_EQUAL(WAIT_INFINITE, f.fake.last_wait_timeout);

    // Alloc() returns nullptr if the wait is canceled
    f.fake.on_wait = nullptr;
    f.fake.Script(WAIT_RESULT_CANCELED);
    CHECK_TRUE(pool.Alloc() == NULL);

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(p));
}

// ---------------------------------------------------------------------------- //
// Typed helpers
// ---------------------------------------------------------------------------- //

namespace {

struct BkBig { uint8_t data[BK_BLOCK + 8U]; };                 // does not fit the block
struct alignas(BlockPool::ALIGN_DEFAULT * 2U) BkWide { uint8_t data[8]; }; // stricter alignment than the pool provides

} // namespace

TEST(MemoryBlockPool, TypedAlloc)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    uint32_t *a = pool.TryAllocT<uint32_t>();
    CHECK_TRUE(a != NULL);
    BP_EQ(0, BkAddr(a) % alignof(uint32_t));

    uint16_t *b = pool.TimedAllocT<uint16_t>(NO_WAIT);
    CHECK_TRUE(b != NULL);

    uint8_t *c = pool.AllocT<uint8_t>();
    CHECK_TRUE(c != NULL);

    *a = 0xA5A5A5A5U;
    *b = 0x1234;
    *c = 0x77;
    CHECK_TRUE(*a == 0xA5A5A5A5U);
    CHECK_TRUE(*b == 0x1234);
    CHECK_TRUE(*c == 0x77);

    // one block per allocation, whatever the type size is
    BP_EQ(3, pool.GetUsedCount());

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
    CHECK_TRUE(pool.Free(c));
}

TEST(MemoryBlockPool, TypedAlloc_TooBigTypeRefused)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;
    BpExpectAssert ea; // API contract: the type must fit the block

    CHECK_TRUE(pool.TryAllocT<BkBig>() == NULL);
    CHECK_TRUE(pool.TimedAllocT<BkBig>(10) == NULL);

    // nothing was taken from the pool, nothing blocked
    BP_EQ(0, pool.GetUsedCount());
    BP_EQ(0, f.fake.wait_calls);
}

TEST(MemoryBlockPool, TypedAlloc_OverAlignedTypeRefused)
{
    BpFixture f;
    memory::StaticBlockPool<128, BK_N> pool; // big enough blocks, but aligned to ALIGN_DEFAULT only
    BpExpectAssert ea; // API contract: blocks are aligned to the pool alignment only

    CHECK_TRUE(pool.TryAllocT<BkWide>() == NULL);
    BP_EQ(0, pool.GetUsedCount());
}

#if STK_MEMORY_PLACEMENT_NEW

TEST(MemoryBlockPool, StaticPoolFor)
{
    BpFixture f;

    memory::StaticBlockPoolFor<BpObj, 3> pool;
    BP_EQ(3, pool.GetCapacity());
    CHECK_TRUE(pool.GetBlockSize() >= sizeof(BpObj));

    // the alignment follows the type if it is stricter than the default
    memory::StaticBlockPoolFor<BkWide, 2> wide;
    BP_EQ(alignof(BkWide), wide.GetBlockAlignment());

    BkWide *w = wide.TryAllocT<BkWide>();
    CHECK_TRUE(w != NULL);
    BP_EQ(0, BkAddr(w) % alignof(BkWide));
    CHECK_TRUE(wide.Free(w));
}

TEST(MemoryBlockPool, NewT_DeleteT)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    BpObj::ctor_count = BpObj::dtor_count = 0;

    BpObj *o = pool.TryNewT<BpObj>(42);
    CHECK_TRUE(o != NULL);
    CHECK_EQUAL(1, BpObj::ctor_count);
    CHECK_EQUAL(42, o->value);
    BP_EQ(1, pool.GetUsedCount());

    pool.DeleteT(o);
    CHECK_EQUAL(1, BpObj::dtor_count);
    BP_EQ(0, pool.GetUsedCount());

    // blocking flavours
    o = pool.NewT<BpObj>(7);
    CHECK_TRUE(o != NULL);
    CHECK_EQUAL(7, o->value);
    pool.DeleteT(o);

    o = pool.TimedNewT<BpObj>(NO_WAIT, 9);
    CHECK_TRUE(o != NULL);
    CHECK_EQUAL(9, o->value);
    pool.DeleteT(o);

    CHECK_EQUAL(3, BpObj::ctor_count);
    CHECK_EQUAL(3, BpObj::dtor_count);
    BP_EQ(0, pool.GetUsedCount());
}

TEST(MemoryBlockPool, DeleteT_NullptrIsNoop)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    BpObj::ctor_count = BpObj::dtor_count = 0;

    pool.DeleteT(static_cast<BpObj *>(NULL));

    CHECK_EQUAL(0, BpObj::dtor_count);
}

TEST(MemoryBlockPool, TryNewT_FailsWhenFull)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, 2> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);

    BpObj::ctor_count = BpObj::dtor_count = 0;

    // no block: no object is constructed
    CHECK_TRUE(pool.TryNewT<BpObj>(1) == NULL);
    CHECK_EQUAL(0, BpObj::ctor_count);

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
}

TEST(MemoryBlockPool, TryNewT_TooBigTypeConstructsNothing)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;
    BpExpectAssert ea;

    BpObj::ctor_count = 0;

    CHECK_TRUE(pool.TryNewT<BkBig>() == NULL);
    BP_EQ(0, pool.GetUsedCount());
}

TEST(MemoryBlockPool, TryMakeT_AutoFree)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, BK_N> pool;

    BpObj::ctor_count = BpObj::dtor_count = 0;

    {
        auto p = pool.TryMakeT<BpObj>(5);
        CHECK_EQUAL(1, BpObj::ctor_count);
        CHECK_EQUAL(5, BpObj::last_arg);
        BP_EQ(1, pool.GetUsedCount());
        CHECK_EQUAL(0, BpObj::dtor_count);
    }

    // destroyed and returned to the pool at the end of the scope
    CHECK_EQUAL(1, BpObj::dtor_count);
    BP_EQ(0, pool.GetUsedCount());

    {
        auto p = pool.MakeT<BpObj>(6);
        CHECK_EQUAL(2, BpObj::ctor_count);
        CHECK_EQUAL(6, BpObj::last_arg);
    }

    CHECK_EQUAL(2, BpObj::dtor_count);
    BP_EQ(0, pool.GetUsedCount());
}

TEST(MemoryBlockPool, TryMakeT_FailureOwnsNothing)
{
    BpFixture f;
    memory::StaticBlockPool<BK_RAW, 2> pool;

    void *a = pool.TryAlloc();
    void *b = pool.TryAlloc();
    CHECK_TRUE(a != NULL && b != NULL);

    BpObj::ctor_count = BpObj::dtor_count = 0;

    {
        auto p = pool.TryMakeT<BpObj>(1);
        CHECK_EQUAL(0, BpObj::ctor_count);
    }

    // nothing was constructed, nothing destroyed, nothing freed
    CHECK_EQUAL(0, BpObj::dtor_count);
    BP_EQ(2, pool.GetUsedCount());

    CHECK_TRUE(pool.Free(a));
    CHECK_TRUE(pool.Free(b));
}

#endif // STK_MEMORY_PLACEMENT_NEW

// ---------------------------------------------------------------------------- //
// Stress
// ---------------------------------------------------------------------------- //

TEST(MemoryBlockPool, Stress_RandomAllocFree)
{
    BpFixture f;

    static const size_t SLOTS = 32U;
    memory::StaticBlockPool<16, SLOTS> pool;

    struct Slot { uint8_t *ptr; uint8_t tag; };
    Slot slots[SLOTS];
    memset(slots, 0, sizeof(slots));

    uint32_t seed = 54321U;
    #define BK_RAND() (seed = (seed * 1103515245U + 12345U), (seed >> 16) & 0x7FFFU)

    size_t live = 0;

    for (int iter = 0; iter < 4000; ++iter)
    {
        Slot &s = slots[BK_RAND() % SLOTS];

        if (s.ptr == NULL)
        {
            s.ptr = static_cast<uint8_t *>(pool.TryAlloc());

            // as many slots as blocks: an allocation can not fail
            CHECK_TRUE(s.ptr != NULL);
            BP_EQ(0, BkAddr(s.ptr) % BlockPool::ALIGN_DEFAULT);

            s.tag = static_cast<uint8_t>(1U + (BK_RAND() % 250U));
            memset(s.ptr, s.tag, 16);
            ++live;
        }
        else
        {
            // contents survived all the allocations and frees around the block
            for (size_t i = 0; i < 16; ++i)
                CHECK_EQUAL(s.tag, s.ptr[i]);

            CHECK_TRUE(pool.Free(s.ptr));
            s.ptr = NULL;
            --live;
        }

        BP_EQ(live, pool.GetUsedCount());
    }

    #undef BK_RAND

    for (size_t i = 0; i < SLOTS; ++i)
    {
        if (slots[i].ptr != NULL)
            CHECK_TRUE(pool.Free(slots[i].ptr));
    }

    CHECK_TRUE(pool.IsEmpty());
    BP_EQ(0, pool.GetStats().allocated);
    BP_EQ(0, pool.GetAllocFailCount());

    // no block was lost: all of them can be taken again, each only once
    void *all[SLOTS];
    for (size_t i = 0; i < SLOTS; ++i)
    {
        all[i] = pool.TryAlloc();
        CHECK_TRUE(all[i] != NULL);

        for (size_t j = 0; j < i; ++j)
            CHECK_TRUE(all[i] != all[j]);
    }
    CHECK_TRUE(pool.IsFull());
    CHECK_TRUE(pool.TryAlloc() == NULL);

    for (size_t i = 0; i < SLOTS; ++i)
        CHECK_TRUE(pool.Free(all[i]));
}

// ============================================================================ //
// ============================ memory::MemoryAllocator ======================= //
// ============================================================================ //

// Covers what the pool tests do not reach: Stats, the checked front-end, AllocateAligned()/FreeAligned(), the typed
// AllocateOneT / AllocateArrayT / AllocateTrivialArrayT and their Free counterparts, and PoolPtr (with a fake pool).
// Not reachable in a binary which links a backend: the "no backend" branches of IsAvailable() / Allocate() / Free() /
// GetStats(). The replaced global operator new / delete are tested in stktest_memory_newdelete.cpp.

TEST_GROUP(MemoryAllocator)
{
    void setup()
    {
        g_MemBackend.Reset();
    }

    void teardown()
    {
        g_TestContext.RethrowAssertException(true);
        g_TestContext.ExpectAssert(false);
        g_TestContext.ExpectPanic(false);
        test::g_PanicValue = KERNEL_PANIC_NONE;
        g_MemBackend.Reset();

        CHECK_EQUAL(0, test::g_CriticalSectionState);
    }
};

typedef memory::MemoryAllocator Alloc;

// ---------------------------------------------------------------------------- //
// Alignment constant
// ---------------------------------------------------------------------------- //

TEST(MemoryAllocator, MinAlignment)
{
    const size_t a = Alloc::MIN_ALIGNMENT;

    CHECK_TRUE((a & (a - 1U)) == 0U);
    CHECK_TRUE(a >= alignof(max_align_t));
    CHECK_TRUE(a >= sizeof(void *));
}

// ---------------------------------------------------------------------------- //
// Stats
// ---------------------------------------------------------------------------- //

TEST(MemoryAllocator, Stats_Default)
{
    Alloc::Stats st;

    BP_EQ(0, st.capacity);
    BP_EQ(0, st.allocated);
    BP_EQ(0, st.peak_allocated);
    BP_EQ(0, st.allocate_count);
    BP_EQ(0, st.free_count);
    BP_EQ(0, st.alloc_fail_count);
    BP_EQ(0, st.min_ever_free);
    BP_EQ(0, st.GetCapacity());
    BP_EQ(0, st.GetAvailable());
}

TEST(MemoryAllocator, Stats_Capacity)
{
    Alloc::Stats st(100);

    BP_EQ(100, st.capacity);
    BP_EQ(100, st.GetCapacity());
    BP_EQ(100, st.GetAvailable());
    BP_EQ(100, st.min_ever_free);
    BP_EQ(0, st.allocated);
    BP_EQ(0, st.peak_allocated);
}

TEST(MemoryAllocator, Stats_RecordAllocateAndFree)
{
    Alloc::Stats st(100);

    st.RecordAllocate(30);
    BP_EQ(30, st.allocated);
    BP_EQ(30, st.peak_allocated);
    BP_EQ(1, st.allocate_count);
    BP_EQ(70, st.min_ever_free);
    BP_EQ(70, st.GetAvailable());

    st.RecordFree(30);
    BP_EQ(0, st.allocated);
    BP_EQ(1, st.free_count);
    BP_EQ(100, st.GetAvailable());

    // the watermarks do not move back
    BP_EQ(30, st.peak_allocated);
    BP_EQ(70, st.min_ever_free);

    // a smaller allocation changes neither of them
    st.RecordAllocate(10);
    BP_EQ(10, st.allocated);
    BP_EQ(30, st.peak_allocated);
    BP_EQ(70, st.min_ever_free);
    BP_EQ(2, st.allocate_count);

    // a bigger one moves both
    st.RecordAllocate(80);
    BP_EQ(90, st.allocated);
    BP_EQ(90, st.peak_allocated);
    BP_EQ(10, st.min_ever_free);
}

TEST(MemoryAllocator, Stats_AvailableNeverUnderflows)
{
    Alloc::Stats st(100);

    // more than the capacity (an allocator with overhead not counted in the capacity)
    st.RecordAllocate(140);
    BP_EQ(140, st.allocated);
    BP_EQ(0, st.GetAvailable());
    BP_EQ(0, st.min_ever_free);

    st.RecordAllocate(1);
    BP_EQ(0, st.GetAvailable());
}

TEST(MemoryAllocator, Stats_RecordFreeMoreThanAllocated)
{
    Alloc::Stats st(100);
    st.RecordAllocate(10);

    {
        BpExpectAssert ea; // freeing more than was allocated is a logic error (asserted)
        st.RecordFree(50);
    }

    // clamped, not wrapped around
    BP_EQ(0, st.allocated);
    BP_EQ(1, st.free_count);
}

TEST(MemoryAllocator, Stats_RecordAllocFail)
{
    Alloc::Stats st(100);

    st.RecordAllocFail();
    st.RecordAllocFail();

    BP_EQ(2, st.alloc_fail_count);
    BP_EQ(0, st.allocate_count);
    BP_EQ(0, st.allocated);
}

TEST(MemoryAllocator, Stats_Reset)
{
    Alloc::Stats st(100);

    st.RecordAllocate(40);
    st.RecordFree(10);
    st.RecordAllocFail();

    st.Reset(256);

    BP_EQ(256, st.capacity);
    BP_EQ(0, st.allocated);
    BP_EQ(0, st.peak_allocated);
    BP_EQ(0, st.allocate_count);
    BP_EQ(0, st.free_count);
    BP_EQ(0, st.alloc_fail_count);
    BP_EQ(256, st.min_ever_free);
    BP_EQ(256, st.GetAvailable());
}

TEST(MemoryAllocator, Stats_Copy)
{
    Alloc::Stats st(100);
    st.RecordAllocate(25);

    const Alloc::Stats copy = st;
    st.RecordAllocate(25);

    // a snapshot is independent of the original
    BP_EQ(25, copy.allocated);
    BP_EQ(1, copy.allocate_count);
    BP_EQ(50, st.allocated);
}

// ---------------------------------------------------------------------------- //
// Checked front-end
// ---------------------------------------------------------------------------- //

TEST(MemoryAllocator, IsAvailable)
{
    // the test suite links a backend
    CHECK_TRUE(Alloc::IsAvailable());
}

TEST(MemoryAllocator, AllocateFree)
{
    const size_t base = g_MemBackend.outstanding;

    void *p = Alloc::Allocate(48);
    CHECK_TRUE(p != NULL);
    memset(p, 0x5A, 48);

    BP_EQ(1, g_MemBackend.alloc_calls);
    BP_EQ(48, g_MemBackend.last_size);
    BP_EQ(base + 1, g_MemBackend.outstanding);

    Alloc::Free(p);

    BP_EQ(1, g_MemBackend.free_calls);
    BP_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryAllocator, Allocate_BackendFailure)
{
    g_MemBackend.fail_alloc = true;

    CHECK_TRUE(Alloc::Allocate(16) == NULL);
    BP_EQ(1, g_MemBackend.alloc_calls);
}

TEST(MemoryAllocator, Free_NullptrIsForwardedAsNoop)
{
    const size_t base = g_MemBackend.outstanding;

    Alloc::Free(NULL);

    BP_EQ(1, g_MemBackend.free_calls);
    BP_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryAllocator, GetStats_ForwardsToBackend)
{
    g_MemBackend.stats_capacity = 4096;

    void *p = Alloc::Allocate(8);
    CHECK_TRUE(p != NULL);

    const Alloc::Stats st = Alloc::GetStats();
    BP_EQ(4096, st.capacity);
    BP_EQ(1, st.allocate_count);
    BP_EQ(0, st.free_count);
    CHECK_TRUE(st.allocated >= 1U);

    Alloc::Free(p);

    BP_EQ(1, Alloc::GetStats().free_count);
}

// ---------------------------------------------------------------------------- //
// PoolPtr (with a fake pool: the real pools are covered by their own groups)
// ---------------------------------------------------------------------------- //

#if STK_MEMORY_PLACEMENT_NEW

namespace {

struct BpPlain { int v; };

struct BpFakePool
{
    BpFakePool() : delete_calls(0), last(NULL) {}

    template <typename T> void DeleteT(T *ptr)
    {
        ++delete_calls;
        last = ptr;
    }

    int         delete_calls;
    const void *last;
};

typedef memory::PoolPtr<BpPlain, BpFakePool> BpPtr;

} // namespace

TEST(MemoryAllocator, PoolPtr_Empty)
{
    BpFakePool pool;

    {
        BpPtr p;

        CHECK_TRUE(p.Get() == NULL);
        CHECK_FALSE(static_cast<bool>(p));
        CHECK_TRUE(p.Release() == NULL);

        p.Reset(); // noop
    }

    BP_EQ(0, pool.delete_calls);
}

TEST(MemoryAllocator, PoolPtr_Access)
{
    BpFakePool pool;
    BpPlain obj = { 7 };

    BpPtr p(&obj, &pool);

    CHECK_TRUE(static_cast<bool>(p));
    CHECK_TRUE(p.Get() == &obj);
    CHECK_EQUAL(7, p->v);
    CHECK_EQUAL(7, (*p).v);

    (*p).v = 9;
    CHECK_EQUAL(9, obj.v);
}

TEST(MemoryAllocator, PoolPtr_DestructorReturnsToPool)
{
    BpFakePool pool;
    BpPlain obj = { 1 };

    {
        BpPtr p(&obj, &pool);
        BP_EQ(0, pool.delete_calls);
    }

    BP_EQ(1, pool.delete_calls);
    CHECK_TRUE(pool.last == &obj);
}

TEST(MemoryAllocator, PoolPtr_Reset)
{
    BpFakePool pool;
    BpPlain obj = { 1 };

    BpPtr p(&obj, &pool);

    p.Reset();
    BP_EQ(1, pool.delete_calls);
    CHECK_TRUE(p.Get() == NULL);
    CHECK_FALSE(static_cast<bool>(p));

    // already empty: neither a second return nor one more at destruction
    p.Reset();
    BP_EQ(1, pool.delete_calls);
}

TEST(MemoryAllocator, PoolPtr_Release)
{
    BpFakePool pool;
    BpPlain obj = { 1 };

    {
        BpPtr p(&obj, &pool);

        CHECK_TRUE(p.Release() == &obj);
        CHECK_TRUE(p.Get() == NULL);
    }

    // the caller owns the object now
    BP_EQ(0, pool.delete_calls);
}

TEST(MemoryAllocator, PoolPtr_NothingToReturn)
{
    BpFakePool pool;
    BpPlain obj = { 1 };

    {
        BpPtr no_pool(&obj, NULL);   // no pool to return to
        BpPtr no_obj(NULL, &pool);   // no object to return
    }

    BP_EQ(0, pool.delete_calls);
}

TEST(MemoryAllocator, PoolPtr_MoveConstruct)
{
    BpFakePool pool;
    BpPlain obj = { 1 };

    {
        BpPtr a(&obj, &pool);
        BpPtr b(std::move(a));

        CHECK_TRUE(a.Get() == NULL);
        CHECK_TRUE(b.Get() == &obj);
    }

    // returned once, by the new owner
    BP_EQ(1, pool.delete_calls);
}

TEST(MemoryAllocator, PoolPtr_MoveAssign)
{
    BpFakePool pool;
    BpPlain o1 = { 1 }, o2 = { 2 };

    {
        BpPtr a(&o1, &pool);
        BpPtr b(&o2, &pool);

        // the object which 'a' owned is returned, 'b' is emptied
        a = std::move(b);

        BP_EQ(1, pool.delete_calls);
        CHECK_TRUE(pool.last == &o1);
        CHECK_TRUE(a.Get() == &o2);
        CHECK_TRUE(b.Get() == NULL);
    }

    BP_EQ(2, pool.delete_calls);
    CHECK_TRUE(pool.last == &o2);
}

TEST(MemoryAllocator, PoolPtr_MoveAssignToEmpty)
{
    BpFakePool pool;
    BpPlain obj = { 1 };

    {
        BpPtr a;
        BpPtr b(&obj, &pool);

        a = std::move(b);

        BP_EQ(0, pool.delete_calls);
        CHECK_TRUE(a.Get() == &obj);
    }

    BP_EQ(1, pool.delete_calls);
}

TEST(MemoryAllocator, PoolPtr_SelfMoveAssign)
{
    BpFakePool pool;
    BpPlain obj = { 1 };

    {
        BpPtr a(&obj, &pool);
        BpPtr &alias = a;

        a = std::move(alias); // must keep the object

        BP_EQ(0, pool.delete_calls);
        CHECK_TRUE(a.Get() == &obj);
    }

    BP_EQ(1, pool.delete_calls);
}

#endif // STK_MEMORY_PLACEMENT_NEW

// ---------------------------------------------------------------------------- //
// Heap helpers
// ---------------------------------------------------------------------------- //

#if STK_MEMORY_HAS_HEAP

namespace {

// records the order of destruction: elements get ids 1..n in the order of construction
struct BpSeq
{
    static int ctor_seq;
    static int log[16];
    static int log_n;

    static void ResetLog() { ctor_seq = 0; log_n = 0; }

    BpSeq() : id(++ctor_seq) {}
    ~BpSeq() { log[log_n++] = id; }

    int id;
};

int BpSeq::ctor_seq = 0;
int BpSeq::log[16]  = {};
int BpSeq::log_n    = 0;

} // namespace

// ---- AllocateAligned / FreeAligned ----

TEST(MemoryAllocator, AllocateAligned_Alignments)
{
    const size_t base = g_MemBackend.outstanding;
    static const size_t aligns[] = { 4, 8, 16, 32, 64, 256, 4096 };

    for (size_t i = 0; i < sizeof(aligns) / sizeof(aligns[0]); ++i)
    {
        void *p = Alloc::AllocateAligned(100, aligns[i]);
        CHECK_TRUE(p != NULL);

        // values below the pointer size are raised to it
        const size_t effective = (aligns[i] > sizeof(void *)) ? aligns[i] : sizeof(void *);
        BP_EQ(0, BkAddr(p) % effective);

        // the whole requested size is usable
        memset(p, 0xA5, 100);

        BP_EQ(base + 1, g_MemBackend.outstanding);

        Alloc::FreeAligned(p);
        BP_EQ(base, g_MemBackend.outstanding);
    }
}

TEST(MemoryAllocator, AllocateAligned_Offset)
{
    const size_t base = g_MemBackend.outstanding;
    static const size_t aligns[]  = { 16, 64 };
    static const size_t offsets[] = { 1, 3, 7, 8, 12, 15 };

    for (size_t a = 0; a < sizeof(aligns) / sizeof(aligns[0]); ++a)
    {
        for (size_t o = 0; o < sizeof(offsets) / sizeof(offsets[0]); ++o)
        {
            uint8_t *p = static_cast<uint8_t *>(Alloc::AllocateAligned(64, aligns[a], offsets[o]));
            CHECK_TRUE(p != NULL);

            // (result + offset) is on the alignment boundary
            BP_EQ(0, (BkAddr(p) + offsets[o]) % aligns[a]);

            memset(p, 0x3C, 64);

            Alloc::FreeAligned(p);
            BP_EQ(base, g_MemBackend.outstanding);
        }
    }
}

TEST(MemoryAllocator, AllocateAligned_InvalidAlignment)
{
    BpExpectAssert ea; // the alignment must be a power of two (asserted)

    CHECK_TRUE(Alloc::AllocateAligned(64, 24) == NULL);
    CHECK_TRUE(Alloc::AllocateAligned(64, 3) == NULL);

    // refused before the backend is asked
    BP_EQ(0, g_MemBackend.alloc_calls);
}

TEST(MemoryAllocator, AllocateAligned_InvalidOffset)
{
    // a non-zero offset must be less than the size
    CHECK_TRUE(Alloc::AllocateAligned(16, 32, 16) == NULL);
    CHECK_TRUE(Alloc::AllocateAligned(16, 32, 100) == NULL);
    BP_EQ(0, g_MemBackend.alloc_calls);

    // ... the last valid one
    void *p = Alloc::AllocateAligned(16, 32, 15);
    CHECK_TRUE(p != NULL);
    Alloc::FreeAligned(p);
}

TEST(MemoryAllocator, AllocateAligned_ZeroSize)
{
    const size_t base = g_MemBackend.outstanding;

    void *p = Alloc::AllocateAligned(0, 32);
    CHECK_TRUE(p != NULL);
    BP_EQ(0, BkAddr(p) % 32);

    Alloc::FreeAligned(p);
    BP_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryAllocator, AllocateAligned_SizeOverflow)
{
    // size + the room for the alignment would wrap around
    CHECK_TRUE(Alloc::AllocateAligned(static_cast<size_t>(~static_cast<size_t>(0U)), 16) == NULL);
    CHECK_TRUE(Alloc::AllocateAligned(static_cast<size_t>(~static_cast<size_t>(0U)) - 8U, 4096) == NULL);
    BP_EQ(0, g_MemBackend.alloc_calls);
}

TEST(MemoryAllocator, AllocateAligned_BackendFailure)
{
    g_MemBackend.fail_alloc = true;

    CHECK_TRUE(Alloc::AllocateAligned(64, 32) == NULL);
    BP_EQ(1, g_MemBackend.alloc_calls);
}

TEST(MemoryAllocator, FreeAligned_ReleasesTheRawPointer)
{
    const size_t base = g_MemBackend.outstanding;

    void *p = Alloc::AllocateAligned(64, 256);
    CHECK_TRUE(p != NULL);
    BP_EQ(1, g_MemBackend.alloc_calls);
    CHECK_TRUE(g_MemBackend.last_size > 64U); // over-allocated for the alignment and the metadata slot

    Alloc::FreeAligned(p);

    // exactly one release of what the backend handed out (a wrong pointer would crash free())
    BP_EQ(1, g_MemBackend.free_calls);
    BP_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryAllocator, FreeAligned_NullptrIsNoop)
{
    Alloc::FreeAligned(NULL);

    BP_EQ(0, g_MemBackend.free_calls);
}

// ---- AllocateOneT / FreeOneT ----

TEST(MemoryAllocator, AllocateOneT_TrivialWithoutArguments)
{
    const size_t base = g_MemBackend.outstanding;

    // trivially default constructible: raw memory, no construction
    uint32_t *p = Alloc::AllocateOneT<uint32_t>();
    CHECK_TRUE(p != NULL);
    BP_EQ(sizeof(uint32_t), g_MemBackend.last_size);

    *p = 0xCAFEBABEU;
    CHECK_TRUE(*p == 0xCAFEBABEU);

    Alloc::FreeOneT(p);
    BP_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryAllocator, AllocateOneT_TrivialWithArguments)
{
    // arguments always construct, even a trivial type
    int *p = Alloc::AllocateOneT<int>(42);
    CHECK_TRUE(p != NULL);
    CHECK_EQUAL(42, *p);

    Alloc::FreeOneT(p);
}

TEST(MemoryAllocator, AllocateOneT_NonTrivial)
{
    const size_t base = g_MemBackend.outstanding;

    BpObj::ctor_count = BpObj::dtor_count = 0;

    // not trivially default constructible: constructed even without arguments
    BpObj *a = Alloc::AllocateOneT<BpObj>();
    CHECK_TRUE(a != NULL);
    CHECK_EQUAL(1, BpObj::ctor_count);
    CHECK_EQUAL(0, a->value);

    BpObj *b = Alloc::AllocateOneT<BpObj>(7);
    CHECK_TRUE(b != NULL);
    CHECK_EQUAL(2, BpObj::ctor_count);
    CHECK_EQUAL(7, b->value);

    Alloc::FreeOneT(a);
    Alloc::FreeOneT(b);

    CHECK_EQUAL(2, BpObj::dtor_count);
    BP_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryAllocator, AllocateOneT_BackendFailure)
{
    BpObj::ctor_count = 0;
    g_MemBackend.fail_alloc = true;

    CHECK_TRUE(Alloc::AllocateOneT<BpObj>(1) == NULL);
    CHECK_TRUE(Alloc::AllocateOneT<uint32_t>() == NULL);

    // nothing is constructed in a missing block
    CHECK_EQUAL(0, BpObj::ctor_count);
}

TEST(MemoryAllocator, FreeOneT_NullptrIsNoop)
{
    BpObj::dtor_count = 0;

    Alloc::FreeOneT(static_cast<BpObj *>(NULL));
    Alloc::FreeOneT(static_cast<int *>(NULL));

    CHECK_EQUAL(0, BpObj::dtor_count);
    BP_EQ(0, g_MemBackend.free_calls);
}

TEST(MemoryAllocator, FreeOneT_TrivialDoesNotDestroy)
{
    int *p = Alloc::AllocateOneT<int>(1);
    CHECK_TRUE(p != NULL);

    Alloc::FreeOneT(p);

    BP_EQ(1, g_MemBackend.free_calls);
}

// ---- AllocateArrayT / AllocateTrivialArrayT / FreeArrayT / FreeTrivialArrayT ----

TEST(MemoryAllocator, AllocateArrayT_Trivial)
{
    const size_t base = g_MemBackend.outstanding;

    uint32_t *p = Alloc::AllocateArrayT<uint32_t>(8);
    CHECK_TRUE(p != NULL);
    BP_EQ(8 * sizeof(uint32_t), g_MemBackend.last_size);

    for (size_t i = 0; i < 8; ++i)
        p[i] = static_cast<uint32_t>(i);
    CHECK_TRUE(p[7] == 7U);

    Alloc::FreeArrayT(p, 8);
    BP_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryAllocator, AllocateArrayT_TrivialWithArguments)
{
    // the arguments are copied into every element
    uint32_t *p = Alloc::AllocateArrayT<uint32_t>(5, 0xABCDU);
    CHECK_TRUE(p != NULL);

    for (size_t i = 0; i < 5; ++i)
        CHECK_TRUE(p[i] == 0xABCDU);

    Alloc::FreeArrayT(p, 5);
}

TEST(MemoryAllocator, AllocateArrayT_NonTrivial)
{
    const size_t base = g_MemBackend.outstanding;

    BpObj::ctor_count = BpObj::dtor_count = 0;

    BpObj *a = Alloc::AllocateArrayT<BpObj>(3);
    CHECK_TRUE(a != NULL);
    CHECK_EQUAL(3, BpObj::ctor_count);
    for (int i = 0; i < 3; ++i)
        CHECK_EQUAL(0, a[i].value);

    BpObj *b = Alloc::AllocateArrayT<BpObj>(4, 9);
    CHECK_TRUE(b != NULL);
    CHECK_EQUAL(7, BpObj::ctor_count);
    for (int i = 0; i < 4; ++i)
        CHECK_EQUAL(9, b[i].value);

    Alloc::FreeArrayT(a, 3);
    CHECK_EQUAL(3, BpObj::dtor_count);

    Alloc::FreeArrayT(b, 4);
    CHECK_EQUAL(7, BpObj::dtor_count);

    BP_EQ(base, g_MemBackend.outstanding);
}

TEST(MemoryAllocator, FreeArrayT_DestroysInReverseOrder)
{
    BpSeq::ResetLog();

    BpSeq *p = Alloc::AllocateArrayT<BpSeq>(4);
    CHECK_TRUE(p != NULL);
    CHECK_EQUAL(4, BpSeq::ctor_seq);

    // constructed in the order of the indices
    for (int i = 0; i < 4; ++i)
        CHECK_EQUAL(i + 1, p[i].id);

    Alloc::FreeArrayT(p, 4);

    // destroyed backwards
    CHECK_EQUAL(4, BpSeq::log_n);
    CHECK_EQUAL(4, BpSeq::log[0]);
    CHECK_EQUAL(3, BpSeq::log[1]);
    CHECK_EQUAL(2, BpSeq::log[2]);
    CHECK_EQUAL(1, BpSeq::log[3]);
}

TEST(MemoryAllocator, AllocateArrayT_ZeroCount)
{
    CHECK_TRUE(Alloc::AllocateArrayT<uint32_t>(0) == NULL);
    CHECK_TRUE(Alloc::AllocateArrayT<BpObj>(0) == NULL);

    BP_EQ(0, g_MemBackend.alloc_calls);
}

TEST(MemoryAllocator, AllocateArrayT_SizeOverflow)
{
    // count * sizeof(element) would wrap around
    const size_t count = (static_cast<size_t>(~static_cast<size_t>(0U)) / sizeof(uint32_t)) + 1U;

    CHECK_TRUE(Alloc::AllocateArrayT<uint32_t>(count) == NULL);
    BP_EQ(0, g_MemBackend.alloc_calls);

    // the biggest count which still fits is passed to the backend (which refuses it here)
    g_MemBackend.fail_alloc = true;
    CHECK_TRUE(Alloc::AllocateArrayT<uint32_t>(count - 1U) == NULL);
    BP_EQ(1, g_MemBackend.alloc_calls);
}

TEST(MemoryAllocator, AllocateArrayT_BackendFailure)
{
    BpObj::ctor_count = 0;
    g_MemBackend.fail_alloc = true;

    CHECK_TRUE(Alloc::AllocateArrayT<BpObj>(4) == NULL);
    CHECK_EQUAL(0, BpObj::ctor_count);
}

TEST(MemoryAllocator, FreeArrayT_NullptrIsNoop)
{
    BpObj::dtor_count = 0;

    Alloc::FreeArrayT(static_cast<BpObj *>(NULL), 4);
    Alloc::FreeArrayT(static_cast<uint8_t *>(NULL), 4);

    CHECK_EQUAL(0, BpObj::dtor_count);
    BP_EQ(0, g_MemBackend.free_calls);
}

TEST(MemoryAllocator, AllocateTrivialArrayT)
{
    const size_t base = g_MemBackend.outstanding;

    uint8_t *p = Alloc::AllocateTrivialArrayT<uint8_t>(32);
    CHECK_TRUE(p != NULL);
    BP_EQ(32, g_MemBackend.last_size);

    memset(p, 0x11, 32);

    Alloc::FreeTrivialArrayT(p);
    BP_EQ(base, g_MemBackend.outstanding);
    BP_EQ(1, g_MemBackend.free_calls);
}

TEST(MemoryAllocator, AllocateTrivialArrayT_Invalid)
{
    CHECK_TRUE(Alloc::AllocateTrivialArrayT<uint32_t>(0) == NULL);

    g_MemBackend.fail_alloc = true;
    CHECK_TRUE(Alloc::AllocateTrivialArrayT<uint32_t>(4) == NULL);
}

TEST(MemoryAllocator, FreeTrivialArrayT_NullptrIsNoop)
{
    Alloc::FreeTrivialArrayT(static_cast<uint32_t *>(NULL));

    BP_EQ(0, g_MemBackend.free_calls);
}

#endif // STK_MEMORY_HAS_HEAP

} // namespace test
} // namespace stk
