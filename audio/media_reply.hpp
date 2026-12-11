#pragma once

#include <cstdint>
#include <functional>

namespace x3fl::audio {

struct ReplyAddress {
    std::int32_t engine{};
    std::int32_t call{};

    explicit operator bool() const {
        return engine != 0 && call != 0;
    }
};

using IntegerReply = std::function<void(ReplyAddress, std::int32_t)>;

} // namespace x3fl::audio
