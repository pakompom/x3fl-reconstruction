#pragma once

#include "../system/settings.hpp"

#include <functional>
#include <span>

namespace x3fl::client {

enum class Location : int {
    Exit,
    Intro,
    Story,
    GalaxyEditor,
    Tutorial,
    Demo,
    PlayableDemo,
    SavedGame,
    ExitScreens
};

struct LocationRequest {
    Location location{Location::Exit};
    int object{};
    int parameter{};
};

struct LaunchOptions {
    std::array<std::string, 7> locations{
        {"", "x3intro", "x3story", "x3galedit", "x3tutorial", "x3demo", "x3pdemo"}};
    std::string config{"x3config"};
    std::string alternateDirectory;
    std::optional<std::string> storyOverride;
    std::string serverName{"localhost"};
    int serverPort{4242};
    std::uint16_t debugPort{};
    int object{-1};
    int parameter{};
    int runInBackground{-1};
    std::optional<int> requestedWidth;
    std::optional<int> requestedHeight;
    std::optional<bool> requestedWindowed;
    bool noAbout{};
    bool skipIntro{};
    bool retailSaves{};
    bool clearStats{};
    bool clearAchievements{};
    bool debugOutput{};
    std::optional<std::string> fastStart;
    std::optional<std::filesystem::path> debugOutputPath;
};

using Arguments = std::span<const std::string_view>;
std::filesystem::path selectInstallation(Arguments args);
bool writeDebugOutputHeader(const std::filesystem::path& path, std::string_view executable, Arguments args);

// The two original passes independently visit argv[1..argc). Arguments excludes argv[0].
void X_InitGeneralArguments(Arguments args, system::SystemState& state, LaunchOptions& options,
                            const std::function<void(std::string_view)>& changeDirectory = {},
                            const std::function<void(std::string_view)>& openDebugOutput = {});
void CL_ParseGameArguments(Arguments args, LaunchOptions& options, system::SystemState& state);
LocationRequest CL_InitialLocation(const LaunchOptions& options, std::uint32_t profilingFlags);

} // namespace x3fl::client
