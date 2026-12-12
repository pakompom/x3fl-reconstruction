#pragma once

#include "story/runtime.hpp"

namespace x3fl::story {

std::optional<NativeResult> dispatchMathCommand(std::uint16_t command, std::span<const Value> args,
                                                const std::function<int(int)>& random);

} // namespace x3fl::story
