#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace x3fl::types {

struct NameValue {
    std::string_view name;
    std::int32_t value;
};

using Names = std::span<const NameValue>;

std::span<const std::uint8_t> terminateUnpackedText(std::span<std::uint8_t> bytes);

// Borrows the supplied bytes. Text may end in a NUL or at the span boundary.
class EgoReader {
public:
    EgoReader(std::span<const std::uint8_t> bytes, bool binary = false);

    bool failed() const {
        return error_;
    }

    void setError() {
        error_ = true;
    }

    bool binary() const {
        return binary_;
    }

    std::size_t position() const {
        return cursor_;
    }

    void skipWhitespaceAndComments();
    bool consumeTextMarker(std::string_view marker);
    int character(std::string_view allowed = {});
    std::string string();
    std::int32_t integer();
    std::int16_t shortInteger();
    std::int32_t fixed();
    float floating();
    std::int32_t namedInteger(Names names, std::string* unrecognized = nullptr);
    std::int32_t flags(Names names);
    std::uint8_t byteFlags(Names names = {});
    std::int16_t shortFlags(Names names = {});
    std::uint32_t dwordFlags();

private:
    std::uint8_t peek(std::size_t ahead = 0) const;
    std::uint32_t unsignedBigEndian(unsigned width);
    std::string token(bool discardSpaces);
    std::int32_t textInteger(unsigned radix = 0);
    double textReal();
    std::span<const std::uint8_t> bytes_;
    std::size_t cursor_{};
    bool binary_;
    bool error_{};
};

} // namespace x3fl::types
