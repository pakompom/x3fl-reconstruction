#include "settings.hpp"

#include "game/profile.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <numeric>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#else
#include <pwd.h>
#include <unistd.h>
#endif

namespace x3::system {

// Linux 0x08160700 | Windows 0x004d8f40. S_InitVideo calls this again with the actual display format.
void SystemState::S_InitVideoFlagPresets(std::uint32_t surfaceFlags, std::uint32_t activeVideoFlags) {
    std::uint32_t format;
    if (surfaceFlags & 0x100) {
        format = 0x100000;
    } else if (surfaceFlags & 0x2200) {
        format = 0x80000;
    } else {
        return;
    }
    screenBitmapFlags = format | 0x80002c;
    frameBitmapFlags = format | 0x81002c;
    if (!(activeVideoFlags & VideoFlag::DoubleBuffer)) {
        frameBitmapFlags |= 0x40;
    }
}

// S_InitDefaultPlatformSettings, with the platform defaults used by X_InitGeneral.
// Linux 0x081608c0, 0x0815fd00 | Windows 0x004d8fb0, 0x004d7730
void SystemState::S_InitDefaultPlatformSettings() {
    S_ResetVideoDefaultsFromHardware();
    versionText = gameProfile().version;
    captureDirectory = "screenshots";
    lowFpsTarget = 10.;
    highFpsTarget = 25.;
    musicVolume = 215;
    effectsVolume = 255;
    voiceVolume = 205;
    masterVolume = 255;
    forceFeedbackGain = 2;
    joyDeadzone = joySensitivity = 20;
    playerLogoNumber = 0;
    playerLogo.clear();
    modNames.clear();
    defaultProfile = "default";
    gameState = 63;
    availableStartModes = 0;
#ifdef _WIN32
    max3DSounds = 6;
    ioRequirements = 0x70200107;
    joystickGuid.fill(0);
    HKEY key{};
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion", 0, KEY_READ, &key) ==
        ERROR_SUCCESS) {
        DWORD size = 0;
        if (RegQueryValueExA(key, "RegisteredOwner", nullptr, nullptr, nullptr, &size) == ERROR_SUCCESS &&
            size) {
            std::vector<char> owner(size + 1, 0);
            if (RegQueryValueExA(key, "RegisteredOwner", nullptr, nullptr,
                                 reinterpret_cast<BYTE*>(owner.data()), &size) == ERROR_SUCCESS) {
                userName = owner.data();
            }
        }
        RegCloseKey(key);
    }
#else
    mouseGrab = 1;
    max3DSounds = 10;
    joystickIndex = 0;
    axisMap = {0, 1, 2, 3, 5, 4, 6, 7};
    axisScale.fill(1.f);
    std::iota(buttonMap.begin(), buttonMap.end(), 0);
#ifdef __ANDROID__
    mouseGrab = 0;
    userName = "Pilot";
#else
    if (auto account = getpwuid(geteuid())) {
        userName = account->pw_name;
    }
#endif
#endif
}

// Linux 0x0815fad0 | Windows 0x004d7570
void SystemState::S_ResetVideoDefaults(int desktopWidth, int desktopHeight, int videoMemoryMB) {
    adapterName.clear();
    adapterOrdinal = -1;
    videoMode = 0;
    depth = 32;
    videoFlags = 0x100;
    shaderQuality = 2;
    gamma = 127;
#ifdef _WIN32
    width = static_cast<std::int16_t>(desktopWidth);
    height = static_cast<std::int16_t>(desktopHeight);
    textureQuality = videoMemoryMB <= 140 ? 1 : 2;
    antialias = videoMemoryMB > 140;
    anisotropic = videoMemoryMB > 260 ? 2 : 1;
    viewDistance = 1;
#else
    (void)desktopWidth;
    (void)desktopHeight;
    (void)videoMemoryMB;
    borderless = 0;
#if defined(__APPLE__) || defined(__ANDROID__)
    // Unpaced Metal presentation can alternate between short bursts and long drawable waits.
    verticalSync = 1;
#else
    verticalSync = 0;
#endif
    width = 1024;
    height = 768;
    textureQuality = 2;
    // ORIGINAL_DEVIATION: Match the Windows high-memory defaults. YAML modes use powers of two.
    antialias = 2;   // 4x MSAA
    anisotropic = 3; // 8x AF
#endif
    renderFlags = 1108585823u;
    renderFlags2 =
        RenderFlag2::AnisotropicFiltering | RenderFlag2::GlowFilter | RenderFlag2::DisableFontOutline;
}

namespace {
int axisDeadzoneValue(int value) {
#ifdef _WIN32
    return std::min(value, 99);
#else
    return value;
#endif
}
}

// Linux 0x0819b8a0 | Windows 0x004ec610
void SystemState::S_SetJoystickDeadzone(int value) {
    joyDeadzone = axisDeadzoneValue(value);
    axisDeadzone.fill(joyDeadzone);
}

// Linux 0x0819b8e0, 0x0819b900 | Windows in P_SysCall 0x004b4040
int SystemState::S_GetJoystickAxisDeadzone(int axis) const {
    return axis >= 256 && axis < 264 ? axisDeadzone[axis - 256] : 0;
}

void SystemState::S_SetJoystickAxisDeadzone(int axis, int value) {
    if (axis >= 256 && axis < 264) {
        axisDeadzone[axis - 256] = axisDeadzoneValue(value);
    }
}

// Linux 0x081615e0 | Windows 0x004ebf10
std::filesystem::path S_GetUserConfigDirectory() {
    // Keep FL's old working-directory fallback. The other games can share
    // that same installation, so give each its own local profile.
    auto localProfile = []() -> std::filesystem::path {
        if (gameEdition() == GameEdition::FL) {
            return ".";
        }
        std::error_code ec;
        std::filesystem::create_directories(gameProfile().name, ec);
        return gameProfile().name;
    };
    std::filesystem::path path;
#ifdef _WIN32
    char documents[MAX_PATH]{};
    if (!SHGetSpecialFolderPathA(nullptr, documents, CSIDL_PERSONAL, FALSE)) {
        return localProfile();
    }
    path = std::filesystem::path(documents) / "Egosoft" / gameProfile().name;
#else
    if (const char* configured = std::getenv("XDG_CONFIG_HOME")) {
        path = configured;
    } else if (const char* home = std::getenv("HOME")) {
#ifdef __APPLE__
        // The Albion Prelude Mac port keeps profiles and save slots under Documents/EgoSoft.
        // Continue using existing profiles from earlier builds of this reconstruction.
        path = std::filesystem::path(home) / "Documents";
        std::error_code ec;
        auto oldRoot = std::filesystem::path(home) / ".config";
        auto macProfile = path / "EgoSoft" / gameProfile().name;
        if ((!std::filesystem::exists(macProfile, ec) || std::filesystem::is_empty(macProfile, ec)) &&
            std::filesystem::is_directory(oldRoot / "EgoSoft" / gameProfile().name, ec)) {
            path = oldRoot;
        }
#else
        path = std::filesystem::path(home) / ".config";
#endif
    } else {
        return localProfile();
    }
    path = path / "EgoSoft" / gameProfile().name;
#endif
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return ec ? localProfile() : path;
}

namespace {
#ifdef _WIN32
struct ValuesKey {
    HKEY key{};

    explicit ValuesKey(bool write) {
        const auto path = gameProfile().registryKey() + "\\Values";
        if (write) {
            RegCreateKeyExA(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key,
                            nullptr);
        } else {
            RegOpenKeyExA(HKEY_CURRENT_USER, path.c_str(), 0, KEY_READ, &key);
        }
    }

    ~ValuesKey() {
        if (key) {
            RegCloseKey(key);
        }
    }
};
#else
// S_ResolveUserConfigPath. Linux 0x081617a0
std::filesystem::path configFile(const std::filesystem::path& root, std::string name) {
    std::replace(name.begin(), name.end(), '\\', '/');
    return std::filesystem::path(root.string() + "/" + name);
}
#endif
}

// Linux 0x0815ff60 | Windows 0x004d8b90
bool Registry::S_WriteRegistryInt(const std::string& name, std::int32_t value) const {
#ifdef _WIN32
    ValuesKey entry(true);
    return entry.key && RegSetValueExA(entry.key, name.c_str(), 0, REG_DWORD,
                                       reinterpret_cast<const BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS;
#else
    std::ofstream file(configFile(directory_, name), std::ios::binary | std::ios::trunc);
    return static_cast<bool>(file << value);
#endif
}

// Linux 0x0815ffe0 | Windows 0x004d8c90
bool Registry::S_WriteRegistryString(const std::string& name, const std::string& value) const {
#ifdef _WIN32
    ValuesKey entry(true);
    return entry.key &&
           RegSetValueExA(entry.key, name.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                          static_cast<DWORD>(value.size() + 1)) == ERROR_SUCCESS;
#else
    std::ofstream file(configFile(directory_, name), std::ios::binary | std::ios::trunc);
    return static_cast<bool>(file << value.c_str());
#endif
}

// Linux 0x08160060 | Windows 0x004d8da0
std::int32_t Registry::S_ReadRegistryInt(const std::string& name) const {
    std::int32_t value{};
#ifdef _WIN32
    ValuesKey entry(false);
    DWORD size = sizeof(value);
    if (!entry.key || RegQueryValueExA(entry.key, name.c_str(), nullptr, nullptr,
                                       reinterpret_cast<BYTE*>(&value), &size) != ERROR_SUCCESS) {
        return 0;
    }
#else
    std::ifstream file(configFile(directory_, name), std::ios::binary);
    file >> value;
#endif
    return value;
}

// Linux 0x081600e0 | Windows 0x004d8e50
std::optional<std::string> Registry::S_ReadRegistryString(const std::string& name) const {
#ifdef _WIN32
    ValuesKey entry(false);
    std::array<char, 501> bytes{};
    DWORD size = 500;
    DWORD type = 0;
    if (!entry.key ||
        RegQueryValueExA(entry.key, name.c_str(), nullptr, &type, reinterpret_cast<BYTE*>(bytes.data()),
                         &size) != ERROR_SUCCESS ||
        type != REG_SZ || size <= 1) {
        return {};
    }
    return std::string(bytes.data());
#else
    std::ifstream file(configFile(directory_, name), std::ios::binary);
    if (!file) {
        return {};
    }
    // Windows TC 0x004b8c12, AP 0x004b8652 and FL 0x004d8ee4 read a 500-byte REG_SZ.
    // The file writer omits its terminator. Preserve spaces in names and paths.
    std::array<char, 500> bytes{};
    file.read(bytes.data(), bytes.size());
    if (file.bad() || !file.gcount() || file.gcount() == bytes.size()) {
        return {};
    }
    return std::string(bytes.data());
#endif
}
} // namespace x3::system
