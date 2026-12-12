#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace x3fl::save {

// A cursor over uncompressed XFile bytes. A span returned by bytes() remains
// valid until the next read. A short read sets the sticky error flag.
class Reader {
public:
    using Source = std::function<std::size_t(std::span<std::uint8_t>)>;

    explicit Reader(std::span<const std::uint8_t> data) : input_(data) {}

    explicit Reader(Source source);

    std::span<const std::uint8_t> bytes(std::size_t size);
    bool cookie(std::string_view expected);
    // A u32 byte count followed by text. Consume the full count even for an embedded NUL.
    bool text(std::string& value, std::uint32_t maximum = UINT32_MAX, bool keepPartial = false);
    std::uint8_t u8();
    std::uint16_t u16();
    std::uint32_t u32();

    bool good() const {
        return good_;
    }

    std::size_t position() const {
        return position_;
    }

private:
    Source source_;
    std::span<const std::uint8_t> input_;
    std::vector<std::uint8_t> scratch_;
    std::size_t position_ = 0;
    bool good_ = true;
};

class Writer {
public:
    using Sink = std::function<bool(std::span<const std::uint8_t>)>;
    explicit Writer(Sink sink);
    explicit Writer(std::vector<std::uint8_t>& target);
    void bytes(std::span<const std::uint8_t> data);
    void cookie(std::string_view value);
    bool text(std::string_view value, std::uint32_t maximum);
    void u8(std::uint8_t value);
    void u16(std::uint16_t value);
    void u32(std::uint32_t value);
    // A length that the retail reader cannot represent invalidates the stream.
    std::uint32_t checkedSize(std::size_t size, std::uint32_t maximum = UINT32_MAX);

    std::int32_t checkedCount(std::size_t count) {
        return static_cast<std::int32_t>(checkedSize(count, INT32_MAX));
    }

    bool good() const {
        return good_;
    }

private:
    Sink sink_;
    bool good_ = true;
};

} // namespace x3fl::save
