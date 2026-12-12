#include "../../game/profile.hpp"
#include "dialogs.hpp"
#include "resources.h"

#include <array>

namespace x3fl::client::launcher {
namespace {
int prompt(HWND dialog, const Context& ui, int page, int message, int title, UINT style) {
    auto body = Win_UTF8ToANSI(ui.texts.get(page, message));
    auto caption = Win_UTF8ToANSI(ui.texts.get(page, title));
    return MessageBoxA(dialog, body.c_str(), caption.c_str(), style);
}
}

// Win_CaptureFolderDialogProc. Windows 0x004fc270 | Linux loads the folder from its config file.
INT_PTR CALLBACK Win_CaptureFolderDialogProc(HWND dialog, UINT message, WPARAM param, LPARAM value) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrA(dialog, DWLP_USER, value);
        auto& ui = context(dialog);
        SendDlgItemMessageA(dialog, 1205, EM_SETLIMITTEXT, MAX_PATH - 1, 0);
        SetDlgItemTextA(dialog, 1205, ui.settings.captureDirectory.c_str());
        localize(dialog, ui, 1913, IDD_CAPTURE_FOLDER, {IDOK, IDCANCEL, 1221});
        return TRUE;
    }
    if (message != WM_COMMAND) {
        return FALSE;
    }
    if (LOWORD(param) != IDOK && LOWORD(param) != IDCANCEL) {
        return FALSE;
    }
    if (LOWORD(param) == IDOK) {
        auto& ui = context(dialog);
        std::array<char, MAX_PATH> buffer{};
        if (GetDlgItemTextA(dialog, 1205, buffer.data(), buffer.size())) {
            std::string path(buffer.data());
            bool useUserDirectory = path.find_first_of(":\\/") == std::string::npos;
            auto user = useUserDirectory ? &ui.userDirectory : nullptr;
            if (ui.assets.fileSize(path, user) != -2) {
                if (prompt(dialog, ui, 1913, 10000, 10001, MB_YESNO | MB_ICONEXCLAMATION) == IDNO) {
                    return TRUE;
                }
                std::error_code error;
                if (!std::filesystem::create_directory(ui.assets.resolvePath(path, user), error)) {
                    prompt(dialog, ui, 1913, 10010, 10011, MB_ICONERROR);
                    return TRUE;
                }
            }
            if (path.back() == '/' || path.back() == '\\') {
                path.pop_back();
            }
            ui.settings.captureDirectory = std::move(path);
        }
    }
    // ORIGINAL_BEHAVIOR: Cancel closes this page with the same dialog result as OK.
    EndDialog(dialog, 1);
    return TRUE;
}

// Win_ModSelectionDialogProc. Windows 0x004fdac0 | Linux reads the same mod names from its config file.
INT_PTR CALLBACK Win_ModSelectionDialogProc(HWND dialog, UINT message, WPARAM param, LPARAM value) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrA(dialog, DWLP_USER, value);
        auto& ui = context(dialog);
        localize(dialog, ui, 1918, IDD_MODS, {IDOK, IDCANCEL, 3});
        auto list = GetDlgItem(dialog, 1243);
        SendMessageA(list, LB_RESETCONTENT, 0, 0);
        bool selected = false;
        for (auto name : ui.assets.directoryEntries(gamePath("mods/*.cat"))) {
            if (name.size() < 4) {
                continue;
            }
            name.resize(name.size() - 4);
            SendMessageA(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
            if (!selected) {
                for (const auto& active : ui.settings.modNames) {
                    if (_stricmp(name.c_str(), active.c_str()) == 0) {
                        auto row = SendMessageA(list, LB_FINDSTRINGEXACT, -1,
                                                reinterpret_cast<LPARAM>(name.c_str()));
                        SendMessageA(list, LB_SETCURSEL, row, 0);
                        selected = true;
                        break;
                    }
                }
            }
        }
        return TRUE;
    }
    if (message != WM_COMMAND) {
        return FALSE;
    }
    auto list = GetDlgItem(dialog, 1243);
    switch (LOWORD(param)) {
    case IDOK: {
        auto& mods = context(dialog).settings.modNames;
        mods.clear();
        auto row = SendMessageA(list, LB_GETCURSEL, 0, 0);
        auto length = SendMessageA(list, LB_GETTEXTLEN, row, 0);
        if (row != LB_ERR && length > 0) {
            std::string value(length + 1, '\0');
            if (SendMessageA(list, LB_GETTEXT, row, reinterpret_cast<LPARAM>(value.data())) != LB_ERR) {
                value.resize(length);
                mods.push_back(std::move(value));
            }
        }
        break;
    }
    case IDCANCEL:
        break;
    case 3:
        SendMessageA(list, LB_SETCURSEL, -1, 0);
        return FALSE;
    default:
        return FALSE;
    }
    EndDialog(dialog, 1);
    return TRUE;
}
} // namespace x3fl::client::launcher
