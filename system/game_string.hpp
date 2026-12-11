#pragma once

#include "native_memory.hpp"

#include <cstring>
#include <string_view>
#include <utility>

namespace x3fl::system {

// X_CopyString / X_FreeString. Linux 0x080cc440, 0x080cc570 | Windows 0x0050bbf0, 0x0050bd00
template <unsigned Class> class GameString {
public:
    GameString() = default;

    explicit GameString(std::string_view name, bool allocateEmpty = false) {
        if (auto nul = name.find('\0'); nul != name.npos) {
            name = name.substr(0, nul);
        }
        if (name.empty() && !allocateEmpty) {
            return;
        }
        text_ = static_cast<char*>(allocateMemory(name.size() + 1, memoryClass(Class)));
        if (text_ && !name.empty()) {
            std::memcpy(text_, name.data(), name.size());
        }
    }

    GameString(const GameString& other) : GameString(other.view(), other.text_ != nullptr) {}

    GameString(GameString&& other) noexcept : text_(std::exchange(other.text_, nullptr)) {}

    GameString& operator=(GameString other) noexcept {
        std::swap(text_, other.text_);
        return *this;
    }

    ~GameString() {
        if (text_) {
            freeMemory(text_, std::strlen(text_) + 1, memoryClass(Class));
        }
    }

    bool hasValue() const {
        return text_ != nullptr;
    }

    bool empty() const {
        return !text_ || !*text_;
    }

    std::string_view view() const {
        return text_ ? std::string_view(text_) : std::string_view{};
    }

    // Some original setters directly replace a pointer without calling X_FreeString.
    void overwrite(std::string_view name, bool allocateEmpty = false) {
        GameString replacement(name, allocateEmpty);
        if (text_) {
            freeMemory(text_, 0, kExternalMemory);
        }
        text_ = std::exchange(replacement.text_, nullptr);
    }

private:
    char* text_{};
};
} // namespace x3fl::system
