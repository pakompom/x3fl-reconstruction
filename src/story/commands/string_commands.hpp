#pragma once

#include "story/runtime.hpp"

namespace x3fl::story {

std::int32_t compareStoryStrings(std::string_view left, std::string_view right, bool foldCase);
std::optional<NativeResult> dispatchStringCommand(const Program& program, std::uint16_t command,
                                                  std::span<const Value> arguments);
std::optional<NativeResult> dispatchXmlCommand(const Program& program, std::uint16_t command,
                                               std::span<const Value> arguments);

} // namespace x3fl::story
