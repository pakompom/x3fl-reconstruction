#pragma once

#include "audio/scene_sound.hpp"
#include "audio/sound_commands.hpp"
#include "client/input/player_input.hpp"
#include "client_state.hpp"
#include "effects/effect_system.hpp"
#include "game/data.hpp"
#include "loading_screen.hpp"
#include "movie/movie_commands.hpp"
#include "presentation/cockpit/cockpits.hpp"
#include "recording/recorder.hpp"
#include "save/live/live_slots.hpp"
#include "sector/galaxy_routes.hpp"
#include "sector/sector_world.hpp"
#include "story/native/game_natives.hpp"
#include "system/timers.hpp"
#include "text/text_database.hpp"
#include "video/texture_canvas.hpp"

namespace x3fl::client {

struct ClientServices {
    std::function<bool(std::string_view, int, std::optional<std::string_view>, bool)> showGamepadText;
    std::function<std::optional<std::string>()> lastGamepadText;
    // Steam's user stats and friends interfaces consume the STA suffix of the X2 command table.
    std::function<story::Value(std::uint16_t, std::span<const story::Value>)> steam;
    std::function<void(std::string_view)> report;
};

class Game : public system::TimerServices {
public:
    Game(GameData& data, system::SystemState& settings, video::Display& video,
         const std::filesystem::path& user, audio::ChannelOutput& audio, audio::SoundSettings soundSettings,
         movie::OpenStream streams, movie::LookupTexture movieTextures = {}, types::Report report = {});
    ~Game();
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    bool P_LoadStoryLocation(std::string_view name, bool configuration = false);
    bool SB_LoadLocation(std::string_view name, bool configuration = false);
    void P_StartStoryLocation(std::string_view name);
    void CL_FlushAssetCaches();
    void B3D_FreeAllBodies(bool force);
    void P_UnloadLocation(bool includePersistent);
    void CL_UpdateAudioMovieAndTimerEvents();
    void CL_NotifyLeaveAndExit();

    void CL_InitGame(const LaunchOptions&);
    void CL_BeginLocation(const LaunchOptions&);
    bool CL_RunFrame();
    void CL_EndLocation();
    int CL_GameMain(const LaunchOptions&);

    story::Runtime* runtime() {
        return program_ ? runtime_.get() : nullptr;
    }

    story::GameNatives* natives() {
        return natives_.get();
    }

    const story::Program* program() const {
        return program_.get();
    }

    story::TaskHandle call(int object, std::string_view method, std::span<const story::Value> args = {},
                           int caller = 0, int cookie = 0,
                           story::ArgumentConvention convention = story::ArgumentConvention::Integers);
    void queue(int object, std::string_view method, std::initializer_list<story::Value> args = {});
    bool callInput(int object, std::string_view method, std::initializer_list<story::Value> args = {});
    int CL_InvokeStoryInput(int key);
    int CL_TranslateKey(int key);
    int CL_CheckEquipment(int ware);
    std::optional<int> objectQuery(const sector::SectorObject& object, std::string_view method,
                                   std::span<const int> args);

    void sendResult(int engine, int call, int value) override;

    void updateClock() override {
        clock.X_UpdateClock();
    }

    void syncGameTime() override;

    int readSystemClock() override {
        return clock.S_UpdateGameClocks();
    }

    int nextCRand() override {
        return data.random.nextCRand();
    }

    GameData& data;
    system::SystemState& settings;
    video::Display& video;
    const std::filesystem::path directory;

    ClientState state;
    system::ClockState time;
    system::GameClock clock;
    text::TextDatabase texts;
    story::Diagnostics diagnostics;

    sector::GalaxyRoutes routes;
    sector::SectorWorld world;

    video::TextureLoader textures;
    video::Fonts fonts;
    video::TextureCanvas raster;
    LoadingScreen loading;
    movie::MovieSystem movies;
    audio::SoundSystem sound;
    effects::EffectSystem effects;
    recording::Recorder recorder;

    ClientServices services;
    presentation::Cockpits instruments;
    save::LiveSlots slots;

    std::function<bool(int slot)> loadSlot;
    std::function<bool(int slot)> saveSlot;
    std::function<bool()> showLauncher;
    std::function<void()> renderScenes;
    std::function<void()> steamCallbacks;
    std::function<void()> openVideo;
    std::function<bool()> prepareShaderResources;
    std::function<void()> openAudio;
    int systemTimer{};
    int mouseGrab{1};
    int storyCursorX{};
    int storyCursorY{};
    int max3DSounds{16};
    bool allowModifiedStats{};

private:
    system::Registry registry_{directory};
    void X_FlipVideoBuffers();
    void X_DrawFrameRate(const video::Bitmap*);
    std::uint32_t lastAllocationCount_{};
    std::unique_ptr<story::Program> program_;
    std::unique_ptr<story::Runtime> runtime_;
    std::unique_ptr<story::GameNatives> natives_;
    std::unique_ptr<audio::SceneSound> sceneSound_;
    AdaptiveDetail detail_;
    bool videoOpened_{};
    int previousKey_{};
    int inputResult_{};
    PlayerInput playerInput_;
    types::Report validationReport_ = [this](std::string_view message) {
        if (services.report) {
            services.report(std::string(message) + " " + world.services.currentStoryAddress());
        }
    };
    story::NativeResult dispatch(std::uint16_t group, std::uint16_t command, std::span<story::Value> args);
    story::NativeResult P_SysCall(std::uint16_t, std::span<const story::Value>);
    story::NativeResult X2_SysCall(std::uint16_t, std::span<const story::Value>);
    bool retailSaves_{};
    std::filesystem::path saveDirectory() const;
    story::Value X2_LoadSaveNames() const;
    std::optional<story::NativeResult> B3D_SysCall(std::uint16_t, std::span<const story::Value>);
    int lastScreenshot_{};
    float captureRemainder_{};
    void X_SaveScreenshot();
    std::optional<std::string> formatKey(std::uint16_t combination, int uppercase) const;
    void poll();
    bool introInput();
    bool CL_PollPlayerInput();
    void updateRelativeMouse();
};
} // namespace x3fl::client
