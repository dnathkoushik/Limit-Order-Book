#include "../Limit_Order_Book/FlatHashMap.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <climits>
#include <cstdint>
#include <random>
#include <unordered_map>
#include <vector>

TEST(FlatHashMapTests, InsertGetContainsErase) {
    FlatHashMap<std::uintptr_t> m;
    EXPECT_TRUE(m.empty());
    m.insert(7, 70);
    m.insert(8, 80);
    EXPECT_EQ(m.size(), 2u);
    EXPECT_TRUE(m.contains(7));
    EXPECT_EQ(m.get(7), 70u);
    EXPECT_EQ(m.get(8), 80u);
    EXPECT_TRUE(m.erase(7));
    EXPECT_FALSE(m.erase(7));
    EXPECT_FALSE(m.contains(7));
    EXPECT_EQ(m.get(8), 80u);
    EXPECT_EQ(m.size(), 1u);
}

TEST(FlatHashMapTests, GetOnMissingKeyReturnsDefaultValue) {
    FlatHashMap<int*> m;
    int x = 1;
    m.insert(1, &x);
    EXPECT_EQ(m.get(2), nullptr);
    EXPECT_EQ(m.get(1), &x);
}

// Same contract as std::unordered_map::emplace, which the book used before
// this map: a second insert of a key is refused and the first value is kept.
TEST(FlatHashMapTests, InsertKeepsTheExistingValueLikeEmplace) {
    FlatHashMap<std::uintptr_t> m;
    EXPECT_TRUE(m.insert(5, 1));
    EXPECT_FALSE(m.insert(5, 2));
    EXPECT_EQ(m.get(5), 1u);
    EXPECT_EQ(m.size(), 1u);
}

// INT_MIN is the empty-slot marker inside the table, so it is stored out of
// band. Before that, contains(INT_MIN) matched the first empty slot it probed
// and returned true on an empty map.
TEST(FlatHashMapTests, IntMinIsAnOrdinaryKey) {
    FlatHashMap<std::uintptr_t> m(16);
    EXPECT_FALSE(m.contains(INT_MIN));
    EXPECT_EQ(m.get(INT_MIN), 0u);
    EXPECT_FALSE(m.erase(INT_MIN));

    EXPECT_TRUE(m.insert(INT_MIN, 9));
    EXPECT_FALSE(m.insert(INT_MIN, 10));
    m.insert(3, 30);
    EXPECT_TRUE(m.contains(INT_MIN));
    EXPECT_EQ(m.get(INT_MIN), 9u);
    EXPECT_EQ(m.size(), 2u);

    std::vector<int> seen;
    m.forEach([&](int key, std::uintptr_t) { seen.push_back(key); });
    std::sort(seen.begin(), seen.end());
    EXPECT_EQ(seen, (std::vector<int>{INT_MIN, 3}));

    EXPECT_TRUE(m.erase(INT_MIN));
    EXPECT_FALSE(m.contains(INT_MIN));
    EXPECT_EQ(m.size(), 1u);

    m.insert(INT_MIN, 1);
    m.clear();
    EXPECT_FALSE(m.contains(INT_MIN));
    EXPECT_TRUE(m.empty());
}

TEST(FlatHashMapTests, GrowsPastInitialCapacityAndKeepsEveryEntry) {
    FlatHashMap<std::uintptr_t> m(16);
    for (int k = 1; k <= 5000; ++k) m.insert(k, static_cast<std::uintptr_t>(k) * 3);
    EXPECT_EQ(m.size(), 5000u);
    EXPECT_GE(m.capacity(), 10000u);  // load factor stays at or below 0.5
    for (int k = 1; k <= 5000; ++k) EXPECT_EQ(m.get(k), static_cast<std::uintptr_t>(k) * 3);
    EXPECT_FALSE(m.contains(5001));
}

TEST(FlatHashMapTests, ForEachVisitsEveryLiveEntryExactlyOnce) {
    FlatHashMap<std::uintptr_t> m;
    for (int k = 100; k < 200; ++k) m.insert(k, 1);
    for (int k = 100; k < 200; k += 2) m.erase(k);
    std::vector<int> seen;
    m.forEach([&](int key, std::uintptr_t) { seen.push_back(key); });
    std::sort(seen.begin(), seen.end());
    ASSERT_EQ(seen.size(), 50u);
    for (std::size_t i = 0; i < seen.size(); ++i) EXPECT_EQ(seen[i], 101 + static_cast<int>(i) * 2);
}

TEST(FlatHashMapTests, ClearEmptiesTheMap) {
    FlatHashMap<std::uintptr_t> m;
    for (int k = 1; k <= 100; ++k) m.insert(k, 1);
    m.clear();
    EXPECT_TRUE(m.empty());
    EXPECT_FALSE(m.contains(50));
    m.insert(50, 5);
    EXPECT_EQ(m.get(50), 5u);
}

// Randomised differential test against std::unordered_map. The key range is
// kept narrow so the table stays near its load limit and erase() constantly
// has to shift entries backwards across probe runs.
TEST(FlatHashMapTests, MatchesUnorderedMapUnderHeavyInsertEraseChurn) {
    FlatHashMap<std::uintptr_t> m(16);
    std::unordered_map<int, std::uintptr_t> oracle;
    std::mt19937 rng(2024);
    // Negative keys and the INT_MIN sentinel are in range too.
    std::uniform_int_distribution<int> keyDist(-1500, 1500);
    std::uniform_int_distribution<int> opDist(0, 9);

    for (int step = 0; step < 300000; ++step) {
        int key = keyDist(rng);
        if (key == -1500) key = INT_MIN;
        const int op = opDist(rng);
        if (op < 5) {
            const auto value = static_cast<std::uintptr_t>(step) + 1;
            const bool a = m.insert(key, value);
            const bool b = oracle.emplace(key, value).second;
            ASSERT_EQ(a, b) << "insert mismatch at step " << step << " key " << key;
        } else if (op < 9) {
            const bool a = m.erase(key);
            const bool b = oracle.erase(key) > 0;
            ASSERT_EQ(a, b) << "erase mismatch at step " << step << " key " << key;
        } else {
            const auto it = oracle.find(key);
            const std::uintptr_t expected = it == oracle.end() ? 0u : it->second;
            ASSERT_EQ(m.get(key), expected) << "get mismatch at step " << step << " key " << key;
            ASSERT_EQ(m.contains(key), it != oracle.end());
        }
        if (step % 50000 == 0) ASSERT_EQ(m.size(), oracle.size());
    }

    ASSERT_EQ(m.size(), oracle.size());
    for (const auto& [key, value] : oracle) EXPECT_EQ(m.get(key), value);
    std::size_t visited = 0;
    m.forEach([&](int key, std::uintptr_t value) {
        ++visited;
        const auto it = oracle.find(key);
        ASSERT_NE(it, oracle.end());
        EXPECT_EQ(it->second, value);
    });
    EXPECT_EQ(visited, oracle.size());
}

TEST(FlatHashMapTests, ReserveRehashesOnceAndThenNeverDuringFill) {
    FlatHashMap<std::uintptr_t> m(16);
    for (int k = 1; k <= 5; ++k) m.insert(k, static_cast<std::uintptr_t>(k));
    m.reserve(1000);
    const std::size_t cap = m.capacity();
    EXPECT_GE(cap, 2000u);
    for (int k = 1; k <= 5; ++k) EXPECT_EQ(m.get(k), static_cast<std::uintptr_t>(k));
    for (int k = 6; k <= 1000; ++k) m.insert(k, static_cast<std::uintptr_t>(k));
    EXPECT_EQ(m.capacity(), cap);
    m.reserve(10);  // never shrinks
    EXPECT_EQ(m.capacity(), cap);
    EXPECT_EQ(m.size(), 1000u);
}
