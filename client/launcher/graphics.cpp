#include "../../video/win_video_mode.hpp"
#include "dialogs.hpp"
#include "resources.h"

#include <cstdio>

namespace x3fl::client::launcher {

namespace RenderFlag = system::RenderFlag;
namespace RenderFlag2 = system::RenderFlag2;
namespace VideoFlag = system::VideoFlag;

namespace {
enum Control {
    Resolution = 1003,
    FilteringLevel = 1004,
    Adapter = 1005,
    Samples = 1006,
    TextureQuality = 1076,
    Defaults = 1101,
    Antialias = 1222,
    Anisotropic = 1241,
    Glow = 1242,
    ShaderQuality = 1245,
    Lights = 1254,
    ShipColors = 1255,
    VertexOptimizations = 1256,
    ManualCodecs = 1258,
    ViewDistance = 1260,
    WindowMode = 1261
};

constexpr int kPage = 1912;

int selection(HWND dialog, int id) {
    return static_cast<int>(SendDlgItemMessageA(dialog, id, CB_GETCURSEL, 0, 0));
}

void select(HWND dialog, int id, int row) {
    SendDlgItemMessageA(dialog, id, CB_SETCURSEL, row, 0);
}

void clear(HWND dialog, int id) {
    SendDlgItemMessageA(dialog, id, CB_RESETCONTENT, 0, 0);
}

void append(HWND dialog, int id, const char* name) {
    SendDlgItemMessageA(dialog, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
}

bool checked(HWND dialog, int id) {
    return IsDlgButtonChecked(dialog, id) == BST_CHECKED;
}

void check(HWND dialog, int id, bool value) {
    CheckDlgButton(dialog, id, value ? BST_CHECKED : BST_UNCHECKED);
}

void enable(HWND dialog, int id, bool value) {
    EnableWindow(GetDlgItem(dialog, id), value);
}

void addLabels(HWND dialog, int id, const Context& ui, int text, int count) {
    clear(dialog, id);
    for (int i = 0; i < count; ++i) {
        append(dialog, id, Win_UTF8ToANSI(ui.texts.get(kPage, text + i)).c_str());
    }
}

const video::VideoAdapter* selectedAdapter(HWND dialog, const Context& ui) {
    int row = selection(dialog, Adapter);
    return row < 0 || std::size_t(row) >= ui.video.adapters.size() ? nullptr : &ui.video.adapters[row];
}

// Win_PopulateVideoAdapterCombo. Windows 0x004fa0b0 | Linux uses SDL video settings.
void populateAdapters(HWND dialog, const Context& ui) {
    clear(dialog, Adapter);
    for (std::size_t i = 0; i < ui.video.adapters.size(); ++i) {
        const auto& a = ui.video.adapters[i];
        append(dialog, Adapter, a.name.c_str());
        if (ui.settings.adapterOrdinal == int(i) && ui.settings.adapterName == a.name) {
            select(dialog, Adapter, int(i));
        }
    }
    if (selection(dialog, Adapter) == CB_ERR) {
        select(dialog, Adapter, 0);
    }
}

// Win_PopulateWindowModeCombo. Windows 0x004fabc0 | Linux has no corresponding dialog.
void populateWindowModes(HWND dialog, const Context& ui) {
    clear(dialog, WindowMode);
    for (int id : {1096, 1095, 20001}) {
        append(dialog, WindowMode, Win_UTF8ToANSI(ui.texts.get(kPage, id)).c_str());
    }
    auto flags = ui.settings.videoFlags;
    select(dialog, WindowMode,
           (flags & VideoFlag::BorderlessWindow) ? 2
           : (flags & VideoFlag::Windowed)       ? 1
                                                 : 0);
}

// Win_PopulateResolutionCombo. Windows 0x004fa8f0 | Linux has no corresponding dialog.
void populateResolutions(HWND dialog, const Context& ui) {
    clear(dialog, Resolution);
    auto* a = selectedAdapter(dialog, ui);
    if (!a) {
        return;
    }
    const auto& modes = selection(dialog, WindowMode) == 0 ? a->fullscreen : a->windowed;
    const auto& s = ui.settings;
    int selected = 0;
    for (std::size_t i = 0; i < modes.size(); ++i) {
        const auto& mode = modes[i];
        char text[96];
        std::snprintf(text, sizeof(text), "%d x %d x %d", int(mode.Width), int(mode.Height),
                      video::S_GetD3DFormatColorDepth(mode.Format));
        append(dialog, Resolution, text);
        if (s.width == int(mode.Width) && s.height == int(mode.Height) &&
            s.videoMode == unsigned(mode.Format) && selection(dialog, Resolution) == CB_ERR) {
            selected = int(i);
            select(dialog, Resolution, selected);
        }
    }
    if (!modes.empty()) {
        select(dialog, Resolution, selected);
    }
}

// Win_PopulateViewDistanceCombo, Win_PopulateTextureQualityCombo and Win_PopulateShaderQualityCombo.
// Windows 0x004fa1b0, 0x004fa280, 0x004fa400 | Linux has no corresponding dialog.
void populateQuality(HWND dialog, const Context& ui) {
    const auto& s = ui.settings;
    addLabels(dialog, ViewDistance, ui, 10000, 4);
    select(dialog, ViewDistance, unsigned(s.viewDistance) >= 4 ? 2 : s.viewDistance);
    addLabels(dialog, TextureQuality, ui, 10000, 3);
    select(dialog, TextureQuality, unsigned(s.textureQuality) > 2 ? 2 : s.textureQuality);
    addLabels(dialog, ShaderQuality, ui, 10000, 3);
    select(dialog, ShaderQuality, unsigned(s.shaderQuality) > 2 ? 2 : s.shaderQuality);
}

void checkShaderOptions(HWND dialog, const system::SystemState& s) {
    const bool high = selection(dialog, ShaderQuality) == 2;
    for (int id : {Lights, ShipColors, Glow}) {
        enable(dialog, id, high);
    }
    check(dialog, Lights, high && !(s.renderFlags2 & RenderFlag2::DisableDynamicLights));
    check(dialog, ShipColors, high && !(s.renderFlags2 & RenderFlag2::DisableShipColorVariations));
    check(dialog, Glow, high && (s.renderFlags2 & RenderFlag2::GlowFilter));
}

void checkMultisampling(HWND dialog, const system::SystemState& s, bool fullscreen) {
    enable(dialog, Antialias, fullscreen);
    bool active = fullscreen && (s.renderFlags & RenderFlag::Antialiasing);
    check(dialog, Antialias, active);
    enable(dialog, Samples, active);
}

// Win_PopulateAntialiasingCombo. Windows 0x004fa580 | Linux has no corresponding dialog.
void populateMultisampling(HWND dialog, const Context& ui) {
    auto ordinal = selection(dialog, Adapter);
    int count = 0;
    if (ordinal >= 0 && ui.video.api) {
        for (int n = 8; n >= 2; n -= 2) {
            auto type = static_cast<D3DMULTISAMPLE_TYPE>(n);
            auto supports = [&](D3DFORMAT format) {
                return SUCCEEDED(ui.video.api->CheckDeviceMultiSampleType(ordinal, D3DDEVTYPE_HAL, format,
                                                                          FALSE, type, nullptr));
            };
            // ORIGINAL_BEHAVIOR: All lower levels are listed once the highest supported pair succeeds.
            if (supports(D3DFMT_A8R8G8B8) && supports(D3DFMT_D24X8)) {
                count = n / 2;
                break;
            }
        }
    }
    addLabels(dialog, Samples, ui, 11000, count);
    auto n = ui.settings.antialias;
    // ORIGINAL_BUG: An index equal to count passes validation and leaves the combo unselected.
    select(dialog, Samples, n < 0 || n > count ? 0 : n);
}

// Win_PopulateTextureFilterCombo. Windows 0x004fa770 | Linux has no corresponding dialog.
void populateFiltering(HWND dialog, const Context& ui) {
    int count = 0;
    auto* a = selectedAdapter(dialog, ui);
    if (a && (a->caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC)) {
        switch (a->caps.MaxAnisotropy) {
        case 4:
            count = 2;
            break;
        case 8:
            count = 3;
            break;
        case 16:
            count = 4;
            break;
        default:
            count = 1;
            break;
        }
    }
    addLabels(dialog, FilteringLevel, ui, 12000, count);
    int n = ui.settings.anisotropic;
    select(dialog, FilteringLevel, n < 0 || n > count ? 1 : n);
}

void refresh(HWND dialog, Context& ui, bool reset) {
    auto& s = ui.settings;
    if (reset || !video::S_ApplyDefault3DSettings(s, ui.video)) {
        s.S_ResetVideoDefaultsFromHardware();
        video::S_ApplyDefault3DSettings(s, ui.video);
    }
    if (!reset) {
        populateWindowModes(dialog, ui);
    }
    checkMultisampling(dialog, s,
                       reset ? !(s.videoFlags & VideoFlag::Windowed) : selection(dialog, WindowMode) == 0);
    bool filtering = (s.renderFlags2 & RenderFlag2::AnisotropicFiltering) != 0;
    if (reset) {
        auto* a = selectedAdapter(dialog, ui);
        filtering = filtering && a && (a->caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC);
        if (!filtering) {
            s.renderFlags2 &= ~RenderFlag2::AnisotropicFiltering;
        }
    }
    check(dialog, Anisotropic, filtering);
    enable(dialog, FilteringLevel, filtering);
    populateQuality(dialog, ui);
    checkShaderOptions(dialog, s);
    check(dialog, VertexOptimizations, (s.renderFlags2 & RenderFlag2::DisableVertexSizeOptimizations) != 0);
    check(dialog, ManualCodecs, (s.renderFlags2 & RenderFlag2::DisableManualCodecControl) != 0);
    populateAdapters(dialog, ui);
    if (selection(dialog, Adapter) != CB_ERR) {
        populateResolutions(dialog, ui);
    }
    populateMultisampling(dialog, ui);
    populateFiltering(dialog, ui);
}

void apply(HWND dialog, Context& ui) {
    auto& s = ui.settings;
    s.adapterOrdinal = selection(dialog, Adapter);
    auto* a = selectedAdapter(dialog, ui);
    if (a) {
        s.adapterName = a->name;
    }
    s.viewDistance = selection(dialog, ViewDistance);
    setFlag(s.renderFlags, RenderFlag::AutomaticQualityControl, s.viewDistance <= 0);
    s.textureQuality = selection(dialog, TextureQuality);
    s.shaderQuality = selection(dialog, ShaderQuality);
    s.antialias = selection(dialog, Samples);
    s.anisotropic = selection(dialog, FilteringLevel);
    int window = selection(dialog, WindowMode);
    if (window >= 0 && window <= 2) {
        setFlag(s.videoFlags, VideoFlag::Windowed, window != 0);
        setFlag(s.videoFlags, VideoFlag::BorderlessWindow, window == 2);
        if (a) {
            const auto& modes = window ? a->windowed : a->fullscreen;
            int row = selection(dialog, Resolution);
            if (row >= 0 && std::size_t(row) < modes.size()) {
                const auto& mode = modes[row];
                s.width = std::int16_t(mode.Width);
                s.height = std::int16_t(mode.Height);
                s.depth = std::int16_t(video::S_GetD3DFormatColorDepth(mode.Format));
                s.videoMode = unsigned(mode.Format);
            }
        }
    }
    clear(dialog, Resolution);
    setFlag(s.renderFlags, RenderFlag::Antialiasing, checked(dialog, Antialias));
    setFlag(s.renderFlags2, RenderFlag2::AnisotropicFiltering, checked(dialog, Anisotropic));
    setFlag(s.renderFlags2, RenderFlag2::GlowFilter, checked(dialog, Glow));
    setFlag(s.renderFlags2, RenderFlag2::DisableShipColorVariations, !checked(dialog, ShipColors));
    setFlag(s.renderFlags2, RenderFlag2::DisableDynamicLights, !checked(dialog, Lights));
    setFlag(s.renderFlags2, RenderFlag2::DisableVertexSizeOptimizations,
            checked(dialog, VertexOptimizations));
    setFlag(s.renderFlags2, RenderFlag2::DisableManualCodecControl, checked(dialog, ManualCodecs));
}
} // namespace

// Win_GraphicsSettingsDialogProc. Windows 0x004fad50 | Linux uses SDL configuration.
INT_PTR CALLBACK Win_GraphicsSettingsDialogProc(HWND dialog, UINT message, WPARAM param, LPARAM value) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrA(dialog, DWLP_USER, value);
        auto& ui = context(dialog);
        refresh(dialog, ui, false);
        localize(dialog, ui, kPage, IDD_GRAPHICS,
                 {1250, 1219, 20000, 1220, 1251, 1259, 1248, 1247, 1252, Antialias, Anisotropic, Glow, Lights,
                  ShipColors, 1257, VertexOptimizations, ManualCodecs, Defaults});
        setLabel(dialog, IDOK, ui, kPage, 1102);
        setLabel(dialog, IDCANCEL, ui, kPage, 1103);
        return TRUE;
    }
    if (message != WM_COMMAND) {
        return FALSE;
    }
    auto& ui = context(dialog);
    switch (LOWORD(param)) {
    case Adapter:
        // ORIGINAL_BUG: Changing adapter here only rebuilds the resolutions. The AA and AF lists retain their old caps.
        if (HIWORD(param) == CBN_SELCHANGE) {
            populateResolutions(dialog, ui);
        }
        break;
    case WindowMode:
        if (HIWORD(param) == CBN_SELCHANGE) {
            populateAdapters(dialog, ui);
            populateResolutions(dialog, ui);
            checkMultisampling(dialog, ui.settings, selection(dialog, WindowMode) == 0);
        }
        break;
    case ShaderQuality:
        if (HIWORD(param) == CBN_SELCHANGE) {
            checkShaderOptions(dialog, ui.settings);
        }
        break;
    case Antialias:
        enable(dialog, Samples, checked(dialog, Antialias));
        break;
    case Anisotropic:
        enable(dialog, FilteringLevel, checked(dialog, Anisotropic));
        break;
    case Defaults:
        // ORIGINAL_BUG: Reset modifies live settings immediately. Cancel later closes the dialog with those defaults intact.
        refresh(dialog, ui, true);
        break;
    case IDOK:
        apply(dialog, ui);
        EndDialog(dialog, 1);
        return TRUE;
    case IDCANCEL:
        EndDialog(dialog, 0);
        return TRUE;
    }
    return FALSE;
}

} // namespace x3fl::client::launcher
