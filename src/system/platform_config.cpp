#include "game/profile.hpp"
#include "settings.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <numeric>
#include <type_traits>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifdef X3_D3D9
#include "video/win32/win_video_mode.hpp"
#endif

#include <windows.h>
#else
#include <SDL3/SDL.h>
#include <yaml.h>
#endif

namespace x3::system {
#ifdef _WIN32
namespace {
struct SettingsKey {
    HKEY handle{};

    SettingsKey() {
        RegOpenKeyExA(HKEY_CURRENT_USER, gameProfile().registryKey().c_str(), 0, KEY_READ, &handle);
    }

    ~SettingsKey() {
        if (handle) {
            RegCloseKey(handle);
        }
    }

    bool read(const char* name, void* out, DWORD& size) const {
        return RegQueryValueExA(handle, name, nullptr, nullptr, static_cast<BYTE*>(out), &size) ==
               ERROR_SUCCESS;
    }

    template <class T> bool number(const char* name, T& value) const {
        DWORD word{};
        DWORD size = sizeof(word);
        if (!read(name, &word, size)) {
            return false;
        }
        value = static_cast<T>(word);
        return true;
    }

    bool string(const char* name, std::string& out, DWORD limit, bool terminateLast = false) const {
        char buffer[501]{};
        if (!read(name, buffer, limit)) {
            return false;
        }
        if (terminateLast && limit) {
            buffer[limit - 1] = 0;
        }
        if (limit > 1) {
            out = buffer;
        }
        return true;
    }

    void guid(const char* name, std::array<std::uint8_t, 16>& out) const {
        std::array<std::uint8_t, 16> bytes{};
        DWORD size = bytes.size();
        if (read(name, bytes.data(), size) && size == bytes.size() &&
            std::any_of(bytes.begin(), bytes.end(), [](auto byte) { return byte != 0; })) {
            out = bytes;
        }
    }
};

// Win_LoadCaptureFolder. Windows 0x004d7d20 | Linux S_LoadConfigFile 0x08167d80
bool loadCaptureFolder(SystemState& s) {
    SettingsKey key;
    if (!key.handle) {
        return false;
    }
    key.string("CaptureFolder", s.captureDirectory, 500);
    return true;
}

// Win_LoadVideoRegistrySettings. Windows 0x004d7930 | Linux S_LoadConfigFile 0x08167d80
bool loadVideoSettings(SystemState& s) {
    SettingsKey key;
    if (!key.handle) {
        return false;
    }
    bool valid = key.number("VideoWidth", s.width);
    valid &= key.number("VideoHeight", s.height);
#ifdef X3_D3D9
    valid &= key.string("VideoAdapterName", s.adapterName, 500);
    valid &= key.number("VideoAdapterOrdinal", s.adapterOrdinal);
    unsigned format{};
    if (key.number("VideoMode", format) && format) {
        s.videoMode = format;
        s.depth = video::S_GetD3DFormatColorDepth(D3DFORMAT(format));
    } else {
        valid = false;
    }
#endif
    // TC 0x004b7580 has no view-distance setting. Rejecting that profile also
    // skips the game starts, input, mods and audio settings that follow.
    if (gameEdition() != GameEdition::TC) {
        valid &= key.number("VideoViewDistance", s.viewDistance);
    }
    valid &= key.number("VideoTextureQuality", s.textureQuality);
    valid &= key.number("VideoShaderQuality", s.shaderQuality);
    valid &= key.number("VideoAntialiasMode", s.antialias);
    valid &= key.number("VideoFilterMode", s.anisotropic);
    valid &= key.number("VideoFlags", s.videoFlags);
    valid &= key.number("VideoD3DFlags", s.renderFlags);
    valid &= key.number("VideoD3DFlags2", s.renderFlags2);
    valid &= key.number("VideoFullscreenGamma", s.gamma);
    // ORIGINAL_BEHAVIOR: A partial video key retains its readable settings and drops the adapter name.
    if (!valid) {
        s.adapterName.clear();
    }
    return valid;
}
}

// Windows 0x004d7df0 | Linux 0x08160220
bool SystemState::S_LoadRegistrySettings(const std::filesystem::path&) {
    if (!loadCaptureFolder(*this) || !loadVideoSettings(*this)) {
        return false;
    }
    SettingsKey key;
    if (!key.handle) {
        return false;
    }
    key.number("InputFlags", ioRequirements);
    key.guid("InputJoyGUID", joystickGuid);
    key.number("InputFFGain", forceFeedbackGain);
    key.number("InputJoyDeadzone", joyDeadzone);
    key.number("InputJoySensitivity", joySensitivity);
    key.string("DefaultProfile", defaultProfile, 100);
    key.number("LogoPictureNum", playerLogoNumber);
    key.string("LogoPictureName", playerLogo, 99);
    std::string mods;
    if (key.string("ModName", mods, 99, true)) {
        modNames.clear();
        for (std::size_t start = 0; start < mods.size();) {
            auto end = mods.find(';', start);
            if (end == mods.npos) {
                end = mods.size();
            }
            if (end != start) {
                modNames.push_back(mods.substr(start, end - start));
            }
            start = end + 1;
        }
    }
    key.number("AudioFlags", soundFlags);
    auto format = waveFormat;
    DWORD size = sizeof(format);
    if (key.read("AudioWaveFormat", &format, size) && size == sizeof(format)) {
        waveFormat = format;
    }
    key.number("AudioSpeakerConfig", speakerConfig);
    key.guid("AudioA3DGUID", audioA3DGuid);
    key.number("AudioModVolume", musicVolume);
    key.number("AudioFXVolume", effectsVolume);
    key.number("AudioVoiceVolume", voiceVolume);
    key.number("AudioMasterVolume", masterVolume);
    key.number("AudioNum3DSounds", max3DSounds);
    key.number("VideoLowerAQCFPS", lowFpsTarget);
    key.number("VideoUpperAQCFPS", highFpsTarget);
    key.number("GameState", gameState);
    key.number("GameStarts", availableStartModes);
    return true;
}

// S_SaveRegistrySettings. Windows 0x004d8450 | Linux 0x081605e0
bool SystemState::S_SaveRegistrySettings(const std::filesystem::path&) {
    HKEY key{};
    if (RegCreateKeyExA(HKEY_CURRENT_USER, gameProfile().registryKey().c_str(), 0, nullptr, 0, KEY_WRITE,
                        nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    bool success = true;
    auto put = [&](const char* name, DWORD type, const void* data, DWORD size) {
        if (success) {
            success =
                RegSetValueExA(key, name, 0, type, static_cast<const BYTE*>(data), size) == ERROR_SUCCESS;
        }
    };
    auto number = [&](const char* name, DWORD value, DWORD type = REG_DWORD) {
        put(name, type, &value, sizeof(value));
    };
    auto string = [&](const char* name, const std::string& value) {
        put(name, REG_SZ, value.c_str(), DWORD(value.size() + 1));
    };
    string("CaptureFolder", captureDirectory);
#ifdef X3_D3D9
    if (!adapterName.empty()) {
        string("VideoAdapterName", adapterName);
    }
    number("VideoAdapterOrdinal", adapterOrdinal);
    number("VideoMode", videoMode);
#endif
    number("VideoWidth", width);
    number("VideoHeight", height);
    if (gameEdition() != GameEdition::TC) {
        number("VideoViewDistance", viewDistance);
    }
    number("VideoTextureQuality", textureQuality);
    number("VideoShaderQuality", shaderQuality);
    number("VideoAntialiasMode", antialias);
    number("VideoFilterMode", anisotropic);
    number("VideoFlags", videoFlags, REG_BINARY);
    number("VideoD3DFlags", renderFlags, REG_BINARY);
    number("VideoD3DFlags2", renderFlags2, REG_BINARY);
    number("VideoFullscreenGamma", gamma);
    number("InputFlags", ioRequirements, REG_BINARY);
    put("InputJoyGUID", REG_BINARY, joystickGuid.data(), 16);
    number("InputFFGain", forceFeedbackGain);
    number("InputJoyDeadzone", joyDeadzone);
    number("InputJoySensitivity", joySensitivity);
    number("LogoPictureNum", playerLogoNumber);
    if (!playerLogo.empty()) {
        string("LogoPictureName", playerLogo);
    }
    std::string selected;
    for (const auto& mod : modNames) {
        if (!selected.empty()) {
            selected += ';';
        }
        selected += mod;
    }
    string("ModName", selected);
    number("AudioFlags", soundFlags, REG_BINARY);
    put("AudioWaveFormat", REG_BINARY, &waveFormat, sizeof(waveFormat));
    number("AudioSpeakerConfig", speakerConfig);
    number("AudioModVolume", musicVolume);
    number("AudioFXVolume", effectsVolume);
    number("AudioVoiceVolume", voiceVolume);
    number("AudioMasterVolume", masterVolume);
    put("AudioA3DGUID", REG_BINARY, audioA3DGuid.data(), 16);
    number("AudioNum3DSounds", max3DSounds);
    number("VideoLowerAQCFPS", DWORD(lowFpsTarget));
    number("VideoUpperAQCFPS", DWORD(highFpsTarget));
    number("GameState", gameState);
    // ORIGINAL_BUG: DefaultProfile is written as REG_SZ without a terminating NUL.
    put("DefaultProfile", REG_SZ, defaultProfile.c_str(), DWORD(defaultProfile.size()));
    number("GameStarts", availableStartModes);
    RegCloseKey(key);
    return success;
}
#else
namespace {
using Fields = std::vector<std::pair<std::string, std::string>>;
using Config = std::map<std::string, Fields>;

// S_ReadConfigYamlSettings. Linux 0x081659e0 | Windows Win_LoadVideoRegistrySettings 0x004d7930
void readConfig(FILE* file, Config& config, std::vector<std::string>& mods) {
    yaml_parser_t parser;
    if (!yaml_parser_initialize(&parser)) {
        return;
    }
    yaml_parser_set_input_file(&parser, file);
    mods.clear();
    std::string section;
    yaml_event_t event;
    while (yaml_parser_parse(&parser, &event)) {
        auto type = event.type;
        std::string key;
        if (type == YAML_SCALAR_EVENT) {
            key = reinterpret_cast<const char*>(event.data.scalar.value);
        }
        yaml_event_delete(&event);
        if (type == YAML_STREAM_END_EVENT) {
            break;
        }
        if (type != YAML_SCALAR_EVENT) {
            continue;
        }
        if (!yaml_parser_parse(&parser, &event)) {
            break;
        }
        // ORIGINAL_BUG: The parser pairs each scalar with the next event. An unrecognised
        // section can continue supplying keys to the last recognised category.
        if (event.type == YAML_MAPPING_START_EVENT) {
            if (key == "Video" || key == "Audio" || key == "Input" || key == "Other") {
                section = key;
            }
        } else if (event.type == YAML_MAPPING_END_EVENT) {
            section.clear();
        } else if (event.type == YAML_SCALAR_EVENT && !section.empty()) {
            std::string value = reinterpret_cast<const char*>(event.data.scalar.value);
            if (section == "Other" && key == "Mod Names") {
                mods.push_back(std::move(value));
            } else {
                config[section].emplace_back(std::move(key), std::move(value));
            }
        }
        yaml_event_delete(&event);
    }
    yaml_parser_delete(&parser);
}

// S_WriteConfigYamlSettings. Linux 0x08162750
void writeConfig(FILE* f, const Config& config, const std::vector<std::string>& mods) {
    yaml_document_t doc;
    yaml_emitter_t emitter;
    if (!yaml_emitter_initialize(&emitter)) {
        return;
    }
    yaml_emitter_set_output_file(&emitter, f);
    if (!yaml_document_initialize(&doc, nullptr, nullptr, nullptr, 1, 1)) {
        yaml_emitter_delete(&emitter);
        return;
    }
    auto mapping = [&] { return yaml_document_add_mapping(&doc, nullptr, YAML_BLOCK_MAPPING_STYLE); };
    auto label = [&](const std::string& s) {
        return yaml_document_add_scalar(&doc, nullptr, reinterpret_cast<const yaml_char_t*>(s.data()),
                                        int(s.size()), YAML_SINGLE_QUOTED_SCALAR_STYLE);
    };
    int root = mapping();
    for (const auto* name : {"Video", "Audio", "Input", "Other"}) {
        int section = mapping();
        yaml_document_append_mapping_pair(&doc, root, label(name), section);
        if (std::string_view(name) == "Other") {
            // ORIGINAL_BEHAVIOR: Mod names are repeated scalar keys in the Other mapping.
            for (auto& mod : mods) {
                yaml_document_append_mapping_pair(&doc, section, label("Mod Names"), label(mod));
            }
        }
        if (auto group = config.find(name); group != config.end()) {
            for (auto& [key, value] : group->second) {
                yaml_document_append_mapping_pair(&doc, section, label(key), label(value));
            }
        }
    }
    yaml_emitter_dump(&emitter, &doc);
    yaml_emitter_delete(&emitter);
}

// S_CaptureConfigSettings / S_ApplyConfigSettings. Linux 0x081675b0, 0x08167850
void transfer(SystemState& s, Config& cfg, bool writing) {
    auto number = [&](const char* group, const std::string& key, auto& field) {
        auto& values = cfg[group];
        using T = std::remove_reference_t<decltype(field)>;
        if (writing) {
            if constexpr (std::is_floating_point_v<T>) {
                values.emplace_back(key, std::to_string(float(field)));
            } else {
                values.emplace_back(key, std::to_string(field));
            }
            return;
        }
        for (const auto& [name, value] : values) {
            if (key != name) {
                continue;
            }
            if constexpr (std::is_floating_point_v<T>) {
                float parsed;
                if (std::sscanf(value.c_str(), "%f", &parsed) == 1) {
                    field = parsed;
                }
            } else {
                int parsed;
                if (std::sscanf(value.c_str(), "%d", &parsed) == 1) {
                    field = static_cast<T>(parsed);
                }
            }
        }
    };
    auto bit = [&](const char* group, const char* key, std::uint32_t& word, std::uint32_t mask,
                   bool inverted = false) {
        std::uint8_t flag = bool(word & mask) != inverted;
        number(group, key, flag);
        if (bool(flag) != inverted) {
            word |= mask;
        } else {
            word &= ~mask;
        }
    };
    auto text = [&](const char* key, std::string& value) {
        if (writing) {
            cfg["Other"].emplace_back(key, value);
        } else {
            for (const auto& [name, saved] : cfg["Other"]) {
                if (name == key && !saved.empty()) {
                    value = saved;
                }
            }
        }
    };
    auto video = [&](auto key, auto& field) { number("Video", key, field); };
    video("Monitor Idx", s.monitorIndex);
    video("Width", s.width);
    video("Height", s.height);
    video("Bits Per Pixel", s.depth);
    bit("Video", "Full Screen", s.videoFlags, VideoFlag::Windowed, true);
    video("Vertical Sync", s.verticalSync);
    video("Border Less", s.borderless);
    video("Texture Quality", s.textureQuality);
    video("Shader Quality", s.shaderQuality);
    video("View Distance", s.viewDistance);
    bit("Video", "Glow", s.renderFlags2, RenderFlag2::GlowFilter);
    bit("Video", "AQC", s.renderFlags, RenderFlag::AutomaticQualityControl);
    bit("Video", "Dynamic Lights", s.renderFlags2, RenderFlag2::DisableDynamicLights, true);
    bit("Video", "Ship Colors", s.renderFlags2, RenderFlag2::DisableShipColorVariations, true);
    video("AA Mode", s.antialias);
    video("AF Mode", s.anisotropic);
    video("Gamma", s.gamma);
    video("Frame Finish", s.frameFinish);
    video("Hack FPS Replace Text", s.fpsText);
    video("Lower AQC FrameRate", s.lowFpsTarget);
    video("Upper AQC FrameRate", s.highFpsTarget);
    video("Memory", s.memoryMB);
    number("Audio", "Master Volume", s.masterVolume);
    number("Audio", "SFX Volume", s.effectsVolume);
    number("Audio", "Voice Volume", s.voiceVolume);
    number("Audio", "Music Volume", s.musicVolume);
    number("Input", "Mouse Grab", s.mouseGrab);
    bit("Input", "Mouse Invert Tilt", s.ioRequirements, InputFlag::InvertMouseTilt);
    bit("Input", "Mouse Swap Rudder with Steering", s.ioRequirements, InputFlag::SwapMouseRudderAndSteering);
    number("Input", "Joy Index", s.joystickIndex);
    // Like InputJoyDeadzone and InputJoySensitivity in the Windows profile.
    // Story sets the individual gamepad axis deadzones at run time.
    number("Input", "Joy Deadzone", s.joyDeadzone);
    number("Input", "Joy Sensitivity", s.joySensitivity);
    bit("Input", "Joy Use as GamePad", s.ioRequirements, InputFlag::UseAsGamepad);
    bit("Input", "Display GamePad Layout", s.renderFlags2, RenderFlag2::HideGamepadLayout, true);
    constexpr const char* kAxes[]{"Joy 1X",     "Joy 1Y",       "Joy 2X",       "Joy 2Y",
                                  "Joy Rudder", "Joy Throttle", "Joy TriggerL", "Joy TriggerR"};
    for (unsigned i = 0; i < 8; ++i) {
        number("Input", std::string(kAxes[i]) + " Src", s.axisMap[i]);
    }
    for (unsigned i = 0; i < 8; ++i) {
        number("Input", std::string(kAxes[i]) + " Scale", s.axisScale[i]);
    }
    for (unsigned i = 0; i < s.buttonMap.size(); ++i) {
        number("Input", "Joy Button" + std::to_string(i) + " Src", s.buttonMap[i]);
    }
    bit("Input", "Joy Use Rudder", s.ioRequirements, InputFlag::UseRudder);
    bit("Input", "Joy Use Throttle", s.ioRequirements, InputFlag::UseThrottle);
    bit("Input", "Joy Use POV Hat", s.ioRequirements, InputFlag::UsePovHat);
    text("Capture Folder", s.captureDirectory);
    text("Profile", s.defaultProfile);
    number("Other", "Player Logo Number", s.playerLogoNumber);
    text("Player Logo Name", s.playerLogo);
}

#ifndef __ANDROID__
void defaultDisplayAndController(SystemState& s) {
    // S_GetDefaultDisplaySize / S_DetectGameController. Linux 0x081622c0, 0x08162330
    if (SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        const auto display = SDL_GetPrimaryDisplay();
#ifdef __APPLE__
        // Keep the game's initial 1024x768 or explicit dimensions for a new windowed profile.
        if (!(s.videoFlags & VideoFlag::Windowed)) {
            if (const auto* mode = SDL_GetDesktopDisplayMode(display)) {
                s.width = mode->w;
                s.height = mode->h;
            }
        }
#else
        int count{};
        auto** modes = SDL_GetFullscreenDisplayModes(display, &count);
        if (count > 0) {
            s.width = modes[0]->w;
            s.height = modes[0]->h;
        }
        SDL_free(modes);
#endif
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
    if (!SDL_InitSubSystem(SDL_INIT_JOYSTICK)) {
        return;
    }
    int best = 1000;
    int selected = 0;
    int count{};
    auto* devices = SDL_GetJoysticks(&count);
    for (int i = 0; i < count; ++i) {
        const auto* name = SDL_GetJoystickNameForID(devices[i]);
        std::string lower = name ? name : "";
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return char(std::tolower(c)); });
        const bool receiver = lower == "xbox 360 wireless receiver" || lower == "wireless 360 controller";
        const bool gamepad = lower.find("xbox") != lower.npos || lower.find("gamepad") != lower.npos ||
                             lower.find("controller") != lower.npos;
        int rank = receiver ? 10 : gamepad ? 100 : 1000;
        if (rank < best) {
            selected = i;
            best = rank;
        } else if (best > 100 && lower.find("joy") != lower.npos) {
            // ORIGINAL_BEHAVIOR: A joystick changes the mapping without selecting its device index.
            s.ioRequirements &= ~InputFlag::UseAsGamepad;
            s.axisMap = {0, 1, 4, 5, 2, 3, 6, 7};
            s.axisScale.fill(1.f);
            std::iota(s.buttonMap.begin(), s.buttonMap.end(), 0);
        }
    }
    SDL_free(devices);
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
    s.joystickIndex = static_cast<std::int8_t>(selected);
    if (best <= 100) {
        s.ioRequirements |= InputFlag::UseAsGamepad;
        s.renderFlags2 &= ~RenderFlag2::HideGamepadLayout;
        s.axisMap = {0, 1, 3, 4, -1, -1, 2, 5};
        s.axisScale.fill(1.f);
        std::iota(s.buttonMap.begin(), s.buttonMap.end(), 0);
        constexpr std::int8_t kButtons[] = {13, 14, 11, 12, 7, 6, 9, 10, 4, 5, 8, 15, 0, 1, 2, 3};
        std::copy(std::begin(kButtons), std::end(kButtons), s.buttonMap.begin());
    }
}
#endif
}

// Linux 0x08160220 | Windows 0x004d7df0
bool SystemState::S_LoadRegistrySettings(const std::filesystem::path& dir) {
    auto legacy = [&](const char* key, auto& value) {
        std::error_code ec;
        auto bytes = std::filesystem::file_size(dir / key, ec);
        if (!ec && bytes) {
            value = Registry(dir).S_ReadRegistryInt(key);
        }
    };
    legacy("SYS_D3DFlags", renderFlags);
    legacy("SYS_D3DFlags2", renderFlags2);
    legacy("SYS_VideoRequirements", videoFlags);
    legacy("SYS_AudioRequirements", soundFlags);
    legacy("SYS_IORequirements", ioRequirements);
    legacy("SYS_GameState", gameState);
    legacy("SYS_GameStarts", availableStartModes);
    Config config;
    if (auto f = std::fopen((dir / "config.yaml").c_str(), "r+b")) {
        // ORIGINAL_BEHAVIOR: Settings already read take effect even after a YAML syntax error.
        readConfig(f, config, modNames);
        transfer(*this, config, false);
        std::fclose(f);
        // Older SDL profiles wrote all three switches off by default and ignored them.
        // Preserve their active controls. Profiles with deadzone settings honor all switches.
        constexpr auto controls = InputFlag::UseRudder | InputFlag::UseThrottle | InputFlag::UsePovHat;
        if (!(ioRequirements & controls) && std::ranges::none_of(config["Input"], [](const auto& field) {
                return field.first == "Joy Deadzone" || field.first == "Joy Sensitivity";
            })) {
            ioRequirements |= controls;
        }
    } else {
#ifndef __ANDROID__
        defaultDisplayAndController(*this);
#endif
        transfer(*this, config, true);
        if (auto out = std::fopen((dir / "config.yaml").c_str(), "w+b")) {
            writeConfig(out, config, modNames);
            std::fclose(out);
        }
    }
#ifdef __ANDROID__
    // The launcher applies the same graphics choices to existing and new profiles.
    if (const char* aa = std::getenv("X3_AA_MODE")) {
        antialias = std::clamp(std::atoi(aa), 0, 2);
    }
    if (const char* af = std::getenv("X3_AF_MODE")) {
        anisotropic = std::clamp(std::atoi(af), 0, 3);
    }
#endif
    if (antialias > 0) {
        renderFlags |= RenderFlag::Antialiasing;
    } else {
        renderFlags &= ~RenderFlag::Antialiasing;
    }
    if (anisotropic > 0) {
        renderFlags2 |= RenderFlag2::AnisotropicFiltering;
    } else {
        renderFlags2 &= ~RenderFlag2::AnisotropicFiltering;
    }
    return true;
}

// S_SaveRegistrySettings. Linux 0x081605e0 | Windows 0x004d8450
bool SystemState::S_SaveRegistrySettings(const std::filesystem::path& dir) {
    Registry registry(dir);
    registry.S_WriteRegistryInt("SYS_D3DFlags", renderFlags);
    registry.S_WriteRegistryInt("SYS_D3DFlags2", renderFlags2);
    registry.S_WriteRegistryInt("SYS_VideoRequirements", videoFlags);
    registry.S_WriteRegistryInt("SYS_AudioRequirements", soundFlags);
    registry.S_WriteRegistryInt("SYS_IORequirements", ioRequirements);
    registry.S_WriteRegistryInt("SYS_GameState", gameState);
    registry.S_WriteRegistryInt("SYS_GameStarts", availableStartModes);
    auto* file = std::fopen((dir / "config.yaml").c_str(), "w+b");
    if (!file) {
        return false;
    }
    Config config;
    transfer(*this, config, true);
    writeConfig(file, config, modNames);
    std::fclose(file);
    return true;
}
#endif
} // namespace x3::system
