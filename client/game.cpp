#include "game.hpp"

#include "../story/job_commands.hpp"
#include "../story/native_commands.hpp"
#include "../story/signatures.hpp"
#include "../system/native_memory.hpp"
#include "../types/native_commands.hpp"

namespace x3fl::client {

using story::NativeGroup;

namespace {
std::vector<story::Value> arguments(std::span<const int> integers) {
    return {integers.begin(), integers.end()};
}
}

// ORIGINAL_DEVIATION: Retail uses save/ unconditionally. Keep its slots separate unless explicitly selected.
std::filesystem::path Game::saveDirectory() const {
    return directory / (retailSaves_ ? "save" : "save-reconstructed");
}

// Engine registration and shared resource bindings in CL_GameMain. Linux 0x08052fd0 | Windows 0x00476c60
Game::Game(GameData& gameData, system::SystemState& systemSettings, video::Display& display,
           const std::filesystem::path& user, audio::ChannelOutput& output,
           audio::SoundSettings soundSettings, movie::OpenStream streams, movie::LookupTexture movieTextures,
           types::Report report)
    : data(gameData), settings(systemSettings), video(display), directory(user), clock(time),
      texts(gameData.language(), report), routes(report), world(gameData),
      textures(gameData.assets, gameData.language()),
      fonts(gameData.assets, textures, systemSettings, gameData.language()),
      raster(gameData.rendering, gameData.animations, textures, fonts, systemSettings),
      loading(gameData.assets, textures, video, systemSettings, time, clock, gameData.random),
      movies(
          std::move(streams),
          [this](auto address, int value) { sendResult(address.engine, address.call, value); },
          movieTextures ? std::move(movieTextures)
                        : movie::LookupTexture([this](auto id) { return raster.cachedMovieSurface(id); }),
          systemSettings.musicVolume, systemSettings.voiceVolume, movie::Voices::Initialization::Deferred),
      sound(
          gameData.assets, gameData.random, time.realTimeMs, output, movies,
          [this](auto address, int value) { sendResult(address.engine, address.call, value); }, soundSettings,
          audio::SoundSystem::Initialization::Deferred, &systemSettings),
      effects(world, sound), recorder(gameData, effects.particles, user), instruments(*this), slots(*this) {
    clock.timeChanged = [this] { syncGameTime(); };
    diagnostics.memoryTotals = [] {
        auto usage = system::memoryUsage();
        return story::EngineMemoryTotals{usage.allocated, usage.classes[0]};
    };
    diagnostics.averageFrameRate = [this] { return clock.averageFps; };

    effects.callStory = [this](int objectId, auto method) { call(objectId, method, {}, NativeGroup::SA, 0); };
    world.movies = &movies;
    world.services.systemTimer = [this] { return systemTimer; };
    world.services.freeBodyResources = [this](bool force) { B3D_FreeAllBodies(force); };
    world.services.resetFrameTimers = [this] { clock.S_ResetFrameTimers(); };
    world.services.resolveString = [this](const story::Value& v) -> std::optional<std::string_view> {
        return program_ ? story::stringValue(*program_, v) : std::nullopt;
    };

    data.graph.loadOriginalTexture = [this](int id) { raster.TC_GetOriginalTexture(id); };
    video.flipGameFrame = [this] { X_FlipVideoBuffers(); };
    video.pauseMovies = [this] { movies.pause(); };
    video.notifyLeave = [this] { CL_NotifyLeaveAndExit(); };
    video.relieveMemoryPressure = system::relieveMemoryPressure;
    slots.setDeviceGamma = [this](int gamma) { video.setGamma(gamma); };
    recorder.canvas = &raster;
    raster.recording = &recorder;
    world.takes.clearEffects = [this] { effects.clearAll(); };
    data.graph.releaseSceneParticles = [this](auto& scene) { effects.particles.releaseScene(scene); };
    effects.bindWorldServices();
    slots.clearEffects = [this] { effects.clearAll(); };
    slots.freeActiveEffectObjects = [this] { effects.clearActive(); };
    loadSlot = [this](int slot) { return slots.load(saveDirectory(), slot); };
    saveSlot = [this](int slot) {
        return slots.save(saveDirectory(), slot, {state.gameName, state.secondName, state.saveParameter});
    };
    world.services.removedFromInstruments = [this](const auto& object) { instruments.removedObject(object); };
    world.services.callGlobal = [this](auto method, auto args) {
        call(0, method, arguments(args), NativeGroup::SA);
    };

    services.report = std::move(report);
    world.services.forceEffect = [this](int type, int x, int z) { video.forceEffect(type, x, z); };
    textures.quality = settings.textureQuality;
    textures.report = services.report;
    world.services.report = services.report;
    world.natives.typeCommands.emplace(program_, services.report, validationReport_);
    world.services.currentStoryAddress = [this] {
        auto task = runtime_ ? runtime_->currentTask() : nullptr;
        return task ? diagnostics.taskAddress(*runtime_, *task) : std::string("no story address");
    };
    world.services.hasClass = [this](int id, int base) {
        if (!program_) {
            return false;
        }
        for (auto* c = runtime_->classOf(id); c; c = program_->findClass(c->parentId)) {
            if (c->id == base) {
                return true;
            }
        }
        return false;
    };
    world.services.queueStory = [this](int object, auto method, auto args) {
        call(object, method, arguments(args), NativeGroup::SA);
    };
    world.services.callStoryValues = [this](int object, auto method, auto args) {
        call(object, method, args, NativeGroup::SA, 0, story::ArgumentConvention::Values);
    };
    world.services.callStory = [this](const auto& object, auto method, auto args) {
        return objectQuery(object, method, args);
    };
    world.services.sendInteger = [this](int engine, int cookie, int value) {
        sendResult(engine, cookie, value);
    };
    world.services.text = [this](int page, int entry) { return std::string(texts.get(page, entry)); };
    data.animations.startMovie = [this](int texture, const engine3d::TextureAnimationDefinition& a) {
        if (movies.load(a.movie, 0) && movies.connect(a.movie, texture)) {
            movies.playFrom({}, a.movie, {a.movieStart[0], a.movieStart[1], a.movieStart[2]},
                            {a.movieEnd[0], a.movieEnd[1], a.movieEnd[2]}, false);
        }
    };
    data.bodies.updateMovies = data.scenes.updateMovies = [this] { movies.update(); };
    data.graph.jobs.engineReply = world.services.sendInteger;
    data.graph.jobs.storyCutEvent = [this](int object, auto event, int value) {
        std::array<story::Value, 2> args{std::string(event), value};
        call(object, "CutEvent", args, 0, 0, story::ArgumentConvention::Values);
    };
    data.graph.stopSound = [this](int sample, int channel) { sound.stopChannel(sample, channel); };
    if (auto native = dynamic_cast<audio::NativeOutput*>(&output)) {
        sceneSound_ =
            std::make_unique<audio::SceneSound>(data.graph, data.bodies, sound, *native, settings.soundFlags);
        data.graph.beginViewSound = [this](const auto& camera) { sceneSound_->beginView(camera); };
        data.graph.endViewSound = [this](const auto& camera) { sceneSound_->endView(camera); };
        data.graph.updateSceneSound = [this](auto& scene, auto& camera) {
            sceneSound_->update(scene, camera, max3DSounds);
        };
    }
}

// Final game-state release in P_Leave. Linux 0x08052230 | Windows 0x004762d0
Game::~Game() {
    system::setMemoryPressureHandler({});
    if (sceneSound_) {
        sceneSound_->stopSceneChannels();
    }
    effects.shutdown();
    world.reset();
    instruments.shutdown();
    P_UnloadLocation(true);

    data.graph.loadOriginalTexture = {};
    video.flipGameFrame = {};
    video.pauseMovies = {};
    video.notifyLeave = {};
    video.relieveMemoryPressure = {};
    data.graph.releaseSceneParticles = {};
    data.graph.updateSceneSound = {};
    data.graph.beginViewSound = {};
    data.graph.endViewSound = {};
    data.graph.stopSound = {};
    data.graph.jobs.storyCutEvent = {};
    data.graph.jobs.engineReply = {};
    data.animations.startMovie = {};
    data.bodies.updateMovies = {};
    data.scenes.updateMovies = {};
}

story::TaskHandle Game::call(int object, std::string_view method, std::span<const story::Value> args,
                             int caller, int cookie, story::ArgumentConvention convention) {
    if (!natives_) {
        return {};
    }
    return runtime_->launch(object, method, args, natives_->dispatch(), {},
                            {caller, cookie, story::STORY_RESULT_INTEGER}, convention);
}

void Game::queue(int object, std::string_view method, std::initializer_list<story::Value> args) {
    call(object, method, args);
}

bool Game::callInput(int object, std::string_view name, std::initializer_list<story::Value> args) {
    state.received = false;
    return bool(call(object, name, args, NativeGroup::X2));
}

// CL_NotifyLeaveAndExit. Linux 0x08052190 | Windows 0x00476250
void Game::CL_NotifyLeaveAndExit() {
    auto* type = program_ ? runtime_->classOf(state.current.object) : nullptr;
    if (type && program_->findMethod(*type, "NotifyLeave") &&
        call(state.current.object, "NotifyLeave", {}, NativeGroup::X2) && state.received &&
        story::truth(state.replyValue)) {
        return;
    }
    P_Leave(0);
}

std::optional<int> Game::objectQuery(const sector::SectorObject& object, std::string_view method,
                                     std::span<const int> args) {
    if (!program_ || !object.eventObjectId) {
        return {};
    }
    const int id = object.id;
    if (method == "GetScannerRange") {
        auto* type = runtime_->classOf(object.eventObjectId);
        if (!type || !program_->findMethod(*type, method)) {
            return {};
        }
    }
    call(object.eventObjectId, method, arguments(args), NativeGroup::SA, id);
    // ORIGINAL_BEHAVIOR: Immediate SA queries read the object's last answer even if the new task yielded.
    if (auto* live = world.find(id)) {
        return live->storyResult.value_or(0);
    }
    return {};
}

void Game::sendResult(int engine, int cookie, int value) {
    if (runtime_) {
        runtime_->sendInteger(engine, cookie, value);
    }
}

// Linux 0x0805e850 | Windows 0x004b35c0
bool Game::P_LoadStoryLocation(std::string_view name, bool configuration) {
    P_UnloadLocation(false);
    return SB_LoadLocation(name, configuration);
}

// SB_LoadLocation. Linux 0x0809e250 | Windows 0x004b9360
bool Game::SB_LoadLocation(std::string_view name, bool configuration) {
    auto bytes = data.assets.readPreferred("addon2/L/" + std::string(name), "obj", data.language());
    if (!bytes) {
        return false;
    }
    std::unique_ptr<story::Program> next;
    try {
        const auto& groups =
            configuration ? story::configurationNativeGroups() : story::shippedNativeGroups();
        next = std::make_unique<story::Program>(story::Program::load(
            *bytes, name, groups,
            {.verifyStory = [this](auto image) { return story::verifyStory(data.assets, image); }}));
    } catch (const story::StoryFormatError& error) {
        natives_.reset();
        if (runtime_) {
            runtime_->unloadProgram();
        }
        program_.reset();
        if (services.report) {
            services.report(error.what());
        }
        return false;
    }
    natives_.reset();
    if (runtime_) {
        runtime_->unloadProgram();
    }
    program_ = std::move(next);
    if (runtime_) {
        runtime_->loadProgram(*program_);
    } else {
        runtime_ = std::make_unique<story::Runtime>(*program_);
    }
    if (configuration) {
        for (auto group : {NativeGroup::SA, NativeGroup::X2, NativeGroup::INS}) {
            runtime_->setNativeReturns(group, {});
        }
    } else {
        // SA_InitSectorManager. Linux 0x080e7c20 | Windows 0x0043dc30
        runtime_->setNativeReturns(NativeGroup::SA,
                                   {[this](int cookie, int n) { world.onStoryInteger(cookie, n); }, {}, {}});
        // X2 registration in CL_GameMain. Linux 0x08052fd0 | Windows 0x00476c60
        runtime_->setNativeReturns(NativeGroup::X2,
                                   {[this](int cookie, int n) { state.CL_SetReplyValue(cookie, n); },
                                    [this](int cookie, std::optional<std::string_view> text) {
                                        state.CL_SetReplyString(cookie, text);
                                    },
                                    {}});
        // INS_RegisterCommands. Linux 0x08134ee0 | Windows 0x0041df20
        runtime_->setNativeReturns(
            NativeGroup::INS, {[this](int, int n) { instruments.returnInteger(n); },
                               {},
                               [this](int, const story::Value& value) { instruments.returnValue(value); }});
    }
    natives_ = std::make_unique<story::GameNatives>(
        *runtime_, data.assets, texts, routes, world.natives, time, *this, system::kNativeRandomABI,
        [this](auto group, auto command, auto args) { return dispatch(group, command, args); }, directory);
    natives_->useDiagnostics(diagnostics);
    return true;
}

// Linux 0x0805e8a0 | Windows 0x004b35f0
void Game::P_UnloadLocation(bool includePersistent) {
    if (natives_) {
        natives_->timers().clear();
    }
    natives_.reset();
    if (runtime_) {
        runtime_->unloadProgram();
    }
    program_.reset();
    sound.clearLocation(includePersistent);
    data.graph.shadowAlpha = 200;
    data.graph.reset();
    B3D_FreeAllBodies(true);
    raster.TC_ReleaseCachedTextures();
    movies.clearLocation();
}

// Linux 0x0805e910 | Windows 0x004b3660
void Game::P_StartStoryLocation(std::string_view name) {
    std::array<story::Value, 1> args{std::string(name)};
    call(0, "_Init", args, 0, 0, story::ArgumentConvention::Values);
    CL_UpdateAudioMovieAndTimerEvents();
}

// CL_FlushAssetCaches. Linux 0x08058b20 | Windows 0x0047b620
void Game::CL_FlushAssetCaches() {
    data.bodies.flushUnused(data.graph.jobs);
    raster.TC_MemoryFlush(false);
    if (settings.usableRamMB <= 1199 && settings.cachePressure < 4) {
        ++settings.cachePressure;
    }
}

// B3D_FreeAllBodies. Linux 0x080822f0 | Windows 0x004a2360
void Game::B3D_FreeAllBodies(bool force) {
    if (force || settings.usableRamMB <= 1199) {
        data.scenes.freeAllCuts();
        data.bodies.clear();
        raster.TC_MemoryFlush(false);
    }
    settings.cachePressure = 0;
}

void Game::poll() {
    video.input.flags = settings.inputFlags;
    video.input.averageFps = clock.averageFps;
    video.input.gameTimeMs = time.gameTimeMs;
    video.poll();
    settings.inputFlags = video.input.flags;
    if (video.input.quit) {
        P_Leave(0);
    }
}

// J3D_StartPathJob reads the shared simulation time even from a resumed Story task.
// Linux 0x0808c0a0 | Windows 0x004aac60
void Game::syncGameTime() {
    data.graph.jobs.clock = time.gameTimeMs;
    world.setClock(time.gameTimeMs, time.frameDeltaMs);
    world.timeScale = time.timeScale;
    effects.setFrame(time.gameTimeMs, time.frameDeltaMs, settings.renderFlags, settings.renderFlags2);
    recorder.setClock(time.gameTimeMs, time.realTimeMs);
}

// Linux 0x08055630 | Windows 0x004789d0
void Game::CL_UpdateAudioMovieAndTimerEvents() {
    if (natives_) {
        natives_->timers().update();
    } else {
        syncGameTime();
    }
    poll();
    sound.update();
    if (natives_) {
        runtime_->runRunnableTasks(natives_->dispatch());
    }
    movies.update();
}

story::NativeResult Game::dispatch(std::uint16_t group, std::uint16_t cmd, std::span<story::Value> args) {
    const auto caller = [&] { return audio::ReplyAddress{NativeGroup::SE, runtime_->currentTaskId()}; };
    switch (group) {
    case NativeGroup::B3D:
        if (cmd >= story::J3D_GetNumPaths && cmd <= story::J3D_JobPlayAsyncS) {
            if (auto reply = story::dispatchJobCommand(data.graph, data.scenes, cmd, args, caller().call)) {
                return std::move(*reply);
            }
        } else if ((cmd >= story::B3D_MemStatistics && cmd <= story::B3D_ExitReplay) ||
                   cmd == story::B3D_DumpUsedBodies) {
            if (auto reply = recorder.dispatch(*program_, cmd, args)) {
                return std::move(*reply);
            }
        } else if (auto reply = B3D_SysCall(cmd, args)) {
            return std::move(*reply);
        }
        break;
    case NativeGroup::P:
        return P_SysCall(cmd, args);
    case NativeGroup::SFX:
        return audio::dispatchSoundCommand(sound, *program_, caller(), cmd, args,
                                           [this](int id) -> std::optional<audio::SpatialSource> {
                                               if (auto* instance = data.graph.find(id)) {
                                                   return audio::spatialSource(*instance);
                                               }
                                               return {};
                                           });
    case NativeGroup::MOV:
        return movie::dispatchMovieCommand(movies, data.assets, data.language(), caller(), cmd, args,
                                           [this](int object, auto name, int arg) {
                                               std::array<story::Value, 1> a{arg};
                                               call(object, name, a);
                                           });
    case NativeGroup::SA: {
        if ((cmd == story::SA_TypeCreatesDebris || cmd == story::SA_TypeCreatesWreck) && args.size() >= 2) {
            const auto mainType = args[0].getIf<int>();
            const auto subtype = args[1].getIf<int>();
            if (!mainType || !subtype) {
                return {story::NativeAction::Return, 0};
            }
            if (!data.objects.SA_ValidateMainAndSubType(*mainType, *subtype, validationReport_)) {
                return {story::NativeAction::Return, 0};
            }
            types::TypeId type{types::MainType(*mainType), *subtype};
            return {story::NativeAction::Return,
                    int(cmd == story::SA_TypeCreatesDebris ? effects.typeCreatesDebris(type)
                                                           : effects.typeCreatesWreck(type))};
        }
        break;
    }
    case NativeGroup::X2:
        return X2_SysCall(cmd, args);
    case NativeGroup::INS:
        return instruments.dispatch(cmd, args);
    }
    const auto& groups = story::shippedNativeGroups();
    std::string name = (group < groups.size() && cmd < groups[group].size())
                           ? std::string(groups[group][cmd])
                           : std::to_string(group) + "/" + std::to_string(cmd);
    const auto task = runtime_->currentTask();
    throw story::StoryFormatError("Unreconstructed native " + name + " in " + state.locationName +
                                  " at story PC " + std::to_string(task ? task->pc : 0));
}

} // namespace x3fl::client
