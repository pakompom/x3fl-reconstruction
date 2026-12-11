#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace x3fl::system {
struct SystemState;
}

namespace x3fl::video {
class Display;
}

namespace x3fl::client {
struct Benchmark;
struct LeaveGame;
void S_SystemMessage(const std::string& message);
void P_FormatCriticalError(std::string_view reason, const std::function<void(std::string_view)>& report);
void reportExit(const LeaveGame& leave);
std::string writeBenchmarkResults(const Benchmark& benchmark, const system::SystemState& settings,
                                  const video::Display& display, const std::filesystem::path& directory);
}
