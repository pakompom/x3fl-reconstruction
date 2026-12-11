#pragma once

#define WIN32_LEAN_AND_MEAN
#include "../../system/settings.hpp"
#include "../../text/text_database.hpp"
#include "../../vfs/asset_store.hpp"
#include "../../video/win_video_mode.hpp"

#include <windows.h>
#include <filesystem>
#include <initializer_list>
#include <string_view>

namespace x3fl::client::launcher {

struct Context {
    system::SystemState& settings;
    const text::TextDatabase& texts;
    const vfs::AssetStore& assets;
    const std::filesystem::path& userDirectory;
    video::AdapterCatalog& video;
    int& systemTimer;
};

Context& context(HWND dialog);
std::string Win_UTF8ToANSI(std::string_view value);
void setLabel(HWND dialog, int control, const Context&, int page, int entry);
void localize(HWND dialog, const Context&, int page, int title, std::initializer_list<int> controls);
void setFlag(std::uint32_t& word, std::uint32_t mask, bool enabled);
INT_PTR CALLBACK Win_GraphicsSettingsDialogProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK Win_ControllerDialogProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK Win_CaptureFolderDialogProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK Win_ModSelectionDialogProc(HWND, UINT, WPARAM, LPARAM);
bool show(Context&);

} // namespace x3fl::client::launcher
