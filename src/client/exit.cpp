#include "exit.hpp"

#include "client_state.hpp"
#include "game/profile.hpp"
#include "video/display.hpp"

#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__ANDROID__)
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_messagebox.h>
#endif

namespace x3::client {

namespace RenderFlag2 = system::RenderFlag2;

namespace {
// P_Leave's reason table. Linux 0x082a3620 | Windows 0x0057b990
constexpr std::string_view kReasons[]{
    "Ready.\n",
    "File not found.\n",
    "Error opening AudioBase.\n",
    "Out of memory.\nFurther information can be found in the manual!\n",
    "Fatal error.\n",
    "Error opening SystemBase.\n",
    "Error opening IO device.\n",
    "Error opening video.\nCheck your display settings!\nFurther information can be found in the manual or readme.txt!\n",
    "Wrong arguments.\n",
    "Error opening ProgramBase.\n",
    "Error opening GUIBase.\n",
    "Error opening BOBBase.\n",
    "Error opening StoryBase.\n",
    "Error handling video display\n",
    "Error handling picture\n",
    "Menu overrides second popup\n",
    "Error creating or opening file\n",
    "Error initializing task.\n",
    "Error opening an EBM\n",
    "Error concerning Status Task\n",
    "Error initializing sound effect base\n",
    "This program requires a properly installed mouse driver\n",
    "Function need Chunky tabs\n",
    "Error initializing window base\n",
    "Error initializing input base\n",
    "Error initializing Chunkmonger engine\n",
    "Error within Chunkmonger Engine\n",
    "Error initializing MPEG engine\n",
    "Error initializing Terms\n",
    "Error loading savegame, may be corrupt!\n",
    "Error initializing B3DBase\n",
    "Error initializing NetNase\n",
    "Can't connect to the network server.\n",
    "Starting new Process...\n",
    "Error initializing Movie replay",
    "Deleting registry settings.\n",
    "Printing benchmark results!\n",
    "Generic error (custom string is displayed instead of this text)",
    "Unknown error ERR_INIT_SPEECH\n",
    "Exiting because of unrecoverable error.\nError reading contents of file.\n"};

// S_FormatTextureQuality and S_FormatShaderQuality. Linux 0x0819b4b0, 0x0819b570 | Windows 0x004f5520, 0x004f5590
const char* quality(int level) {
    constexpr const char* kNames[]{"low", "medium", "high"};
    return unsigned(level) < std::size(kNames) ? kNames[level] : "not defined";
}

const char* enabled(bool value) {
    return value ? "enabled" : "disabled";
}
}

// Linux 0x0819be70 | Windows 0x004edc50
void S_SystemMessage(const std::string& message) {
#ifdef _WIN32
    MessageBoxA(nullptr, message.c_str(), gameProfile().name, 0x52030);
#elif defined(__ANDROID__)
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", message.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, gameProfile().title, message.c_str(), nullptr);
#else
    // ORIGINAL_DEVIATION: [port] Linux prints a stub diagnostic. Send the actual message to stderr.
    std::fwrite(message.data(), 1, message.size(), stderr);
    if (!message.ends_with('\n')) {
        std::fputc('\n', stderr);
    }
#endif
}

// P_FormatCriticalError. Linux 0x0805dfe0 | Windows 0x004ce780
void P_FormatCriticalError(std::string_view reason, const std::function<void(std::string_view)>& report) {
    // ORIGINAL_DEVIATION: Retail directs errors to the publisher. Report reconstruction issues here.
    std::string message = "X3 Engine Reconstruction encountered a critical error.\n\n";
    message.append(reason);
    message +=
        "\n\nPlease share this message and steps to reproduce the error in the project's issue tracker.";
#ifdef _WIN32
    if (auto window = GetActiveWindow()) {
        ShowWindow(window, SW_HIDE);
    }
    MessageBoxA(nullptr, message.c_str(), "Critical Error", MB_ICONERROR);
#elif defined(__ANDROID__)
    S_SystemMessage(message);
#else
    if (report) {
        report(message);
    } else {
        S_SystemMessage(message);
    }
#endif
}

// P_Leave. Linux 0x08052230 | Windows 0x004762d0
void reportExit(const LeaveGame& leave) {
    if (!leave.reason) {
        return;
    }
    std::string message(unsigned(leave.reason) < std::size(kReasons) ? kReasons[leave.reason] : kReasons[4]);
    if (!leave.context.empty()) {
        message += "(" + leave.context + ")";
    }
    S_SystemMessage(message);
}

// Results block of P_Leave. Linux 0x08052230 | Windows 0x004762d0
std::string writeBenchmarkResults(const Benchmark& benchmark, const system::SystemState& s,
                                  const video::Display& display, const std::filesystem::path& directory) {
    char name[26]{};
    auto now = std::time(nullptr);
    if (auto time = std::localtime(&now)) {
        std::strftime(name, sizeof(name), "xperf_%Y%m%d_%H%M%S.txt", time);
    }
    auto path = directory / name;
    std::ofstream file(path);
    // ORIGINAL_BEHAVIOR: Both FL executables kept the Albion Prelude benchmark title and 2008 footer.
    const char* title = gameEdition() == GameEdition::TC ? "X3 - Terran Conflict" : "X3 - Albion Prelude";
    file << "--------------------------\n   " << title
         << "\n--------------------------\nGame Version: " << s.versionText << "\n\nOperating System:\t"
         << s.osDescription << "\nDirectX Version:\t" << s.graphicsApi << "\nGraphics Card Info:\t"
         << s.graphicsCard << "\nCPU Info:\t\t" << s.cpuName << "\nUsable System Memory:\t" << s.usableRamMB
         << " MB\n\n\nVideo Settings During Benchmark:\n\tScreen Resolution:\t" << display.width() << " x "
         << display.height() << " * [" << display.depth() << "], "
         << ((s.videoFlags & system::VideoFlag::Windowed) ? "window" : "fullscreen")
         << "\n\tUsing Shader Profile:\t" << s.shaderProfile << "\n\tAntialias Mode:\t\t" << s.antialiasName
         << "\n\tAnisotropic Mode:\t" << s.anisotropicName
         << "\n\nGraphics & Shader Settings:\n\tTexture Quality:\t" << quality(s.textureQuality)
         << "\n\tShader Quality:\t\t" << quality(s.shaderQuality) << "\n\tHigh Quality Bumpmaps:\t"
         << enabled(!(s.renderFlags2 & RenderFlag2::LowQualityBumpMaps)) << "\n\tEnvironment Mapping:\t"
         << enabled(!(s.renderFlags2 & RenderFlag2::DisableEnvironmentMapping)) << "\n\tGlow Filter:\t\t"
         << enabled(s.renderFlags2 & RenderFlag2::GlowFilter) << "\n\tShip Color Variations:\t"
         << enabled(!(s.renderFlags2 & RenderFlag2::DisableShipColorVariations))
         << "\n\tMore Dynamic Lights:\t" << enabled(!(s.renderFlags2 & RenderFlag2::DisableDynamicLights))
         << "\n\tUsed Vertexsize:\t" << s.renderVertexSize << " bytes\n\nFramerates\n"
         << std::string(80, '-') << '\n';
    constexpr const char* kScenes[]{"Trade", "Fight", "Build", "Think"};
    double sum = 0;
    unsigned count = 0;
    for (const char* scene : kScenes) {
        auto sample = benchmark.samples.find(count);
        if (sample == benchmark.samples.end() || sample->second.average == 0) {
            break;
        }
        const auto& value = sample->second;
        char line[200];
        std::snprintf(line, sizeof(line),
                      "  Scene \"%s\"\t %02.1f average fps\t %02.1f minimum fps\t %02.1f maximum fps\n",
                      scene, value.average, value.minimum, value.maximum);
        file << line;
        sum += value.average;
        ++count;
    }
    // ORIGINAL_BEHAVIOR: Zero captured averages produce the x86 division's negative NaN.
    double average = count ? sum / count : -std::numeric_limits<double>::quiet_NaN();
    auto printAverage = [&](std::ostream& out, int precision) {
#ifndef _WIN32
        if (!count) {
            out << "-nan";
            return;
        }
#endif
        out << std::fixed << std::setprecision(precision) << average;
    };
    file << "\nOverall average framerate: ";
    printAverage(file, 1);
    file << " fps\n\n\n(c)2008 EGOSOFT\nFor more information visit http://www.egosoft.com \n";
    std::ostringstream message;
    message << title << " - 3D benchmark completed.\n\nResults saved in " << path.string()
            << ".\nOverall average framerate: ";
    printAverage(message, 3);
    message << " fps.";
    return message.str();
}
} // namespace x3::client
