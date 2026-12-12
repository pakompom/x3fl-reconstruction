#pragma once

#include "story/runtime.hpp"

namespace x3fl::story {

std::optional<NativeResult> dispatchCollectionCommand(const Program& program, std::uint16_t command,
                                                      std::span<const Value> arguments,
                                                      const std::function<int(int)>& random);

} // namespace x3fl::story
