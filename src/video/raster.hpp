#pragma once

#include "bitmap.hpp"

#include <bit>

namespace x3fl::video::raster {

struct PixelFormat {
    int bytes{};
    std::uint32_t red{};
    std::uint32_t green{};
    std::uint32_t blue{};
    std::uint32_t alpha{};
    std::uint32_t pack(std::uint32_t argb) const;
};

constexpr PixelFormat kIndexed8{1};
constexpr PixelFormat kRgb565{2, 0xf800, 0x07e0, 0x001f};
constexpr PixelFormat kArgb1555{2, 0x7c00, 0x03e0, 0x001f, 0x8000};
constexpr PixelFormat kRgb24{3, 0xff, 0xff00, 0xff0000};
constexpr PixelFormat kBgr24{3, 0xff0000, 0xff00, 0xff};
constexpr PixelFormat kRgba32{4, 0xff, 0xff00, 0xff0000, 0xff000000};
constexpr PixelFormat kBgra32{4, 0xff0000, 0xff00, 0xff, 0xff000000};

template <class Byte> struct BasicSurface {
    std::span<Byte> pixels;
    int width{};
    int height{};
    int pitch{};
    PixelFormat format;

    bool valid() const {
        return width >= 0 && height >= 0 && format.bytes >= 1 && format.bytes <= 4 &&
               std::int64_t(width) * format.bytes <= pitch && std::uint64_t(pitch) * height <= pixels.size();
    }

    Byte* at(int x, int y) const {
        return pixels.data() + std::size_t(y) * pitch + std::size_t(x) * format.bytes;
    }
};

using Surface = BasicSurface<std::uint8_t>;
using Source = BasicSurface<const std::uint8_t>;
Surface surface(ImageLevel& image);
Source source(const ImageLevel& image);

struct BlitRect {
    int sx{};
    int sy{};
    int dx{};
    int dy{};
    int width{};
    int height{};
};

void blit(Source from, Surface to, BlitRect area);
void cookie(Source from, Surface to, BlitRect area, std::uint8_t threshold);
void alphaBlit(Source from, Surface to, BlitRect area, std::uint32_t tint);
void bitBltSet(std::span<const std::uint8_t> mask, int width, int height, int pitch, Surface to,
               BlitRect area, std::uint32_t color);
bool changeEbmType(Source from, Surface to);
void setPixel(Surface to, int x, int y, std::uint32_t color);
void rectangle(Surface to, int x, int y, int width, int height, std::uint32_t color);
void line(Surface to, int x1, int y1, int x2, int y2, std::uint32_t color);
void ellipse(Surface to, int x, int y, int radius, int aspect, std::uint32_t color, bool filled);
} // namespace x3fl::video::raster
