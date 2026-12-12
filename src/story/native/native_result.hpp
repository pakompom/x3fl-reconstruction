#pragma once

#include "story/value.hpp"

namespace x3fl::story {
enum class NativeAction { Return, Wait, Stop };

struct NativeResult {
    NativeAction action;
    Value value = std::int32_t{0};
};

} // namespace x3fl::story
