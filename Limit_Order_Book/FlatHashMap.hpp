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
// INT_MIN is reserved as the empty-slot marker and cannot be used as a key.
// Order ids and prices in the book are positive.
template <typename V>
class FlatHashMap {
    static_assert(std::is_trivially_copyable_v<V>, "FlatHashMap stores values by copy");
    static constexpr int kEmpty = std::numeric_limits<int>::min();

    struct Slot {
        int key;
        V value;
    };

    std::vector<Slot> slots;
    std::size_t count = 0;
    std::size_t mask = 0;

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
            if (s.key != kEmpty) insert(s.key, s.value);
        }
    }

public:
    explicit FlatHashMap(std::size_t initialCapacity = 1024) {
        std::size_t cap = 16;
        while (cap < initialCapacity) cap <<= 1;
        slots.assign(cap, Slot{kEmpty, V{}});
        mask = cap - 1;
    }

    std::size_t size() const { return count; }
    std::size_t capacity() const { return slots.size(); }
    bool empty() const { return count == 0; }

    bool contains(int key) const { return slots[findSlot(key)].key == key; }

    // Returns the stored value, or V{} (nullptr for pointer values) when absent.
    V get(int key) const {
        const Slot& s = slots[findSlot(key)];
        return s.key == key ? s.value : V{};
    }

    // Inserts, or overwrites the value of an existing key.
    void insert(int key, V value) {
        if ((count + 1) * 2 > slots.size()) rehash(slots.size() * 2);
        const std::size_t i = findSlot(key);
        if (slots[i].key != key) {
            slots[i].key = key;
            ++count;
        }
        slots[i].value = value;
    }

    // Removes `key` if present. Backward-shift deletion closes the hole by
    // moving later entries of the same probe run down, so no tombstones are
    // needed and lookups never degrade as entries churn.
    bool erase(int key) {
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
    }

    // Calls f(key, value) for every live entry, in unspecified order.
    template <typename F>
    void forEach(F&& f) const {
        for (const Slot& s : slots) {
            if (s.key != kEmpty) f(s.key, s.value);
        }
    }
};

#endif
