#pragma once

#include "../audio/mixer_volumes.hpp"
#include "../audio/sound_flags.hpp"
#include "../audio/wave_format.hpp"
#include "settings_flags.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace x3fl::system {

struct SystemState : audio::MixerVolumes {
    std::uint32_t flags{0x21};
    std::uint32_t videoFlags{};
    std::uint32_t renderFlags{};
    std::uint32_t renderFlags2{};
    std::uint32_t profilingFlags{};
    std::uint32_t ioRequirements{};
    std::uint32_t screenBitmapFlags{0x81002c};
    std::uint32_t frameBitmapFlags{0x81006c};
    std::uint32_t soundFlags{audio::DeviceFlag::EffectsEnabled | audio::DeviceFlag::MusicEnabled |
                             audio::DeviceFlag::SceneSoundEnabled};
    std::uint32_t inputModeMask{};
    std::uint32_t availableStartModes{};

    std::int16_t width{};
    std::int16_t height{};
    std::int16_t depth{};

    std::string cpuName;
    std::string osDescription;
    std::string graphicsApi;
    std::string graphicsCard;
    float cpuSpeed{};
    float modelLodScale{1.f};
    std::string versionText;
    std::string shaderProfile;
    std::string antialiasName;
    std::string anisotropicName;
    int renderVertexSize{};
    unsigned usableRamMB{1024};
    int cachePressure{};
    std::int16_t memoryFillSpeed{};

    int interfaceScale{1};
    int viewDistance{};
    int gamma{};
    int textureQuality{};
    int shaderQuality{};
    int antialias{};
    int anisotropic{};
    double lowFpsTarget{10.};
    double highFpsTarget{25.};
    int adaptiveDetail{50};
    int language{44};
    int gameState{63};
    std::array<std::string, 6> debugLines;

    int max3DSounds{10};
    int memoryMB{};
    int playerLogoNumber{};
    int fpsText{};
    std::uint8_t monitorIndex{};
    std::uint8_t mouseGrab{1};
    std::uint8_t verticalSync{};
    std::uint8_t borderless{};
#ifdef __APPLE__
    bool maximizeWindow{};
#endif
    std::uint8_t frameFinish{};
    std::int8_t joystickIndex{};
    std::string playerLogo;
    std::string adapterName;
    int adapterOrdinal{-1};
    unsigned videoMode{};
    std::vector<std::string> modNames;

    std::array<std::int8_t, 8> axisMap{0, 1, 2, 3, 5, 4, 6, 7};
    std::array<float, 8> axisScale{1, 1, 1, 1, 1, 1, 1, 1};
    std::array<std::int8_t, 30> buttonMap = [] {
        std::array<std::int8_t, 30> b{};
        for (int i = 0; i < 30; ++i) {
            b[i] = std::int8_t(i);
        }
        return b;
    }();

    std::string captureDirectory{"screenshots"};
    std::string defaultProfile{"default"};
    std::string userName;
    std::array<std::uint8_t, 16> joystickGuid{};
    audio::WaveFormat waveFormat;
    std::array<std::uint8_t, 16> audioA3DGuid{};
    unsigned speakerConfig{4};
    int forceFeedbackGain{-1};
    int joySensitivity{20};
    int joyDeadzone{20};
    std::array<int, 8> axisDeadzone{};
    std::array<bool, 32> ignoredButtons{};
    std::uint32_t inputFlags{};

    void S_ResetVideoDefaultsFromHardware();
    void S_InitVideoFlagPresets(std::uint32_t surfaceFlags, std::uint32_t activeVideoFlags);
    void S_InitDefaultPlatformSettings();
    bool S_SetHardwareRequirements();
    void S_ResetVideoDefaults(int desktopWidth = 1024, int desktopHeight = 768, int videoMemoryMB = 0);
    bool S_LoadRegistrySettings(const std::filesystem::path& directory);
    bool S_SaveRegistrySettings(const std::filesystem::path& directory);
    void S_SetJoystickDeadzone(int value);
    int S_GetJoystickAxisDeadzone(int axis) const;
    void S_SetJoystickAxisDeadzone(int axis, int value);
};

std::filesystem::path S_GetUserConfigDirectory();

class Registry {
public:
    explicit Registry(std::filesystem::path userDirectory) : directory_(std::move(userDirectory)) {}

    bool S_WriteRegistryInt(const std::string& name, std::int32_t value) const;
    bool S_WriteRegistryString(const std::string& name, const std::string& value) const;
    std::int32_t S_ReadRegistryInt(const std::string& name) const;
    std::optional<std::string> S_ReadRegistryString(const std::string& name) const;

private:
    std::filesystem::path directory_;
};

} // namespace x3fl::system
