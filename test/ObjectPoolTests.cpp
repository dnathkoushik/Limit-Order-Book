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
