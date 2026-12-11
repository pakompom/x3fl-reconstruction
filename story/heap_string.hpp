#pragma once

#include "../system/native_memory.hpp"
#include "heap_ref.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace x3fl::story {

struct HeapEntry {
    explicit HeapEntry(std::function<void()> onRelease) : release(std::move(onRelease)) {}

    ~HeapEntry() {
        release();
    }

    HeapEntry(const HeapEntry&) = delete;
    HeapEntry& operator=(const HeapEntry&) = delete;

private:
    std::function<void()> release;
};

// StoryString in SV_SetString/SV_Release. Linux 0x080ade70, 0x080ad880 | Windows 0x004c5b50, 0x004c56a0
struct HeapString {
    explicit HeapString(std::string value = {}, std::uint32_t savedId = 0)
        : text(std::move(value)), id(savedId) {}

    HeapString(const HeapString&) = delete;

    HeapString(HeapString&& rhs) noexcept
        : text(std::move(rhs.text)), id(rhs.id), registration(std::move(rhs.registration)),
          tracked_(std::exchange(rhs.tracked_, false)) {}

    ~HeapString() {
        releaseText();
    }

    void trackText() {
        if (tracked_) {
            return;
        }
        tracked_ = true;
        system::accountRepresentedAllocation(0, std::uint32_t(text.size() + 1));
    }

    // X_CopyStringN frees the old contents before allocating the replacement.
    // Linux 0x080cc4c0 | Windows 0x0050bc70
    void replaceText(std::string value) {
        releaseText();
        text = std::move(value);
        if (tracked_) {
            system::accountRepresentedAllocation(0, std::uint32_t(text.size() + 1));
        }
    }

    std::string text;
    std::uint32_t id = 0;
    std::shared_ptr<HeapEntry> registration{};

private:
    bool tracked_ = false;

    void releaseText() const {
        if (tracked_) {
            system::accountRepresentedRelease(
                0, std::uint32_t(std::char_traits<char>::length(text.c_str()) + 1));
        }
    }
};

using HeapStringRef = HeapRef<HeapString>;

} // namespace x3fl::story
