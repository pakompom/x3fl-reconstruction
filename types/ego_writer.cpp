#include "ego_writer.hpp"

#include <array>
#include <charconv>
#include <cmath>

namespace x3fl::types {

// EGOFile_InitFromPath, write branch. Linux 0x080dcb90 | Windows 0x005071f0
EgoWriter::EgoWriter(std::ostream& destination, bool binary, bool compact)
    : out_([&destination](std::span<const std::uint8_t> bytes) {
          destination.write(reinterpret_cast<const char*>(bytes.data()),
                            static_cast<std::streamsize>(bytes.size()));
          return bool(destination);
      }),
      binary_(binary), compact_(compact) {}

// EGOFile_WriteTextToken / EGOFile_WriteText. Linux 0x080dcfc0, 0x080ddca0 | Windows 0x005075c0, 0x00507e20
void EgoWriter::token(std::string_view value) {
    out_.cookie(value);
    out_.cookie(compact_ ? ";" : "; ");
}

void EgoWriter::text(std::string_view value) {
    if (!binary_) {
        out_.cookie(value);
    }
}

// Binary branch of EGOFile_WriteToken. Linux 0x080dd530 | Windows 0x00507aa0
void EgoWriter::binaryMarker(std::string_view marker) {
    if (binary_ && marker.size() == 4) {
        out_.cookie(marker);
    }
}

// EGOFile_WriteString. Linux 0x080ddbc0 | Windows 0x00507dd0
void EgoWriter::string(std::string_view value) {
    if (binary_) {
        out_.cookie(value);
        out_.u8(0);
    } else {
        token(value);
    }
}

// EGOFile_WriteLong / EGOFile_WriteShort. Linux 0x080dfca0, 0x080dfbc0 | Windows 0x00508be0, 0x00508b10
void EgoWriter::integer(std::int32_t value) {
    if (binary_) {
        out_.u32(static_cast<std::uint32_t>(value));
    } else {
        token(std::to_string(value));
    }
}

void EgoWriter::shortInteger(std::int16_t value) {
    if (binary_) {
        out_.u16(static_cast<std::uint16_t>(value));
    } else {
        integer(value);
    }
}

// EGOFile_WriteFloat/FormattedFloat, WriteFixed/FormattedFixed. Linux 0x080e17e0..0x080e1d00
// Windows 0x00509180 (fixed), float output in EGOFile_FormatFloatText 0x0050a250
void EgoWriter::floating(float value, unsigned precision) {
    if (binary_) {
        float scaled = value * 65536.0f;
        auto fixedValue =
            scaled >= -2147483648.f && scaled < 2147483648.f ? static_cast<std::int32_t>(scaled) : INT32_MIN;
        out_.u32(static_cast<std::uint32_t>(fixedValue));
    } else {
        std::array<char, 150> buffer;
        auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value,
                                    std::chars_format::fixed, precision <= 99 ? precision : 6);
        token({buffer.data(), static_cast<std::size_t>(result.ptr - buffer.data())});
    }
}

void EgoWriter::fixed(std::int32_t value, unsigned precision) {
    if (binary_) {
        out_.u32(static_cast<std::uint32_t>(value));
    } else {
        floating(static_cast<float>(value) / 65536.0f, precision);
    }
}

// EGOFile_WriteNamedInteger. Linux 0x080dfe60 | Windows 0x005089d0
void EgoWriter::namedInteger(std::int32_t value, Names names) {
    if (!binary_) {
        for (auto& entry : names) {
            if (entry.value == value) {
                token(entry.name);
                return;
            }
        }
    }
    integer(value);
}

// EGOFile_WriteByteFlags/ShortFlags/DwordFlags. Linux 0x080e1130, 0x080dfff0, 0x080e0b80
// Windows short fallback 0x00508dc0, dword flags 0x00508ef0
void EgoWriter::flags(std::uint32_t value, unsigned width, Names names) {
    if (binary_) {
        switch (width) {
        case 1:
            out_.u8(static_cast<std::uint8_t>(value));
            break;
        case 2:
            out_.u16(static_cast<std::uint16_t>(value));
            break;
        default:
            out_.u32(value);
            break;
        }
        return;
    }
    auto remaining = value;
    std::string named;
    for (auto& entry : names) {
        auto bits = static_cast<std::uint32_t>(entry.value);
        const auto mask = width == 2 ? std::uint32_t(static_cast<std::int16_t>(remaining)) : remaining;
        if (bits ? (bits & mask) != bits : value != 0) {
            continue;
        }
        if (!named.empty()) {
            named += '|';
        }
        named += entry.name;
        remaining &= ~bits;
        if (!remaining) {
            token(named);
            return;
        }
    }
    // ORIGINAL_BEHAVIOR: An unrecognized bit discards all names already matched. The entire value is printed in hex.
    // ORIGINAL_BEHAVIOR: EGOFile_FormatShortText sign-extends before applying "%04X".
    if (width == 2 && (value & 0x8000)) {
        value |= 0xffff0000u;
        width = 4;
    }
    constexpr char kDigits[] = "0123456789ABCDEF";
    std::array<char, 10> buffer{'0', 'x'};
    for (unsigned i = 0; i < 2 * width; ++i) {
        buffer[1 + 2 * width - i] = kDigits[(value >> (4 * i)) & 15];
    }
    token({buffer.data(), 2 + 2 * width});
}

void EgoWriter::byteFlags(std::uint8_t value, Names names) {
    flags(value, 1, names);
}

void EgoWriter::shortFlags(std::uint16_t value, Names names) {
    flags(value, 2, names);
}

void EgoWriter::dwordFlags(std::uint32_t value, Names names) {
    flags(value, 4, names);
}

} // namespace x3fl::types
