#ifndef OBJECTPOOL_HPP
#define OBJECTPOOL_HPP

#include <cstddef>
#include <memory>
#include <new>
#include <utility>
#include <vector>

// Under AddressSanitizer, free slots are poisoned so that a use-after-free of
// a pooled object is reported, just as it would be for new/delete. Without
// this, a dangling Order* reads whichever order reused the slot, silently.
#if defined(__SANITIZE_ADDRESS__)
#define LOB_POOL_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define LOB_POOL_ASAN 1
#endif
#endif

#if defined(LOB_POOL_ASAN)
#include <sanitizer/asan_interface.h>
#define LOB_POOL_POISON(p, n) ASAN_POISON_MEMORY_REGION((p), (n))
#define LOB_POOL_UNPOISON(p, n) ASAN_UNPOISON_MEMORY_REGION((p), (n))
#else
#define LOB_POOL_POISON(p, n) ((void)(p), (void)(n))
#define LOB_POOL_UNPOISON(p, n) ((void)(p), (void)(n))
#endif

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
        LOB_POOL_POISON(chunk.get(), sizeof(Slot) * ChunkSize);
        freeList = &chunk[0];
        chunks.push_back(std::move(chunk));
    }

public:
    ObjectPool() = default;
    ObjectPool(const ObjectPool&) = delete;
    ObjectPool& operator=(const ObjectPool&) = delete;

    // Objects still live here are not destroyed: the owner (Book) destroys
    // everything it holds before the pool goes away.
    ~ObjectPool() {
        for (auto& chunk : chunks) LOB_POOL_UNPOISON(chunk.get(), sizeof(Slot) * ChunkSize);
    }

    // Constructs a T in a free slot, growing the pool by one chunk if needed.
    template <typename... Args>
    T* create(Args&&... args) {
        if (freeList == nullptr) grow();
        Slot* slot = freeList;
        LOB_POOL_UNPOISON(slot, sizeof(Slot));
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
        LOB_POOL_POISON(slot, sizeof(Slot));
        --live;
    }

    // Allocates chunks up front until `n` objects fit, so that create() never
    // has to allocate (and zero) a fresh chunk in the middle of a request.
    void reserve(std::size_t n) {
        while (capacity() < n) grow();
    }

    std::size_t liveObjects() const noexcept { return live; }
    std::size_t capacity() const noexcept { return chunks.size() * ChunkSize; }
};

#endif
