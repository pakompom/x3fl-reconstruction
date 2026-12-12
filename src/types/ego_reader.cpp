#include "ego_reader.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace x3fl::types {
namespace {
bool space(int c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool decimal(int c) {
    return c >= '0' && c <= '9';
}

int hexDigit(int c) {
    if (decimal(c)) {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}
}

// EGOFile_SetBinaryMode, owned input in text mode. Linux 0x080dcde0 | Windows inlined in 0x00488260
std::span<const std::uint8_t> terminateUnpackedText(std::span<std::uint8_t> bytes) {
    // ORIGINAL_BUG: The terminator replaces the last byte, even when it is part of a token.
    if (!bytes.empty()) {
        bytes.back() = 0;
    }
    return bytes;
}

// Linux 0x080dcb40 | Windows 0x005071a0 (EGOFile_InitFromBuffer)
EgoReader::EgoReader(std::span<const std::uint8_t> bytes, bool binary)
    : bytes_(bytes), binary_(binary), error_(bytes.data() == nullptr) {}

std::uint8_t EgoReader::peek(std::size_t ahead) const {
    return ahead < bytes_.size() - cursor_ ? bytes_[cursor_ + ahead] : 0;
}

std::uint32_t EgoReader::unsignedBigEndian(unsigned width) {
    if (error_ || width > bytes_.size() - cursor_) {
        error_ = true;
        return 0;
    }
    std::uint32_t value = 0;
    while (width--) {
        value = (value << 8) | bytes_[cursor_++];
    }
    return value;
}

// Linux 0x080dce00 | Windows 0x00507360
void EgoReader::skipWhitespaceAndComments() {
    for (;;) {
        if (space(peek())) {
            ++cursor_;
        }
        // ORIGINAL_BEHAVIOR: A single slash starts a comment, even in the middle of a token.
        else if (peek() == '/') {
            while (peek() && peek() != '\n') {
                ++cursor_;
            }
        } else {
            return;
        }
    }
}

// Text-marker comparison in EGOFile_FindToken. Linux 0x080dd100 | Windows 0x00507630
bool EgoReader::consumeTextMarker(std::string_view marker) {
    if (error_ || binary_ || marker.empty()) {
        return false;
    }
    skipWhitespaceAndComments();
    if (marker.size() > bytes_.size() - cursor_) {
        return false;
    }
    for (std::size_t i = 0; i < marker.size(); ++i) {
        if (peek(i) != static_cast<unsigned char>(marker[i])) {
            return false;
        }
    }
    cursor_ += marker.size();
    return true;
}

// Linux 0x080dd920 | Windows 0x00507c50
int EgoReader::character(std::string_view allowed) {
    if (error_) {
        return 0;
    }
    if (!binary_) {
        skipWhitespaceAndComments();
    }
    const auto c = peek();
    // ORIGINAL_BEHAVIOR: A mismatch still returns the character and leaves it for the next read.
    if (cursor_ < bytes_.size() && (allowed.empty() || allowed.find(char(c)) != allowed.npos)) {
        ++cursor_;
    }
    return c;
}

// Linux 0x080dce70 | Windows 0x00507400
std::string EgoReader::token(bool discardSpaces) {
    std::string result;
    while (const auto c = peek()) {
        ++cursor_;
        if (c == ';') {
            break;
        }
        if (c == '/') {
            while (peek() && peek() != '\n') {
                ++cursor_;
            }
        } else if (!space(c) || (c == ' ' && !discardSpaces)) {
            result += char(c);
        }
    }
    return result;
}

// Linux 0x080dd9b0 | Windows 0x00507ca0
std::string EgoReader::string() {
    if (error_) {
        return {};
    }
    if (!binary_) {
        skipWhitespaceAndComments();
        return token(false);
    }
    const auto begin = cursor_;
    while (peek()) {
        ++cursor_;
    }
    if (cursor_ == bytes_.size()) {
        error_ = true;
        return {};
    }
    const auto length = cursor_++ - begin;
    return {reinterpret_cast<const char*>(bytes_.data() + begin), length};
}

// Linux 0x080e2080, 0x080e2540 | Windows 0x00509280 (integer text parsers)
std::int32_t EgoReader::textInteger(unsigned radix) {
    std::uint32_t value = 0;
    bool negative = false;
    for (;;) {
        skipWhitespaceAndComments();
        const auto c = peek();
        if (!c || c == ';') {
            if (!radix) {
                break;
            }
            if (c) {
                ++cursor_;
            }
            return std::bit_cast<std::int32_t>(negative ? 0u - value : value);
        }
        if (!radix && c == '#') {
            while (peek() && peek() != ';') {
                ++cursor_;
            }
            if (peek()) {
                ++cursor_;
            }
            return 0;
        }
        if (!radix && c == '-' && !negative) {
            negative = true;
            ++cursor_;
            continue;
        }
        if (!radix && c == '%') {
            radix = 2;
            ++cursor_;
            continue;
        }
        if (!radix && c == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
            radix = 16;
            cursor_ += 2;
            continue;
        }
        if (!radix) {
            radix = 10;
        }
        const int digit = hexDigit(c);
        if (digit < 0 || static_cast<unsigned>(digit) >= radix || (negative && radix != 10)) {
            break;
        }
        value = value * radix + static_cast<unsigned>(digit);
        ++cursor_;
    }
    error_ = true;
    return 0;
}

// EGOFile_ReadDwordFlags with a null name table reads bare binary digits in text files.
// Linux 0x080df030 | Windows 0x00508570
std::uint32_t EgoReader::dwordFlags() {
    if (error_) {
        return 0;
    }
    return binary_ ? unsignedBigEndian(4) : static_cast<std::uint32_t>(textInteger(2));
}

// Linux 0x080ddcf0, 0x080ddd90 | Windows 0x00507e60, 0x005082c0
std::int32_t EgoReader::integer() {
    if (error_) {
        return 0;
    }
    return binary_ ? std::bit_cast<std::int32_t>(unsignedBigEndian(4)) : textInteger();
}

// Linux 0x080ddd40, 0x080e22e0 | Windows 0x005094d0 (text parser)
std::int16_t EgoReader::shortInteger() {
    if (error_) {
        return 0;
    }
    return std::bit_cast<std::int16_t>(
        static_cast<std::uint16_t>(binary_ ? unsignedBigEndian(2) : textInteger()));
}

// Linux 0x080e2c70, 0x080e2e80 | Windows 0x00509bd0, 0x00509dc0
double EgoReader::textReal() {
    double value = 0;
    double place = 0;
    bool negative = false;
    bool digits = false;
    for (;;) {
        skipWhitespaceAndComments();
        const auto c = peek();
        if (!c || c == ';') {
            if (!digits) {
                break;
            }
            if (c) {
                ++cursor_;
            }
            return negative ? -value : value;
        }
        if (!digits && c == '#') {
            // ORIGINAL_BEHAVIOR: A leading '#' skips the field and leaves its semicolon unread.
            while (peek() && peek() != ';') {
                ++cursor_;
            }
            return 0;
        }
        if (!digits && c == '-') {
            negative = true;
            ++cursor_;
            continue;
        }
        if (place == 0 && c == '.') {
            place = 1;
            ++cursor_;
            continue;
        }
        if (!decimal(c)) {
            break;
        }
        ++cursor_;
        digits = true;
        if (place == 0) {
            value = value * 10.0 + c - 48.0;
        } else {
            // ORIGINAL_BEHAVIOR: [port] Windows multiplies by 0.1. Linux divides by 10.0.
#ifdef _WIN32
            place *= 0.1;
#else
            place /= 10.0;
#endif
            value += (c - '0') * place;
        }
    }
    error_ = true;
    return 0;
}

// Linux 0x080dfa90 | Windows 0x00507f00
std::int32_t EgoReader::fixed() {
    if (error_ || binary_) {
        return integer();
    }
    const double whole = std::trunc(textReal() * 65536.0);
    if (!(whole >= -2147483648.0 && whole < 2147483648.0)) {
        return std::numeric_limits<std::int32_t>::min();
    }
    return static_cast<std::int32_t>(whole);
}

// Linux 0x080dfa20 | Windows 0x00509bd0 (text conversion)
float EgoReader::floating() {
    if (error_) {
        return 0;
    }
    return binary_ ? static_cast<float>(integer()) / 65536.0f : static_cast<float>(textReal());
}

// Linux 0x080ddf90, 0x080dde30 | Windows 0x00508150, 0x00507ed0
std::int32_t EgoReader::namedInteger(Names names, std::string* unrecognized) {
    if (unrecognized) {
        unrecognized->clear();
    }
    if (error_ || binary_ || names.empty()) {
        return integer();
    }
    skipWhitespaceAndComments();
    if (decimal(peek()) || peek() == '%') {
        return integer();
    }
    auto name = token(true);
    for (const auto& item : names) {
        if (item.name == name) {
            return item.value;
        }
    }
    if (unrecognized) {
        *unrecognized = std::move(name);
    } else {
        error_ = true;
    }
    return 0;
}

// Linux 0x080de630, 0x080deb30, 0x080df030 | Windows 0x00508570
std::int32_t EgoReader::flags(Names names) {
    if (error_ || binary_ || names.empty()) {
        return integer();
    }
    skipWhitespaceAndComments();
    if (decimal(peek()) || peek() == '%') {
        return integer();
    }
    const std::string fields = token(true);
    std::int32_t result = 0;
    for (std::string_view rest = fields;;) {
        const auto end = rest.find('|');
        for (auto item : names) {
            if (item.name == rest.substr(0, end)) {
                result |= item.value;
            }
        }
        // ORIGINAL_BEHAVIOR: Unrecognized flag words contribute no bits and leave the stream usable.
        if (end == rest.npos) {
            return result;
        }
        rest.remove_prefix(end + 1);
    }
}

// Linux 0x080df530 | Windows 0x005087b0
std::uint8_t EgoReader::byteFlags(Names names) {
    return static_cast<std::uint8_t>(binary_ ? unsignedBigEndian(1) : flags(names));
}

// Linux 0x080de130 | Windows 0x00508320
std::int16_t EgoReader::shortFlags(Names names) {
    return static_cast<std::int16_t>(binary_ ? shortInteger() : flags(names));
}

} // namespace x3fl::types
