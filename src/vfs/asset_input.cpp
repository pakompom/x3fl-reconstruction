#include "asset_store.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <zlib.h>
#ifdef X3FL_HAVE_LIBDEFLATE
#include <libdeflate.h>
#endif

namespace x3fl::vfs {

// ORIGINAL_DEVIATION: Allow DAT members past 2 GiB and reject failed seeks on open.
// Both retail ports use signed 32-bit fseek and report open success even if it fails.
bool seekPhysical(std::FILE* file, std::int64_t offset, int from) {
#ifdef _WIN32
    return _fseeki64(file, offset, from) == 0;
#else
    return fseeko(file, offset, from) == 0;
#endif
}

namespace {
// Linux 0x080d8270 | Windows 0x00504d70
void xorBytes(std::span<std::uint8_t> bytes, std::uint8_t key) {
    for (auto& byte : bytes) {
        byte ^= key;
    }
}

// Linux 0x080dc950 | Windows 0x00506fc0
std::uint32_t updateChecksum(std::uint32_t seed, std::span<const std::uint8_t> bytes) {
    for (auto byte : bytes) {
        seed = seed * 31u + byte;
    }
    return seed;
}

} // namespace

AssetInput::AssetInput(std::FILE* file, const AssetLocation& location)
    : file_(file), start_(location.offset), length_(location.memberLength) {}

// Linux 0x080dbef0, 0x080db680 | Windows 0x00506940, 0x00506380 (open selected source)
std::optional<AssetInput> AssetInput::open(const AssetLocation& location) {
#ifdef _WIN32
    std::FILE* file = _wfopen(location.physicalFile.c_str(), L"rb");
#else
    std::FILE* file = std::fopen(location.physicalFile.c_str(), "rb");
#endif
    if (!file) {
        return std::nullopt;
    }
    AssetInput stream(file, location);
    if (stream.length_ && !stream.seek(0, SeekFrom::Begin)) {
        return std::nullopt;
    }
    return stream;
}

// Linux 0x080dc370 | Windows 0x00506c80 (ordinary and catalogue stream branches)
std::size_t AssetInput::readItems(std::span<std::uint8_t> dst, std::size_t itemSize, std::size_t itemCount) {
    if (!itemSize || !itemCount || itemCount > dst.size() / itemSize) {
        return 0;
    }
    if (length_) {
        const auto remaining = std::max<std::int64_t>(0, *length_ - memberPosition_);
        const auto bytes = std::min(itemSize * itemCount, static_cast<std::size_t>(remaining));
        const auto got = std::fread(dst.data(), 1, bytes, file_.get());
        // ORIGINAL_BUG: A short physical read still XORs the old contents of the unread tail.
        xorBytes(dst.first(bytes), 0x33);
        // ORIGINAL_BUG: The DAT cursor advances by the bounded request size even
        // if the physical file ends early. It returns bytes and omits the checksum.
        memberPosition_ += bytes;
        return got;
    }
    const auto got = std::fread(dst.data(), itemSize, itemCount, file_.get());
    if (checksum_) {
        checksum_ = updateChecksum(*checksum_, dst.first(itemSize * got));
    }
    return got;
}

std::size_t AssetInput::read(std::span<std::uint8_t> destination) {
    return readItems(destination, 1, destination.size());
}

// Linux 0x080dc2a0 | Windows 0x00506c30
int AssetInput::getChar() {
    if (!length_) {
        return std::getc(file_.get());
    }
    // ORIGINAL_BUG: EOF probes advance the DAT cursor; a physical EOF before the
    // logical member ends is narrowed to 0xff before applying the DAT mask.
    if (++memberPosition_ > *length_) {
        return EOF;
    }
    return static_cast<std::uint8_t>(std::getc(file_.get())) ^ 0x33;
}

// Linux 0x080dc5f0 | Windows inlined at 0x005065d2 (XF_UnpackStream)
std::int64_t AssetInput::tell() const {
    if (length_) {
        return memberPosition_;
    }
#ifdef _WIN32
    return _ftelli64(file_.get());
#else
    return ftello(file_.get());
#endif
}

// Linux 0x080dc640 | Windows 0x00506e20
bool AssetInput::seek(std::int32_t offset, SeekFrom origin) {
    if (length_) {
        std::int64_t base = 0;
        if (origin == SeekFrom::Current) {
            base = memberPosition_;
        } else if (origin == SeekFrom::End) {
            base = *length_;
        }
        memberPosition_ = std::clamp<std::int64_t>(base + offset, 0, *length_);
        return seekPhysical(file_.get(), start_ + memberPosition_, SEEK_SET);
    }
    int whence = SEEK_SET;
    if (origin == SeekFrom::Current) {
        whence = SEEK_CUR;
    } else if (origin == SeekFrom::End) {
        whence = SEEK_END;
    }
    return seekPhysical(file_.get(), offset, whence);
}

// Linux 0x080dc930 | Windows standalone counterpart unidentified
void AssetInput::enableChecksum(std::uint32_t seed) {
    checksum_ = seed;
}

// Linux 0x080dc940 | Windows standalone counterpart unidentified
std::uint32_t AssetInput::checksum() const {
    return checksum_.value_or(0);
}

// Linux 0x080db8d0 | Windows 0x005064c0
std::optional<FileContents> AssetInput::unpack(PackedInput mode) try {
    std::array<std::uint8_t, 3> signature{};
    // ORIGINAL_BEHAVIOR: Even an uncompressed file must supply all three probe bytes.
    if (read(signature) != signature.size()) {
        return std::nullopt;
    }

    std::uint8_t key = 0;
    bool wrapped = false;
    if (signature[0] != 0x1f || signature[1] != 0x8b) {
        key = signature[0] ^ 0xc8;
        wrapped = (signature[1] ^ key) == 0x1f && (signature[2] ^ key) == 0x8b;
        if (!wrapped) {
            if (mode == PackedInput::RequireGzip) {
                return std::nullopt;
            }
            if (!seek(0, SeekFrom::End)) {
                return std::nullopt;
            }
            const auto length = tell();
            if (length < 0 || length > INT32_MAX || !seek(0, SeekFrom::Begin)) {
                return std::nullopt;
            }
            FileContents plain(static_cast<std::size_t>(length));
            if (read(plain) != plain.size()) {
                return std::nullopt;
            }
            return plain;
        }
    }

    std::array<std::uint8_t, 8> trailer{};
    if (!seek(-8, SeekFrom::End) || read(trailer) != trailer.size()) {
        return std::nullopt;
    }
    xorBytes(trailer, key);
    const auto size = static_cast<std::uint32_t>(trailer[4]) | (static_cast<std::uint32_t>(trailer[5]) << 8) |
                      (static_cast<std::uint32_t>(trailer[6]) << 16) |
                      (static_cast<std::uint32_t>(trailer[7]) << 24);

    if (!seek(wrapped ? 3 : 2, SeekFrom::Begin)) {
        return std::nullopt;
    }
    const auto headerByte = [&]() {
        const int value = getChar();
        return value == EOF ? EOF : value ^ key;
    };
    const int method = headerByte();
    const int flags = headerByte();
    if (method != Z_DEFLATED || flags < 0 || (flags & 0xe0)) {
        return std::nullopt;
    }
    const auto skip = [&](int count) {
        for (int n = 0; n < count; ++n) {
            if (getChar() == EOF) {
                return false;
            }
        }
        return true;
    };
    if (!skip(6)) {
        return std::nullopt; // MTIME, XFL, OS.
    }
    if (flags & 4) {
        const int low = headerByte();
        const int high = headerByte();
        if (low < 0 || high < 0 || !skip(low + (high << 8))) {
            return std::nullopt;
        }
    }
    for (const int flag : {8, 16}) {
        if (flags & flag) {
            int byte;
            do {
                byte = headerByte();
            } while (byte > 0);
            // ORIGINAL_DEVIATION: Retail keeps reading at EOF if the filename or comment
            // lacks a terminator. Reject the incomplete header.
            if (byte == EOF) {
                return std::nullopt;
            }
        }
    }
    // ORIGINAL_BUG: FHCRC and the trailer CRC are ignored. A short or invalid DEFLATE
    // stream still yields ISIZE bytes, padded by the game's zero-initialized allocation.
    if ((flags & 2) && !skip(2)) {
        return std::nullopt;
    }
    FileContents output;
    if (size > output.max_size()) {
        return std::nullopt;
    }
    output.resize(size);
#ifdef X3FL_HAVE_LIBDEFLATE
    // DAT members have a known extent. Decode in one pass with bounded scratch space,
    // keeping the streaming path for large members and damaged or short streams.
    if (length_ && size && memberPosition_ < *length_) {
        const auto start = memberPosition_;
        const auto remaining = *length_ - start;
        if (remaining >= 4096 && remaining <= 32 * 1024 * 1024) {
            std::unique_ptr<libdeflate_decompressor, decltype(&libdeflate_free_decompressor)> decoder(
                libdeflate_alloc_decompressor(), libdeflate_free_decompressor);
            std::unique_ptr<std::uint8_t[]> input(new (std::nothrow) std::uint8_t[remaining]);
            if (decoder && input) {
                std::span block(input.get(), static_cast<std::size_t>(remaining));
                if (read(block) == block.size()) {
                    if (wrapped) {
                        xorBytes(block, key);
                    }
                    if (libdeflate_deflate_decompress(decoder.get(), block.data(), block.size(),
                                                      output.data(), size, nullptr) == LIBDEFLATE_SUCCESS) {
                        return output;
                    }
                    std::fill(output.begin(), output.end(), 0);
                }
                memberPosition_ = start;
                if (!seek(0, SeekFrom::Current)) {
                    return std::nullopt;
                }
            }
        }
    }
#endif
    z_stream decoder{};
    if (inflateInit2(&decoder, -MAX_WBITS) != Z_OK) {
        return std::nullopt;
    }
    std::array<std::uint8_t, 1024> block{};
    std::uint8_t dummy = 0;
    auto* base = output.empty() ? &dummy : output.data();
    std::size_t produced = 0;
    while (const auto count = read(block)) {
        if (wrapped) {
            xorBytes(std::span(block).first(count), key);
        }
        decoder.next_in = block.data();
        decoder.avail_in = static_cast<uInt>(count);
        decoder.next_out = base + produced;
        decoder.avail_out = static_cast<uInt>(size - produced);
        const int status = inflate(&decoder, Z_NO_FLUSH);
        produced = size - decoder.avail_out;
        if (status == Z_STREAM_END) {
            break;
        }
    }
    inflateEnd(&decoder);
    return output;
} catch (const std::bad_alloc&) {
    return std::nullopt;
}

} // namespace x3fl::vfs
