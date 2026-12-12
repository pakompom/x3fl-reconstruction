#pragma once

#include "engine3d/scene/scene_jobs.hpp"
#include "story/native/native_result.hpp"
#include "system/hash_table.hpp"

#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace x3fl::save {
struct CutsceneTake;
}

namespace x3fl::sector {

class SectorWorld;
struct SectorObject;

class CutsceneTakes {
public:
    explicit CutsceneTakes(SectorWorld& world) : world_(world) {}

    std::optional<story::NativeResult> dispatch(std::uint16_t command, std::span<const story::Value> args,
                                                int callerTask);
    void removeObject(SectorObject& object);
    void clear();
    std::vector<save::CutsceneTake> saveState() const;
    bool restoreState(std::span<const save::CutsceneTake> saved);
    std::function<void()> clearEffects;

private:
    struct Take {
        int id{};
        int renderId{};
        int spaceId{};
        int savedField10{};
        std::vector<int> pathObjectIds;
    };

    SectorWorld& world_;
    system::HashTable<Take> takes_;
    int replacementBody_{};
    Take* find(int id);
    std::optional<story::NativeResult> dispatchCutQuery(std::uint16_t, std::span<const story::Value>);
    int allocate(SectorObject& space);
    void release(int id);
    bool loadCut(Take&, int cutId, engine3d::SceneInstance& camera);
    void unloadCut(Take&);
    bool start(Take&, int cutId, int marker, int flags, engine3d::SceneInstance& camera,
               const engine3d::Vec3* position, const engine3d::Basis* rotation);
    bool startFromIndex(Take&, int marker, int flags, const engine3d::Vec3*, const engine3d::Basis*);
};

} // namespace x3fl::sector
