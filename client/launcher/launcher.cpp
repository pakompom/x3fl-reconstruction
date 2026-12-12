#include "../../game/profile.hpp"
#include "dialogs.hpp"
#include "resources.h"

#include <string>
#include <xinput.h>

namespace x3fl::client::launcher {
namespace {
struct MainDialog {
    Context& ui;
    HMODULE xinput{};
    using ReadPad = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
    ReadPad readPad{};
    bool padConnected{};

    ~MainDialog() {
        if (xinput) {
            FreeLibrary(xinput);
        }
    }
};

// ORIGINAL_DEVIATION: Use native buttons and text hints instead of loading bitmaps
// from the retail executable and scaling them with a separate image library.
void labelActions(HWND dialog, const MainDialog& state) {
    auto label = [&](int id, const char* hint, const char* fallback) {
        auto text = state.ui.texts.find(1910, id).value_or(fallback);
        std::string caption = state.padConnected ? hint : "";
        caption += Win_UTF8ToANSI(text);
        SetDlgItemTextA(dialog, id, caption.c_str());
    };
    label(IDOK, "[A] ", "Play");
    label(IDCANCEL, "[B] ", "Cancel");
}

// Windows 0x004fc660
bool Win_ConfirmLauncherVersionMismatch(HWND dialog, const Context& ui) {
    auto version = ui.texts.find(1910, ui.settings.language, 10001);
    if (!version || *version == gameProfile().version) {
        return true;
    }
    const auto message = Win_UTF8ToANSI(ui.texts.get(1910, 10003));
    const auto title = Win_UTF8ToANSI(ui.texts.get(1910, 10002));
    return MessageBoxA(dialog, message.c_str(), title.c_str(), MB_YESNO | MB_ICONEXCLAMATION) == IDYES;
}

// Windows 0x004fc7a0
void Win_ReadLauncherCheckboxes(HWND dialog, system::SystemState& s) {
    auto checked = [&](int id) { return IsDlgButtonChecked(dialog, id) == BST_CHECKED; };
    setFlag(s.profilingFlags, system::ProfilingFlag::IgnoreSavedSettings, checked(1108));
    // The disabled benchmark option and the absent control 1110 both read as unchecked.
    s.profilingFlags &= ~(system::ProfilingFlag::Benchmark | 0x20u);
    setFlag(s.soundFlags, audio::DeviceFlag::EaxRequested, checked(1241));
}

// Win_FinishLauncherDialog and Win_DeleteProductRegistryKey. Windows 0x004fc870, 0x004d7500
void finish(HWND dialog, Context& ui) {
    if (!Win_ConfirmLauncherVersionMismatch(dialog, ui)) {
        return;
    }
    auto& s = ui.settings;
    Win_ReadLauncherCheckboxes(dialog, s);
    if (s.profilingFlags & system::ProfilingFlag::IgnoreSavedSettings) {
        HKEY software{};
        if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\EGOSOFT", 0, KEY_READ, &software) == ERROR_SUCCESS) {
            RegDeleteKeyA(software, gameProfile().name);
            RegCloseKey(software);
        }
        s.S_InitDefaultPlatformSettings();
    } else {
        s.S_SaveRegistrySettings(ui.userDirectory);
    }
    EndDialog(dialog, IDOK);
}

// Windows 0x004fc8d0. Linux runs the configuration Story without a Win32 launcher.
INT_PTR CALLBACK Win_LauncherDialogProc(HWND dialog, UINT message, WPARAM param, LPARAM value) {
    if (message == WM_INITDIALOG) {
        auto& state = *reinterpret_cast<MainDialog*>(value);
        SetWindowLongPtrA(dialog, DWLP_USER, value);
        auto& ui = state.ui;
        CheckDlgButton(dialog, 1108, BST_UNCHECKED);
        CheckDlgButton(dialog, 1241,
                       ui.settings.soundFlags & audio::DeviceFlag::EaxRequested ? BST_CHECKED
                                                                                : BST_UNCHECKED);
        EnableWindow(GetDlgItem(dialog, 1242), !ui.assets.directoryEntries(gamePath("mods/*.cat")).empty());
        SetDlgItemTextA(dialog, IDD_LAUNCHER, gameProfile().title);
        localize(dialog, ui, 1910, 0, {IDD_LAUNCHER, 1197, 1199, 1201, 1242, 1241, 1108});
        labelActions(dialog, state);
        ui.systemTimer = 12;
        if (state.readPad) {
            SetTimer(dialog, 42, 100, nullptr);
        }
        SetFocus(GetDlgItem(dialog, IDOK));
        return FALSE;
    }
    auto state = reinterpret_cast<MainDialog*>(GetWindowLongPtrA(dialog, DWLP_USER));
    if (!state) {
        return FALSE;
    }
    auto& ui = state->ui;
    if (message == WM_USER + 1) {
        ui.systemTimer = 12;
    } else if (message == WM_TIMER && param == 42 && state->readPad && IsWindowEnabled(dialog)) {
        XINPUT_STATE pad{};
        bool connected = state->readPad(0, &pad) == ERROR_SUCCESS;
        if (connected != state->padConnected) {
            state->padConnected = connected;
            labelActions(dialog, *state);
        }
        if (connected && (pad.Gamepad.wButtons & XINPUT_GAMEPAD_B)) {
            EndDialog(dialog, 0);
        } else if (connected && (pad.Gamepad.wButtons & XINPUT_GAMEPAD_A)) {
            finish(dialog, ui);
        }
    } else if (message == WM_COMMAND) {
        int page{};
        DLGPROC proc{};
        switch (LOWORD(param)) {
        case IDOK:
            finish(dialog, ui);
            break;
        case IDCANCEL:
            EndDialog(dialog, 0);
            break;
        case 1197:
            page = IDD_GRAPHICS;
            proc = Win_GraphicsSettingsDialogProc;
            break;
        case 1199:
            page = IDD_CONTROLLER;
            proc = Win_ControllerDialogProc;
            break;
        case 1201:
            page = IDD_CAPTURE_FOLDER;
            proc = Win_CaptureFolderDialogProc;
            break;
        case 1242:
            page = IDD_MODS;
            proc = Win_ModSelectionDialogProc;
            break;
        }
        // Win_ShowCaptureFolder/GraphicsSettings/Controller/ModSelectionDialog. Windows 0x004f9f40 through 0x004fa000.
        if (proc) {
            DialogBoxParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(page), dialog, proc,
                            reinterpret_cast<LPARAM>(&ui));
        }
    }
    return FALSE;
}
}

Context& context(HWND dialog) {
    return *reinterpret_cast<Context*>(GetWindowLongPtrA(dialog, DWLP_USER));
}

// Win_UTF8ToANSI. Windows 0x004f9c60
std::string Win_UTF8ToANSI(std::string_view value) {
    if (value.empty()) {
        return {};
    }
    auto length = static_cast<int>(value.size());
    auto count = MultiByteToWideChar(CP_UTF8, 0, value.data(), length, nullptr, 0);
    std::wstring wide(count, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.data(), length, wide.data(), count);
    auto bytes = WideCharToMultiByte(CP_ACP, 0, wide.data(), count, nullptr, 0, "*", nullptr);
    std::string result(bytes, '\0');
    WideCharToMultiByte(CP_ACP, 0, wide.data(), count, result.data(), bytes, "*", nullptr);
    return result;
}

void setLabel(HWND dialog, int control, const Context& ui, int page, int entry) {
    if (auto text = ui.texts.find(page, entry); text && !text->empty()) {
        auto title = Win_UTF8ToANSI(*text);
        SetWindowTextA(control ? GetDlgItem(dialog, control) : dialog, title.c_str());
    }
}

void localize(HWND dialog, const Context& ui, int page, int title, std::initializer_list<int> controls) {
    for (auto id : controls) {
        setLabel(dialog, id, ui, page, id);
    }
    if (title) {
        setLabel(dialog, 0, ui, page, title);
    }
}

void setFlag(std::uint32_t& word, std::uint32_t mask, bool enabled) {
    if (enabled) {
        word |= mask;
    } else {
        word &= ~mask;
    }
}

bool show(Context& ui) {
    MainDialog state{ui};
    state.xinput = LoadLibraryA("xinput1_3.dll");
    if (state.xinput) {
        state.readPad = reinterpret_cast<MainDialog::ReadPad>(GetProcAddress(state.xinput, "XInputGetState"));
    }
    auto result = DialogBoxParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(IDD_LAUNCHER), nullptr,
                                  Win_LauncherDialogProc, reinterpret_cast<LPARAM>(&state));
    if (result == -1) {
        MessageBoxA(nullptr, "Could not open the launcher.", "X3 Engine Reconstruction", MB_ICONERROR);
    }
    return result == IDOK;
}
} // namespace x3fl::client::launcher
