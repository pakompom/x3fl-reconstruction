#pragma once

#include "save/scene_state.hpp"

namespace x3 {
class GameData;
}

namespace x3::save {

void captureSceneGraph(GameData&, SceneState&);
// Restore a decoded scene image into an empty graph, retaining saved reference IDs.
bool restoreSceneGraph(GameData&, SceneState&);

} // namespace x3::save
