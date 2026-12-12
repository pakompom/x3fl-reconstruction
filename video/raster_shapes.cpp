#include "../engine3d/fixed_math.hpp"
#include "raster.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace x3fl::video::raster {
namespace {
void put(Surface to, int x, int y, std::uint32_t pixel, int count) {
    if (unsigned(x) >= unsigned(to.width) || unsigned(y) >= unsigned(to.height)) {
        return;
    }
    auto* p = to.at(x, y);
    auto available = to.pixels.data() + to.pixels.size() - p;
    for (int i = 0; i < count && i < available; ++i) {
        p[i] = std::uint8_t(pixel >> (8 * i));
    }
}

// X_ClipLineCoordinates. Linux 0x080d25e0 | Windows 0x0050c520
bool clipLine(int& x1, int& y1, int& x2, int& y2, int width, int height) {
    if (!width || !height || std::abs(std::int64_t(x1) - x2) > 32767 ||
        std::abs(std::int64_t(y1) - y2) > 32767) {
        return false;
    }
    // ORIGINAL_BEHAVIOR: An oversized endpoint is repeatedly shifted right before clipping.
    auto reduce = [](int& x, int& y) {
        while (std::abs(std::int64_t(x)) > 32767 || std::abs(std::int64_t(y)) > 32767) {
            x >>= 1;
            y >>= 1;
        }
    };
    reduce(x2, y2);
    reduce(x1, y1);
    auto outside = [&](int x, int y) {
        return (y < 0 ? 1 : 0) | (y >= height ? 2 : 0) | (x >= width ? 4 : 0) | (x < 0 ? 8 : 0);
    };
    for (int pass = 0; pass < 10; ++pass) {
        int a = outside(x1, y1);
        int b = outside(x2, y2);
        if (a & b) {
            return false;
        }
        if (!b) {
            if (!a) {
                return true;
            }
            std::swap(x1, x2);
            std::swap(y1, y2);
            b = a;
        }
        if (b & 1) {
            x2 += int(std::int64_t(y2) * (x2 - x1) / (y1 - y2));
            y2 = 0;
        } else if (b & 2) {
            x2 += int(std::int64_t(x1 - x2) * (y2 + 1 - height) / (y2 - y1));
            y2 = height - 1;
        } else if (b & 4) {
            y2 += int(std::int64_t(y1 - y2) * (x2 + 1 - width) / (x2 - x1));
            x2 = width - 1;
        } else {
            y2 += int(std::int64_t(x2) * (y2 - y1) / (x1 - x2));
            x2 = 0;
        }
    }
    return false;
}
}

// X_SetClippedPixel, S_SetPixel_Indexed8/16Bit/24Bit/32Bit. Linux 0x080d2e50, 0x080bfc40..0x080bfd50
// Windows in B3D_SetTexturePixel 0x004a7a40, 0x004d4600..0x004d46f0
void setPixel(Surface to, int x, int y, std::uint32_t color) {
    if (to.valid()) {
        put(to, x, y, to.format.pack(color), std::min(3, to.format.bytes));
    }
}

// X_RectFill / W_RectFill. Linux 0x080d20d0 / 0x0819ad90 | Windows 0x0050c3c0 / 0x004f4890
void rectangle(Surface to, int x, int y, int width, int height, std::uint32_t color) {
    // ORIGINAL_BEHAVIOR: A partly off-surface fill is rejected in its entirety.
    if (!to.valid() || width <= 0 || height <= 0 || x < 0 || y < 0 || x > to.width - width ||
        y > to.height - height) {
        return;
    }
    const auto pixel = to.format.pack(color);
    const auto rowBytes = std::size_t(width) * to.format.bytes;
    auto* first = to.at(x, y);
    if (pixel == 0 && rowBytes == std::size_t(to.pitch)) {
        std::memset(first, 0, rowBytes * height);
        return;
    }
    auto* p = first;
    for (int col = 0; col < width; ++col) {
        for (int i = 0; i < to.format.bytes; ++i) {
            *p++ = std::uint8_t(pixel >> (8 * i));
        }
    }
    for (int row = 1; row < height; ++row) {
        std::memcpy(to.at(x, y + row), first, rowBytes);
    }
}

// X_DrawClippedLine / S_Line_24Bit32Bit. Linux 0x080d28e0 / 0x080bf4e0 | Windows in 0x004a7b70 / 0x004d4090
void line(Surface to, int x1, int y1, int x2, int y2, std::uint32_t color) {
    if (!to.valid() || !clipLine(x1, y1, x2, y2, to.width, to.height)) {
        return;
    }
    bool mirror = (x1 > x2 && y1 < y2) || (x1 < x2 && y1 > y2);
    if (mirror) {
        x1 = -x1;
        x2 = -x2;
    }
    bool steep = std::abs(x2 - x1) < std::abs(y2 - y1);
    if (steep) {
        std::swap(x1, y1);
        std::swap(x2, y2);
    }
    if (x1 > x2) {
        std::swap(x1, x2);
        std::swap(y1, y2);
    }
    const int length = x2 - x1;
    const int rise = y2 - y1;
    auto error = std::int16_t(2 * rise - length);
    auto pixel = to.format.pack(color);
    // ORIGINAL_DEVIATION: Both retail ports use a four-byte store for 24- and 32-bit lines,
    // which can overrun a 24-bit surface. Clip the store at the end of the backing pixel span.
    int bytes = to.format.bytes >= 3 ? 4 : to.format.bytes;
    for (int major = x1, minor = y1; major <= x2; ++major) {
        int x = steep ? minor : major;
        int y = steep ? major : minor;
        put(to, mirror ? -x : x, y, pixel, bytes);
        if (error > 0) {
            ++minor;
            error = std::int16_t(error + 2 * (rise - length));
        } else {
            error = std::int16_t(error + 2 * rise);
        }
    }
}

// X_ClipCircle / X_ClipFilledCircle. Linux 0x080d4090 / 0x080d4700 | Windows 0x0050ca00 / 0x0050cec0
void ellipse(Surface to, int cx, int cy, int radius, int aspect, std::uint32_t color, bool filled) {
    if (!to.valid() || radius < 0) {
        return;
    }
    auto packed = to.format.pack(color);
    auto plot = [&](int x, int y) {
        for (int row : {cy + y, cy - y}) {
            if (unsigned(row) >= unsigned(to.height)) {
                continue;
            }
            if (filled) {
                // ORIGINAL_BEHAVIOR: A 32-bit fill writes all four bytes through S_HorLine_32Bit.
                // An outline uses S_SetPixel_32Bit and preserves destination alpha.
                int end = std::min(cx + x, to.width - 1);
                for (int col = std::max(0, cx - x); col <= end; ++col) {
                    put(to, col, row, packed, to.format.bytes);
                }
            } else {
                int bytes = std::min(3, to.format.bytes);
                put(to, cx + x, row, packed, bytes);
                put(to, cx - x, row, packed, bytes);
            }
        }
    };
    using engine3d::wrap;
    auto square = engine3d::fixedMul(aspect, aspect);
    if (!square) {
        return;
    }
    int a = radius * radius;
    int b = engine3d::truncateToWord(double(a) / (float(square) / 65536.f));
    int x = 0;
    int y = radius;
    auto error = wrap(2LL * b * radius * (radius - 1) + b + 2LL * a * (1LL - b));
    while (wrap(std::int64_t(y) * b) > wrap(std::int64_t(x) * a)) {
        if (!filled || error >= 0) {
            plot(x, y);
        }
        if (error >= 0) {
            error = wrap(error - 4LL * b * --y);
        }
        error = wrap(error + 2LL * a * (2 * x + 3));
        if (++x > 32767 || y < 0) {
            return;
        }
    }
    error = wrap(2LL * a * x * (x + 1) + 2LL * b * (y - 1) * (y - 1) + std::int64_t(a) * (1LL - 2LL * b));
    while (y >= 0) {
        plot(x, y);
        if (error <= 0) {
            error = wrap(error + 4LL * a * ++x);
        }
        error = wrap(error + (3 - 2 * --y) * 2LL * b);
    }
}

} // namespace x3fl::video::raster
