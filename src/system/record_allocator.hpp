#pragma once

#include "native_memory.hpp"

#include <memory>
#include <utility>

namespace x3fl::system {

// The host object may contain 64-bit pointers or C++ containers. The game's counters
// use the size of the corresponding 32-bit allocation.
template <class T, unsigned Class, std::uint32_t RecordSize> struct RecordAllocator {
    using value_type = T;

    template <class U> struct rebind {
        using other = RecordAllocator<U, Class, RecordSize>;
    };

    RecordAllocator() = default;

    template <class U> RecordAllocator(const RecordAllocator<U, Class, RecordSize>&) noexcept {}

    T* allocate(std::size_t count) {
        static_assert(alignof(T) <= alignof(std::max_align_t));
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
            throw std::bad_array_new_length();
        }
        if constexpr (sizeof(T) == RecordSize) {
            return NativeAllocator<T, Class>{}.allocate(count);
        }
        auto* storage = allocateMemory(count * sizeof(T), kExternalMemory);
        if (!storage) {
            throw std::bad_alloc();
        }
        accountRepresentedAllocation(Class, static_cast<std::uint32_t>(count * RecordSize));
        return static_cast<T*>(storage);
    }

    void deallocate(T* storage, std::size_t count) noexcept {
        if constexpr (sizeof(T) == RecordSize) {
            NativeAllocator<T, Class>{}.deallocate(storage, count);
        } else {
            freeMemory(storage, 0, kExternalMemory);
            accountRepresentedRelease(Class, static_cast<std::uint32_t>(count * RecordSize));
        }
    }

    template <class U> bool operator==(const RecordAllocator<U, Class, RecordSize>&) const noexcept {
        return true;
    }
};

// An original block whose fields live together with another record in the C++ owner.
template <unsigned Class, std::uint32_t Bytes> class RecordCharge {
public:
    explicit RecordCharge(bool active = false) : active_(active) {
        if (active_) {
            accountRepresentedAllocation(Class, Bytes);
        }
    }

    RecordCharge(const RecordCharge& other) : RecordCharge(other.active_) {}

    RecordCharge(RecordCharge&& other) noexcept : active_(std::exchange(other.active_, false)) {}

    RecordCharge& operator=(RecordCharge other) noexcept {
        std::swap(active_, other.active_);
        return *this;
    }

    ~RecordCharge() {
        if (active_) {
            accountRepresentedRelease(Class, Bytes);
        }
    }

private:
    bool active_;
};

template <class T, unsigned Class, std::uint32_t Bytes> struct RecordDeleter {
    void operator()(T* p) const noexcept {
        std::destroy_at(p);
        RecordAllocator<T, Class, Bytes>{}.deallocate(p, 1);
    }
};
template <class T, unsigned Class, std::uint32_t Bytes>
using RecordPtr = std::unique_ptr<T, RecordDeleter<T, Class, Bytes>>;

template <class T, unsigned Class, std::uint32_t Bytes, class... Args>
RecordPtr<T, Class, Bytes> makeRecord(Args&&... args) {
    auto allocator = RecordAllocator<T, Class, Bytes>{};
    T* storage = allocator.allocate(1);
    try {
        std::construct_at(storage, std::forward<Args>(args)...);
    } catch (...) {
        allocator.deallocate(storage, 1);
        throw;
    }
    return RecordPtr<T, Class, Bytes>(storage);
}

} // namespace x3fl::system
