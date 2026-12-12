#include "../game_profile.hpp"
#include "../types/ego_reader.hpp"
#include "win_video_mode.hpp"

#include <algorithm>
#include <array>

namespace x3fl::video {
namespace {
constexpr std::array kBackBuffers{D3DFMT_X1R5G5B5, D3DFMT_R5G6B5, D3DFMT_X8R8G8B8, D3DFMT_A8R8G8B8};
using Resolution = std::pair<int, int>;

// Win_LoadVideoResolutions. Windows 0x004f0f80
std::vector<Resolution> loadResolutions(const vfs::AssetStore& assets) {
    std::vector<Resolution> result;
    if (auto bytes =
            assets.readPreferred(gameEdition() == GameEdition::FL ? "addon2/res" : "res", "pck dat")) {
        types::EgoReader input(types::terminateUnpackedText(*bytes));
        while (!input.failed() && result.size() < 256) {
            int width = input.integer();
            int height = input.integer();
            if (!input.failed()) {
                result.emplace_back(width, height);
            }
        }
    }
    if (result.empty()) {
        result = {{1024, 768},  {1152, 768},  {1280, 720},  {1280, 768}, {1280, 800}, {1280, 960},
                  {1280, 1024}, {1366, 768},  {1400, 1050}, {1440, 900}, {1440, 960}, {1600, 1200},
                  {1680, 1050}, {1920, 1080}, {1920, 1200}, {2560, 1440}};
    }
    return result;
}

bool alphaBlend(const D3DCAPS9& caps) {
    return (caps.TextureCaps & D3DPTEXTURECAPS_ALPHA) && (caps.SrcBlendCaps & D3DPBLENDCAPS_SRCALPHA) &&
           (caps.DestBlendCaps & D3DPBLENDCAPS_INVSRCALPHA);
}

bool additive(const D3DCAPS9& caps) {
    return (caps.SrcBlendCaps & D3DPBLENDCAPS_ONE) && (caps.DestBlendCaps & D3DPBLENDCAPS_ONE);
}

// S_EvalAdapter. Windows 0x004f1d70
int scoreAdapter(const D3DCAPS9& caps) {
    if (!caps.DeviceType ||
        ((caps.TextureCaps & D3DPTEXTURECAPS_MIPMAP) && !(caps.TextureFilterCaps & 0x30000)) ||
        !(caps.ShadeCaps & D3DPSHADECAPS_COLORGOURAUDRGB) || (!alphaBlend(caps) && !additive(caps)) ||
        !(caps.PrimitiveMiscCaps & D3DPMISCCAPS_CULLCW) || !(caps.LineCaps & D3DLINECAPS_ZTEST)) {
        return -1;
    }
    int score = (caps.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT) ? 10 : 0;
    if (caps.TextureCaps & D3DPTEXTURECAPS_PERSPECTIVE) {
        score += 5;
    }
    if (caps.TextureOpCaps & D3DTEXOPCAPS_DOTPRODUCT3) {
        ++score;
    }
    if (caps.MaxSimultaneousTextures > 1 && !(caps.DevCaps & 0x4000) &&
        (caps.TextureOpCaps & D3DTEXOPCAPS_ADD)) {
        score += 5 * (caps.MaxSimultaneousTextures - 1);
    }
    return score;
}

// S_SetDefault3DSettings. Windows 0x004f1f00 | Linux 0x08199720
void setDefaultFlags(unsigned& flags, const D3DCAPS9& caps) {
    auto set = [&](unsigned bit, bool enabled) {
        if (enabled) {
            flags |= bit;
        } else {
            flags &= ~bit;
        }
    };
    if (alphaBlend(caps)) {
        flags = (flags & ~0x1080000u) | 0x80000;
    } else {
        flags &= ~0x80000u;
        if (additive(caps)) {
            flags |= 0x1040000;
        }
    }
    set(0x400, caps.LineCaps & D3DLINECAPS_ZTEST);
    if ((caps.LineCaps & D3DLINECAPS_ZTEST) && !(caps.RasterCaps & 0x40000)) {
        flags &= ~0x8000000u;
    }
    set(0x100000, caps.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT);
    set(0x40, caps.TextureCaps & D3DPTEXTURECAPS_PERSPECTIVE);
    set(0x200000, caps.TextureOpCaps & 0xd);
    set(0x10000000, caps.MaxSimultaneousTextures > 1);
    set(0x20000, (caps.VertexShaderVersion & 0xffff) >= 0x101);
}

// S_CheckAdapterMode. Windows 0x004f11b0
bool checkMode(IDirect3D9& api, unsigned ordinal, AdapterMode& mode, bool windowed,
               const std::vector<AdapterMode>& fullscreen) {
    if (mode.Width < 1024 || mode.Height < 600 || S_GetD3DFormatColorDepth(mode.Format) < 24) {
        return false;
    }
    for (const auto& existing : fullscreen) {
        if (existing.Width == mode.Width && existing.Height == mode.Height &&
            existing.Format == mode.Format) {
            return false;
        }
    }
    auto supported = std::make_shared<AdapterModeFormats>();
    for (auto format : kBackBuffers) {
        if (SUCCEEDED(api.CheckDeviceType(ordinal, D3DDEVTYPE_HAL, mode.Format, format, windowed))) {
            supported->backBuffers.push_back(format);
        }
    }
    if (supported->backBuffers.empty()) {
        return false;
    }
    constexpr D3DFORMAT kTextures[]{
        D3DFMT_R8G8B8,   D3DFMT_A8R8G8B8,   D3DFMT_X8R8G8B8,    D3DFMT_R5G6B5,      D3DFMT_X1R5G5B5,
        D3DFMT_A1R5G5B5, D3DFMT_A4R4G4B4,   D3DFMT_R3G3B2,      D3DFMT_A8,          D3DFMT_A8R3G3B2,
        D3DFMT_X4R4G4B4, D3DFMT_A8P8,       D3DFMT_P8,          D3DFMT_L8,          D3DFMT_A8L8,
        D3DFMT_A4L4,     D3DFMT_V8U8,       D3DFMT_L6V5U5,      D3DFMT_X8L8V8U8,    D3DFMT_Q8W8V8U8,
        D3DFMT_V16U16,   D3DFMT_L16,        D3DFMT_A2B10G10R10, D3DFMT_A2R10G10B10, D3DFMT_A16B16G16R16,
        D3DFMT_G16R16,   D3DFMT_A8L8,       D3DFMT_UYVY,        D3DFMT_YUY2,        D3DFMT_DXT1,
        D3DFMT_DXT2,     D3DFMT_DXT3,       D3DFMT_DXT4,        D3DFMT_DXT5,        D3DFMT_D16_LOCKABLE,
        D3DFMT_D32,      D3DFMT_D15S1,      D3DFMT_D24S8,       D3DFMT_D16,         D3DFMT_D24X8,
        D3DFMT_D24X4S4,  D3DFMT_VERTEXDATA, D3DFMT_INDEX16,     D3DFMT_INDEX32};
    for (auto format : kTextures) {
        if (SUCCEEDED(
                api.CheckDeviceFormat(ordinal, D3DDEVTYPE_HAL, mode.Format, 0, D3DRTYPE_TEXTURE, format))) {
            supported->textures.push_back(format);
        }
    }
    if (supported->textures.empty()) {
        return false;
    }
    constexpr D3DFORMAT kDepths[]{D3DFMT_D16_LOCKABLE, D3DFMT_D32,   D3DFMT_D15S1,  D3DFMT_D24S8,
                                  D3DFMT_D16,          D3DFMT_D24X8, D3DFMT_D24X4S4};
    for (auto format : kDepths) {
        if (SUCCEEDED(api.CheckDeviceFormat(ordinal, D3DDEVTYPE_HAL, mode.Format, D3DUSAGE_DEPTHSTENCIL,
                                            D3DRTYPE_SURFACE, format)) &&
            SUCCEEDED(
                api.CheckDepthStencilMatch(ordinal, D3DDEVTYPE_HAL, mode.Format, mode.Format, format))) {
            supported->depths.push_back(format);
        }
    }
    if (supported->depths.empty()) {
        return false;
    }
    mode.formats = std::move(supported);
    return true;
}

// S_EnumAdapterModes. Windows 0x004f1440
void enumerateModes(IDirect3D9& api, unsigned ordinal, VideoAdapter& adapter,
                    const std::vector<Resolution>& sizes) {
    D3DADAPTER_IDENTIFIER9 id{};
    api.GetAdapterIdentifier(ordinal, 0, &id);
    adapter.name = id.Description;
    adapter.monitor = api.GetAdapterMonitor(ordinal);
    if (FAILED(api.GetDeviceCaps(ordinal, D3DDEVTYPE_HAL, &adapter.caps))) {
        adapter.caps = {};
    }
    if (SUCCEEDED(api.GetAdapterDisplayMode(ordinal, &adapter.desktop)) &&
        checkMode(api, ordinal, adapter.desktop, true, adapter.fullscreen)) {
        for (int displays = 1; displays <= 3; ++displays) {
            for (auto [w, h] : sizes) {
                auto width = std::int64_t(displays) * w;
                if (width > adapter.desktop.Width || h > int(adapter.desktop.Height)) {
                    continue;
                }
                auto mode = adapter.desktop;
                mode.Width = static_cast<UINT>(width);
                mode.Height = h;
                adapter.windowed.push_back(std::move(mode));
            }
        }
    }
    std::array<UINT, kBackBuffers.size()> count{};
    for (unsigned i = 0; i < count.size(); ++i) {
        count[i] = api.GetAdapterModeCount(ordinal, kBackBuffers[i]);
    }
    auto rows = *std::max_element(count.begin(), count.end());
    for (unsigned row = 0; row < rows; ++row) {
        for (unsigned i = 0; i < count.size(); ++i) {
            AdapterMode mode{};
            if (row < count[i] && SUCCEEDED(api.EnumAdapterModes(ordinal, kBackBuffers[i], row, &mode)) &&
                checkMode(api, ordinal, mode, false, adapter.fullscreen)) {
                adapter.fullscreen.push_back(std::move(mode));
            }
        }
    }
}

const AdapterMode* findMode(const VideoAdapter& adapter, const system::SystemState& settings) {
    bool windowed = (settings.videoFlags & system::VideoFlag::Windowed) != 0;
    for (const auto& mode : windowed ? adapter.windowed : adapter.fullscreen) {
        if (mode.Width == unsigned(settings.width) && mode.Height == unsigned(settings.height) &&
            (windowed || S_GetD3DFormatColorDepth(mode.Format) == settings.depth)) {
            return &mode;
        }
    }
    return nullptr;
}
}

// S_EnumerateVideoAdapters. Windows 0x004f1910 | Linux SDL enumerates its displays separately.
AdapterCatalog::AdapterCatalog(const vfs::AssetStore& assets) : api(Direct3DCreate9(D3D_SDK_VERSION)) {
    if (!api) {
        return;
    }
    const auto sizes = loadResolutions(assets);
    adapters.resize(api->GetAdapterCount());
    for (unsigned i = 0; i < adapters.size(); ++i) {
        enumerateModes(*api, i, adapters[i], sizes);
    }
}

AdapterCatalog::~AdapterCatalog() {
    if (api) {
        api->Release();
    }
}

// Windows 0x004f2020 | Linux 0x08199870
bool S_ApplyDefault3DSettings(system::SystemState& settings, const AdapterCatalog& catalog) {
    if (unsigned(settings.adapterOrdinal) < catalog.adapters.size()) {
        const auto& current = catalog.adapters[settings.adapterOrdinal];
        if (current.name == settings.adapterName) {
            if (auto mode = findMode(current, settings)) {
                settings.videoMode = mode->Format;
                return true;
            }
        }
    }
    settings.adapterName.clear();
    int best = -1;
    for (unsigned i = 0; i < catalog.adapters.size(); ++i) {
        const auto& a = catalog.adapters[i];
        int score = scoreAdapter(a.caps);
        if (score <= best) {
            continue;
        }
        if (auto mode = findMode(a, settings)) {
            best = score;
            settings.adapterOrdinal = i;
            settings.videoMode = mode->Format;
        }
    }
    if (best < 0) {
        return false;
    }
    const auto& selected = catalog.adapters[settings.adapterOrdinal];
    settings.adapterName = selected.name;
    setDefaultFlags(settings.renderFlags, selected.caps);
    return true;
}

bool S_ApplyDefault3DSettings(system::SystemState& settings, const vfs::AssetStore& assets) {
    return S_ApplyDefault3DSettings(settings, AdapterCatalog(assets));
}
} // namespace x3fl::video
