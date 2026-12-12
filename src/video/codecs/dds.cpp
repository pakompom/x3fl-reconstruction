#include "video/bitmap.hpp"

#include <algorithm>
#include <bit>
#include <limits>

namespace x3fl::video {
namespace {
unsigned word(const std::uint8_t* p) {
    return p[0] | unsigned(p[1]) << 8;
}

std::uint32_t dword(const std::uint8_t* p) {
    return word(p) | std::uint32_t(word(p + 2)) << 16;
}

constexpr std::uint32_t fourCC(char a, char b, char c, char d) {
    return std::uint32_t(a) | (std::uint32_t(b) << 8) | (std::uint32_t(c) << 16) | (std::uint32_t(d) << 24);
}

constexpr std::uint32_t DDPF_ALPHAPIXELS = 0x1;
constexpr std::uint32_t DDPF_FOURCC = 0x4;
constexpr std::uint32_t DDPF_RGB = 0x40;
constexpr std::uint32_t DDPF_LUMINANCE = 0x20000;
constexpr std::uint32_t DDSCAPS2_CUBEMAP = 0x200;
constexpr std::uint32_t kD3dA16B16G16R16 = 36;
constexpr std::size_t kDdsHeaderSize = 124;
constexpr std::size_t kDdsDataOffset = sizeof(std::uint32_t) + kDdsHeaderSize;

using Color = std::array<std::uint8_t, 4>;

Color rgb565(unsigned v) {
    unsigned r = v >> 11;
    unsigned g = (v >> 5) & 63;
    unsigned b = v & 31;
    return {std::uint8_t((r << 3) | (r >> 2)), std::uint8_t((g << 2) | (g >> 4)),
            std::uint8_t((b << 3) | (b >> 2)), 255};
}

void decompressBlock(const std::uint8_t* block, Format format, Color (&out)[16]) {
    auto colorData = block + (format == Format::Dxt1 ? 0 : 8);
    unsigned a = word(colorData);
    unsigned b = word(colorData + 2);
    Color colors[4]{rgb565(a), rgb565(b), {0, 0, 0, 255}, {}};
    if (a > b || format != Format::Dxt1) {
        for (unsigned c = 0; c < 3; ++c) {
            colors[2][c] = (2 * colors[0][c] + colors[1][c]) / 3;
            colors[3][c] = (colors[0][c] + 2 * colors[1][c]) / 3;
        }
        colors[3][3] = 255;
    } else {
        for (unsigned c = 0; c < 3; ++c) {
            colors[2][c] = (colors[0][c] + colors[1][c]) / 2;
        }
    }
    std::uint32_t indices = dword(colorData + 4);
    for (auto& pixel : out) {
        pixel = colors[indices & 3];
        indices >>= 2;
    }
    if (format == Format::Dxt3) {
        for (int i = 0; i < 16; ++i) {
            out[i][3] = ((block[i / 2] >> (4 * (i & 1))) & 15) * 17;
        }
    } else if (format == Format::Dxt5) {
        unsigned alpha[8]{block[0], block[1]};
        unsigned divisor = alpha[0] > alpha[1] ? 7 : 5;
        for (unsigned i = 1; i < divisor; ++i) {
            alpha[i + 1] = ((divisor - i) * alpha[0] + i * alpha[1]) / divisor;
        }
        if (divisor == 5) {
            alpha[6] = 0;
            alpha[7] = 255;
        }
        std::uint64_t slots = 0;
        for (int i = 0; i < 6; ++i) {
            slots |= std::uint64_t(block[2 + i]) << (8 * i);
        }
        for (auto& pixel : out) {
            pixel[3] = alpha[slots & 7];
            slots >>= 3;
        }
    }
}
}

// Linux 0x08169ef0 | Windows 0x004f57e0
BitmapRef S_ReadDDS(std::span<const std::uint8_t> bytes, std::uint32_t flags, int requested, int quality) {
    if (bytes.size() < kDdsDataOffset || dword(bytes.data()) != fourCC('D', 'D', 'S', ' ') ||
        dword(bytes.data() + 4) != kDdsHeaderSize) {
        return {};
    }
    auto field = [&](int offset) { return dword(bytes.data() + offset); };
    int width = field(16);
    int height = field(12);
    if (width <= 0 || height <= 0 || width > 32767 || height > 32767) {
        return {};
    }
    const auto mipCount = field(28);
    const auto pixelFlags = field(80);
    const auto formatCode = field(84);
    const bool cube = (field(112) & DDSCAPS2_CUBEMAP) != 0;
    Format format;
    const auto pixelBits = field(88);
    const auto redMask = field(92);
    const auto greenMask = field(96);
    int storedPixelBytes = int(pixelBits) / 8;
    if ((pixelFlags & DDPF_FOURCC) && formatCode == kD3dA16B16G16R16) {
        format = Format::Rgba16;
        storedPixelBytes = 8;
    } else if ((pixelFlags & DDPF_LUMINANCE) && (pixelBits == 8 || pixelBits == 16)) {
        format = pixelBits == 8 ? Format::Indexed8 : Format::L16;
    } else if ((pixelFlags & DDPF_RGB) && pixelBits == 32 && redMask == 0xffff && greenMask == 0xffff0000) {
        format = Format::Rg16;
    } else if ((pixelFlags & (DDPF_RGB | DDPF_ALPHAPIXELS)) == DDPF_RGB && pixelBits == 32) {
        format = Format::Bgrx;
    } else if ((pixelFlags & DDPF_RGB) && pixelBits == 16 && redMask == 0xf800 && greenMask == 0x7e0) {
        format = Format::Rgb565;
    } else if (!(pixelFlags & DDPF_FOURCC) && storedPixelBytes != ((pixelFlags & DDPF_ALPHAPIXELS) ? 4 : 3)) {
        return {};
    } else if (pixelFlags & DDPF_FOURCC) {
        switch (formatCode) {
        case fourCC('D', 'X', 'T', '1'):
            format = Format::Dxt1;
            break;
        case fourCC('D', 'X', 'T', '3'):
            format = Format::Dxt3;
            break;
        case fourCC('D', 'X', 'T', '5'):
            format = Format::Dxt5;
            break;
        default:
            return {};
        }
    } else if (pixelFlags & DDPF_RGB) {
        format = (pixelFlags & DDPF_ALPHAPIXELS) ? Format::Bgra : Format::Bgr;
    } else {
        return {};
    }
    if (format < Format::Dxt1 && (storedPixelBytes <= 0 || storedPixelBytes > 8)) {
        return {};
    }
    auto bitmap = std::make_shared<Bitmap>();
    bitmap->flags = flags;
    bitmap->cube = cube;
    int count = std::max(1, int(mipCount));
    if (count > 32) {
        return {};
    }
#ifdef _WIN32
    // D3DXGetImageInfoFromFileInMemory supplies the count encoded in the file, including single-level images.
    if (!requested) {
        requested = count;
    }
#else
    if (!requested) {
        requested = std::bit_width(unsigned(std::max(width, height)));
    }
#endif
    bitmap->requestedLevels = requested;
    bitmap->storageFormat = format;
    bitmap->mipFilter =
        (pixelFlags & DDPF_FOURCC) ? (mipCount ? MipFilter::Nearest : MipFilter::Base) : MipFilter::Linear;
    bytes = bytes.subspan(kDdsDataOffset);
    auto level = [&](unsigned face, int w, int h, Format fmt, std::size_t size, bool keep) {
        if (bytes.size() < size) {
            return false;
        }
        if (keep) {
            bitmap->faces[face].push_back({w, h, fmt, {bytes.begin(), bytes.begin() + size}});
        }
        bytes = bytes.subspan(size);
        return true;
    };
    // ORIGINAL_DEVIATION: [port] Both renderers use DDS cube face and mip order.
    // Linux read six raw RGBA base images and exchanged the Y faces, even for DXT data.
    const bool compressed = format >= Format::Dxt1;
#ifdef _WIN32
    const int limit = std::max(requested + quality - 2, 7);
#else
    // ORIGINAL_BEHAVIOR: Linux uploads only the base of an RGB image and generates
    // lower levels from it. Quality selects a smaller base only for compressed DDS.
    if (!cube && !compressed && (pixelFlags & DDPF_RGB)) {
        count = 1;
    }
    const int limit = std::max(quality + requested - 2, quality + 9);
#endif
    const int skip = cube || (flags & 0x40000) ? 0 : std::clamp(requested - limit, 0, count - 1);
    bitmap->requestedLevels -= skip;
    for (int face = 0; face < (cube ? 6 : 1); ++face) {
        int w = width;
        int h = height;
        for (int i = 0; i < count; ++i) {
            const std::size_t size =
                compressed ? std::size_t((w + 3) / 4) * ((h + 3) / 4) * (format == Format::Dxt1 ? 8 : 16)
                           : std::size_t(w) * h * storedPixelBytes;
            if (!level(face, w, h, format, size, i >= skip)) {
                return {};
            }
            w = std::max(w / 2, 1);
            h = std::max(h / 2, 1);
        }
    }
    bitmap->width = bitmap->faces[0].front().width;
    bitmap->height = bitmap->faces[0].front().height;
#ifndef _WIN32
    // ORIGINAL_BUG: A discarded top mip changes the EBM dimensions, but the header pitch uses the DDS file width.
    bitmap->setImageHeader(32, static_cast<std::int16_t>(width * 4));
    bitmap->flags |= 0x400;
    if (cube) {
        bitmap->flags |= 0x42000000;
    }
#endif
    return bitmap;
}

// CPU access to texture and surface pixels.
ImageLevel rgbaPixels(const ImageLevel& image) {
    if (image.format == Format::Rgba && (!image.pitch || image.pitch == image.width * 4)) {
        return image;
    }
    const int width = image.width;
    const int height = image.height;
    ImageLevel result{width, height, Format::Rgba, vfs::Bytes(std::size_t(width) * height * 4)};
    const auto* p = image.pixels.data();
    auto* dst = result.pixels.data();
    if (image.format < Format::Dxt1) {
        const bool swap = image.format == Format::Bgra || image.format == Format::Bgr;
        const int bytes = image.format == Format::Rgba16 ? 8
                          : image.format == Format::Rgba || image.format == Format::Bgra ||
                                  image.format == Format::Bgrx || image.format == Format::Rg16
                              ? 4
                          : image.format == Format::Rgb || image.format == Format::Bgr    ? 3
                          : image.format == Format::Rgb565 || image.format == Format::L16 ? 2
                                                                                          : 1;
        const auto pitch = image.pitch ? image.pitch : width * bytes;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x, dst += 4) {
                if (image.format == Format::Planar) {
                    const auto index = std::size_t(y) * pitch + x / 8;
                    unsigned value = 0;
                    for (int plane = 0; plane < image.depth && plane < 8; ++plane) {
                        auto offset = index + std::size_t(plane) * image.planeStep;
                        if (x / 8 < pitch && offset < image.pixels.size() &&
                            (p[offset] & (0x80 >> (x % 8)))) {
                            value |= 1u << plane;
                        }
                    }
                    dst[0] = dst[1] = dst[2] = image.depth == 1 ? 255 : std::uint8_t(value);
                    dst[3] = image.depth == 1 && !value ? 0 : 255;
                    continue;
                }
                const auto* src = p + std::size_t(y) * pitch + x * bytes;
                if (image.format == Format::Bgrx) {
                    dst[0] = src[2];
                    dst[1] = src[1];
                    dst[2] = src[0];
                    dst[3] = 255;
                } else if (image.format == Format::L16) {
                    dst[0] = dst[1] = dst[2] = src[1];
                    dst[3] = 255;
                } else if (image.format == Format::Rg16) {
                    dst[0] = src[1];
                    dst[1] = src[3];
                    dst[2] = 0;
                    dst[3] = 255;
                } else if (image.format == Format::Rgba16) {
                    for (int i = 0; i < 4; ++i) {
                        dst[i] = src[2 * i + 1];
                    }
                } else if (bytes == 1) {
                    dst[0] = dst[1] = dst[2] = *src;
                    dst[3] = 255;
                } else if (bytes == 2) {
                    auto color = rgb565(word(src));
                    std::copy(color.begin(), color.end(), dst);
                } else {
                    dst[0] = src[swap ? 2 : 0];
                    dst[1] = src[1];
                    dst[2] = src[swap ? 0 : 2];
                    dst[3] = bytes == 4 ? src[3] : 255;
                }
            }
        }
    } else {
        for (int y = 0; y < height; y += 4) {
            for (int x = 0; x < width; x += 4) {
                Color block[16];
                decompressBlock(p, image.format, block);
                p += image.format == Format::Dxt1 ? 8 : 16;
                for (int j = 0; j < 4 && y + j < height; ++j) {
                    for (int i = 0; i < 4 && x + i < width; ++i) {
                        std::copy_n(block[4 * j + i].data(), 4,
                                    dst + 4 * (std::size_t(y + j) * width + x + i));
                    }
                }
            }
        }
    }
    return result;
}

} // namespace x3fl::video
