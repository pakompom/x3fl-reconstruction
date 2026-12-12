#include "video/bitmap.hpp"
#include "video/pixel_transfer.hpp"

#include <algorithm>
#include <bit>
#include <fstream>

namespace x3fl::video {
namespace {
struct TgaHeader {
    static constexpr std::size_t kSize = 18;

    enum Field : std::size_t {
        IdLength = 0,
        ColorMapType = 1,
        ImageType = 2,
        ColorMapDepth = 7,
        Width = 12,
        Height = 14,
        PixelDepth = 16,
        Descriptor = 17
    };
};

constexpr std::uint8_t kTrueColorImage = 2;
constexpr std::uint8_t kRleTrueColorImage = 10;
constexpr std::uint8_t kTopOrigin = 0x20;
constexpr std::uint8_t kRightOrigin = 0x10;
constexpr std::uint8_t kRleRepeatPacket = 0x80;
constexpr std::uint8_t kRleLengthMask = 0x7f;
}

// Linux 0x0816b4f0 | Windows 0x004f7b60
BitmapRef S_ReadTGA(std::span<const std::uint8_t> bytes, std::uint32_t flags, int levels) {
    if (bytes.size() < TgaHeader::kSize || bytes[TgaHeader::ColorMapType] == 1) {
        return {};
    }
    const int type = bytes[TgaHeader::ImageType];
    const int stride = bytes[TgaHeader::PixelDepth] / 8;
    if ((type != kTrueColorImage && type != kRleTrueColorImage) || (bytes[TgaHeader::Descriptor] & 7) != 0 ||
        (bytes[TgaHeader::PixelDepth] != 8 && bytes[TgaHeader::PixelDepth] != 16 &&
         bytes[TgaHeader::PixelDepth] != 24 && bytes[TgaHeader::PixelDepth] != 32)) {
        return {};
    }
    const int width = bytes[TgaHeader::Width] + 256 * bytes[TgaHeader::Width + 1];
    const int height = bytes[TgaHeader::Height] + 256 * bytes[TgaHeader::Height + 1];
    std::size_t cursor = TgaHeader::kSize + bytes[TgaHeader::IdLength];
    std::size_t count = std::size_t(width) * height;
    if (!count || cursor > bytes.size()) {
        return {};
    }
    // Check the largest output possible from the available packets before allocating the surface.
    if (type == kTrueColorImage ? count > (bytes.size() - cursor) / stride
                                : count > ((bytes.size() - cursor) / (stride + 1) + 1) * 128) {
        return {};
    }
    const bool fromTop = (bytes[TgaHeader::Descriptor] & kTopOrigin) != 0;
    auto bitmap = std::make_shared<Bitmap>();
    bitmap->width = width;
    bitmap->height = height;
    bitmap->flags = flags;
    bitmap->compressOnUpload = flags & 0x40000000;
    bitmap->storageFormat = stride == 4 ? Format::Rgba : stride == 3 ? Format::Rgb : Format::Indexed8;
#ifndef X3FL_D3D9
    bitmap->setImageHeader(stride * 8, stride * width);
    if (flags & 0x8000) {
        bitmap->autoMipmaps = true;
        bitmap->requestedLevels = std::bit_width(unsigned(std::max(width, height)));
        bitmap->mipFilter = MipFilter::Linear;
    }
#else
    bitmap->opaqueTexture = stride != 4;
    bitmap->autoMipmaps = true;
    bitmap->requestedLevels = levels ? levels : std::bit_width(unsigned(std::max(width, height)));
#endif
    auto& level =
        bitmap->faces[0].emplace_back(ImageLevel{width, height, Format::Rgba, vfs::Bytes(count * 4)});
    std::size_t pixel = 0;
    while (pixel < count) {
        bool repeat = false;
        std::size_t packet = count;
        if (type == kRleTrueColorImage) {
            if (cursor >= bytes.size()) {
                return {};
            }
            auto command = bytes[cursor++];
            repeat = command & kRleRepeatPacket;
            packet = 1 + (command & kRleLengthMask);
        }
        if (packet > count - pixel || (repeat ? 1 : packet) > (bytes.size() - cursor) / stride) {
            return {};
        }
        for (std::size_t i = 0; i < packet; ++i, ++pixel) {
            const auto p = bytes.data() + cursor + (repeat ? 0 : i * stride);
            auto row = pixel / width;
            if (!fromTop) {
                row = height - 1 - row;
            }
            auto column = pixel % width;
#ifdef X3FL_D3D9
            if (bytes[TgaHeader::Descriptor] & kRightOrigin) {
                column = width - 1 - column;
            }
#endif
            auto out = level.pixels.data() + 4 * (row * width + column);
            if (stride >= 3) {
                out[0] = p[2];
                out[1] = p[1];
                out[2] = p[0];
            } else if (stride == 1) {
                out[0] = out[1] = out[2] = p[0];
            }
#ifdef X3FL_D3D9
            else {
                const unsigned packed = p[0] | (unsigned(p[1]) << 8);
                for (unsigned j = 0; j < 3; ++j) {
                    unsigned c = (packed >> (10 - j * 5)) & 31;
                    out[j] = std::uint8_t((c << 3) | (c >> 2));
                }
            }
#else
            // ORIGINAL_BUG: [port] Windows decodes two-byte pixels as RGB555. Linux skips their RGB copy.
#endif
            out[3] = stride == 4 ? p[3] : 255;
        }
        cursor += (repeat ? 1 : packet) * stride;
    }
    return bitmap;
}

// Linux 0x080d7a20 | No separate Windows TGA writer identified.
bool X_WriteTgaFile(Bitmap& bitmap, const std::filesystem::path& filename, raster::PixelFormat screen) {
    std::ofstream output(filename, std::ios::binary);
    if (!output) {
        return false;
    }
    std::array<std::uint8_t, TgaHeader::kSize> header{};
    header[TgaHeader::ImageType] = kTrueColorImage;
    // ORIGINAL_BEHAVIOR: The writer sets the palette entry depth even though the file has no palette.
    header[TgaHeader::ColorMapDepth] = 24;
    header[TgaHeader::Width] = std::uint8_t(bitmap.width);
    header[TgaHeader::Width + 1] = std::uint8_t(bitmap.width >> 8);
    header[TgaHeader::Height] = std::uint8_t(bitmap.height);
    header[TgaHeader::Height + 1] = std::uint8_t(bitmap.height >> 8);
    header[TgaHeader::PixelDepth] = std::uint8_t(bitmap.depth);
    header[TgaHeader::Descriptor] = kTopOrigin;
    output.write(reinterpret_cast<const char*>(header.data()), header.size());
    auto* pixels = bitmap.lockPixels();
    if (!pixels) {
        return false;
    }
    if ((bitmap.flags & 0x100) && screen.bytes == 2 &&
        (std::countr_zero(screen.red) != 10 || std::countr_zero(screen.green) != 5 ||
         std::countr_zero(screen.blue) != 0)) {
        // ORIGINAL_BUG: Export converts the source pixels to 5:5:5 in place and leaves the bitmap in that order.
        X_ChangeBitOrdering(raster::surface(*pixels), raster::kArgb1555, false);
    }
    const int stride = pixels->pitch ? pixels->pitch : pixels->width * ((bitmap.depth + 7) / 8);
    const int rowBytes = bitmap.planeRowBytes;
    if (stride < 0 || rowBytes < 0 || bitmap.height < 0) {
        return false;
    }
    for (int y = 0; y < bitmap.height; ++y) {
        auto offset = std::size_t(y) * stride;
        if (offset > pixels->pixels.size() || std::size_t(rowBytes) > pixels->pixels.size() - offset) {
            return false;
        }
        if (rowBytes) {
            output.write(reinterpret_cast<const char*>(pixels->pixels.data() + offset), rowBytes);
        }
    }
    return bool(output);
}

} // namespace x3fl::video
