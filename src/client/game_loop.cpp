#include "exit.hpp"
#include "game.hpp"
#include "game/profile.hpp"
#include "story/native/native_commands.hpp"
#include "system/native_memory.hpp"

#include <bit>
#include <cstdio>

namespace x3::client {

namespace InputFlag = system::InputFlag;
namespace VideoFlag = system::VideoFlag;
using video::GameKey;

// Linux 0x080c4790 | Windows 0x005011c0
void Game::X_FlipVideoBuffers() {
    if (video.flags & VideoFlag::DisableVideoSurfaces) {
        return;
    }
    if (!(video.flags & VideoFlag::DoubleBuffer)) {
        auto front = video.X_GetVideoSurface(1);
        if (front && front->display && !front->display->children.empty()) {
            video::X_PropagateDisplayDirtyRects(*front->display);
            video.withFrontBuffer([&] {
                video.X_ClipDisplayDirtyRegions(*front->display, 0, 0,
                                                [this](const auto& source) { X_DrawFrameRate(&source); });
            });
        }
        return;
    }
    if (!(settings.profilingFlags & system::ProfilingFlag::SkipBufferFlip)) {
        video.flip();
    }
    video.flags ^= VideoFlag::AlternateBuffer;
    auto back = video.X_GetVideoSurface(0);
    if (back && back->display && (back->display->flags & video::EBMDisplay::TrackPreviousRegions) &&
        ((video.flags & VideoFlag::ClearCameraBuffersOnFlip) ||
         (settings.renderFlags & system::RenderFlag::DepthBuffer)) &&
        video.clearSceneCameraBuffers) {
        video.clearSceneCameraBuffers();
    }
    X_DrawFrameRate(nullptr);
}

// Linux 0x080c4890 | Windows 0x00501280
void Game::X_DrawFrameRate(const video::Bitmap* surface) {
    if (!(settings.profilingFlags & system::ProfilingFlag::ShowFrameRate) || !clock.averageFps) {
        return;
    }
    auto usage = system::memoryUsage();
    const double allocatedMiB = std::bit_cast<int>(usage.allocated) / 1048576.;
    char line[200];
    if (video.flags & VideoFlag::DoubleBuffer) {
        auto warp = engine3d::fixedMul(time.timeScale, 100);
        auto realWarp = engine3d::fixedMul(engine3d::fixedMul(time.timeScale, time.warpMultiplier), 100);
        std::snprintf(line, sizeof(line), "%u fps, Warp: %d%% (real %d%%), %3.3f MB, %d Allocs",
                      clock.averageFps, warp, realWarp, allocatedMiB,
                      std::bit_cast<int>(usage.calls - lastAllocationCount_));
        lastAllocationCount_ = usage.calls;
    } else {
        int count = 0;
        if (surface) {
            count = surface->display && (surface->display->flags & video::EBMDisplay::TrackPreviousRegions)
                        ? surface->display->regionCount
                        : surface->dirtyRectCount;
        }
        std::snprintf(line, sizeof(line), "%u fps, %04d Rect., %3.3f MB ", clock.averageFps, count,
                      allocatedMiB);
    }
    auto& text = settings.debugLines[0];
    if (text.size() < 255) {
        text.append(std::string_view(line).substr(0, 255 - text.size()));
    }
}

// Startup and location selection. Linux 0x08052fd0 | Windows 0x00476c60
void Game::CL_InitGame(const LaunchOptions& options) {
    clock.S_InitGameClocks();
    diagnostics.profilingFlags = [this] { return settings.profilingFlags; };
    diagnostics.systemMessage = [](std::string_view message) { S_SystemMessage(std::string(message)); };
    if (options.debugOutputPath) {
        diagnostics.setOutputPath(options.debugOutputPath);
    }
    state.storyString = options.fastStart;
    retailSaves_ = options.retailSaves;
    slots.storyOverride = options.storyOverride;
    if (!options.noAbout) {
        if (!P_LoadStoryLocation(options.config, true)) {
            P_Leave(1, options.config);
        }
        std::array<story::Value, 1> args{settings.language};
        call(0, "_Init", args);
        if (showLauncher && !showLauncher()) {
            P_Leave(0);
        }
        P_UnloadLocation(false);
    }
    systemTimer = 12;
    for (const auto& mod : settings.modNames) {
        data.assets.appendMod(mod);
    }
    if (settings.profilingFlags & system::ProfilingFlag::Benchmark) {
        settings.renderFlags &= ~system::RenderFlag::AutomaticQualityControl;
        settings.profilingFlags |= system::ProfilingFlag::SkipSettingsSave;
    }
    video.input.flags = settings.ioRequirements;
    if (openVideo) {
        openVideo();
    }
    constexpr unsigned kStartupSurfaceFlags =
        VideoFlag::DoubleBuffer | VideoFlag::ClearCameraBuffersOnFlip | (1u << 7);
    video.openVideoSurfaces(settings.videoFlags | kStartupSurfaceFlags);
    if (auto front = video.X_GetVideoSurface(1)) {
        settings.S_InitVideoFlagPresets(front->flags, video.flags);
    }
    videoOpened_ = true;
    textures.quality = settings.textureQuality;
    textures.deviceSettings = &settings;
    if (settings.playerLogoNumber < 0) {
        textures.playerLogoPath = settings.playerLogo;
    } else if (settings.playerLogoNumber < 5) {
        textures.playerLogoPath = "images/logo0" + std::to_string(settings.playerLogoNumber + 1) + ".jpg";
    }
    textures.loadDefaultTextures();
    data.B3DB_InitCatalogs(services.report);
    data.rendering.lowBumpTextures = (settings.renderFlags2 & system::RenderFlag2::LowQualityBumpMaps) != 0;
    video.input.flags |= InputFlag::ReadLatestKey;
    const int background = options.runInBackground >= 0
                               ? options.runInBackground
                               : system::Registry(directory).S_ReadRegistryInt("RunInBackground");
    if (background) {
        video.input.flags |= InputFlag::RunInBackground;
    } else {
        video.input.flags &= ~InputFlag::RunInBackground;
    }
    if (gameEdition() != GameEdition::TC) {
        video.initializeHeadTracking();
    }
    if (openAudio) {
        openAudio();
    }
    settings.memoryFillSpeed = system::measureMemoryFillSpeed(clock);
    if (!sound.SFX_Init()) {
        P_Leave(20);
    }
    if (!loading.P_LoadStartupScreenBitmaps()) {
        P_Leave(1, "GfxRes");
    }
    movies.MOV_RegisterEngine();
    // TC_Init. Linux 0x08086220 | Windows in CL_GameMain at 0x00477885
    if (prepareShaderResources && !prepareShaderResources()) {
        P_Leave(7);
    }
    data.B3D_LoadMaterialAndInterfaceResources(services.report);
    loading.openFrameDisplays();
    if (settings.profilingFlags & system::ProfilingFlag::GenerateTextureResources) {
        data.rendering.writeXboxTextureResourceFiles();
    }
    data.bodies.convertTextBodies = (settings.profilingFlags & system::ProfilingFlag::ConvertBodies) != 0;
    if (data.bodies.convertTextBodies) {
        data.bodies.B3DB_ConvertAllBodiesToBinary();
    }
    data.registerDockTunnelBody();
    data.objects.load(data.assets, &data.scenes, services.report, data.language());
    world.configure();
    video.X_FlipVideoBuffers();
    system::setMemoryPressureHandler([this] { CL_FlushAssetCaches(); });
    sound.definitions.load(data.assets, data.language());
    state.current = CL_InitialLocation(options, settings.profilingFlags);
}

int Game::CL_GameMain(const LaunchOptions& options) {
    try {
        CL_InitGame(options);
        for (;;) {
            CL_BeginLocation(options);
            while (CL_RunFrame()) {
            }
            CL_EndLocation();
            if (state.next.location == Location::Intro && state.next.object == 101 &&
                (settings.profilingFlags & system::ProfilingFlag::Benchmark)) {
                P_Leave(36);
            }
            state.current = state.next;
        }
    } catch (const LeaveGame& leave) {
        // P_Leave. Linux 0x08052230 | Windows 0x004762d0
        if (!leave.reason && videoOpened_ &&
            !(settings.profilingFlags & system::ProfilingFlag::SkipSettingsSave)) {
            if (!settings.S_SaveRegistrySettings(directory) && services.report) {
                services.report("Couldn't save registry settings.");
            }
            settings.profilingFlags |= system::ProfilingFlag::SkipSettingsSave;
        }
        if (leave.reason == 36 && videoOpened_) {
            S_SystemMessage(writeBenchmarkResults(state.benchmark, settings, video, directory));
        } else {
            reportExit(leave);
        }
        loading.P_FreeStartupScreenBitmaps();
        // ORIGINAL_BEHAVIOR: P_Leave reports an engine reason and always terminates the process with status zero.
        return 0;
    }
}

// Location entry in CL_GameMain and CL_GameLoop. Linux 0x08052fd0, 0x08054150 | Windows 0x00476c60, 0x00477c60
void Game::CL_BeginLocation(const LaunchOptions& options) {
    settings.cachePressure = 0;
    auto& current = state.current;
    switch (current.location) {
    case Location::Intro:
    case Location::Story:
    case Location::GalaxyEditor:
    case Location::Tutorial:
    case Location::Demo:
    case Location::PlayableDemo:
        state.locationName = options.locations[static_cast<int>(current.location)];
        break;
    case Location::SavedGame:
        break;
    case Location::ExitScreens:
        if (current.parameter == 1) {
            for (auto name : {"exit_01", "exit_02", "exit_03", "exit_04", "exit_05"}) {
                loading.P_ViewEBMFullscreen(name, 10);
            }
        } else if (state.storyString) {
            loading.P_ViewEBMFullscreen(*state.storyString, 30);
        }
        P_Leave(settings.profilingFlags & system::ProfilingFlag::Benchmark ? 36 : 0);
    default:
        P_Leave(0);
    }
    do {
        poll();
    } while (video.input.S_PopKeyEvent());
    state.next = {Location::Intro, 101, 950};
    state.exitLocation = false;
    movies.pause();
    state.modified = true;
    routes.clear();
    if (current.location == Location::SavedGame) {
        effects.init();
        loading.P_InitLoadingScreen();
        loading.P_ShowNextLoadingScreen();
        if (loadSlot && loadSlot(current.parameter % 100)) {
            callInput(current.object, "Restart", {current.parameter});
        } else {
            state.exitLocation = true;
        }
        return;
    }
    world.clientDataFlags = 0;
    if (current.object == 101) {
        loading.P_ViewLoadingScreen(LoadingScreen::splashPath(), time.realTimeMs, true);
    } else if (current.location != Location::Intro) {
        loading.P_InitLoadingScreen();
        loading.P_ShowNextLoadingScreen();
    }
    if (!P_LoadStoryLocation(state.locationName)) {
        P_Leave(1, state.locationName);
    }
    P_StartStoryLocation(state.locationName);
    effects.init();
    callInput(current.object, "Init", {current.parameter});
    world.configureSimulation(true, true);
    instruments.initialize();
    callInput(current.object, "Run", {current.parameter});
    // ORIGINAL_BEHAVIOR: Run gets two timer and Story updates before the first simulation frame.
    // The saved-game path above resumes with Restart and skips both updates.
    CL_UpdateAudioMovieAndTimerEvents();
    CL_UpdateAudioMovieAndTimerEvents();
}

// Intro input handling in CL_GameLoop. Linux 0x08054150 | Windows 0x00477c60
bool Game::introInput() {
    data.graph.flags &= ~engine3d::SceneGraphFlag::EnvironmentMapReady;
    const auto object = state.current.object;
    auto& input = video.input;
    int key = input.S_PopKeyEvent();
    const bool mouseInput = object >= 103 && object <= 105;
    if (!mouseInput) {
        if (input.leftDown()) {
            key = GameKey::MouseLeft;
        } else if (input.rightDown()) {
            key = GameKey::MouseRight;
        }
        if (input.wheel >= video::kWheelDeltaPerNotch) {
            key = GameKey::WheelUp;
            input.wheel -= video::kWheelDeltaPerNotch;
        } else if (input.wheel <= -video::kWheelDeltaPerNotch) {
            key = GameKey::WheelDown;
            input.wheel += video::kWheelDeltaPerNotch;
        }
    }
    if (!key) {
        for (unsigned i = 0; i < 30; ++i) {
            if (input.joystickButtons & (1u << i)) {
                key = GameKey::JoystickButton1 + i;
                break;
            }
        }
    }
    if (input.dx || input.dy) {
        callInput(object, "InputMouseDelta", {input.dx, input.dy});
    }
    callInput(object, "Input", {key});
    if (story::truth(state.replyValue)) {
        return false;
    }
    if (mouseInput) {
        int left = input.leftDown();
        callInput(object, "MouseInput", {GameKey::MouseLeft, left, left});
        callInput(object, "MouseInput", {GameKey::MouseRight, int(input.rightDown()), 0});
        if (input.dx) {
            callInput(object, "MouseInput", {GameKey::MouseDeltaX, input.dx, 0});
        }
        if (input.dy) {
            callInput(object, "MouseInput", {GameKey::MouseDeltaY, input.dy, 0});
        }
    }
    return true;
}

// Linux 0x08055410 | Windows 0x004787b0
bool Game::CL_PollPlayerInput() {
    auto& input = video.input;
    int oldKey = previousKey_;
    int key = input.S_PopKeyEvent();
    previousKey_ = key;
    if (state.flags & ClientState::Paused) {
        auto oldMouse = input.mouseButtons;
        auto oldJoystick = input.joystickButtons;
        while ((!key || !((key ^ oldKey) & video::kKeyCodeMask)) && !(input.mouseButtons & ~oldMouse) &&
               (gameEdition() != GameEdition::FL || !(input.joystickButtons & ~oldJoystick))) {
            oldKey = key;
            oldMouse = input.mouseButtons;
            oldJoystick = input.joystickButtons;
            poll();
            key = input.S_PopKeyEvent();
        }
        state.flags = (state.flags & ~(ClientState::Paused | ClientState::SuppressResumeKey)) |
                      ClientState::SuppressResumeKey;
        clock.S_ResetFrameTimers();
        previousKey_ = key;
        return true;
    }
    if (state.flags & ClientState::SuppressResumeKey) {
        if (key && !((key ^ oldKey) & video::kKeyCodeMask)) {
            key = 0;
        } else {
            state.flags &= ~ClientState::SuppressResumeKey;
        }
    }
    // ORIGINAL_BEHAVIOR: After a synthesized press, an empty key queue reuses
    // the previous poll's Input result. A result of 2 still suppresses controls.
    if (!playerInput_.synthesized || key) {
        inputResult_ = CL_InvokeStoryInput(key);
        if (inputResult_ == -1) {
            return false;
        }
    }
    playerInput_.synthesized = false;
    auto& manager = instruments.manager;
    auto* cockpit = manager.find(manager.activeCockpitId);
    auto* ship = cockpit
                     ? world.find((cockpit->viewMode & 4 ? cockpit->cockpitReference : cockpit->reference).id)
                     : nullptr;
#ifdef __ANDROID__
    input.flightControls = ship && inputResult_ != 2;
    auto* sidebar = data.graph.find(manager.displayInstance.id);
    input.flightSidebar = input.flightControls && gameEdition() == GameEdition::FL && video.height() == 768 &&
                          sidebar && sidebar->position.x >= 0 &&
                          !(sidebar->flags & engine3d::InstanceFlag::Invisible);
#endif
    playerInput_.CL_ProcessPlayerInput(*this, ship, inputResult_ != 2);
    return true;
}

// Linux 0x08054150, relative input block in CL_GameLoop
void Game::updateRelativeMouse() {
#ifndef X3_D3D9
    int grab = video.input.mouseGrabMode >= 0 ? video.input.mouseGrabMode : mouseGrab;
    if (grab == 2) {
        return;
    }
    callInput(502, "GetSteeringMode");
    const bool relative = story::nativeInteger(state.replyValue) != 0;
    if (!relative) {
        callInput(502, "GetCursorX");
        storyCursorX = story::nativeInteger(state.replyValue);
        callInput(502, "GetCursorY");
        storyCursorY = story::nativeInteger(state.replyValue);
    }
    video.input.storyCursorX = storyCursorX;
    video.input.storyCursorY = storyCursorY;
    if (relative != video.input.relative) {
        video.input.relative = relative;
        if (grab == 1) {
            video.relativeMouse(relative);
        }
    }
#endif
}

// Frame and location teardown in CL_GameLoop. Linux 0x08054150 | Windows 0x00477c60
bool Game::CL_RunFrame() {
    if (state.exitLocation) {
        return false;
    }
    settings.profilingFlags &= ~system::ProfilingFlag::ExcludeFromMinimumFps;
    ++clock.frameNumber;
    fonts.beginFrame(clock.averageFps);
    if (steamCallbacks) {
        steamCallbacks();
    }
    if (state.flags & ClientState::Paused) {
        clock.S_ResetFrameTimers();
    }
    CL_UpdateAudioMovieAndTimerEvents();
    effects.setFrame(time.gameTimeMs, time.frameDeltaMs, settings.renderFlags, settings.renderFlags2);
    if (!(state.flags & ClientState::Paused)) {
        data.graph.jobs.update(time.gameTimeMs);
        world.timeScale = time.timeScale;
        world.weapons.adaptiveDetailPercent = settings.adaptiveDetail;
        world.update(time.gameTimeMs, time.frameDeltaMs);
        world.purge();
    }
    if (!(state.current.location == Location::Intro ? introInput() : CL_PollPlayerInput())) {
        state.exitLocation = true;
        return false;
    }
    updateRelativeMouse();
    if (state.flags & ClientState::SaveRequested) {
        callInput(state.current.object, "BeforeSave");
        state.flags &= ~ClientState::SaveRequested;
        const int result = saveSlot && saveSlot(state.saveSlot);
        state.gameName.clear();
        state.secondName.clear();
        // ORIGINAL_BEHAVIOR: Fall back only if SaveFinished2 failed to start. Its return value is ignored.
        if (!callInput(state.current.object, "SaveFinished2", {result})) {
            callInput(state.current.object, "SaveFinished", {result});
        }
    }
    int originalDetail = settings.adaptiveDetail;
    int originalDistance = settings.viewDistance;
    if (state.screenshotPending) {
        settings.adaptiveDetail = 100;
        settings.viewDistance = 4;
    }
    effects.moveExplObjects();
    instruments.update();
    if (renderScenes) {
        renderScenes();
    }
    if (state.screenshotPending) {
        settings.adaptiveDetail = originalDetail;
        settings.viewDistance = originalDistance;
    }
    detail_.P_AdjustDetailForFrameRate(settings, time);
    if (state.screenshotPending && (video.flags & VideoFlag::Windowed)) {
        X_SaveScreenshot();
    }
    video.X_FlipVideoBuffers();
    if (state.screenshotPending && !(video.flags & VideoFlag::Windowed)) {
        X_SaveScreenshot();
    }
    state.screenshotPending = false;
    state.benchmark.frame(time.gameTimeMs, clock.averageFps, settings.profilingFlags);
    return !state.exitLocation;
}

void Game::CL_EndLocation() {
#ifdef __ANDROID__
    video.input.flightControls = video.input.flightSidebar = false;
#endif
    queue(state.current.object, "Stop");
    effects.shutdown();
    sound.unloadDefinitions();
    world.reset();
    instruments.shutdown();
    P_UnloadLocation(false);
    time.timeScale = engine3d::kFixedOne;
    video.input.S_PopKeyEvent();
}
} // namespace x3::client
