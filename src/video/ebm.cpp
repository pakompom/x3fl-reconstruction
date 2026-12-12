#include "bitmap.hpp"

namespace x3fl::video {
namespace {
unsigned depthFlag(int depth) {
    if (depth == 32) {
        return 0x2000;
    }
    if (depth == 24) {
        return 0x200;
    }
    if (depth == 16) {
        return 0x100;
    }
    return 0;
}

} // namespace

// S_ReadJPEG and S_ReadTGA. Linux 0x0816ae80, 0x0816b4f0
void Bitmap::setImageHeader(int bits, int rowBytes) {
    depth = bits;
    planeRowBytes = static_cast<std::int16_t>(rowBytes);
    planeBytes = static_cast<std::int16_t>(height) * rowBytes;
    const auto format = depthFlag(bits);
    flags = 0x804008 | (format ? format | 4 : 0);
}

// X_AllocateBitmapTables and X_MakeStandardTabs. Linux 0x080d6b60, 0x080d68f0 | Windows 0x00510a00, 0x00510850
void X_AllocateBitmapTables(Bitmap& b, int rowPitch) {
    const auto flags = b.flags;
    if ((flags & 0x50) != 0x40) {
        b.flags &= ~0x40u;
    }
    bool shadow = !(flags & 0x20) && ((flags & 4) || b.depth != 1);
    if (!(b.flags & 0x40) && !shadow && (!(flags & 0x10000) || (flags & 0x10))) {
        return;
    }
    auto& tables = *(b.tables = std::make_unique<EBMTables>());
    if (b.flags & 0x40) {
        tables.dirtyRects.resize(101); // X3FL resource definition has 100 rectangles plus a sentinel.
    }
    if (shadow) {
        tables.shadow.resize(b.planeBytes);
    }
    if (!(flags & 0x10000) || (flags & 0x10)) {
        return;
    }
    tables.rowOffsets.resize(b.height);
    for (int row = 0; row < b.height; ++row) {
        tables.rowOffsets[row] = row * rowPitch;
    }
    if (!(flags & 4)) {
        return;
    }
    tables.flipWidth.resize(b.width);
    tables.flipHeight.resize(b.height);
    // ORIGINAL_BEHAVIOR: The last entry is one and the first is the full dimension.
    for (int col = 0; col < b.width; ++col) {
        tables.flipWidth[col] = std::int16_t(b.width - col);
    }
    for (int row = 0; row < b.height; ++row) {
        tables.flipHeight[row] = std::int16_t(b.height - row);
    }
}

// X_GenerateEBM and the pitch replacement in S_CreateSurface.
// Linux 0x080d7580, 0x0819e400 | Windows 0x00511220, 0x004f5c50
BitmapRef X_GenerateEBM(std::int16_t width, std::int16_t height, std::int16_t depth, std::uint32_t flags) {
    if (width <= 0 || height <= 0) {
        return {};
    }
    if (flags & 0x100) {
        depth = 16;
    }
    if (flags & 0x200) {
        depth = 24;
    }
    if (flags & 0x2000) {
        depth = 32;
    }
    if (depth < 1 || depth > 32) {
        return {};
    }
    auto b = std::make_shared<Bitmap>();
    b->width = width;
    b->height = height;
    b->flags = flags | depthFlag(depth);
    const int bytes = (depth + 7) / 8;
    const int planePitch = 2 * ((width + 15) / 16);
    b->planeRowBytes = planePitch;
    b->planeBytes = planePitch * height;
    b->depth = (flags & 4) ? bytes * 8 : depth;
    auto& level = b->faces[0].emplace_back();
    level.width = width;
    level.height = height;
    level.depth = b->depth;
    if (flags & 4) {
        level.pitch = b->planeRowBytes = planePitch * 8 * bytes;
        level.planeStep = level.pitch;
        level.format = bytes == 4   ? Format::Rgba
                       : bytes == 3 ? Format::Rgb
                       : bytes == 2 ? Format::Rgb565
                                    : Format::Indexed8;
    } else {
        level.format = Format::Planar;
        level.pitch = (flags & 1) ? planePitch * depth : planePitch;
        level.planeStep = (flags & 1) ? planePitch : b->planeBytes;
    }
    if ((flags & 0x1008) == 8) {
        level.pitch = b->planeRowBytes = width * bytes;
        level.planeStep = b->planeBytes = level.pitch * height;
        auto nativeDepth = depthFlag(b->depth);
        b->flags = (b->flags & ~0x2300u) | 0x804008 | nativeDepth;
        if (nativeDepth) {
            b->flags |= 4;
            level.format = bytes == 4 ? Format::Rgba : bytes == 3 ? Format::Rgb : Format::Rgb565;
        }
    }
    b->storageFormat = b->depth == 32 ? Format::Rgba : b->depth == 24 ? Format::Rgb : Format::Indexed8;
#ifndef _WIN32
    b->compressOnUpload = flags & 0x40000000;
#endif
    b->mipFilter = flags & 0x8000 ? MipFilter::Linear : MipFilter::Base;
    if (level.pitch > INT16_MAX) {
        return {}; // The 32-bit executable stores the row stride in a signed short.
    }
    level.pixels.resize(level.format == Format::Planar ? std::size_t(b->planeBytes) * depth
                                                       : std::size_t(level.pitch) * height);
    X_AllocateBitmapTables(*b, level.pitch);
    return b;
}

// S_LockDDSurfaces. Linux 0x0819eb40 | Windows 0x004f6160
ImageLevel* Bitmap::lockPixels() {
    if (faces[0].empty()) {
        return nullptr;
    }
#ifdef X3FL_D3D9
    // Mutable EBM locks expose the CPU copy. Its next upload must see edits made before the first draw.
    deviceTexture.reset();
    deviceSurface.reset();
#endif
    return lockPixelsForUpload();
}

ImageLevel* Bitmap::lockPixelsForUpload() {
    if (faces[0].empty()) {
        return nullptr;
    }
    auto& image = faces[0].front();
    if (image.format == Format::Planar) {
        return &image;
    }
#ifdef _WIN32
    constexpr auto kRgb = Format::Bgr;
    constexpr auto kRgba = Format::Bgra;
#else
    constexpr auto kRgb = Format::Rgb;
    constexpr auto kRgba = Format::Rgba;
#endif
    const auto layout = depth == 32   ? kRgba
                        : depth == 24 ? kRgb
                        : depth == 16 ? Format::Rgb565
                                      : Format::Indexed8;
    if (image.format == layout) {
        return &image;
    }
    auto converted = rgbaPixels(image);
    if (layout == Format::Rgba) {
        image = std::move(converted);
        return &image;
    }
    const int bytes = (depth + 7) / 8;
    ImageLevel locked{image.width, image.height, layout,
                      vfs::Bytes(std::size_t(image.width) * image.height * bytes)};
    auto* dst = locked.pixels.data();
    for (std::size_t i = 0; i < converted.pixels.size(); i += 4, dst += bytes) {
        auto* src = converted.pixels.data() + i;
        if (bytes == 1) {
            dst[0] = src[0];
        } else if (bytes == 2) {
            unsigned value = ((src[0] & 0xf8) << 8) | ((src[1] & 0xfc) << 3) | (src[2] >> 3);
            dst[0] = std::uint8_t(value);
            dst[1] = std::uint8_t(value >> 8);
        } else {
            const bool swap = layout == Format::Bgra || layout == Format::Bgr;
            dst[0] = src[swap ? 2 : 0];
            dst[1] = src[1];
            dst[2] = src[swap ? 0 : 2];
            if (bytes == 4) {
                dst[3] = src[3];
            }
        }
    }
    image = std::move(locked);
    return &image;
}
} // namespace x3fl::video
