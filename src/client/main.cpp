#include "audio/platform.hpp"
#include "exit.hpp"
#include "game.hpp"
#include "game/profile.hpp"
#include "movie/native_movie.hpp"
#include "steam/game_stats.hpp"
#include "story/commands/asset_commands.hpp"
#include "system/native_memory.hpp"
#ifdef X3_D3D9
#include "client/launcher/dialogs.hpp"
#include "engine3d/render/d3d9/d3d_renderer.hpp"
#include "video/win32/win_video_mode.hpp"
#else
#include "engine3d/render/sdl_gpu/gpu_renderer.hpp"
#endif

#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#ifdef __ANDROID__
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_main.h>
#endif

namespace x3::text::xml {

void initialize();
}

namespace fs = std::filesystem;
using namespace x3;

// CL_RunGameWithExceptionHandler / CL_GameMain. Linux 0x08052ef0 / 0x08052fd0 | Windows 0x00476be0 / 0x00476c60
int CL_RunGameWithExceptionHandler(int argc, char** argv) {
    story::Diagnostics startupDiagnostics;
    auto earlyReport = [&](std::string_view message) {
        std::error_code error;
        const auto directory = fs::current_path(error);
        if (error) {
            client::S_SystemMessage(std::string(message));
            return;
        }
        startupDiagnostics.report(directory, 0, std::string(message) + "\n");
    };
    try {
#ifndef _WIN32
        story::setLaunchArguments({argv, static_cast<std::size_t>(argc)});
#endif
        std::vector<std::string_view> args(argv + 1, argv + argc);
        fs::path root;
        try {
            root = client::selectInstallation(args);
        } catch (const std::invalid_argument& error) {
            client::S_SystemMessage(error.what());
            return EXIT_FAILURE;
        }
        text::xml::initialize();
        system::SystemState settings;
        settings.S_InitDefaultPlatformSettings();
        client::LaunchOptions options;
        // X_InitGeneral. Linux 0x080ca840 | Windows 0x0050a380
        settings.language = story::gameLanguage(vfs::AssetStore(root));
        client::X_InitGeneralArguments(
            args, settings, options,
            [&](auto path) {
                fs::current_path(path);
                root = fs::current_path();
            },
            [&](auto path) {
                if (!client::writeDebugOutputHeader(path, argv[0], args)) {
                    earlyReport("INIT:unable to write to file: -o");
                    client::P_Leave(1, "-o");
                }
                startupDiagnostics.setOutputPath(std::filesystem::path(path));
            });
        // X_InitGeneral seeds the process-wide generator after scanning arguments. Linux 0x080cb1a0 | Windows 0x0050ab74
        const auto randomSeed = static_cast<std::uint32_t>(std::time(nullptr));
        client::CL_ParseGameArguments(args, options, settings);
        if (!system::hasStartupMemory(settings.language)) {
            return 0;
        }
        steam::GameStats steam;
        if (!steam.Steam_Init()) {
            return 0;
        }
        if (options.clearStats) {
            steam.SteamStats_ResetAllStats(options.clearAchievements);
        }
        auto user = system::S_GetUserConfigDirectory();
        // Keep both session objects off the smaller Java-created SDL thread stack.
        auto dataOwner = std::make_unique<GameData>(root, settings.language);
        auto& data = *dataOwner;
        data.random.seed(randomSeed);
#ifdef X3_D3D9
        video::AdapterCatalog adapters(data.assets);
#endif
        if (!(settings.profilingFlags & system::ProfilingFlag::IgnoreSavedSettings)) {
            auto window = settings.videoFlags & system::VideoFlag::Windowed;
            auto managed = settings.renderFlags2 & system::RenderFlag2::ManagedBuffers;
            auto startupProfiling = settings.profilingFlags & 0xf0;
            if (settings.S_LoadRegistrySettings(user)) {
                settings.profilingFlags |= system::ProfilingFlag::LoadedSettings;
            } else {
                startupDiagnostics.report(fs::current_path(), 0,
                                          "Couldn't find registry settings.\nUsing defaults.\n");
                settings.profilingFlags &= ~system::ProfilingFlag::LoadedSettings;
            }
            settings.profilingFlags |= startupProfiling;
            settings.videoFlags |= window;
            settings.renderFlags2 |= managed;
        }
#if defined(__APPLE__) || defined(__ANDROID__)
        // The launcher knows the current display. A saved mode may describe a different screen.
        if (options.requestedWidth && *options.requestedWidth > 0 && *options.requestedWidth <= INT16_MAX) {
            settings.width = static_cast<std::int16_t>(*options.requestedWidth);
        }
        if (options.requestedHeight && *options.requestedHeight > 0 &&
            *options.requestedHeight <= INT16_MAX) {
            settings.height = static_cast<std::int16_t>(*options.requestedHeight);
        }
        if (options.requestedWindowed) {
            if (*options.requestedWindowed) {
                settings.videoFlags |= system::VideoFlag::Windowed;
            } else {
                settings.videoFlags &= ~system::VideoFlag::Windowed;
            }
        }
#endif
        settings.renderFlags2 |= system::RenderFlag2::ManagedBuffers;
#ifdef X3_D3D9
        video::S_ApplyDefault3DSettings(settings, adapters);
#endif
        if (!settings.S_SetHardwareRequirements()) {
            client::P_Leave(5);
        }
#ifdef X3_D3D9
        auto display = video::allocateDisplay(settings, adapters);
#else
        auto display = video::allocateDisplay(settings);
#endif
        auto audio = audio::NativeOutput::allocate();
        display->suspendAudio = [&] { audio->suspend(); };
        display->resumeAudio = [&] { audio->resume(); };
        audio::SoundSettings sound{settings.soundFlags,
                                   settings.masterVolume,
                                   settings.effectsVolume,
                                   settings.musicVolume,
                                   settings.voiceVolume,
                                   std::int16_t(settings.language),
                                   32};
        movie::OpenStream streams;
        client::Game* activeGame{};
        auto report = [&](std::string_view message) {
            if (activeGame) {
                activeGame->diagnostics.report(data.assets.rootPath(), activeGame->time.gameTimeMs,
                                               std::string(message) + "\n");
            } else {
                earlyReport(message);
            }
        };
#ifdef X3_D3D9
        std::optional<engine3d::D3DRenderer> rendererLifetime;
#else
        std::optional<engine3d::GPURenderer> rendererLifetime;
#endif
        auto gameOwner = std::make_unique<client::Game>(
            data, settings, *display, user, *audio, sound,
            [&](int id, unsigned flags) { return streams ? streams(id, flags) : nullptr; },
            movie::LookupTexture{}, report);
        auto& game = *gameOwner;
        activeGame = &game;
        game.mouseGrab = settings.mouseGrab;
        game.max3DSounds = settings.max3DSounds;
        steam.bind(game);
#ifdef X3_D3D9
        game.showLauncher = [&] {
            client::launcher::Context ui{settings, game.texts, data.assets, user, adapters, game.systemTimer};
            return client::launcher::show(ui);
        };
        auto& renderer = rendererLifetime.emplace(game.textures);
        renderer.report = report;
        renderer.changeTextureReference = [&](int id, int delta) {
            data.rendering.changeTextureReference(id, delta);
        };
        display->onLostDevice = [&] { renderer.onLostDevice(data.graph); };
        display->onResetDevice = [&] { renderer.onResetDevice(data.graph); };
        display->resetAlphaAndCull = [&] { renderer.S3D_ResetAlphaAndCullState(); };
#else
        auto& renderer = rendererLifetime.emplace(game.textures);
        display->present = [&] { renderer.present(); };
        display->fillScreen = [&](auto rect, auto color) { renderer.fill(rect, color); };
        display->saveScreen = [&](const auto& path) { return renderer.saveScreen(path); };
        display->drawScreenImage = [&](const video::Bitmap& image, video::Rect src, video::Rect dest,
                                       bool blend) { renderer.drawScreenImage(image, src, dest, blend); };
#endif
        display->clearSceneCameraBuffers = [&] {
            for (auto& scene : data.graph.jobs.scenes) {
                for (auto* camera : scene->cameras) {
                    renderer.clearCameraBuffers(*camera, settings.renderFlags);
                }
            }
        };
        game.raster.clearDeviceBindings = [&](bool reset) { renderer.clearTextureBindings(reset); };
        game.raster.releaseDeviceTexture = [&](int id) { renderer.releaseTexture(id); };
        game.raster.uploadMovieFrame = [&](int id, const auto& bitmap, unsigned revision) {
            renderer.uploadMovieFrame(id, {bitmap, revision, true});
        };
        renderer.textureOverride = [&](int id) {
            auto bitmap = game.raster.TC_GetOriginalTexture(id);
            return engine3d::RenderTexture{std::move(bitmap), game.raster.revision(id), true};
        };
        game.openVideo = [&] {
#ifdef X3_D3D9
            if (!video::S_ApplyDefault3DSettings(settings, adapters))
                client::P_Leave(7);
#else
            settings.renderFlags |= 0x10280000;
#endif
            display->initializeDevice(settings);
#ifdef X3_D3D9
            if (!renderer.initialize(display->device()))
                client::P_Leave(7);
            renderer.applyDeviceSettings(settings);
#else
#ifndef __ANDROID__
            if (!(settings.videoFlags & system::VideoFlag::Windowed)) {
                game.mouseGrab = 2;
            }
#endif
            renderer.initialize(*display, settings);
#endif
            if (display->multisampleCount == 0)
                settings.renderFlags &= ~system::RenderFlag::Antialiasing;
            game.data.graph.lightSlots = renderer.lightSlotCount();
#ifdef X3_D3D9
            const int samples = display->multisampleCount;
            settings.antialiasName =
                (samples == 2 || samples == 4 || samples == 6 || samples == 8 || samples == 16)
                    ? std::to_string(samples) + "x"
                    : "NONE";
#endif
        };
        game.openAudio = [&] {
            sound.deviceFlags = settings.soundFlags;
            audio->initializeDevice(sound);
            game.sound.setDeviceFlags(sound.deviceFlags);
            movie::NativeMovieOptions media;
            media.windowsSampleRate = settings.waveFormat.sampleRate;
            media.audio = audio->context();
            media.soundFlags = [&] { return settings.soundFlags; };
            media.disableManualCodecControl = [&] {
                return (settings.renderFlags2 & system::RenderFlag2::DisableManualCodecControl) != 0;
            };
            media.videoInitialized = [&] { return display->canUpdateMovies(); };
            media.relieveMemoryPressure = system::relieveMemoryPressure;
            streams = movie::nativeOpener(data.assets, std::move(media));
        };
        auto renderOptions = [&] {
            engine3d::RenderFrameOptions frame;
            frame.width = display->width();
            frame.height = display->height();
#ifndef X3_D3D9
            frame.drawable = renderer.drawableViewport();
#endif
            frame.scaleX = display->scaleX;
            frame.scaleY = display->scaleY;
            frame.shaderQuality = settings.shaderQuality;
            frame.interfaceScale = settings.interfaceScale;
            // TC uses the sector's fog range directly for visibility and shading
            // (Windows SC3D_SubmitInstancesAndSceneBuffers and S3D_RenderMaterialPasses).
            frame.viewDistance = gameEdition() == GameEdition::TC ? 1 : settings.viewDistance;
            frame.averageFps = game.clock.averageFps;
            frame.anisotropic = settings.anisotropic;
            frame.lodScale = settings.modelLodScale;
            frame.adaptiveDetail = settings.adaptiveDetail;
            frame.renderFlags = settings.renderFlags;
            frame.renderFlags2 = settings.renderFlags2;
            return frame;
        };
        game.prepareShaderResources = [&] { return renderer.prepareShaderResources(renderOptions()); };
        game.renderScenes = [&] {
            auto frame = renderOptions();
            frame.captureFrame = [&] { game.recorder.B3D_RecordFrame(); };
            frame.replayFrame = [&] { game.recorder.B3D_ReplayFrame(); };
            frame.particles = [&](auto& scene, auto& camera) {
                return game.effects.buildParticleBuffer(scene, camera);
            };
            frame.uploadTextures = [&] { game.raster.TC_UploadQueuedTextures(); };
            engine3d::renderScenes(data.graph, data.bodies, renderer, frame);
        };
        return game.CL_GameMain(options);
    } catch (const client::LeaveGame& exit) {
        client::reportExit(exit);
        return 0;
    } catch (const std::exception& ex) {
        client::P_FormatCriticalError(ex.what(), earlyReport);
    } catch (...) {
        client::P_FormatCriticalError("Unknown exception.", earlyReport);
    }
    // ORIGINAL_DEVIATION: Report the exception once and signal failure instead of leaving through P_Leave(39).
    return EXIT_FAILURE;
}

#ifndef _WIN32
int main(int argc, char** argv) {
#ifdef __ANDROID__
    // Returning to the launcher must allow a second session in the same process.
    SDL_SetHint(SDL_HINT_ANDROID_ALLOW_RECREATE_ACTIVITY, "1");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
#endif
    return CL_RunGameWithExceptionHandler(argc, argv);
}
#endif
