#pragma once

#include "../vfs/asset_store.hpp"
#include "ebm_display.hpp"

#include <array>
#include <functional>
#include <memory>
#include <optional>

#ifdef X3FL_D3D9
struct IDirect3DDevice9;
struct IDirect3DBaseTexture9;
struct IDirect3DSurface9;

namespace x3fl::system {
struct SystemState;
}
#endif

namespace x3fl::video {

enum class Format {
    Rgb,
    Rgba,
    Bgr,
    Bgra,
    Indexed8,
    Rgb565,
    Planar,
    Bgrx,
    Rg16,
    L16,
    Rgba16,
    Dxt1,
    Dxt3,
    Dxt5
};
enum class MipFilter { Base, Nearest, Linear };

struct ImageLevel {
    int width{};
    int height{};
    Format format{Format::Rgba};
    vfs::Bytes pixels;
    int pitch{};
    int planeStep{};
    int depth{};
};

struct EBMTables {
    std::vector<EBMRect> dirtyRects;
    std::vector<std::int16_t> flipWidth;
    std::vector<std::int16_t> flipHeight;
    std::vector<int> rowOffsets;
    vfs::Bytes shadow;
};
#ifdef X3FL_D3D9
struct ReleaseDeviceResource {
    void operator()(IDirect3DBaseTexture9*) const noexcept;
    void operator()(IDirect3DSurface9*) const noexcept;
};
#endif
struct Bitmap {
    int width{};
    int height{};
    int requestedLevels{1};
    std::uint32_t flags{};
    bool cube{};
    std::optional<Format> storageFormat;
    MipFilter mipFilter{MipFilter::Base};
    bool compressOnUpload{};
    bool autoMipmaps{};
#ifdef X3FL_D3D9
    bool opaqueTexture{}; // X8 surfaces sample alpha as one regardless of the unused CPU byte.
    std::uint32_t deviceFormat{};
    std::optional<bool> defaultDevicePool;
    std::unique_ptr<IDirect3DBaseTexture9, ReleaseDeviceResource> deviceTexture;
    std::unique_ptr<IDirect3DSurface9, ReleaseDeviceResource> deviceSurface;

    bool usesDefaultPool() const {
        return defaultDevicePool.value_or((flags & 0x08000080) != 0);
    }
#endif
    int depth{32};
    int planeRowBytes{};
    int planeBytes{};
    std::unique_ptr<EBMTables> tables;
    std::int16_t dirtyRectCount{};
    std::string name;
    std::unique_ptr<EBMDisplay> display;
    void setImageHeader(int bits, int rowBytes);
    ImageLevel* lockPixels();
    ImageLevel* lockPixelsForUpload();
    // In GPU face order. Only face zero is used for ordinary textures.
    std::array<std::vector<ImageLevel>, 6> faces;
};

using BitmapRef = std::shared_ptr<Bitmap>;

void X_AllocateBitmapTables(Bitmap& bitmap, int rowPitch);
BitmapRef X_GenerateEBM(std::int16_t width, std::int16_t height, std::int16_t depth, std::uint32_t flags);
BitmapRef X_ReadBMP(std::span<const std::uint8_t>);
BitmapRef S_ReadDDS(std::span<const std::uint8_t>, std::uint32_t flags, int levels, int quality);
BitmapRef S_ReadJPEG(std::span<const std::uint8_t>, std::uint32_t flags, int levels = 0);
BitmapRef S_ReadTGA(std::span<const std::uint8_t>, std::uint32_t flags, int levels = 0);
ImageLevel rgbaPixels(const ImageLevel& image);

class TextureLoader {
public:
    TextureLoader(const vfs::AssetStore& assets, int language) : assets_(assets), language_(language) {}

    const vfs::AssetStore& assets() const {
        return assets_;
    }

    int quality{};
    std::string playerLogoPath;
    bool shaderNormals{true};
#ifdef X3FL_D3D9
    int rgbDepth{32};
    int rgbaDepth{32};
    std::uint32_t rgbFormat{};
    std::uint32_t rgbaFormat{};
    IDirect3DDevice9* imageDevice{};
    const system::SystemState* deviceSettings{};
    BitmapRef readDeviceImage(std::span<const std::uint8_t>, std::uint32_t flags, int levels, bool tga) const;
    BitmapRef readDeviceDDS(std::span<const std::uint8_t>, std::uint32_t flags, int levels) const;
    void releaseDefaultPoolImages();
#else
    // ORIGINAL_BUG: [port] Linux S3D_CreateRendererResources registers both zero-initialized format IDs
    // at key 1. The 32-bit RGBA record replaces the 24-bit RGB record used by TC_LoadOriginalTexture.
    // Windows selects supported adapter formats. Linux 0x0816d1f0, 0x08086270 | Windows 0x004f2370.
    int rgbDepth{32};
    int rgbaDepth{32};
#endif
    BitmapRef gray;
    BitmapRef normal;
    BitmapRef lowNormal;
    BitmapRef white;
    BitmapRef black;
    BitmapRef occlusion;
    BitmapRef defaultEnvironment;
    BitmapRef environment;
    void loadDefaultTextures();
    std::function<void(std::string_view)> report;
    BitmapRef X_LoadTextureWithFallback(std::string_view file, std::uint32_t flags, bool suppressFallback,
                                        int levels = 0) const;
    BitmapRef X_OpenTexture(std::string_view name, std::uint32_t flags, int levels = 0) const;

private:
#ifdef X3FL_D3D9
    void rememberDefaultPoolImage(const BitmapRef&) const;
    mutable std::vector<std::weak_ptr<Bitmap>> defaultPoolImages_;
#endif
    const vfs::AssetStore& assets_;
    int language_;
};

} // namespace x3fl::video
