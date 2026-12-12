#include "startup.hpp"

#include "../game_profile.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

namespace x3fl::client {

namespace RenderFlag = system::RenderFlag;
namespace VideoFlag = system::VideoFlag;

namespace {
std::string folded(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') {
            c += 'a' - 'A';
        }
    }
    return result;
}

std::string operand(Arguments args, std::size_t i) {
    if (++i >= args.size()) {
        throw std::invalid_argument("missing argument after " + std::string(args[i - 1]));
    }
    return std::string(args[i]);
}

int decimal(const std::string& text) {
    return static_cast<int>(std::clamp<long>(std::strtol(text.c_str(), nullptr, 10), INT32_MIN, INT32_MAX));
}
}

// Select the game before opening lang.dat, Steam or any per-game settings.
// Resolve -w here without changing where the original argument scan writes -o.
std::filesystem::path selectInstallation(Arguments args) {
    auto root = std::filesystem::current_path();
    std::string requested;
    for (std::size_t i = 0; i < args.size(); ++i) {
        auto key = folded(args[i]);
        if (key == "-game") {
            requested = operand(args, i);
        } else if (key == "-w") {
            root /= operand(args, i);
        }
    }
    selectGame(root, requested);
    return root;
}

// -o in X_InitGeneral. Linux 0x080ca840 | Windows 0x0050a380
bool writeDebugOutputHeader(const std::filesystem::path& path, std::string_view executable, Arguments args) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return false;
    }
#ifdef _WIN32
    constexpr auto kBuildTime = "18:18:51";
#else
    constexpr auto kBuildTime = "17:33:16";
#endif
    file << " * Ausgabe\n * Version: Nov  4 2021, " << kBuildTime << "\n * Aufruf: " << executable;
    for (auto arg : args) {
        file << ' ' << arg;
    }
    file << "\n *\n";
    return bool(file);
}

// Argument scan in X_InitGeneral. Linux 0x080ca840 | Windows 0x0050a380
void X_InitGeneralArguments(Arguments args, system::SystemState& s, LaunchOptions& o,
                            const std::function<void(std::string_view)>& changeDirectory,
                            const std::function<void(std::string_view)>& openDebugOutput) {
    for (std::size_t i = 0; i < args.size(); ++i) {
        auto key = folded(args[i]);
        auto number = [&] { return decimal(operand(args, i)); };
        if (key == "-s") {
            s.soundFlags = (s.soundFlags & ~audio::DeviceFlag::EffectsEnabled) | audio::DeviceFlag::NoEffects;
        } else if (key == "-m") {
            s.soundFlags = (s.soundFlags & ~audio::DeviceFlag::MusicEnabled) | audio::DeviceFlag::NoMusic;
        } else if (key == "-language") {
            s.language = number();
            if (s.language == 1) {
                s.language = 44;
            }
        } else if (key == "-x") {
            o.requestedWidth = number();
            s.width = static_cast<std::int16_t>(*o.requestedWidth);
#ifdef __APPLE__
            s.maximizeWindow = false;
#endif
        } else if (key == "-y") {
            o.requestedHeight = number();
            s.height = static_cast<std::int16_t>(*o.requestedHeight);
#ifdef __APPLE__
            s.maximizeWindow = false;
        } else if (key == "-maximized") {
            s.maximizeWindow = true;
#endif
        } else if (key == "-z") {
            s.depth = static_cast<std::int16_t>(number());
        } else if (key == "-hicol") {
            s.depth = 16;
        } else if (key == "-truecol") {
            s.depth = 24;
        } else if (key == "-3") {
            s.videoFlags |= VideoFlag::ExtraSurfaces;
        } else if (key == "-window") {
            o.requestedWindowed = true;
            s.videoFlags |= VideoFlag::Windowed;
        } else if (key == "-fullscreen") {
            o.requestedWindowed = false;
            s.videoFlags &= ~VideoFlag::Windowed;
        } else if (key == "-double") {
            s.videoFlags |= VideoFlag::DoubleBuffer;
        } else if (key == "-mipmap") {
            s.renderFlags &= ~RenderFlag::Mipmapping;
        } else if (key == "+mipmap") {
            s.renderFlags |= RenderFlag::Mipmapping;
        } else if (key == "-ramp") {
            s.videoFlags |= VideoFlag::RampMode;
        } else if (key == "-rgb") {
            s.videoFlags &= ~VideoFlag::RampMode;
        } else if (key == "-fontscale") {
            s.interfaceScale = number();
        } else if (key == "-generaterdf") {
            s.profilingFlags |= system::ProfilingFlag::GenerateTextureResources;
        } else if (key == "-convertbodies") {
            s.profilingFlags |= system::ProfilingFlag::ConvertBodies;
        } else if (key == "-dumpusedbodies") {
            s.profilingFlags |= system::ProfilingFlag::DumpUsedBodies;
        } else if (key == "-managed") {
            s.renderFlags2 |= system::RenderFlag2::ManagedBuffers;
        } else if (key == "-o") {
            auto path = operand(args, i);
            if (openDebugOutput) {
                openDebugOutput(path);
            }
            o.debugOutputPath = std::move(path);
        } else if (key == "-w" && changeDirectory) {
            changeDirectory(operand(args, i));
        } else if (key == "+d") {
            o.debugOutput = true;
        } else if (key == "+r") {
            s.flags &= ~0x20u;
        } else if (key == "-ignorejoy") {
            int button = number();
            if (button >= 1 && button <= 32) {
                s.ignoredButtons[button - 1] = true;
            }
        }
    }
}

// Argument scan in CL_GameMain. Linux 0x08052fd0 | Windows 0x00476c60
void CL_ParseGameArguments(Arguments args, LaunchOptions& o, system::SystemState& s) {
    s.ioRequirements |= system::InputFlag::RequestForceFeedback;
    s.renderFlags |= RenderFlag::DepthBuffer;
    for (std::size_t i = 0; i < args.size(); ++i) {
        auto key = folded(args[i]);
        if (key.empty() || (key.front() != '/' && key.front() != '-')) {
            continue;
        }
        key.erase(0, 1);
        auto next = [&] { return operand(args, i); };
        // ORIGINAL_BEHAVIOR: Neither scan skips an option's operand when advancing argv.
        if (key == "profi") {
            s.profilingFlags |= system::ProfilingFlag::Profi;
        } else if (key == "noabout") {
            o.noAbout = true;
        } else if (key == "location" || key == "story") {
            o.storyOverride = i + 1 < args.size() ? std::optional(next()) : std::nullopt;
            o.locations[2] = o.storyOverride.value_or("");
        } else if (key == "intro") {
            o.locations[1] = next();
        } else if (key == "obj") {
            o.object = decimal(next());
        } else if (key == "par") {
            o.parameter = decimal(next());
        } else if (key == "tutorial") {
            o.locations[4] = next();
        } else if (key == "galedit") {
            o.locations[3] = next();
        } else if (key == "config") {
            o.config = next();
        } else if (key == "demo") {
            o.locations[5] = next();
        } else if (key == "pdemo") {
            o.locations[6] = next();
        } else if (key == "altdir") {
            o.alternateDirectory = next();
        } else if (key == "retailsaves") {
            o.retailSaves = true;
        } else if (key == "load") {
            o.storyOverride = i + 1 < args.size() ? std::optional(next()) : std::nullopt;
        } else if (key == "sservername" && i + 1 < args.size()) {
            o.serverName = next();
        } else if (key == "sserverport" && i + 1 < args.size()) {
            o.serverPort = decimal(next());
        } else if (key == "debugport" && i + 1 < args.size()) {
            o.debugPort = static_cast<std::uint16_t>(decimal(next()));
        } else if (key == "runinbg") {
            o.runInBackground = 1;
        } else if (key == "noruninbg") {
            o.runInBackground = 0;
        } else if (key == "clearstats") {
            o.clearStats = true;
        } else if (key == "clearstatsandachievements") {
            o.clearStats = o.clearAchievements = true;
        } else if (key == "faststart") {
            auto value = args.subspan(i + 1);
            o.fastStart = value.empty() || value.front().starts_with('/') || value.front().starts_with('-')
                              ? "105"
                              : std::string(value.front());
        } else if (key == "skipintro") {
            o.skipIntro = true;
        }
    }
}

// First location choice in CL_GameMain. Linux 0x08052fd0 | Windows 0x00476c60
LocationRequest CL_InitialLocation(const LaunchOptions& o, std::uint32_t flags) {
    if (o.object > 0) {
        return {Location::Intro, o.object, o.parameter};
    }
    if (flags & system::ProfilingFlag::Benchmark) {
        return {Location::Intro, 102, 6628};
    }
    if (flags & system::ProfilingFlag::DumpUsedBodies) {
        return {Location::Intro, 108, 0};
    }
    if (o.fastStart) {
        char c = o.fastStart->empty() ? 0 : o.fastStart->front();
        return {Location::Story, 150, c >= '0' && c <= '9' ? -1 : -2};
    }
    if (o.skipIntro) {
        return {Location::Intro, 101, 950};
    }
    return {Location::Intro, 102, 8300};
}

} // namespace x3fl::client
