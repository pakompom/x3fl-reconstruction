#pragma once

#include "story/runtime.hpp"

namespace x3fl::engine3d {
class SceneGraph;
class TableScenes;
}

namespace x3fl::story {

std::optional<NativeResult> dispatchJobCommand(engine3d::SceneGraph& graph, engine3d::TableScenes& cuts,
                                               std::uint16_t command, std::span<const Value> arguments,
                                               TaskId caller);

} // namespace x3fl::story
