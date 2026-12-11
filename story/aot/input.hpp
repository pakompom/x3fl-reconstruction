#pragma once

#include "../program.hpp"

#include <filesystem>

namespace x3fl::story::aot {

std::vector<Program> loadPrograms(const std::filesystem::path& root);

} // namespace x3fl::story::aot
