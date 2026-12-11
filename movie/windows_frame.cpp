#include "windows_frame.hpp"

#include <algorithm>
#include <array>
#include <bit>

namespace x3fl::movie {

// DirectShow_CopyMovieFrameToSurface. Linux 0x081839d0 (separate GL copy) | Windows 0x004ff280
bool copyDirectDrawFrame(const DirectDrawFrame& src, VideoSurface& target) {
    if (src.width < 0 || src.height < 0 || src.pitch < 0 || target.width < 0 || target.height < 0 ||
        target.rowBytes < 0) {
        return false;
    }
    // ORIGINAL_BUG: A successful lock is reported as a successful copy even for unsupported
    // source bit depths or a texture with fewer than 32 bits per pixel.
    if ((target.format != PixelFormat::Rgba32 && target.format != PixelFormat::Bgra32) ||
        (src.bitsPerPixel != 16 && src.bitsPerPixel != 32)) {
        return true;
    }
    const int pixelBytes = src.bitsPerPixel / 8;
    bool enlarge = target.width == 2LL * src.width;
    bool shrink = src.width == 2LL * target.width;
    auto expand = [](std::uint32_t pixel, std::uint32_t mask) {
        int bits = std::bit_width(mask);
        return bits >= 8 ? ((pixel & mask) >> (bits - 8)) : ((pixel & mask) << (8 - bits));
    };
    auto pixel = [&](int x, int y) -> std::array<unsigned, 3> {
        if (x < 0 || y < 0 || x >= src.width || y >= src.height) {
            return {};
        }
        auto offset = std::uint64_t(y) * src.pitch + std::uint64_t(x) * pixelBytes;
        if (offset + pixelBytes > src.pixels.size()) {
            return {};
        }
        auto* p = src.pixels.data() + offset;
        if (pixelBytes == 4) {
            return {p[0], p[1], p[2]};
        }
        auto rgb = unsigned(p[0]) + (unsigned(p[1]) << 8);
        return {expand(rgb, src.blueMask), expand(rgb, src.greenMask), expand(rgb, src.redMask)};
    };
    // Only the unscaled 32-bit input path centers vertically.
    int top =
        !enlarge && !shrink && src.bitsPerPixel == 32 ? std::max(0, (target.height - src.height) / 2) : 0;
    int width = std::min(target.width, enlarge || shrink ? target.width : src.width);
    int height = static_cast<int>(
        std::min<std::int64_t>(target.height - top, enlarge  ? 2LL * src.height
                                                    : shrink ? (std::int64_t(src.height) + 1) / 2
                                                             : src.height));
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            int sx = enlarge ? x / 2 : shrink ? 2 * x : x;
            int sy = enlarge ? y / 2 : shrink ? 2 * y : y;
            auto bgr = pixel(sx, sy);
            if (shrink) {
                // DirectDraw averages a full 2x2 square. The Linux path samples its upper left.
                auto right = pixel(sx + 1, sy);
                auto below = pixel(sx, sy + 1);
                auto diagonal = pixel(sx + 1, sy + 1);
                for (int c = 0; c < 3; ++c) {
                    bgr[c] = (bgr[c] + right[c] + below[c] + diagonal[c]) / 4;
                }
            }
            auto out = std::uint64_t(y + top) * target.rowBytes + std::uint64_t(x) * 4;
            if (out + 4 > target.pixels.size()) {
                break;
            }
            for (int c = 0; c < 3; ++c) {
                target.pixels[out + c] = static_cast<std::uint8_t>(bgr[c]);
            }
            target.pixels[out + 3] = 255;
        }
    }
    if (target.upload) {
        target.upload();
    }
    return true;
}
} // namespace x3fl::movie
