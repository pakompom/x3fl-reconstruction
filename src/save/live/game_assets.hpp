#pragma once

#include "game/data.hpp"
#include "save/game_save.hpp"

namespace x3fl::save {

// Resource operations shared by the save loader and the scene/type loaders.
// A live game supplies the remaining VM, device and object-list operations.
class AssetGameSaveHost : public GameSaveHost {
public:
    AssetGameSaveHost(GameData& data, const SceneState& scene) : data_(data), scene_(scene) {}

    void reloadTypes() override;
    int dockPortCount(ObjectType type, std::int16_t subtype) const override;
    int turretCount(const SectorObject& object) const override;
    int cutPathCount(TakeRef take) const override;
    void loadCut(SceneWord cutId) override;
    bool applyCutTransform(const CutTransform& cut) override;

private:
    GameData& data_;
    const SceneState& scene_;
};

} // namespace x3fl::save
