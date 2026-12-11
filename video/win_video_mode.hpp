#pragma once

#include "../system/settings.hpp"
#include "../vfs/asset_store.hpp"

#include <d3d9.h>
#include <memory>

namespace x3fl::video {

struct TextureLoader;
struct Bitmap;
bool W_RectStretch(IDirect3DDevice9&, const Bitmap&, const RECT* source, const RECT* destination);

struct AdapterModeFormats {
    std::vector<D3DFORMAT> backBuffers;
    std::vector<D3DFORMAT> textures;
    std::vector<D3DFORMAT> depths;
};

struct AdapterMode : D3DDISPLAYMODE {
    std::shared_ptr<const AdapterModeFormats> formats;
};

struct VideoAdapter {
    std::string name;
    D3DCAPS9 caps{};
    HMONITOR monitor{};
    AdapterMode desktop{};
    std::vector<AdapterMode> fullscreen;
    std::vector<AdapterMode> windowed;
};

class AdapterCatalog {
public:
    explicit AdapterCatalog(const vfs::AssetStore&);
    ~AdapterCatalog();
    AdapterCatalog(const AdapterCatalog&) = delete;
    AdapterCatalog& operator=(const AdapterCatalog&) = delete;
    IDirect3D9* api{};
    std::vector<VideoAdapter> adapters;
};
class Display;
std::unique_ptr<Display> allocateDisplay(const system::SystemState&, const AdapterCatalog&);
bool S_ApplyDefault3DSettings(system::SystemState& settings, const AdapterCatalog&);
void selectTextureDepths(IDirect3DDevice9& device, TextureLoader& textures, system::SystemState& settings);
int S_GetD3DFormatColorDepth(D3DFORMAT format);
bool S_ApplyDefault3DSettings(system::SystemState& settings, const vfs::AssetStore& assets);
bool S_CheckAdapterMode(IDirect3D9& d3d, unsigned adapter, HWND window, const system::SystemState& settings,
                        D3DPRESENT_PARAMETERS& present);

} // namespace x3fl::video
