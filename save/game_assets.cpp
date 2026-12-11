#include "game_assets.hpp"

#include <algorithm>

namespace x3fl::save {

// Linux 0x080f0800 | Windows in SA_Load 0x00448bb0
void AssetGameSaveHost::reloadTypes() {
    data_.scenes.clearDockPorts();
    data_.objects.load(data_.assets, &data_.scenes, {}, data_.language());
}

// Linux 0x08111320 | Windows 0x0045b950 (O_GetDockPortCount)
int AssetGameSaveHost::dockPortCount(ObjectType type, std::int16_t subtype) const {
    auto* defs = data_.scenes.dockPorts(type, subtype);
    return defs ? static_cast<int>(defs->animatedDummies.size()) : 0;
}

// Linux 0x08134370 | Windows 0x0045a960 (SA_GetShipTurretCount)
int AssetGameSaveHost::turretCount(const SectorObject& object) const {
    auto* row = data_.objects.find(ObjectType::Ship, object.subtype);
    auto* ship = row ? std::get_if<types::Ship>(&row->data) : nullptr;
    return ship ? static_cast<int>(ship->turrets.size()) : 0;
}

// Linux in ST_SaveTake 0x08123aa0 | Windows in ST_SaveTake 0x00469fa0
int AssetGameSaveHost::cutPathCount(TakeRef take) const {
    auto t = std::find_if(scene_.takes.begin(), scene_.takes.end(),
                          [take](const auto& item) { return take.id == item.id; });
    auto* cut = t == scene_.takes.end() ? nullptr : data_.scenes.findLoadedCut(t->cutId);
    return cut ? static_cast<int>(cut->paths.size()) : 0;
}

// Linux 0x08090c80 | Windows 0x004af000 (J3D_LoadCut)
void AssetGameSaveHost::loadCut(SceneWord cutId) {
    data_.scenes.loadCut(cutId);
}

// Linux 0x08091670, 0x08091730, 0x08091790 | Windows 0x004af710, 0x004af750, 0x004af780
bool AssetGameSaveHost::applyCutTransform(const CutTransform& saved) {
    auto* cut = data_.scenes.findLoadedCut(saved.id);
    if (!cut) {
        return false;
    }
    cut->flags |= 1;
    cut->position = {saved.position[0], saved.position[1], saved.position[2]};
    for (std::size_t row = 0; row < 3; ++row) {
        std::copy(saved.rotation[row].begin(), saved.rotation[row].end(), cut->rotation.rows[row].begin());
    }
    return true;
}

} // namespace x3fl::save
