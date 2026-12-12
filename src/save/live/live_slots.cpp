#include "live_slots.hpp"

#include "client/exit.hpp"
#include "client/game.hpp"
#include "game_assets.hpp"
#include "live_scene.hpp"
#include "live_sector.hpp"
#include "presentation/cockpit/cockpits.hpp"
#include "system/timers.hpp"

namespace x3fl::save {
namespace {
struct SavedSubsystems {
    StoryState story;
    SceneState scene;
    SectorState sectors;
    MovieState movies;
    SoundState sound;
};

// P_Load reads the TIME section before it replaces the Story interpreter. Keep its timers
// linked independently during that transition, then hand the queue to the installed location.
class PendingTimers final : public system::TimerHost {
public:
    explicit PendingTimers(client::Game& g) : timers(g.time, *this, system::kNativeRandomABI), game(g) {}

    system::Timers timers;

    void sendResult(int engine, int call, int value) override {
        game.sendResult(engine, call, value);
    }

    void returnToTask(int task, int value) override {
        game.sendResult(1, task, value);
    }

    void updateClock() override {
        game.updateClock();
    }

    int readSystemClock() override {
        return game.readSystemClock();
    }

    int nextCRand() override {
        return game.nextCRand();
    }

private:
    client::Game& game;
};

class SlotTransfer final : public AssetGameSaveHost {
public:
    SlotTransfer(client::Game& g, LiveSlots& slots, SavedSubsystems& storage)
        : AssetGameSaveHost(g.data, storage.scene), game(g), hooks(slots), images(storage) {}

    client::Game& game;
    LiveSlots& hooks;
    SavedSubsystems& images;
    GameSaveState* reading{};
    bool restoredGraph{};

    GameSaveState state(system::Timers& timers) {
        return {game.state.locationName,
                game.state.current.object,
                game.state.current.parameter,
                std::uint32_t(game.data.language()),
                std::uint32_t(game.systemTimer),
                game.time,
                timers,
                images.story,
                images.scene,
                game.data.models,
                images.sectors,
                game.routes,
                &game.instruments.manager,
                &images.movies,
                &images.sound};
    }

    void pauseMovies() override {
        // MOV_SetPaused emits pending script replies before MOV_SaveGame snapshots the list.
        game.movies.pause();
        images.movies = game.movies.saveState();
        images.sound = game.sound.saveState();
    }

    int soundLanguage() const override {
        return game.sound.language;
    }

    bool loadVoices(int fileId) override {
        return game.movies.voices.load(game.data.assets, fileId, game.data.language());
    }

    // Linux 0x08098a30 | Windows 0x004b4f90
    void ensureMovieOpen(int id, unsigned flags) override {
        game.movies.load(id, flags);
    }

    void connectTexture(int id, int texture) override {
        game.movies.connect(id, texture);
    }

    // Linux 0x0809c660 | Windows 0x004b7f30
    void soundReply(int engine, int call, int value) override {
        game.sendResult(engine, call, value);
    }

    // EO_ClearAllEffects and EO_FreeActiveEffectObjects. Linux 0x081576f0, 0x081575d0 | Windows 0x004178f0, 0x004177e0
    void clearEffects() override {
        if (hooks.clearEffects) {
            hooks.clearEffects();
        }
    }

    void freeActiveEffectObjects() override {
        if (hooks.freeActiveEffectObjects) {
            hooks.freeActiveEffectObjects();
        }
    }

    void evictUnusedBodies(bool saving) override {
        game.data.bodies.evictUnused(game.time.gameTimeMs, saving ? 1 : 0);
    }

    void captureStoryState(StoryState& state) override {
        state = game.runtime()->saveState();
    }

    // SB_LoadGame. Linux 0x080a2cd0 | Windows 0x004bd050
    bool loadStoryLocation(std::string_view location) override {
        game.syncGameTime();
        // Direct slot loads can enter here with the old actors and cockpit still attached.
        // CL_EndLocation releases these owners before P_UnloadLocation destroys their graph.
        clearEffects();
        freeActiveEffectObjects();
        game.world.reset();
        game.instruments.shutdown();
        // Detached cockpit lights, independent B3D jobs and the lensflare scene have no sector owner.
        game.data.graph.reset();
        // The incoming NAME section replaces the dynamic body IDs referenced by cached cuts.
        game.B3D_FreeAllBodies(true);
        // ORIGINAL_BEHAVIOR: The outer XSA3 name belongs to the client. Only the inner STOR program name
        // is replaced by -load/-story, and the program is loaded again even if already active.
        if (reading) {
            game.state.locationName = reading->storyLocation;
        }
        if (!game.SB_LoadLocation(hooks.storyOverride ? std::string_view(*hooks.storyOverride) : location)) {
            return false;
        }
        if (reading) {
            game.state.current.object = reading->locationObject;
            game.state.current.parameter = reading->locationParameter;
        }
        return true;
    }

    bool installStoryState(const StoryState& saved) override {
        return game.runtime() && game.runtime()->restoreState(saved);
    }

    std::string_view textureName(std::uint16_t texture) const override {
        return game.data.rendering.textureName(static_cast<std::int16_t>(texture));
    }

    std::int16_t resolveTexture(std::string_view name) override {
        return static_cast<std::int16_t>(game.data.rendering.textureId(name));
    }

    std::optional<TextureFrameRange> textureFrames(int id) const override {
        const auto* d = game.data.animations.find(id);
        if (!d) {
            return {};
        }
        TextureFrameRange r{std::uint16_t(d->first), std::uint16_t(d->last), {}};
        if (!d->frames.empty() || !d->steps.empty() || !d->tiles.empty()) {
            r.timedTextureIds = d->savedFrameIds;
        }
        return r;
    }

    // B3D_SaveGame. Linux 0x08071520 | Windows 0x00492600
    void clearCameraLensflares(SceneState& scene) override {
        game.data.graph.clearCameraLensflares();
        if (hooks.clearCameraLensflares) {
            hooks.clearCameraLensflares();
        }
        captureSceneGraph(game.data, scene);
        // B3D_SetFrameBitmap. Linux 0x08070af0 | Windows 0x00491cb0
        int halfWidth = game.video.width() / 2;
        scene.frameProjectionScale = {halfWidth, engine3d::fixedMul(halfWidth, 81920)};
    }

    void captureSectorState(SectorState& state) override {
        captureSectorWorld(game.world, state);
    }

    // ID_Save / IC_LoadSaveCockpitFields. Linux 0x081388f0, 0x0814e660 | Windows 0x00420c40, 0x0041a400
    std::int32_t savedInstanceId(InstanceRef ref) const override {
        const auto* node = game.data.graph.find(ref.id);
        return node && !(node->flags2 & InstanceSaveFlag::OmitFromSave) ? node->id : 0;
    }

    void setGammaRamp(int value) override {
        game.settings.gamma = value;
        if (hooks.setDeviceGamma) {
            hooks.setDeviceGamma(value);
        }
    }

    // Both operations take place with the freshly restored SceneInstance in restoreSceneGraph.
    void setBodySound(SceneInstance&) override {}

    void makeCollisionBox(SceneInstance&) override {}

    void enableAllObjects(SceneState& scene) override {
        restoredGraph = restoreSceneGraph(game.data, scene);
    }

    bool installSceneState(SceneState&) override {
        return restoredGraph;
    }

    // B3D_CreateLensflareScene. Linux 0x08068410 | Windows 0x0048b2b0
    void createLensflareScene(SceneState& s) override {
        if (!restoredGraph) {
            return;
        }
        auto& graph = game.data.graph;
        graph.lensflareSceneId = s.lensflareScene;
        graph.lensflareProbeId = s.lensflareProbe;
        graph.createLensflareScene();
        s.lensflareScene = graph.lensflareSceneId;
        s.lensflareProbe = graph.lensflareProbeId;
    }

    void releaseInstanceResources(SceneInstance& entry) override {
        if (auto* node = game.data.graph.find(entry.id)) {
            game.data.graph.destroy(*node);
        }
    }

    void clearLoadMarks(SceneInstance& entry) override {
        if (auto* node = game.data.graph.find(entry.id)) {
            node->flags2 &= ~InstanceSaveFlag::LoadMarks;
        }
    }

    void linkObjectsAndCleanUp(SectorState&) override {
    } // restoreSectorWorld also needs the player ID after this callback.

    // SA_ReloadTypeDefinitions. Linux 0x080f0800 | Windows in SA_Load 0x00448bb0
    void reloadTypes() override {
        game.effects.init();
        AssetGameSaveHost::reloadTypes();
        game.world.configure();
    }

    bool installSectorState(SectorState& s) override {
        return restoreSectorWorld(game.world, s);
    }

    InstrumentState* createInstruments() override {
        game.instruments.initialize();
        return &game.instruments.manager;
    }

    int openFont(std::string_view name, int width, int height, unsigned flags, bool preload) override {
        return game.instruments.openFont(name, width, height, flags, preload);
    }

    void constructForLoad(Cockpit& c) override {
        game.instruments.constructForLoad(c);
    }

    void resetTargetOverlay(Cockpit& c) override {
        game.instruments.resetTargetOverlay(c);
    }

    int highestNativeGroup() const override {
        return int(story::shippedNativeGroups().size()) - 1;
    }

    void resetFrameTimers() override {
        game.clock.S_ResetFrameTimers();
    }

    void leaveOnLoadFailure(const std::filesystem::path&, int reason) override {
        client::P_Leave(reason);
    }
};
} // namespace

LiveSlots::LiveSlots(client::Game& game) : game_(game) {}

// P_Save. Linux 0x080557c0 | Windows 0x00478b30
bool LiveSlots::save(const std::filesystem::path& dir, int slot, const SaveTitle& title) {
    if (!game_.runtime() || !game_.natives()) {
        return false;
    }
    SavedSubsystems images;
    SlotTransfer transfer(game_, *this, images);
    auto state = transfer.state(game_.natives()->timers());
    return saveSlot(dir, slot, title, state, transfer);
}

// P_Load. Linux 0x08055ef0 | Windows 0x00479550
bool LiveSlots::load(const std::filesystem::path& dir, int slot) {
    PendingTimers pending(game_);
    SavedSubsystems images;
    SlotTransfer transfer(game_, *this, images);
    auto state = transfer.state(pending.timers);
    transfer.reading = &state;
    if (!loadSlot(dir, slot, state, transfer)) {
        return false;
    }
    pending.timers.transferScheduledTo(game_.natives()->timers());
    return true;
}

} // namespace x3fl::save
