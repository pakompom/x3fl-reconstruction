#pragma once

#include "save/scene_state.hpp"

namespace x3fl {
class GameData;
}

namespace x3fl::save {

void captureSceneGraph(GameData&, SceneState&);
// Restore a decoded scene image into an empty graph, retaining saved reference IDs.
bool restoreSceneGraph(GameData&, SceneState&);

} // namespace x3fl::save
