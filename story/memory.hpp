#pragma once

#include "../system/native_memory.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace x3fl::story {

// SV cells in both shipped runtimes contain a one-byte tag and a four-byte payload.
inline constexpr std::uint32_t kValueCellBytes = 5;
inline constexpr unsigned kInstanceHeaderBytes = 16;

// StoryAllocationCategory, shared by both 32-bit executables.
enum class AllocationClass : unsigned {
    Patch = 2,
    Table = 4,
    TableBuckets = 5,
    TableEntries = 6,
    Array = 7,
    ArrayCells = 8,
    ClassData = 11,
    ProgramData = 12,
    TemporaryText = 13,
    ObjectData = 14,
    Task = 15,
    TaskStack = 16,
    String = 17,
    TextPage = 18
};

struct AllocationStatistics {
    std::int32_t currentBytes{};
    std::int32_t peakBytes{};
    std::int32_t currentCount{};
    std::int32_t peakCount{};
};

class StoryMemory {
public:
    explicit StoryMemory(bool systemAccounting = false) : systemAccounting_(systemAccounting) {}

    const AllocationStatistics& statistics(unsigned category) const {
        return classes_.at(category);
    }

    // SB_AllocTrackedMemory. Linux 0x0809de00 | Windows 0x004b8f50
    void allocate(AllocationClass category, std::size_t bytes, std::uint32_t blocks = 1) {
        requestedBytes_ += std::uint32_t(bytes);
        allocations_ += blocks;
        if (systemAccounting_) {
            system::accountRepresentedAllocation(1, std::uint32_t(bytes), blocks);
        }
        auto& totals = classes_[unsigned(category)];
        totals.currentBytes = add(totals.currentBytes, bytes);
        totals.currentCount = add(totals.currentCount, blocks);
        totals.peakBytes = std::max(totals.peakBytes, totals.currentBytes);
        totals.peakCount = std::max(totals.peakCount, totals.currentCount);
    }

    // SB_FreeTrackedMemory. Linux 0x0809de70 | Windows 0x004b8fb0
    void release(AllocationClass category, std::size_t bytes, std::uint32_t blocks = 1) {
        if (systemAccounting_) {
            system::accountRepresentedRelease(1, std::uint32_t(bytes));
        }
        auto& totals = classes_[unsigned(category)];
        totals.currentBytes = add(totals.currentBytes, 0u - std::uint32_t(bytes));
        totals.currentCount = add(totals.currentCount, 0u - blocks);
    }

    // Replay the loader's allocations relative to the session's existing classes and peaks.
    void addProgram(const StoryMemory& program) {
        if (systemAccounting_) {
            program.publish(0, 0, 0);
        }
        requestedBytes_ += program.requestedBytes_;
        allocations_ += program.allocations_;
        for (std::size_t i = 0; i < classes_.size(); ++i) {
            auto& totals = classes_[i];
            const auto& programTotals = program.classes_[i];
            totals.peakBytes = std::max(totals.peakBytes, add(totals.currentBytes, programTotals.peakBytes));
            totals.peakCount = std::max(totals.peakCount, add(totals.currentCount, programTotals.peakCount));
            totals.currentBytes = add(totals.currentBytes, programTotals.currentBytes);
            totals.currentCount = add(totals.currentCount, programTotals.currentCount);
        }
    }

    void releaseProgram(const StoryMemory& program, bool transferred = false) {
        if (systemAccounting_ && !transferred) {
            system::accountRepresentedRelease(1, program.liveBytes());
        }
        for (unsigned i = 0; i < classes_.size(); ++i) {
            const auto& programTotals = program.classes_[i];
            classes_[i].currentBytes =
                add(classes_[i].currentBytes, 0u - std::uint32_t(programTotals.currentBytes));
            classes_[i].currentCount =
                add(classes_[i].currentCount, 0u - std::uint32_t(programTotals.currentCount));
        }
    }

    // Transactional restore builds new values in private. The loaded program is shared
    // by both sides and already belongs to class 1 in the system allocator.
    void commitRestore(const StoryMemory& old, const StoryMemory& program) {
        if (old.systemAccounting_) {
            publish(program.requestedBytes_, program.allocations_, program.liveBytes());
        }
        systemAccounting_ = old.systemAccounting_;
        for (std::size_t i = 0; i < classes_.size(); ++i) {
            classes_[i].peakBytes = std::max(classes_[i].peakBytes, old.classes_[i].peakBytes);
            classes_[i].peakCount = std::max(classes_[i].peakCount, old.classes_[i].peakCount);
        }
    }

private:
    static std::int32_t add(std::int32_t a, std::size_t b) {
        return std::bit_cast<std::int32_t>(std::uint32_t(a) + std::uint32_t(b));
    }

    std::uint32_t liveBytes() const {
        std::uint32_t total = 0;
        for (const auto& row : classes_) {
            total += std::uint32_t(row.currentBytes);
        }
        return total;
    }

    void publish(std::uint32_t excludedBytes, std::uint32_t excludedBlocks,
                 std::uint32_t excludedLive) const {
        const auto obtained = requestedBytes_ - excludedBytes;
        system::accountRepresentedAllocation(1, obtained, allocations_ - excludedBlocks);
        system::accountRepresentedRelease(1, obtained - (liveBytes() - excludedLive));
    }

    bool systemAccounting_;
    std::uint32_t requestedBytes_{};
    std::uint32_t allocations_{};
    std::array<AllocationStatistics, 20> classes_{};
};

// A native buffer can be larger or smaller than its C++ backing store on a 64-bit host.
class AllocationStorage {
public:
    explicit AllocationStorage(AllocationClass kind) : kind_(kind) {}

    AllocationStorage(const AllocationStorage&) = delete;
    AllocationStorage& operator=(const AllocationStorage&) = delete;

    AllocationStorage(AllocationStorage&& rhs) noexcept
        : owner_(std::move(rhs.owner_)), kind_(rhs.kind_), bytes_(std::exchange(rhs.bytes_, 0)),
          count_(std::exchange(rhs.count_, 0)) {}

    AllocationStorage& operator=(AllocationStorage&& rhs) noexcept {
        if (this != &rhs) {
            clear();
            owner_ = std::move(rhs.owner_);
            kind_ = rhs.kind_;
            bytes_ = std::exchange(rhs.bytes_, 0);
            count_ = std::exchange(rhs.count_, 0);
        }
        return *this;
    }

    ~AllocationStorage() {
        clear();
    }

    void bind(const std::shared_ptr<StoryMemory>& owner) {
        if (owner_ == owner) {
            return;
        }
        if (owner_ && count_) {
            owner_->release(kind_, bytes_, count_);
        }
        owner_ = owner;
        if (owner_ && count_) {
            owner_->allocate(kind_, bytes_, count_);
        }
    }

    bool allocated() const {
        return count_ != 0;
    }

    void add(std::size_t bytes, std::uint32_t blocks = 1) {
        if (owner_) {
            owner_->allocate(kind_, bytes, blocks);
        }
        bytes_ += std::uint32_t(bytes);
        count_ += blocks;
    }

    void remove(std::size_t bytes, std::uint32_t blocks = 1) {
        if (owner_) {
            owner_->release(kind_, bytes, blocks);
        }
        bytes_ -= std::uint32_t(bytes);
        count_ -= blocks;
    }

    void clear() {
        if (count_) {
            remove(bytes_, count_);
        }
    }

    // Allocate the replacement before releasing its predecessor, as the SV helpers do.
    void replace(std::size_t bytes) {
        const auto oldBytes = bytes_;
        const auto oldCount = count_;
        add(bytes);
        if (oldCount) {
            remove(oldBytes, oldCount);
        }
    }

    // C++ result builders may fill an originally pre-sized array one word at a time.
    void build(std::size_t bytes) {
        if (!count_) {
            add(bytes);
        } else if (bytes > bytes_) {
            add(bytes - bytes_, 0);
        }
    }

private:
    std::shared_ptr<StoryMemory> owner_;
    AllocationClass kind_;
    std::uint32_t bytes_{};
    std::uint32_t count_{};
};

} // namespace x3fl::story
