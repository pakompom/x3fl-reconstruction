#include "../../system/native_memory.hpp"
#include "dialogs.hpp"
#include "resources.h"
#define DIRECTINPUT_VERSION 0x0800
#include <cstring>
#include <dinput.h>

namespace x3fl::client::launcher {

namespace InputFlag = system::InputFlag;
namespace RenderFlag2 = system::RenderFlag2;

namespace {
enum Control {
    Device = 1076,
    ForceFeedback = 1172,
    Throttle = 1185,
    Rudder = 1186,
    Pov = 1188,
    Joypad = 1241,
    Layout = 1242
};

constexpr int kPage = 1914;

GUID* itemGuid(HWND combo, int row) {
    auto data = SendMessageA(combo, CB_GETITEMDATA, row, 0);
    return data == CB_ERR ? nullptr : reinterpret_cast<GUID*>(data);
}

// Win_AddControllerToCombo. Windows 0x004fce90 | Linux uses SDL joystick enumeration.
BOOL CALLBACK addController(const DIDEVICEINSTANCEA* info, void* context) {
    auto combo = static_cast<HWND>(context);
    auto* guid = static_cast<GUID*>(system::allocateMemory(sizeof(GUID), 0));
    if (!guid) {
        return DIENUM_CONTINUE;
    }
    *guid = info->guidInstance;
    auto name = reinterpret_cast<LPARAM>(info->tszProductName);
    SendMessageA(combo, CB_ADDSTRING, 0, name);
    // ORIGINAL_BUG: Enumeration looks up the product-name prefix after row zero. Identical
    // names can attach the new GUID to an earlier row and leave the appended row empty.
    auto row = SendMessageA(combo, CB_FINDSTRING, 0, name);
    if (row != CB_ERR) {
        if (auto* old = itemGuid(combo, static_cast<int>(row))) {
            system::freeMemory(old, 0, system::kExternalMemory);
        }
        SendMessageA(combo, CB_SETITEMDATA, row, reinterpret_cast<LPARAM>(guid));
    } else {
        system::freeMemory(guid, 0, system::kExternalMemory);
    }
    return DIENUM_CONTINUE;
}

// Win_FindComboItemByData. Windows 0x004f9ee0 | Linux has no corresponding dialog.
void selectGain(HWND dialog, int gain) {
    auto combo = GetDlgItem(dialog, ForceFeedback);
    auto count = static_cast<short>(SendMessageA(combo, CB_GETCOUNT, 0, 0));
    int row = 0;
    while (row < count && SendMessageA(combo, CB_GETITEMDATA, row, 0) != gain) {
        ++row;
    }
    SendMessageA(combo, CB_SETCURSEL, row < count ? row : -1, 0);
}

// Win_ResetControllerDialogDefaults. Windows 0x004fcf00 | Linux has no corresponding dialog.
void displaySettings(HWND dialog, const system::SystemState& s, bool defaults) {
    selectGain(dialog, defaults ? 2 : s.forceFeedbackGain);
    auto check = [dialog](int id, bool on) { CheckDlgButton(dialog, id, on ? BST_CHECKED : BST_UNCHECKED); };
    check(Throttle, defaults || (s.ioRequirements & InputFlag::UseThrottle));
    check(Pov, defaults || (s.ioRequirements & InputFlag::UsePovHat));
    check(Rudder, defaults || (s.ioRequirements & InputFlag::UseRudder));
    check(Joypad, !defaults && (s.ioRequirements & InputFlag::UseAsGamepad));
    check(Layout, (s.renderFlags2 & RenderFlag2::HideGamepadLayout) == 0);
}

void populate(HWND dialog, Context& ui) {
    auto combo = GetDlgItem(dialog, Device);
    auto gain = GetDlgItem(dialog, ForceFeedback);
    IDirectInput8A* input{};
    HRESULT hr = DirectInput8Create(GetModuleHandleA(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8A,
                                    reinterpret_cast<void**>(&input), nullptr);
    EnableWindow(combo, hr == DI_OK);
    EnableWindow(gain, hr == DI_OK);
    if (hr != DI_OK) {
        return;
    }
    bool savedDevice = false;
    if (input->EnumDevices(DI8DEVCLASS_GAMECTRL, addController, combo, DIEDFL_ATTACHEDONLY) == DI_OK) {
        auto count = SendMessageA(combo, CB_GETCOUNT, 0, 0);
        if (count > 0) {
            SendMessageA(combo, CB_SETCURSEL, 0, 0);
        }
        for (int i = 0; i < count; ++i) {
            const auto* guid = itemGuid(combo, i);
            if (guid && !std::memcmp(guid, ui.settings.joystickGuid.data(), sizeof(GUID))) {
                SendMessageA(combo, CB_SETCURSEL, i, 0);
                savedDevice = true;
            }
        }
    }
    input->Release();
    for (int i = 0; i < 3; ++i) {
        auto name = Win_UTF8ToANSI(ui.texts.get(kPage, 10000 + i));
        auto label = reinterpret_cast<LPARAM>(name.c_str());
        SendMessageA(gain, CB_ADDSTRING, 0, label);
        auto row = SendMessageA(gain, CB_FINDSTRING, -1, label);
        SendMessageA(gain, CB_SETITEMDATA, row, i + 1);
    }
    displaySettings(dialog, ui.settings, !savedDevice);
}

void finish(HWND dialog, system::SystemState& s, bool accepted) {
    auto combo = GetDlgItem(dialog, Device);
    auto selected = SendMessageA(combo, CB_GETCURSEL, 0, 0);
    auto count = SendMessageA(combo, CB_GETCOUNT, 0, 0);
    if (accepted) {
        s.joystickGuid = {};
    }
    for (int i = 0; i < count; ++i) {
        if (auto* guid = itemGuid(combo, i)) {
            if (accepted && i == selected) {
                std::memcpy(s.joystickGuid.data(), guid, sizeof(GUID));
            }
            // ORIGINAL_DEVIATION: Retail Cancel leaks the controller GUIDs.
            // Free their storage and retain the retail accounting charge.
            system::freeMemory(guid, accepted ? sizeof(GUID) : 0, accepted ? 0 : system::kExternalMemory);
            SendMessageA(combo, CB_SETITEMDATA, i, 0);
        }
    }
    if (accepted) {
        auto gain = GetDlgItem(dialog, ForceFeedback);
        auto row = SendMessageA(gain, CB_GETCURSEL, 0, 0);
        s.forceFeedbackGain = static_cast<int>(SendMessageA(gain, CB_GETITEMDATA, row, 0));
        auto checked = [dialog](int id) { return IsDlgButtonChecked(dialog, id) == BST_CHECKED; };
        setFlag(s.ioRequirements, InputFlag::UseThrottle, checked(Throttle));
        setFlag(s.ioRequirements, InputFlag::UsePovHat, checked(Pov));
        setFlag(s.ioRequirements, InputFlag::UseRudder, checked(Rudder));
        setFlag(s.ioRequirements, InputFlag::UseAsGamepad, checked(Joypad));
        setFlag(s.renderFlags2, RenderFlag2::HideGamepadLayout, !checked(Layout));
    }
    EndDialog(dialog, accepted);
}
} // namespace

// Win_ControllerDialogProc. Windows 0x004fcfb0 | Linux configures controllers through SDL.
INT_PTR CALLBACK Win_ControllerDialogProc(HWND dialog, UINT message, WPARAM param, LPARAM value) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrA(dialog, DWLP_USER, value);
        auto& ui = context(dialog);
        populate(dialog, ui);
        localize(dialog, ui, kPage, IDD_CONTROLLER,
                 {1223, 1225, Throttle, Rudder, Pov, Joypad, Layout, IDOK, IDCANCEL});
        return TRUE;
    }
    if (message != WM_COMMAND) {
        return FALSE;
    }
    auto& s = context(dialog).settings;
    switch (LOWORD(param)) {
    case IDOK:
        finish(dialog, s, true);
        return TRUE;
    case IDCANCEL:
        finish(dialog, s, false);
        return TRUE;
    case Device:
        if (HIWORD(param) == CBN_SELCHANGE) {
            displaySettings(dialog, s, true);
        }
        break;
    }
    return FALSE;
}

} // namespace x3fl::client::launcher
