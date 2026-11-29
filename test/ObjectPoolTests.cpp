#include "../Limit_Order_Book/ObjectPool.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <set>
#include <vector>

namespace {

struct Probe {
    static int liveCount;
    int value;
    explicit Probe(int v) : value(v) { ++liveCount; }
    ~Probe() { --liveCount; }
};
int Probe::liveCount = 0;

}  // namespace

TEST(ObjectPoolTests, CreateConstructsAndDestroyRunsDestructor) {
    ObjectPool<Probe, 8> pool;
    Probe* p = pool.create(42);
    EXPECT_EQ(p->value, 42);
    EXPECT_EQ(Probe::liveCount, 1);
    EXPECT_EQ(pool.liveObjects(), 1u);
    pool.destroy(p);
    EXPECT_EQ(Probe::liveCount, 0);
    EXPECT_EQ(pool.liveObjects(), 0u);
}

TEST(ObjectPoolTests, RecyclesFreedSlotBeforeGrowing) {
    ObjectPool<Probe, 4> pool;
    Probe* a = pool.create(1);
    pool.destroy(a);
    Probe* b = pool.create(2);
    EXPECT_EQ(a, b);  // LIFO free list hands the same slot straight back
    EXPECT_EQ(pool.capacity(), 4u);
    pool.destroy(b);
}

TEST(ObjectPoolTests, GrowsInChunksAndHandsOutDistinctAlignedAddresses) {
    ObjectPool<Probe, 4> pool;
    std::vector<Probe*> ptrs;
    std::set<Probe*> unique;
    for (int i = 0; i < 10; ++i) {
        Probe* p = pool.create(i);
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p) % alignof(Probe), 0u);
        ptrs.push_back(p);
        unique.insert(p);
    }
    EXPECT_EQ(unique.size(), 10u);
    EXPECT_EQ(pool.capacity(), 12u);  // three chunks of four
    EXPECT_EQ(pool.liveObjects(), 10u);
    for (int i = 0; i < 10; ++i) EXPECT_EQ(ptrs[i]->value, i);
    for (Probe* p : ptrs) pool.destroy(p);
    EXPECT_EQ(Probe::liveCount, 0);
}

TEST(ObjectPoolTests, DestroyNullptrIsANoOp) {
    ObjectPool<Probe, 4> pool;
    pool.destroy(nullptr);
    EXPECT_EQ(pool.liveObjects(), 0u);
}

TEST(ObjectPoolTests, SurvivesManyAllocateFreeCycles) {
    ObjectPool<Probe, 64> pool;
    std::vector<Probe*> live;
    for (int round = 0; round < 1000; ++round) {
        for (int i = 0; i < 50; ++i) live.push_back(pool.create(round * 50 + i));
        for (int i = 0; i < 25; ++i) {
            pool.destroy(live.back());
            live.pop_back();
        }
    }
    EXPECT_EQ(pool.liveObjects(), live.size());
    EXPECT_EQ(Probe::liveCount, static_cast<int>(live.size()));
    for (Probe* p : live) pool.destroy(p);
    EXPECT_EQ(Probe::liveCount, 0);
}

// Free slots are poisoned under AddressSanitizer, so reading an object after
// destroy() is reported like a use-after-free of new/delete memory instead of
// silently returning whatever reused the slot.
TEST(ObjectPoolDeathTest, UseAfterDestroyIsReportedUnderAsan) {
#if defined(LOB_POOL_ASAN)
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ObjectPool<Probe, 4> pool;
    Probe* p = pool.create(7);
    pool.destroy(p);
    EXPECT_DEATH({ volatile int v = p->value; (void)v; }, "use-after-poison");
#else
    GTEST_SKIP() << "needs AddressSanitizer (configure with -DLOB_SANITIZE=ON)";
#endif
}

TEST(ObjectPoolDeathTest, DoubleDestroyIsReportedUnderAsan) {
#if defined(LOB_POOL_ASAN)
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ObjectPool<Probe, 4> pool;
    Probe* p = pool.create(7);
    pool.destroy(p);
    EXPECT_DEATH(pool.destroy(p), "use-after-poison");
#else
    GTEST_SKIP() << "needs AddressSanitizer (configure with -DLOB_SANITIZE=ON)";
#endif
}

TEST(ObjectPoolTests, ReserveAllocatesUpFrontSoCreateNeverGrows) {
    ObjectPool<Probe, 4> pool;
    pool.reserve(10);
    EXPECT_EQ(pool.capacity(), 12u);  // rounded up to whole chunks
    std::vector<Probe*> ptrs;
    for (int i = 0; i < 12; ++i) ptrs.push_back(pool.create(i));
    EXPECT_EQ(pool.capacity(), 12u);
    for (Probe* p : ptrs) pool.destroy(p);
    pool.reserve(5);  // already large enough
    EXPECT_EQ(pool.capacity(), 12u);
}
