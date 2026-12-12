#pragma once

#include "story/program.hpp"

#include <filesystem>

namespace x3fl::story::aot {

std::vector<Program> loadPrograms(const std::filesystem::path& root, const LoadHooks& hooks = {});

} // namespace x3fl::story::aot
