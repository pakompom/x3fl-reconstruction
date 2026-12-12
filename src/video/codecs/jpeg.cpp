#include "video/bitmap.hpp"

#include <algorithm>
#include <bit>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincodec.h>
#else
#include <csetjmp>
#include <jpeglib.h>
#include <stdexcept>
#endif

namespace x3fl::video {
#ifdef _WIN32
namespace {
template <class T> struct Interface {
    T* p{};

    ~Interface() {
        if (p) {
            p->Release();
        }
    }
};
}

// CPU-only decoding for callers without a Direct3D device. S_ReadJPEG uses D3DX in the game client.
BitmapRef S_ReadJPEG(std::span<const std::uint8_t> bytes, std::uint32_t flags, int levels) {
    if (bytes.empty() || bytes.size() > UINT32_MAX) {
        return {};
    }

    struct Apartment {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        ~Apartment() {
            if (SUCCEEDED(hr)) {
                CoUninitialize();
            }
        }
    } apartment;

    Interface<IWICImagingFactory> factory;
    Interface<IWICStream> stream;
    Interface<IWICBitmapDecoder> decoder;
    Interface<IWICBitmapFrameDecode> frame;
    Interface<IWICFormatConverter> convert;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory.p))) ||
        FAILED(factory.p->CreateStream(&stream.p)) ||
        FAILED(stream.p->InitializeFromMemory(const_cast<BYTE*>(bytes.data()),
                                              static_cast<DWORD>(bytes.size()))) ||
        FAILED(factory.p->CreateDecoderFromStream(stream.p, nullptr, WICDecodeMetadataCacheOnDemand,
                                                  &decoder.p)) ||
        FAILED(decoder.p->GetFrame(0, &frame.p)) || FAILED(factory.p->CreateFormatConverter(&convert.p)) ||
        FAILED(convert.p->Initialize(frame.p, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr,
                                     0, WICBitmapPaletteTypeCustom))) {
        return {};
    }
    UINT width = 0;
    UINT height = 0;
    if (FAILED(convert.p->GetSize(&width, &height)) || !width || !height ||
        std::uint64_t(width) * height * 4 > UINT32_MAX) {
        return {};
    }
    auto bitmap = std::make_shared<Bitmap>();
    bitmap->width = width;
    bitmap->height = height;
    bitmap->flags = flags;
#ifdef X3FL_D3D9
    bitmap->opaqueTexture = true;
#else
    bitmap->mipFilter = flags & 0x8000 ? MipFilter::Linear : MipFilter::Base;
#endif
    bitmap->autoMipmaps = true;
    bitmap->requestedLevels =
        (flags & 0x4000) ? (levels ? levels : std::bit_width(std::max(width, height))) : 1;
    bitmap->compressOnUpload = flags & 0x40000000;
    auto& level = bitmap->faces[0].emplace_back(
        ImageLevel{int(width), int(height), Format::Rgba, vfs::Bytes(std::size_t(width) * height * 4)});
    if (FAILED(convert.p->CopyPixels(nullptr, width * 4, static_cast<UINT>(level.pixels.size()),
                                     level.pixels.data()))) {
        return {};
    }
    return bitmap;
}
#else
namespace {
struct JPEGError {
    jpeg_error_mgr error;
    std::jmp_buf jump;
};

void onError(j_common_ptr decoder) {
    auto* error = reinterpret_cast<JPEGError*>(decoder->err);
    std::longjmp(error->jump, 1);
}
}

// S_ReadJPEG / Int_DecompressJPEGPixels. Linux 0x0816ae80, 0x0816ac50 | Windows 0x004f65b0
BitmapRef S_ReadJPEG(std::span<const std::uint8_t> bytes, std::uint32_t flags, int levels) {
    if (bytes.empty()) {
        return {};
    }
    const int channels = flags & 0x2000 ? 4 : (flags & 0x300 ? 3 : 1);
    auto bitmap = std::make_shared<Bitmap>();
    auto storage = std::make_unique<jpeg_decompress_struct>();
    auto& decoder = *storage;
    auto error = std::make_unique<JPEGError>();
    decoder.err = jpeg_std_error(&error->error);
    error->error.error_exit = onError;
    if (setjmp(error->jump)) {
        jpeg_destroy_decompress(&decoder);
        return {};
    }
    jpeg_create_decompress(&decoder);
    jpeg_mem_src(&decoder, bytes.data(), bytes.size());
    jpeg_read_header(&decoder, TRUE);
    jpeg_start_decompress(&decoder);
    if (channels == 1 || (decoder.output_components != 1 && decoder.output_components != 3)) {
        // ORIGINAL_BEHAVIOR: An unsupported pixel conversion terminates loading before the dummy-texture fallback.
        const int sourceChannels = decoder.output_components;
        jpeg_destroy_decompress(&decoder);
        throw std::runtime_error("Int_DecompressJPEGPixels: unsupported conversion " +
                                 std::to_string(sourceChannels) + " => " + std::to_string(channels));
    }
    bitmap->width = decoder.output_width;
    bitmap->height = decoder.output_height;
    bitmap->setImageHeader(channels * 8, static_cast<std::int16_t>(channels * bitmap->width));
    bitmap->storageFormat = channels == 4 ? Format::Rgba : Format::Rgb;
    bitmap->compressOnUpload = flags & 0x40000000;
    if (levels) {
        bitmap->autoMipmaps = true;
        bitmap->requestedLevels = std::bit_width(std::max(decoder.output_width, decoder.output_height));
        bitmap->mipFilter = MipFilter::Linear;
    }
    auto& image = bitmap->faces[0].emplace_back(
        ImageLevel{bitmap->width, bitmap->height, channels == 4 ? Format::Rgba : Format::Rgb, {}});
    image.pixels.resize(std::size_t(bitmap->width) * bitmap->height * channels);
    auto row = (*decoder.mem->alloc_sarray)(reinterpret_cast<j_common_ptr>(&decoder), JPOOL_IMAGE,
                                            bitmap->width * decoder.output_components, 1);
    while (decoder.output_scanline < decoder.output_height) {
        auto dest = image.pixels.data() + std::size_t(decoder.output_scanline) * bitmap->width * channels;
        jpeg_read_scanlines(&decoder, row, 1);
        auto src = row[0];
        for (int x = 0; x < bitmap->width; ++x, dest += channels, src += decoder.output_components) {
            dest[0] = src[0];
            dest[1] = src[decoder.output_components == 1 ? 0 : 1];
            dest[2] = src[decoder.output_components == 1 ? 0 : 2];
            if (channels == 4) {
                dest[3] = 255;
            }
        }
    }
    jpeg_finish_decompress(&decoder);
    jpeg_destroy_decompress(&decoder);
    return bitmap;
}
#endif
} // namespace x3fl::video
