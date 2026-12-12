#include "pixel_transfer.hpp"

#include <algorithm>
#include <array>

namespace x3fl::video {
namespace {
struct ChannelShift {
    unsigned mask{};
    int shift{};

    unsigned apply(unsigned value) const {
        return mask & (shift >= 0 ? value << shift : value >> -shift);
    }
};
}

// Linux 0x080e6fc0; shift helpers 0x080e6c80 and 0x080e6ca0. No Windows entry identified.
void X_ChangeBitOrdering(raster::Surface image, raster::PixelFormat screen, bool toFileOrder) {
    if (!image.valid()) {
        return;
    }
    const std::array masks{screen.red, screen.green, screen.blue};
    if (image.format.bytes == 2 && screen.bytes == 2) {
        if (masks == std::array{0xf800u, 0x07e0u, 0x001fu}) {
            return;
        }
        constexpr std::array kChannelEnds{16, 11, 5};
        std::array<ChannelShift, 3> channels;
        for (unsigned i = 0; i < channels.size(); ++i) {
            int delta = int(std::bit_width(masks[i])) - kChannelEnds[i];
            channels[i] = {masks[i], toFileOrder ? -delta : delta};
        }
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                auto* p = image.at(x, y);
                unsigned pixel = unsigned(p[0]) | (unsigned(p[1]) << 8);
                unsigned result =
                    channels[0].apply(pixel) | channels[1].apply(pixel) | channels[2].apply(pixel);
                p[0] = std::uint8_t(result);
                p[1] = std::uint8_t(result >> 8);
            }
        }
        return;
    }
    if (image.format.bytes < 3 || screen.bytes < 3 || masks == std::array{0xff0000u, 0xff00u, 0xffu}) {
        return;
    }
    const int red = std::countr_zero(screen.red) / 8;
    const int green = std::countr_zero(screen.green) / 8;
    const int blue = std::countr_zero(screen.blue) / 8;
    if (std::max({red, green, blue}) >= image.format.bytes) {
        return;
    }
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            auto* p = image.at(x, y);
            if (toFileOrder) {
                const std::array bgr{p[blue], p[green], p[red]};
                std::copy(bgr.begin(), bgr.end(), p);
            } else {
                const std::array bgr{p[0], p[1], p[2]};
                p[red] = bgr[2];
                p[green] = bgr[1];
                p[blue] = bgr[0];
            }
        }
    }
}

// X_CopyRGBToEbm / S_CopyRGBToRGB565 / S_CopyRGBTo24Bit / S_CopyRGBTo32Bit.
// Linux 0x080d21f0, 0x080c1540, 0x080c1610, 0x080c16a0. No Windows entry identified.
void X_CopyRGBToEbm(std::span<const std::uint8_t> rgb, Bitmap& destination, raster::PixelFormat screen) {
    auto* locked = destination.lockPixels();
    if (!locked) {
        return;
    }
    auto to = raster::surface(*locked);
    if (!to.valid() || to.format.bytes < 2 || std::uint64_t(to.width) * to.height * 3 > rgb.size()) {
        return;
    }
    const auto* src = rgb.data();
    for (int y = 0; y < to.height; ++y) {
        for (int x = 0; x < to.width; ++x, src += 3) {
            auto* dst = to.at(x, y);
            if (to.format.bytes == 2) {
                unsigned pixel = ((src[0] & 0xf8) << 8) | ((src[1] & 0xfc) << 3) | (src[2] >> 3);
                dst[0] = std::uint8_t(pixel);
                dst[1] = std::uint8_t(pixel >> 8);
            } else {
                std::copy_n(src, 3, dst);
                if (to.format.bytes == 4) {
                    dst[3] = 0;
                }
            }
        }
    }
    X_ChangeBitOrdering(to, screen, false);
}

} // namespace x3fl::video
