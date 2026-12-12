#include "win_video_mode.hpp"

#include "video/bitmap.hpp"

#include <algorithm>
#include <array>

namespace x3fl::video {

namespace RenderFlag = system::RenderFlag;

// Windows 0x004f0f30
int S_GetD3DFormatColorDepth(D3DFORMAT format) {
    switch (format) {
    case D3DFMT_R8G8B8:
        return 24;
    case D3DFMT_X8R8G8B8:
    case D3DFMT_A8R8G8B8:
        return 32;
    case D3DFMT_R5G6B5:
    case D3DFMT_X1R5G5B5:
    case D3DFMT_A1R5G5B5:
    case D3DFMT_A4R4G4B4:
    case D3DFMT_X4R4G4B4:
        return 16;
    default:
        return 0;
    }
}

// Texture format selection in S_Create3DDevice. Windows 0x004f2370 | Linux sets fixed depths in 0x0816d1f0.
void selectTextureDepths(IDirect3DDevice9& device, TextureLoader& textures, system::SystemState& settings) {
    textures.imageDevice = &device;
    textures.deviceSettings = &settings;
    D3DDEVICE_CREATION_PARAMETERS params{};
    D3DDISPLAYMODE mode{};
    IDirect3D9* d3d{};
    if (FAILED(device.GetCreationParameters(&params)) || FAILED(device.GetDisplayMode(0, &mode)) ||
        FAILED(device.GetDirect3D(&d3d))) {
        return;
    }

    struct Candidate {
        D3DFORMAT format;
        int bits;
        bool alpha;
    };

    // The order in the mode's supported-format table breaks equal-depth ties.
    constexpr Candidate kFormats[]{
        {D3DFMT_R8G8B8, 24, false},     {D3DFMT_A8R8G8B8, 32, true},      {D3DFMT_X8R8G8B8, 32, false},
        {D3DFMT_R5G6B5, 16, false},     {D3DFMT_X1R5G5B5, 16, false},     {D3DFMT_A1R5G5B5, 16, true},
        {D3DFMT_A4R4G4B4, 16, true},    {D3DFMT_R3G3B2, 8, false},        {D3DFMT_A8, 8, true},
        {D3DFMT_A8R3G3B2, 16, true},    {D3DFMT_X4R4G4B4, 16, false},     {D3DFMT_P8, 16, true},
        {D3DFMT_L8, 8, true},           {D3DFMT_A8L8, 16, true},          {D3DFMT_V8U8, 8, true},
        {D3DFMT_L6V5U5, 8, true},       {D3DFMT_X8L8V8U8, 16, true},      {D3DFMT_Q8W8V8U8, 16, true},
        {D3DFMT_V16U16, 16, true},      {D3DFMT_L16, 16, true},           {D3DFMT_A2B10G10R10, 32, true},
        {D3DFMT_A2R10G10B10, 32, true}, {D3DFMT_A16B16G16R16, 32, false}, {D3DFMT_G16R16, 32, false},
        {D3DFMT_UYVY, 16, true},        {D3DFMT_YUY2, 16, true},          {D3DFMT_DXT1, 16, false},
        {D3DFMT_DXT2, 16, true},        {D3DFMT_DXT3, 16, true},          {D3DFMT_DXT4, 16, true},
        {D3DFMT_DXT5, 16, true},        {D3DFMT_D16_LOCKABLE, 16, false}, {D3DFMT_D32, 32, false},
        {D3DFMT_D15S1, 16, false},      {D3DFMT_D24S8, 8, false},         {D3DFMT_D16, 16, false},
        {D3DFMT_D24X8, 32, false},      {D3DFMT_D24X4S4, 32, false}};
    int color = 0;
    int alpha = 0;
    D3DFORMAT rgbFormat{};
    D3DFORMAT rgbaFormat{};
    for (const auto& candidate : kFormats) {
        if (FAILED(d3d->CheckDeviceFormat(params.AdapterOrdinal, params.DeviceType, mode.Format, 0,
                                          D3DRTYPE_TEXTURE, candidate.format))) {
            continue;
        }
        auto& selected = candidate.alpha ? alpha : color;
        if (candidate.bits > selected) {
            selected = candidate.bits;
            (candidate.alpha ? rgbaFormat : rgbFormat) = candidate.format;
        }
        if (color == 32 && alpha == 32) {
            break;
        }
    }
    d3d->Release();
    if (color || alpha) {
        textures.rgbDepth = color ? color : alpha;
        textures.rgbaDepth = alpha ? alpha : color;
        textures.rgbFormat = color ? rgbFormat : rgbaFormat;
        textures.rgbaFormat = alpha ? rgbaFormat : rgbFormat;
        if (color && !alpha) {
            settings.renderFlags |= RenderFlag::DisableTextureAlpha;
        }
    }
}

namespace {
constexpr std::array kColorFormats{D3DFMT_X1R5G5B5, D3DFMT_R5G6B5, D3DFMT_X8R8G8B8, D3DFMT_A8R8G8B8};
} // namespace

// S_CheckAdapterMode and presentation block of S_Create3DDevice. Windows 0x004f11b0, 0x004f2370
bool S_CheckAdapterMode(IDirect3D9& d3d, unsigned adapter, HWND window, const system::SystemState& settings,
                        D3DPRESENT_PARAMETERS& pp) {
    D3DDISPLAYMODE desktop{};
    if (FAILED(d3d.GetAdapterDisplayMode(adapter, &desktop))) {
        return false;
    }
    bool windowed = (settings.videoFlags & system::VideoFlag::Windowed) != 0;
    auto displayFormat = desktop.Format;
    if (!windowed && settings.videoMode) {
        displayFormat = D3DFORMAT(settings.videoMode);
    }

    int count = 0;
    D3DFORMAT color = D3DFMT_UNKNOWN;
    D3DFORMAT single = D3DFMT_UNKNOWN;
    for (auto format : kColorFormats) {
        if (FAILED(d3d.CheckDeviceType(adapter, D3DDEVTYPE_HAL, displayFormat, format, windowed))) {
            continue;
        }
        single = format;
        ++count;
        if (format != D3DFMT_A8R8G8B8 || color != D3DFMT_UNKNOWN) {
            color = format;
        }
    }
    if (count == 1) {
        color = single;
    }
    if (color == D3DFMT_UNKNOWN) {
        return false;
    }

    struct Depth {
        D3DFORMAT format;
        int bits;
        int stencil;
    };

    constexpr Depth kDepths[]{{D3DFMT_D16_LOCKABLE, 16, 0}, {D3DFMT_D32, 32, 0}, {D3DFMT_D15S1, 15, 1},
                              {D3DFMT_D24S8, 24, 8},        {D3DFMT_D16, 16, 0}, {D3DFMT_D24X8, 24, 0},
                              {D3DFMT_D24X4S4, 24, 4}};
    D3DFORMAT depth = D3DFMT_UNKNOWN;
    int bits = 0;
    for (const auto& d : kDepths) {
        if (FAILED(d3d.CheckDeviceFormat(adapter, D3DDEVTYPE_HAL, displayFormat, D3DUSAGE_DEPTHSTENCIL,
                                         D3DRTYPE_SURFACE, d.format)) ||
            FAILED(d3d.CheckDepthStencilMatch(adapter, D3DDEVTYPE_HAL, displayFormat, color, d.format))) {
            continue;
        }
        if (d.bits > bits || (d.bits == bits && !d.stencil)) {
            depth = d.format;
            bits = d.bits;
        }
        if (d.format == D3DFMT_D32) {
            break;
        }
    }
    if (depth == D3DFMT_UNKNOWN) {
        return false;
    }
    pp = {};
    pp.hDeviceWindow = window;
    pp.Windowed = windowed;
    pp.BackBufferWidth = settings.width;
    pp.BackBufferHeight = settings.height;
    pp.BackBufferCount = 1;
    pp.BackBufferFormat = color;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = depth;
    pp.Flags = D3DPRESENTFLAG_DISCARD_DEPTHSTENCIL | (windowed ? D3DPRESENTFLAG_LOCKABLE_BACKBUFFER : 0);
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (settings.renderFlags & RenderFlag::Antialiasing) {
        auto requested = D3DMULTISAMPLE_TYPE(
            settings.antialias >= 1 && settings.antialias <= 3 ? 2 + 2 * settings.antialias : 2);
        // ORIGINAL_BUG: Both tests use fullscreen and D24X8 even for a window with another depth format.
        for (auto samples : {requested, D3DMULTISAMPLE_2_SAMPLES}) {
            if (SUCCEEDED(d3d.CheckDeviceMultiSampleType(adapter, D3DDEVTYPE_HAL, color, FALSE, samples,
                                                         nullptr)) &&
                SUCCEEDED(d3d.CheckDeviceMultiSampleType(adapter, D3DDEVTYPE_HAL, D3DFMT_D24X8, FALSE,
                                                         samples, nullptr))) {
                pp.MultiSampleType = samples;
                break;
            }
        }
    }
    return true;
}

} // namespace x3fl::video
