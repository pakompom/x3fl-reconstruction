#include "stream.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

namespace x3fl::save {

Reader::Reader(Source source) : source_(std::move(source)) {}

std::span<const std::uint8_t> Reader::bytes(std::size_t size) {
    if (!good_ || size == 0) {
        return {};
    }
    if (!source_) {
        auto part = input_.first(std::min(input_.size(), size));
        input_ = input_.subspan(part.size());
        good_ = part.size() == size;
        position_ += part.size();
        return part;
    }

    // Grow against bytes actually available, including for very large lengths
    // read from damaged compressed files.
    scratch_.clear();
    while (scratch_.size() < size) {
        auto used = scratch_.size();
        auto count = std::min<std::size_t>(32768, size - used);
        scratch_.resize(used + count);
        auto got = source_(std::span(scratch_).subspan(used, count));
        if (got > count) {
            got = 0;
        }
        scratch_.resize(used + got);
        position_ += got;
        if (!got) {
            good_ = false;
            break;
        }
    }
    return scratch_;
}

bool Reader::cookie(std::string_view expected) {
    auto value = bytes(expected.size());
    return good_ && value.size() == expected.size() &&
           (value.empty() || std::memcmp(expected.data(), value.data(), value.size()) == 0);
}

bool Reader::text(std::string& value, std::uint32_t maximum, bool keepPartial) {
    auto length = u32();
    if (length > maximum) {
        return false;
    }
    auto data = bytes(length);
    if (!good() && !keepPartial) {
        return false;
    }
    if (data.empty()) {
        value.clear();
    } else {
        auto end = std::find(data.begin(), data.end(), 0);
        value.assign(reinterpret_cast<const char*>(data.data()),
                     static_cast<std::size_t>(end - data.begin()));
    }
    return good();
}

std::uint8_t Reader::u8() {
    auto part = bytes(1);
    return part.empty() ? 0 : part.front();
}

// Linux 0x080dc850 | Windows inlined in GS_LoadGame 0x00418510
std::uint16_t Reader::u16() {
    auto part = bytes(2);
    std::uint16_t value = 0;
    if (!part.empty()) {
        value = static_cast<std::uint16_t>(part[0]) << 8;
    }
    if (part.size() == 2) {
        value |= part[1];
    }
    return value;
}

// Linux 0x080dc810 | Windows 0x00506f30
std::uint32_t Reader::u32() {
    auto part = bytes(4);
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < part.size(); ++i) {
        value |= static_cast<std::uint32_t>(part[i]) << (24 - 8 * i);
    }
    return value;
}

Writer::Writer(Sink sink) : sink_(std::move(sink)) {}

Writer::Writer(std::vector<std::uint8_t>& target)
    : Writer([&target](std::span<const std::uint8_t> data) {
          target.insert(target.end(), data.begin(), data.end());
          return true;
      }) {}

void Writer::bytes(std::span<const std::uint8_t> data) {
    if (good_ && !data.empty()) {
        good_ = sink_(data);
    }
}

std::uint32_t Writer::checkedSize(std::size_t size, std::uint32_t maximum) {
    if (size > maximum) {
        good_ = false;
        return 0;
    }
    return static_cast<std::uint32_t>(size);
}

void Writer::cookie(std::string_view value) {
    bytes({reinterpret_cast<const std::uint8_t*>(value.data()), value.size()});
}

bool Writer::text(std::string_view value, std::uint32_t maximum) {
    value = value.substr(0, value.find('\0'));
    u32(checkedSize(value.size(), maximum));
    cookie(value);
    return good();
}

void Writer::u8(std::uint8_t value) {
    bytes({&value, 1});
}

// Linux 0x080dc8e0 | Windows inlined in GS_SaveGame 0x004182f0
void Writer::u16(std::uint16_t value) {
    bytes(std::array{static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)});
}

// Linux 0x080dc890 | Windows 0x00506f70
void Writer::u32(std::uint32_t value) {
    bytes(std::array{static_cast<std::uint8_t>(value >> 24), static_cast<std::uint8_t>(value >> 16),
                     static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)});
}

} // namespace x3fl::save
