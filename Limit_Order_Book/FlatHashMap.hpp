#ifndef FLATHASHMAP_HPP
#define FLATHASHMAP_HPP

#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

// Open-addressing hash map from int keys to trivially copyable values (the
// book stores raw pointers), using linear probing and backward-shift deletion.
//
// Why not std::unordered_map: the standard container allocates one node per
// element, so every insert and erase is a heap allocation and every lookup
// chases a pointer into that node. The book inserts or erases a map entry on
// nearly every request, which put those allocations directly on the hot path.
// Here keys and values live inline in a single array of slots, the load factor
// is capped at 0.5, and there are no per-entry allocations once the table has
// grown to its working size.
//
// INT_MIN marks an empty slot in the array, so an entry whose key is INT_MIN
// is kept out of band in `sentinelValue` (the same trick fastutil uses for its
// null key). Every int is therefore a valid key, and the extra branch on the
// sentinel is never taken by the book's positive ids and prices.
//
// Growth doubles the table and rehashes every entry in one go, which is an
// O(n) pause in the middle of whichever insert crosses the load limit. Callers
// that care about tail latency should reserve() their working size up front.
template <typename V>
class FlatHashMap {
    static_assert(std::is_trivially_copyable_v<V>, "FlatHashMap stores values by copy");
    static constexpr int kEmpty = std::numeric_limits<int>::min();

    struct Slot {
        int key;
        V value;
    };

    std::vector<Slot> slots;
    std::size_t count = 0;  // entries in `slots`; the sentinel key is not counted
    std::size_t mask = 0;
    bool hasSentinelKey = false;
    V sentinelValue{};

    // Fibonacci hashing: spreads consecutive ids and prices across the table.
    static std::size_t hash(int key) {
        const uint64_t x = static_cast<uint64_t>(static_cast<uint32_t>(key)) * 0x9E3779B97F4A7C15ull;
        return static_cast<std::size_t>(x >> 32);
    }

    std::size_t home(int key) const { return hash(key) & mask; }

    // Index of `key`, or of the empty slot where its probe sequence ends.
    std::size_t findSlot(int key) const {
        std::size_t i = home(key);
        while (slots[i].key != kEmpty && slots[i].key != key) i = (i + 1) & mask;
        return i;
    }

    void rehash(std::size_t newCapacity) {
        std::vector<Slot> old = std::move(slots);
        slots.assign(newCapacity, Slot{kEmpty, V{}});
        mask = newCapacity - 1;
        count = 0;
        for (const Slot& s : old) {
            if (s.key != kEmpty) {
                slots[findSlot(s.key)] = s;
                ++count;
            }
        }
    }

    static std::size_t roundUpToPowerOfTwo(std::size_t n) {
        std::size_t cap = 16;
        while (cap < n) cap <<= 1;
        return cap;
    }

public:
    explicit FlatHashMap(std::size_t initialCapacity = 1024) {
        const std::size_t cap = roundUpToPowerOfTwo(initialCapacity);
        slots.assign(cap, Slot{kEmpty, V{}});
        mask = cap - 1;
    }

    std::size_t size() const { return count + (hasSentinelKey ? 1 : 0); }
    // Number of slots. At most capacity() / 2 entries fit before the next rehash.
    std::size_t capacity() const { return slots.size(); }
    bool empty() const { return size() == 0; }

    // Grows the table once so that `n` entries fit without any further rehash.
    void reserve(std::size_t n) {
        const std::size_t cap = roundUpToPowerOfTwo(n * 2);
        if (cap > slots.size()) rehash(cap);
    }

    bool contains(int key) const {
        if (key == kEmpty) [[unlikely]] return hasSentinelKey;
        return slots[findSlot(key)].key == key;
    }

    // Returns the stored value, or V{} (nullptr for pointer values) when absent.
    V get(int key) const {
        if (key == kEmpty) [[unlikely]] return hasSentinelKey ? sentinelValue : V{};
        const Slot& s = slots[findSlot(key)];
        return s.key == key ? s.value : V{};
    }

    // Inserts `key` if it is absent and returns true. An existing key keeps its
    // value and false is returned, matching std::unordered_map::emplace, which
    // the book used before this map replaced it.
    bool insert(int key, V value) {
        if (key == kEmpty) [[unlikely]] {
            if (hasSentinelKey) return false;
            hasSentinelKey = true;
            sentinelValue = value;
            return true;
        }
        if ((count + 1) * 2 > slots.size()) rehash(slots.size() * 2);
        const std::size_t i = findSlot(key);
        if (slots[i].key == key) return false;
        slots[i] = Slot{key, value};
        ++count;
        return true;
    }

    // Removes `key` if present. Backward-shift deletion closes the hole by
    // moving later entries of the same probe run down, so no tombstones are
    // needed and lookups never degrade as entries churn.
    bool erase(int key) {
        if (key == kEmpty) [[unlikely]] {
            if (!hasSentinelKey) return false;
            hasSentinelKey = false;
            sentinelValue = V{};
            return true;
        }
        std::size_t i = findSlot(key);
        if (slots[i].key != key) return false;
        std::size_t j = i;
        for (;;) {
            j = (j + 1) & mask;
            if (slots[j].key == kEmpty) break;
            const std::size_t h = home(slots[j].key);
            // The entry at j may move into the hole at i unless its home slot
            // lies cyclically in (i, j], in which case it is already as close
            // to home as it can be.
            const bool stays = (i <= j) ? (i < h && h <= j) : (i < h || h <= j);
            if (!stays) {
                slots[i] = slots[j];
                i = j;
            }
        }
        slots[i].key = kEmpty;
        slots[i].value = V{};
        --count;
        return true;
    }

    void clear() {
        for (Slot& s : slots) {
            s.key = kEmpty;
            s.value = V{};
        }
        count = 0;
        hasSentinelKey = false;
        sentinelValue = V{};
    }

    // Calls f(key, value) for every live entry, in unspecified order.
    template <typename F>
    void forEach(F&& f) const {
        for (const Slot& s : slots) {
            if (s.key != kEmpty) f(s.key, s.value);
        }
        if (hasSentinelKey) f(kEmpty, sentinelValue);
    }
};

#endif
