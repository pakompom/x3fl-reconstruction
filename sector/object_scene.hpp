#pragma once

namespace x3fl {
class GameData;
}

namespace x3fl::engine3d {
struct Cut;
struct DockPortDefinitions;
struct SceneInstance;
}

namespace x3fl::sector {
void applySpecialBodyFlags(GameData&, engine3d::SceneInstance&);
void buildDockPortDefinitions(GameData&, engine3d::Cut&, engine3d::DockPortDefinitions&);
} // namespace x3fl::sector
