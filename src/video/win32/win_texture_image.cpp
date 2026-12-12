#include "system/native_memory.hpp"
#include "video/bitmap.hpp"
#include "win_video_mode.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace x3fl::video {
namespace {
struct ImageInfo {
    UINT width;
    UINT height;
    UINT depth;
    UINT levels;
    D3DFORMAT format;
    D3DRESOURCETYPE resourceType;
    DWORD fileFormat;
};

struct D3DXImages {
    using Info = HRESULT(WINAPI*)(const void*, UINT, ImageInfo*);
    using Texture = HRESULT(WINAPI*)(IDirect3DDevice9*, const void*, UINT, UINT, UINT, UINT, DWORD, D3DFORMAT,
                                     D3DPOOL, DWORD, DWORD, D3DCOLOR, ImageInfo*, PALETTEENTRY*,
                                     IDirect3DTexture9**);
    using Cube = HRESULT(WINAPI*)(IDirect3DDevice9*, const void*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                  DWORD, DWORD, D3DCOLOR, ImageInfo*, PALETTEENTRY*, IDirect3DCubeTexture9**);
    using Load = HRESULT(WINAPI*)(IDirect3DSurface9*, const PALETTEENTRY*, const RECT*, const void*, UINT,
                                  const RECT*, DWORD, D3DCOLOR, ImageInfo*);
    using Copy = HRESULT(WINAPI*)(IDirect3DSurface9*, const PALETTEENTRY*, const RECT*, IDirect3DSurface9*,
                                  const PALETTEENTRY*, const RECT*, DWORD, D3DCOLOR);
    HMODULE library = LoadLibraryW(L"d3dx9_37.dll");
    Info info = entry<Info>("D3DXGetImageInfoFromFileInMemory");
    Texture texture = entry<Texture>("D3DXCreateTextureFromFileInMemoryEx");
    Cube cube = entry<Cube>("D3DXCreateCubeTextureFromFileInMemoryEx");
    Load load = entry<Load>("D3DXLoadSurfaceFromFileInMemory");
    Copy copy = entry<Copy>("D3DXLoadSurfaceFromSurface");

    ~D3DXImages() {
        if (library) {
            FreeLibrary(library);
        }
    }

private:
    template <class T> T entry(const char* symbol) const {
        return library ? reinterpret_cast<T>(GetProcAddress(library, symbol)) : nullptr;
    }
};

const D3DXImages& imageLibrary() {
    static const D3DXImages library;
    return library;
}

template <class T> struct Object {
    T* value{};

    ~Object() {
        if (value) {
            value->Release();
        }
    }

    T* operator->() const {
        return value;
    }

    T* detach() {
        return std::exchange(value, nullptr);
    }
};

template <class F> bool deviceCall(F operation, bool includeVideoMemory = true) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto hr = operation();
        if (SUCCEEDED(hr)) {
            return true;
        }
        if (hr == E_OUTOFMEMORY || (includeVideoMemory && hr == D3DERR_OUTOFVIDEOMEMORY)) {
            system::relieveMemoryPressure();
        }
    }
    return false;
}

struct Pixels {
    Format format;
    int bytes;
    bool blocks{};
};

std::optional<Pixels> layout(D3DFORMAT format) {
    switch (format) {
    case D3DFMT_X8R8G8B8:
        return Pixels{Format::Bgrx, 4};
    case D3DFMT_A8R8G8B8:
        return Pixels{Format::Bgra, 4};
    case D3DFMT_R8G8B8:
        return Pixels{Format::Bgr, 3};
    case D3DFMT_R5G6B5:
        return Pixels{Format::Rgb565, 2};
    case D3DFMT_DXT1:
        return Pixels{Format::Dxt1, 8, true};
    case D3DFMT_DXT3:
        return Pixels{Format::Dxt3, 16, true};
    case D3DFMT_DXT5:
        return Pixels{Format::Dxt5, 16, true};
    case D3DFMT_L8:
        return Pixels{Format::Indexed8, 1};
    case D3DFMT_L16:
        return Pixels{Format::L16, 2};
    case D3DFMT_G16R16:
        return Pixels{Format::Rg16, 4};
    case D3DFMT_A16B16G16R16:
        return Pixels{Format::Rgba16, 8};
    default:
        return {};
    }
}

bool copyPixels(IDirect3DSurface9& surface, D3DSURFACE_DESC desc, Pixels pixels, Bitmap& bitmap, int face) {
    const int rows = pixels.blocks ? (desc.Height + 3) / 4 : desc.Height;
    const int columns = pixels.blocks ? (desc.Width + 3) / 4 : desc.Width;
    const int pitch = columns * pixels.bytes;
    D3DLOCKED_RECT locked{};
    if (FAILED(surface.LockRect(&locked, nullptr, D3DLOCK_READONLY))) {
        return false;
    }

    struct Unlock {
        IDirect3DSurface9& s;

        ~Unlock() {
            s.UnlockRect();
        }
    } unlock{surface};

    if (locked.Pitch < pitch || !locked.pBits) {
        return false;
    }
    ImageLevel level{int(desc.Width), int(desc.Height), pixels.format, vfs::Bytes(std::size_t(pitch) * rows)};
    for (int row = 0; row < rows; ++row) {
        std::memcpy(level.pixels.data() + std::size_t(row) * pitch,
                    static_cast<const BYTE*>(locked.pBits) + std::size_t(row) * locked.Pitch, pitch);
    }
    if (!face && bitmap.faces[0].empty()) {
        bitmap.planeRowBytes = locked.Pitch;
    }
    bitmap.faces[face].push_back(std::move(level));
    return true;
}

// Retain each native mip for bitmap locks, save capture and device recreation.
bool readLevel(IDirect3DDevice9& device, const D3DXImages& dx, IDirect3DSurface9& surface, Bitmap& bitmap,
               int face = 0) {
    D3DSURFACE_DESC desc{};
    if (FAILED(surface.GetDesc(&desc))) {
        return false;
    }
    const auto native = layout(desc.Format);
    if (native && copyPixels(surface, desc, *native, bitmap, face)) {
        return true;
    }
    Object<IDirect3DSurface9> staging;
    const auto target = native ? desc.Format : D3DFMT_A8R8G8B8;
    if (!deviceCall([&] {
            return device.CreateOffscreenPlainSurface(desc.Width, desc.Height, target, D3DPOOL_SYSTEMMEM,
                                                      &staging.value, nullptr);
        })) {
        return false;
    }
    if (!deviceCall(
            [&] { return dx.copy(staging.value, nullptr, nullptr, &surface, nullptr, nullptr, 1, 0); })) {
        return false;
    }
    return copyPixels(*staging.value, desc, *layout(target), bitmap, face);
}

// S_InitSurfaceFormat / S3D_EbmGetPixelFormatFromDPF. Windows 0x004f61e0, 0x004eacd0.
void setSurfaceFormat(Bitmap& bitmap, const D3DSURFACE_DESC& desc, int deviceDepth) {
    bitmap.width = desc.Width;
    bitmap.height = desc.Height;
    bitmap.deviceFormat = desc.Format;
    bitmap.defaultDevicePool = desc.Pool == D3DPOOL_DEFAULT;
    bitmap.depth = S_GetD3DFormatColorDepth(desc.Format);
    switch (desc.Format) {
    case D3DFMT_DXT1:
    case D3DFMT_DXT2:
    case D3DFMT_DXT3:
    case D3DFMT_DXT4:
    case D3DFMT_DXT5:
    case D3DFMT_L16:
    case D3DFMT_A8L8:
        bitmap.depth = 16;
        bitmap.flags |= 0x40000000;
        break;
    case D3DFMT_G16R16:
    case D3DFMT_A16B16G16R16:
    case D3DFMT_A2B10G10R10:
    case D3DFMT_A2R10G10B10:
        bitmap.depth = 32;
        bitmap.flags |= 0x40000000;
        break;
    case D3DFMT_L8:
    case D3DFMT_A8:
    case D3DFMT_R3G3B2:
        bitmap.depth = 8;
        break;
    default:
        if (!bitmap.depth) {
            bitmap.depth = deviceDepth;
        }
    }
    bitmap.flags |= 0x800008;
    if (bitmap.depth == 32) {
        bitmap.flags |= 0x2004;
    } else if (bitmap.depth == 24) {
        bitmap.flags |= 0x204;
    } else if (bitmap.depth == 16) {
        bitmap.flags |= 0x104;
    }
    // ORIGINAL_BEHAVIOR: The Windows EBM divides total pitch bytes by bit depth when populating its plane size.
    if (bitmap.depth) {
        bitmap.planeBytes = int(std::uint64_t(bitmap.planeRowBytes) * desc.Height / bitmap.depth);
    }
    bitmap.storageFormat = bitmap.faces[0].front().format;
}
}

void ReleaseDeviceResource::operator()(IDirect3DBaseTexture9* texture) const noexcept {
    texture->Release();
}

void ReleaseDeviceResource::operator()(IDirect3DSurface9* surface) const noexcept {
    surface->Release();
}

// S_ReadDDS/S_ReadJPEG/S_ReadTGA keep the D3D texture on the EBM until S_FreeSurface releases it.
// Windows 0x004f57e0, 0x004f65b0, 0x004f7b60. Linux uploads its EBM in S_UnlockSurface at 0x0819edf0.
void TextureLoader::rememberDefaultPoolImage(const BitmapRef& bitmap) const {
    if (bitmap->usesDefaultPool()) {
        std::erase_if(defaultPoolImages_, [](const auto& image) { return image.expired(); });
        defaultPoolImages_.push_back(bitmap);
    }
}

void TextureLoader::releaseDefaultPoolImages() {
    for (auto& image : defaultPoolImages_) {
        if (auto bitmap = image.lock()) {
            bitmap->deviceTexture.reset();
            bitmap->deviceSurface.reset();
        }
    }
    defaultPoolImages_.clear();
}

// W_RectStretch and S_StretchWholeSurface. Windows 0x004f4b20, 0x004f4d80 | Linux 0x0819b0f0, 0x0819b1d0.
bool W_RectStretch(IDirect3DDevice9& device, const Bitmap& bitmap, const RECT* from, const RECT* to) {
    Object<IDirect3DSurface9> input;
    Object<IDirect3DSurface9> back;
    if (FAILED(device.GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back.value))) {
        return false;
    }
    if (bitmap.deviceSurface) {
        input.value = bitmap.deviceSurface.get();
        input->AddRef();
    } else if (bitmap.deviceTexture && !bitmap.cube) {
        auto* texture = static_cast<IDirect3DTexture9*>(bitmap.deviceTexture.get());
        if (FAILED(texture->GetSurfaceLevel(0, &input.value))) {
            return false;
        }
    } else {
        if (bitmap.faces[0].empty()) {
            return false;
        }
        auto image = rgbaPixels(bitmap.faces[0].front());
        if (!deviceCall([&] {
                return device.CreateOffscreenPlainSurface(image.width, image.height, D3DFMT_A8R8G8B8,
                                                          D3DPOOL_SYSTEMMEM, &input.value, nullptr);
            })) {
            return false;
        }
        D3DLOCKED_RECT lock{};
        if (FAILED(input->LockRect(&lock, nullptr, 0))) {
            return false;
        }
        for (int row = 0; row < image.height; ++row) {
            auto* out = static_cast<BYTE*>(lock.pBits) + std::size_t(row) * lock.Pitch;
            auto* pixel = image.pixels.data() + std::size_t(row) * image.width * 4;
            for (int col = 0; col < image.width; ++col, out += 4, pixel += 4) {
                out[0] = pixel[2];
                out[1] = pixel[1];
                out[2] = pixel[0];
                out[3] = pixel[3];
            }
        }
        if (FAILED(input->UnlockRect())) {
            return false;
        }
    }
    D3DSURFACE_DESC src{};
    D3DSURFACE_DESC dst{};
    D3DCAPS9 caps{};
    if (FAILED(input->GetDesc(&src)) || FAILED(back->GetDesc(&dst)) || FAILED(device.GetDeviceCaps(&caps))) {
        return false;
    }
    const bool whole = !from && !to;
    if ((!bitmap.deviceTexture || (caps.DevCaps2 & D3DDEVCAPS2_CAN_STRETCHRECT_FROM_TEXTURES)) &&
        src.Pool == D3DPOOL_DEFAULT && dst.Pool == D3DPOOL_DEFAULT && (dst.Usage & D3DUSAGE_RENDERTARGET) &&
        (caps.StretchRectFilterCaps & D3DPTFILTERCAPS_MAGFLINEAR)) {
        return deviceCall(
            [&] { return device.StretchRect(input.value, from, back.value, to, D3DTEXF_LINEAR); }, whole);
    }
    const auto& dx = imageLibrary();
    return dx.copy &&
           deviceCall([&] { return dx.copy(back.value, nullptr, to, input.value, nullptr, from, 3, 0); },
                      whole);
}

// S_ReadJPEG and S_ReadTGA. Windows 0x004f65b0, 0x004f7b60 | Linux 0x0816ae80, 0x0816b4f0
BitmapRef TextureLoader::readDeviceImage(std::span<const std::uint8_t> bytes, std::uint32_t flags, int levels,
                                         bool tga) const {
    const auto& dx = imageLibrary();
    if (!imageDevice || !dx.info || !dx.texture || !dx.load || !dx.copy || bytes.empty() ||
        bytes.size() > UINT_MAX) {
        return {};
    }
    const auto size = UINT(bytes.size());
    ImageInfo info{};
    bool opaque = true;
    if (tga) {
        if (bytes.size() < 18 || bytes[1] == 1 || (bytes[2] != 2 && bytes[2] != 10) || (bytes[17] & 7)) {
            return {};
        }
        const auto bits = bytes[16];
        if (bits != 8 && bits != 16 && bits != 24 && bits != 32) {
            return {};
        }
        opaque = bits != 32;
        info.width = UINT(bytes[12]) + (UINT(bytes[13]) << 8);
        info.height = UINT(bytes[14]) + (UINT(bytes[15]) << 8);
    } else if (!deviceCall([&] { return dx.info(bytes.data(), size, &info); })) {
        return {};
    }
    if (!info.width || !info.height || info.width > 32767 || info.height > 32767) {
        return {};
    }
    const auto format = (flags & 0x40000000) ? D3DFMT_DXT1 : D3DFORMAT(opaque ? rgbFormat : rgbaFormat);
    const bool asTexture = tga || (flags & 0x4000);
    const auto pool = asTexture ? (flags & 0x08000080 ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED)
                                : (flags & 0x08000000 ? D3DPOOL_DEFAULT : D3DPOOL_SYSTEMMEM);
    Object<IDirect3DTexture9> texture;
    Object<IDirect3DTexture9> readable;
    Object<IDirect3DSurface9> single;
    if (asTexture) {
        if (!deviceCall([&] {
                return dx.texture(imageDevice, bytes.data(), size, info.width, info.height, levels, 0, format,
                                  pool, DWORD(-1), DWORD(-1), 0, nullptr, nullptr, &texture.value);
            })) {
            return {};
        }
        if (pool == D3DPOOL_DEFAULT) {
            // Default-pool textures can be un-lockable, including DXT1. Decode the same mip chain for CPU consumers.
            if (!deviceCall([&] {
                    return dx.texture(imageDevice, bytes.data(), size, info.width, info.height, levels, 0,
                                      format, D3DPOOL_SYSTEMMEM, DWORD(-1), DWORD(-1), 0, nullptr, nullptr,
                                      &readable.value);
                })) {
                return {};
            }
        }
    } else {
        if (!deviceCall([&] {
                return imageDevice->CreateOffscreenPlainSurface(info.width, info.height, format, pool,
                                                                &single.value, nullptr);
            })) {
            return {};
        }
        if (!deviceCall([&] {
                return dx.load(single.value, nullptr, nullptr, bytes.data(), size, nullptr, DWORD(-1), 0,
                               nullptr);
            })) {
            return {};
        }
    }
    auto result = std::make_shared<Bitmap>();
    result->requestedLevels = texture.value ? texture->GetLevelCount() : 1;
    D3DSURFACE_DESC first{};
    if (texture.value && FAILED(texture->GetLevelDesc(0, &first))) {
        return {};
    }
    IDirect3DTexture9* pixels = readable.value ? readable.value : texture.value;
    for (int mip = 0; mip < result->requestedLevels; ++mip) {
        Object<IDirect3DSurface9> level;
        if (pixels && !deviceCall([&] { return pixels->GetSurfaceLevel(mip, &level.value); })) {
            return {};
        }
        auto* surface = pixels ? level.value : single.value;
        if (!pixels && FAILED(surface->GetDesc(&first))) {
            return {};
        }
        if (!readLevel(*imageDevice, dx, *surface, *result)) {
            return {};
        }
    }
    result->opaqueTexture = opaque;
    result->flags = asTexture ? 0x4000 : 0;
    setSurfaceFormat(*result, first, opaque ? rgbDepth : rgbaDepth);
    result->deviceTexture.reset(texture.detach());
    result->deviceSurface.reset(single.detach());
    rememberDefaultPoolImage(result);
    return result;
}

// S_ReadDDS. Windows 0x004f57e0 | Linux 0x08169ef0
BitmapRef TextureLoader::readDeviceDDS(std::span<const std::uint8_t> bytes, std::uint32_t flags,
                                       int levels) const {
    const auto& dx = imageLibrary();
    if (!imageDevice || !dx.info || !dx.texture || !dx.cube || !dx.copy || bytes.size() < 128 ||
        bytes.size() > UINT_MAX) {
        return {};
    }
    const auto size = UINT(bytes.size());
    ImageInfo info{};
    if (!deviceCall([&] { return dx.info(bytes.data(), size, &info); })) {
        return {};
    }
    if (!levels) {
        levels = info.levels;
    }
    const bool cube = (bytes[113] & 2) != 0;
    const auto pool = flags & 0x08000080 ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED;
    DWORD mipFilter = 1;
    if (!cube && !(flags & 0x40000)) {
        int pressure = deviceSettings ? deviceSettings->cachePressure : 0;
        int keep = std::max(levels + quality - pressure - 2, 7);
        mipFilter |= (DWORD(std::max(levels - keep, 0)) & 31) << 26;
    }
    Object<IDirect3DCubeTexture9> nativeCube;
    Object<IDirect3DCubeTexture9> readableCube;
    Object<IDirect3DTexture9> texture;
    Object<IDirect3DTexture9> readable;
    auto create = [&](D3DPOOL target, Object<IDirect3DTexture9>& image,
                      Object<IDirect3DCubeTexture9>& faces) {
        if (cube) {
            return dx.cube(imageDevice, bytes.data(), size, UINT(-1), levels, 0, D3DFMT_UNKNOWN, target,
                           DWORD(-1), 1, 0, nullptr, nullptr, &faces.value);
        }
        return dx.texture(imageDevice, bytes.data(), size, UINT(-1), UINT(-1), levels, 0, D3DFMT_UNKNOWN,
                          target, DWORD(-1), mipFilter, 0, nullptr, nullptr, &image.value);
    };
    if (!deviceCall([&] { return create(pool, texture, nativeCube); })) {
        return {};
    }
    if (pool == D3DPOOL_DEFAULT &&
        !deviceCall([&] { return create(D3DPOOL_SYSTEMMEM, readable, readableCube); })) {
        return {};
    }
    auto result = std::make_shared<Bitmap>();
    result->cube = cube;
    result->requestedLevels = cube ? nativeCube->GetLevelCount() : texture->GetLevelCount();
    D3DSURFACE_DESC first{};
    if (FAILED(cube ? nativeCube->GetLevelDesc(0, &first) : texture->GetLevelDesc(0, &first))) {
        return {};
    }
    auto* sourceCube = readableCube.value ? readableCube.value : nativeCube.value;
    auto* source = readable.value ? readable.value : texture.value;
    for (int face = 0; face < (cube ? 6 : 1); ++face) {
        for (int level = 0; level < result->requestedLevels; ++level) {
            Object<IDirect3DSurface9> surface;
            if (!deviceCall([&] {
                    return cube ? sourceCube->GetCubeMapSurface(D3DCUBEMAP_FACES(face), level, &surface.value)
                                : source->GetSurfaceLevel(level, &surface.value);
                })) {
                return {};
            }
            if (!readLevel(*imageDevice, dx, *surface.value, *result, face)) {
                return {};
            }
        }
    }
    result->flags = cube ? 0x42004408 : 0x4408;
    setSurfaceFormat(*result, first, 32);
    if (cube) {
        result->deviceTexture.reset(nativeCube.detach());
    } else {
        result->deviceTexture.reset(texture.detach());
    }
    rememberDefaultPoolImage(result);
    return result;
}
} // namespace x3fl::video
