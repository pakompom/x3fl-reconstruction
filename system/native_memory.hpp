#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <new>
#include <string>
#include <vector>

namespace x3fl::system {

constexpr std::uint32_t memoryClass(unsigned index) {
    return (index & 127u) << 24;
}

constexpr std::uint32_t kVirtualMemory = 1;
constexpr std::uint32_t kReserveMemory = 2;
constexpr std::uint32_t kExternalMemory = 4;

class GameClock;
std::int16_t measureMemoryFillSpeed(GameClock& clock);
bool hasStartupMemory(int language);

struct MemoryUsage {
    std::uint32_t allocated{};
    std::uint32_t calls{};
    std::uint32_t cumulative{};
    std::array<std::uint32_t, 128> classes{};
};

void setMemoryPressureHandler(std::function<void()> handler);
void relieveMemoryPressure();
void* allocateMemory(std::size_t size, std::uint32_t flags);
void* reallocateMemory(void* pointer, std::size_t size, std::size_t oldSize, std::uint32_t flags);
void freeMemory(void* pointer, std::size_t size, std::uint32_t flags);
// Some game records expand into several C++ objects. Account for their original 32-bit
// allocation once when the owner creates/releases the representation.
void accountRepresentedAllocation(unsigned cls, std::uint32_t bytes, std::uint32_t blocks = 1);
void accountRepresentedRelease(unsigned cls, std::uint32_t bytes);
void accountRepresentedReallocation(unsigned cls, std::uint32_t bytes, std::uint32_t oldBytes);
MemoryUsage memoryUsage();
std::string formatMemoryUsage(std::string previous = {});

template <class T, unsigned Class> struct NativeAllocator {
    using value_type = T;

    template <class U> struct rebind {
        using other = NativeAllocator<U, Class>;
    };

    NativeAllocator() = default;

    template <class U> NativeAllocator(const NativeAllocator<U, Class>&) noexcept {}

    T* allocate(std::size_t count) {
        static_assert(alignof(T) <= alignof(std::max_align_t));
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
            throw std::bad_array_new_length();
        }
        auto* memory = allocateMemory(count * sizeof(T), memoryClass(Class));
        if (!memory) {
            throw std::bad_alloc();
        }
        return static_cast<T*>(memory);
    }

    void deallocate(T* pointer, std::size_t count) noexcept {
        freeMemory(pointer, count * sizeof(T), memoryClass(Class));
    }

    template <class U> bool operator==(const NativeAllocator<U, Class>&) const noexcept {
        return true;
    }
};

template <class T, unsigned Class> using NativeVector = std::vector<T, NativeAllocator<T, Class>>;

} // namespace x3fl::system
