#include "raster.hpp"

#include <algorithm>
#include <cstring>

namespace x3fl::video::raster {
namespace {
PixelFormat layout(Format f) {
    switch (f) {
    case Format::Indexed8:
        return kIndexed8;
    case Format::Rgb565:
        return kRgb565;
    case Format::Rgb:
        return kRgb24;
    case Format::Bgr:
        return kBgr24;
    case Format::Rgba:
        return kRgba32;
    case Format::Bgra:
        return kBgra32;
    default:
        return {};
    }
}

std::uint32_t component(unsigned c, std::uint32_t mask) {
    if (!mask) {
        return 0;
    }
    return ((c >> (8 - std::popcount(mask))) << std::countr_zero(mask)) & mask;
}

// Original primitives assume callers supply a valid box. Restrict accesses at the allocation edges.
bool fit(int srcWidth, int srcHeight, Surface to, BlitRect& r) {
    if (!to.valid()) {
        return false;
    }
    int l = std::max({0, -r.sx, -r.dx});
    int t = std::max({0, -r.sy, -r.dy});
    r.width = std::min({r.width, srcWidth - r.sx, to.width - r.dx}) - l;
    r.height = std::min({r.height, srcHeight - r.sy, to.height - r.dy}) - t;
    r.sx += l;
    r.dx += l;
    r.sy += t;
    r.dy += t;
    return r.width > 0 && r.height > 0;
}

unsigned read16(const std::uint8_t* p) {
    return unsigned(p[0]) | (unsigned(p[1]) << 8);
}
}

Surface surface(ImageLevel& image) {
    auto fmt = layout(image.format);
    return {image.pixels, image.width, image.height, image.pitch ? image.pitch : image.width * fmt.bytes,
            fmt};
}

Source source(const ImageLevel& image) {
    auto fmt = layout(image.format);
    return {image.pixels, image.width, image.height, image.pitch ? image.pitch : image.width * fmt.bytes,
            fmt};
}

// S_PackSurfacePixel32, X_MapPixelColor16/TrueColor. Linux 0x0819b420, 0x080e6c50, 0x080e6c70 | Windows 0x004f53f0
std::uint32_t PixelFormat::pack(std::uint32_t argb) const {
    if (bytes == 1) {
        return argb & 255;
    }
    return component((argb >> 16) & 255, red) | component((argb >> 8) & 255, green) |
           component(argb & 255, blue) | component(argb >> 24, alpha);
}

// S_BltBlockManual_Indexed8/16Bit/24Bit/32Bit. Linux 0x080c1750, 0x080c1900, 0x080c1ac0, 0x080c1c70
// Windows 0x004d3180, 0x004d32a0, 0x004d33d0, 0x004d3500
void blit(Source from, Surface to, BlitRect r) {
    if (!from.valid() || from.format.bytes != to.format.bytes || !fit(from.width, from.height, to, r)) {
        return;
    }
    for (int y = 0; y < r.height; ++y) {
        // Preserve top-to-bottom row order on self-blits. memmove defines the original overlapping memcpy case.
        std::memmove(to.at(r.dx, r.dy + y), from.at(r.sx, r.sy + y), std::size_t(r.width) * to.format.bytes);
    }
}

// X_Cookie plus the four chunky S_Cookie routines. Linux 0x080d1e20, 0x080c1e40..0x080c2470
// Windows 0x0050c2a0, 0x004d3630..0x004d3a50
void cookie(Source from, Surface to, BlitRect r, std::uint8_t threshold) {
    int bytes = from.format.bytes;
    if (!from.valid() || bytes != to.format.bytes || !fit(from.width, from.height, to, r)) {
        return;
    }
    for (int y = 0; y < r.height; ++y) {
        auto* src = from.at(r.sx, r.sy + y);
        auto* dst = to.at(r.dx, r.dy + y);
        for (int x = 0; x < r.width; ++x, src += bytes, dst += bytes) {
            if (bytes == 1) {
                if (src[0] > threshold) {
                    dst[0] = src[0];
                }
            } else if (bytes == 2) {
                if (read16(src) > threshold) {
                    dst[0] = src[0];
                    dst[1] = src[1];
                }
            } else if (std::max({src[0], src[1], src[2]}) > threshold) {
                // ORIGINAL_BEHAVIOR: A single 8-bit threshold is tested against all channels. Destination alpha survives.
                dst[0] = src[0];
                dst[1] = src[1];
                dst[2] = src[2];
            }
        }
    }
}

// X_AlphaBlit / S_AlphaBlitR8G8B8A8. Linux 0x080d4d00 / 0x080c2f10 | Windows 0x0050d360 / 0x004d3bc0
void alphaBlit(Source from, Surface to, BlitRect r, std::uint32_t tint) {
    if (!from.valid() || from.format.bytes != 4 || to.format.bytes != 4 ||
        !fit(from.width, from.height, to, r)) {
        return;
    }
    auto packed = to.format.pack(tint);
    std::array<unsigned, 3> multiplier{packed & 255, (packed >> 8) & 255, (packed >> 16) & 255};
    for (int y = 0; y < r.height; ++y) {
        auto* src = from.at(r.sx, r.sy + y);
        auto* dst = to.at(r.dx, r.dy + y);
        for (int x = 0; x < r.width; ++x, src += 4, dst += 4) {
            unsigned a = src[3];
            // ORIGINAL_BUG: Zero source alpha multiplies every destination channel by 255/256.
            // At 8-bit precision each nonzero byte loses exactly one.
            if (a == 0) {
                std::uint32_t background;
                std::memcpy(&background, dst, sizeof(background));
                if (background != 0) {
                    for (int c = 0; c < 4; ++c) {
                        dst[c] -= (dst[c] != 0);
                    }
                }
                continue;
            }
            unsigned inv = 255 - a;
            for (int c = 0; c < 3; ++c) {
                dst[c] = std::uint8_t((256 * inv * dst[c] + a * src[c] * multiplier[c]) >> 16);
            }
            dst[3] = std::uint8_t(a + ((inv * dst[3]) >> 8));
        }
    }
}

// X_BitBltSet, S_BitBltSet_{Indexed8,16,24,32Bit}. Linux 0x080d30f0, 0x080bdf70..0x080be500
// Windows 0x0050c8b0, 0x004d2a90..0x004d2f20
void bitBltSet(std::span<const std::uint8_t> mask, int width, int height, int pitch, Surface to, BlitRect r,
               std::uint32_t color) {
    if (width < 0 || height < 0 || pitch < (width + 7) / 8 || std::uint64_t(pitch) * height > mask.size() ||
        !fit(width, height, to, r)) {
        return;
    }
    auto packed = to.format.pack(color);
    for (int y = 0; y < r.height; ++y) {
        for (int x = 0; x < r.width; ++x) {
            int col = r.sx + x;
            if (!(mask[std::size_t(r.sy + y) * pitch + col / 8] & (0x80u >> (col % 8)))) {
                continue;
            }
            auto* dst = to.at(r.dx + x, r.dy + y);
            for (int c = 0; c < std::min(to.format.bytes, 3); ++c) {
                dst[c] = static_cast<std::uint8_t>(packed >> (8 * c));
            }
        }
    }
}

// X_ChangeEBMType. Linux 0x080e6cc0 | Windows equivalent unconfirmed
bool changeEbmType(Source from, Surface to) {
    if (!from.valid() || !to.valid() || from.width != to.width || from.height != to.height) {
        return false;
    }
    const int srcBytes = from.format.bytes;
    const int dstBytes = to.format.bytes;
    if (srcBytes == dstBytes) {
        blit(from, to, {0, 0, 0, 0, to.width, to.height});
        return true;
    }
    if (srcBytes < 2 || dstBytes < 2) {
        return false;
    }
    for (int y = 0; y < to.height; ++y) {
        for (int x = 0; x < to.width; ++x) {
            const auto* src = from.at(x, y);
            auto* dst = to.at(x, y);
            if (dstBytes == 2) {
                auto p = (src[0] >> 3) | ((src[1] & 0xfc) << 3) | ((src[2] & 0xf8) << 8);
                dst[0] = std::uint8_t(p);
                dst[1] = std::uint8_t(p >> 8);
            } else if (srcBytes == 2) {
                unsigned p = read16(src);
                dst[0] = std::uint8_t(p << 3);
                dst[1] = std::uint8_t((p & 0x7e0) >> 3);
                dst[2] = std::uint8_t((p & 0xf800) >> 8);
            } else {
                dst[0] = src[0];
                dst[1] = src[1];
                dst[2] = src[2];
            }
        }
    }
    return true;
}

} // namespace x3fl::video::raster
