#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace x3fl::story {

class StoryMemory;

struct HeapBlock {
    std::uint32_t strong = 1, weak = 1;
    const StoryMemory* registeredWith = nullptr;
    void (*destroy)(HeapBlock*) noexcept;
    static void release(HeapBlock* block) noexcept;
};

// The 64-bit Value stores its type in the low four bits of a HeapStorage address.
inline constexpr std::size_t kHeapAlignment = sizeof(void*) == 8 ? 16 : alignof(HeapBlock);

template <class T> struct alignas(std::max(kHeapAlignment, alignof(T))) HeapStorage final : HeapBlock {
    std::optional<T> value;

    static void releaseWeak(HeapBlock* p) noexcept {
        if (p && !--p->weak) {
            delete static_cast<HeapStorage*>(p);
        }
    }

    static void destroyValue(HeapBlock* p) noexcept {
        static_cast<HeapStorage*>(p)->value.reset();
        releaseWeak(p);
    }

    template <class... Args>
    explicit HeapStorage(Args&&... args)
        : HeapBlock{1, 1, nullptr, destroyValue}, value(std::in_place, std::forward<Args>(args)...) {}
};

// A view borrows the tagged cell's strong reference. Copying a HeapRef takes ownership.
// The VM and its heap directories are confined to the game thread.
template <class T> struct HeapView {
    using Element = T;
    HeapBlock* block = nullptr;

    T* get() const noexcept {
        return block ? &*static_cast<HeapStorage<T>*>(block)->value : nullptr;
    }

    T& operator*() const noexcept {
        return *get();
    }

    T* operator->() const noexcept {
        return get();
    }

    explicit operator bool() const noexcept {
        return block != nullptr;
    }

    long use_count() const noexcept {
        return block ? block->strong : 0;
    }

    friend bool operator==(HeapView, HeapView) = default;
};

template <class T> class HeapRef : public HeapView<T> {
    using View = HeapView<T>;

public:
    HeapRef() noexcept = default;

    HeapRef(std::nullptr_t) noexcept {}

    HeapRef(View value) noexcept : View(value) {
        if (this->block) {
            ++this->block->strong;
        }
    }

    HeapRef(const HeapRef& other) noexcept : HeapRef(View(other)) {}

    HeapRef(HeapRef&& other) noexcept : View{std::exchange(other.block, nullptr)} {}

    HeapRef& operator=(HeapRef other) noexcept {
        std::swap(this->block, other.block);
        return *this;
    }

    ~HeapRef() {
        if (this->block) {
            HeapBlock::release(this->block);
        }
    }

    template <class... Args> static HeapRef make(Args&&... args) {
        static_assert(alignof(HeapStorage<T>) >= kHeapAlignment);
        HeapRef result;
        result.block = new HeapStorage<T>(std::forward<Args>(args)...);
        return result;
    }
};

template <class T, class... Args> HeapRef<T> makeHeapRef(Args&&... args) {
    return HeapRef<T>::make(std::forward<Args>(args)...);
}

template <class T> class WeakHeapRef {
    HeapBlock* block_ = nullptr;

public:
    WeakHeapRef() noexcept = default;

    WeakHeapRef(HeapView<T> source) noexcept : block_(source.block) {
        if (block_) {
            ++block_->weak;
        }
    }

    WeakHeapRef(const WeakHeapRef& other) noexcept : WeakHeapRef(HeapView<T>{other.block_}) {}

    WeakHeapRef(WeakHeapRef&& other) noexcept : block_(std::exchange(other.block_, nullptr)) {}

    WeakHeapRef& operator=(WeakHeapRef other) noexcept {
        std::swap(block_, other.block_);
        return *this;
    }

    ~WeakHeapRef() {
        HeapStorage<T>::releaseWeak(block_);
    }

    HeapRef<T> lock() const noexcept {
        return block_ && block_->strong ? HeapRef<T>(HeapView<T>{block_}) : HeapRef<T>{};
    }
};

} // namespace x3fl::story
