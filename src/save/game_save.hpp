#pragma once

#include "instruments.hpp"
#include "scene_state.hpp"
#include "sections.hpp"
#include "story_state.hpp"

#include <filesystem>
#include <optional>
#include <string>

namespace x3fl::system {
struct ClockState;
class Timers;
}

namespace x3fl::save {

struct SaveTitle {
    std::string gameName;
    std::string secondName;
    std::int32_t saveParameter{};
};

inline constexpr int kManualSlotCount = 10;
inline constexpr int kAutosaveSlotCount = 3;
inline constexpr int kSlotCount = kManualSlotCount + kAutosaveSlotCount;

struct SlotInfo {
    std::string gameName;
    std::string secondName;
    std::int32_t saveParameter{};
    std::int32_t compileMarker{};
    std::int32_t modifiedTime{};
};

struct GameSaveState {
    std::string storyLocation;
    std::int32_t locationObject{};
    std::int32_t locationParameter{};
    std::uint32_t language{};
    std::uint32_t systemTimer{};
    system::ClockState& clock;
    system::Timers& timers;
    StoryState& story;
    SceneState& scene;
    engine3d::ResourceCatalog& catalog;
    SectorState& sectors;
    sector::GalaxyRoutes& galaxy;
    InstrumentState* instruments;
    const MovieState* movies;
    const SoundState* sound;
};

class GameSaveHost : public MediaHost, public InstrumentSaveHost, public SceneSaveHost {
public:
    virtual void pauseMovies() = 0;
    virtual void clearEffects() = 0;
    virtual void freeActiveEffectObjects() = 0;
    virtual void evictUnusedBodies(bool saving) = 0;

    virtual void captureStoryState(StoryState&) {}

    virtual bool loadStoryLocation(std::string_view savedLocation) = 0;
    virtual bool
    installStoryState(const StoryState&) = 0; // Resolve references, migrate variables/PCs, restore queues.

    virtual bool installSceneState(SceneState&) {
        return true;
    }

    virtual bool installSectorState(SectorState&) {
        return true;
    }

    virtual InstrumentState* createInstruments() = 0; // ID_LoadInstrumentResources
    virtual std::int32_t highestNativeGroup() const = 0;
    virtual void resetFrameTimers() = 0;
    // P_Leave(29), called after the timers have been cleared.
    virtual void leaveOnLoadFailure(const std::filesystem::path&, int reason) = 0;
};

// directory is the resolved save directory. Script slots are zero-based.
bool saveSlot(const std::filesystem::path& directory, int slot, const SaveTitle& title, GameSaveState& state,
              GameSaveHost& host);
bool loadSlot(const std::filesystem::path& directory, int slot, GameSaveState& state, GameSaveHost& host);
std::array<std::optional<SlotInfo>, kSlotCount> listSlots(const std::filesystem::path& directory);

} // namespace x3fl::save
