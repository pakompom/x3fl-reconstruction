#pragma once

namespace x3 {
class GameData;
}

namespace x3::engine3d {
struct Cut;
struct DockPortDefinitions;
struct SceneInstance;
}

namespace x3::sector {
void applySpecialBodyFlags(GameData&, engine3d::SceneInstance&);
void buildDockPortDefinitions(GameData&, engine3d::Cut&, engine3d::DockPortDefinitions&);
} // namespace x3::sector
