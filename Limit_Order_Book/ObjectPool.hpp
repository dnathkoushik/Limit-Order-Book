#ifndef OBJECTPOOL_HPP
#define OBJECTPOOL_HPP

#include <cstddef>
#include <memory>
#include <new>
#include <utility>
#include <vector>

// Fixed-size object pool with an intrusive free list.
//
// Objects are carved out of large chunks that are allocated up front and are
// recycled through a singly linked free list, so create() and destroy() are
// O(1) and stop touching the general-purpose heap once the pool has warmed up.
// Memory is only returned to the OS when the pool itself is destroyed, which
// matches the lifetime of a Book: orders and price levels churn constantly
// while the book is alive, and everything goes away together at the end.
//
// The pool is not thread-safe. The matching engine is single-threaded by
// design (see README, "Matching Engine"), so no locking is needed here.
template <typename T, std::size_t ChunkSize = 4096>
class ObjectPool {
    static_assert(ChunkSize > 0, "ChunkSize must be positive");

    union Slot {
        Slot* next;
        alignas(T) unsigned char storage[sizeof(T)];
    };

    std::vector<std::unique_ptr<Slot[]>> chunks;
    Slot* freeList = nullptr;
    std::size_t live = 0;

    void grow() {
        auto chunk = std::make_unique<Slot[]>(ChunkSize);
        for (std::size_t i = 0; i < ChunkSize; ++i) {
            chunk[i].next = (i + 1 < ChunkSize) ? &chunk[i + 1] : freeList;
        }
        freeList = &chunk[0];
        chunks.push_back(std::move(chunk));
    }

public:
    ObjectPool() = default;
    ObjectPool(const ObjectPool&) = delete;
    ObjectPool& operator=(const ObjectPool&) = delete;

    // Constructs a T in a free slot, growing the pool by one chunk if needed.
    template <typename... Args>
    T* create(Args&&... args) {
        if (freeList == nullptr) grow();
        Slot* slot = freeList;
        freeList = slot->next;
        ++live;
        return ::new (static_cast<void*>(slot->storage)) T(std::forward<Args>(args)...);
    }

    // Runs T's destructor and returns the slot to the free list. nullptr is a no-op.
    void destroy(T* obj) noexcept {
        if (obj == nullptr) return;
        obj->~T();
        Slot* slot = reinterpret_cast<Slot*>(obj);
        slot->next = freeList;
        freeList = slot;
        --live;
    }

    std::size_t liveObjects() const noexcept { return live; }
    std::size_t capacity() const noexcept { return chunks.size() * ChunkSize; }
};

#endif
