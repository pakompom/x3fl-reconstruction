#include "video/bitmap.hpp"

#include <algorithm>

namespace x3fl::video {

// Linux 0x080e6270 | Windows 0x00517a20
BitmapRef X_ReadBMP(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 30 || bytes[0] != 'B' || bytes[1] != 'M' || bytes[28] != 1 || bytes[29]) {
        return {};
    }
    auto u32 = [&](int pos) {
        return std::uint32_t(bytes[pos]) | (std::uint32_t(bytes[pos + 1]) << 8) |
               (std::uint32_t(bytes[pos + 2]) << 16) | (std::uint32_t(bytes[pos + 3]) << 24);
    };
    int w = std::int32_t(u32(18));
    int h = std::int32_t(u32(22));
    auto offset = u32(10);
    if (w <= 0 || h <= 0 || w > 32767 || h > 32767 || offset > bytes.size()) {
        return {};
    }
    // ORIGINAL_BEHAVIOR: Font BMPs use width/8 bytes per row, even for widths that need a padded DIB stride.
    int pitch = w >> 3;
    if (std::uint64_t(pitch) * h > bytes.size() - offset) {
        return {};
    }
    auto bitmap = std::make_shared<Bitmap>();
    bitmap->width = w;
    bitmap->height = h;
    bitmap->depth = 1;
    bitmap->flags = 0x200020;
    bitmap->planeBytes = h * 2 * ((w + 15) / 16);
    ImageLevel level{
        w, h, Format::Planar, vfs::Bytes((std::size_t(w) * h) >> 3), pitch, int((std::size_t(w) * h) >> 3),
        1};
    for (int y = 0; y < h; ++y) {
        auto row = bytes.subspan(offset + (h - y - 1) * std::size_t(pitch), pitch);
        std::copy(row.begin(), row.end(), level.pixels.begin() + std::size_t(y) * pitch);
    }
    bitmap->faces[0].push_back(std::move(level));
    return bitmap;
}

} // namespace x3fl::video
