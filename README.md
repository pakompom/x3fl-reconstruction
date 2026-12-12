# X3 Engine Reconstruction

One C++20 engine runs X3: Terran Conflict, Albion Prelude and Farnham's Legacy on macOS, Linux, Windows and Android (experimental). It loads each game's Story programs, missions, scripts and assets from your own installation.

It supports CAT/DAT mods and loose file overrides. Terran Conflict and Albion Prelude support is experimental. See [Saves](#saves) before importing a campaign.

This reconstruction was developed almost entirely by AI agents under human direction.

<details>
<summary>Reading the source</summary>

All engine code lives in [src/](src/). Includes use the filename for a neighboring header and the path from `src/` for a header in another directory.

### Following a frame

[Startup](src/client/startup.cpp) selects a [game profile](src/game/profile.hpp). [GameData](src/game/data.cpp) loads catalogs and type tables, and [Game](src/client/game.cpp) connects the running systems. In the [client loop](src/client/game_loop.cpp), `CL_GameMain` enters a location and calls `CL_RunFrame` until the location ends.

1. `CL_UpdateAudioMovieAndTimerEvents` in [game.cpp](src/client/game.cpp) services timers, polls devices, updates sound, runs ready [Story tasks](src/story/runtime.cpp) and updates movies.
2. While unpaused, [scene jobs](src/engine3d/scene/scene_jobs.cpp) run before [SectorWorld::update](src/sector/sector_update.cpp). For each simulated space, follow [checkCollisions](src/sector/combat/collision_pairs.cpp), `updateCourses` and `updateObjects`. The next pass integrates motion and updates attachments.
3. The client handles [player input](src/client/input/player_input.cpp) and pending saves, then updates [effects](src/effects/) and [cockpit instruments](src/presentation/cockpit/cockpits.cpp).
4. The `renderScenes` callback in [main.cpp](src/client/main.cpp) sends the scene to the [shared renderer](src/engine3d/render/scene_renderer.cpp). [SDL GPU](src/engine3d/render/sdl_gpu/) and [Direct3D 9](src/engine3d/render/d3d9/) implement the same [SceneRenderDevice](src/engine3d/render/renderer.hpp) interface.

For save or load issues, start at [LiveSlots](src/save/live/live_slots.cpp). The [live adapters](src/save/live/) translate between running objects and saved state. [game_save.cpp](src/save/game_save.cpp) controls the order of the sections, with individual formats in [save/](src/save/).

### Finding a native command

Look up the original command name in the [native tables](src/story/native/). [native_groups.cpp](src/story/native/native_groups.cpp) selects commands for each edition. The [interpreter](src/story/runtime.cpp) and [AOT compiler](src/story/aot/compiler.cpp) share the [execution interface](src/story/execution.hpp). [GameNatives](src/story/native/game_natives.cpp) handles SE, TI, GS and SA, then passes unhandled calls to [Game::dispatch](src/client/game.cpp).

| Group | Start here |
| --- | --- |
| SE | [Story command handlers](src/story/commands/) and [VM operations](src/story/runtime.cpp) |
| TI, GS | [Timer scheduler](src/system/timers.cpp) and [galaxy routes](src/sector/galaxy_routes.cpp) |
| SA | [Sector dispatch](src/sector/commands/sector_commands.cpp), [world commands](src/sector/commands/world_commands.cpp) and [type queries](src/types/type_commands.cpp) |
| B3D | [Scene commands](src/client/scene_commands.cpp), [J3D jobs](src/story/commands/job_commands.cpp) and [recording](src/recording/recorder.cpp) |
| P, X2 | [Platform and client commands](src/client/client_commands.cpp) |
| INS | [Cockpit commands](src/presentation/cockpit/cockpit_commands.cpp) |
| SFX, MOV | [Sound](src/audio/sound_commands.cpp) and [movies](src/movie/movie_commands.cpp) |

For example, find `SA_SetPos` in [sa_commands.inc](src/story/native/sa_commands.inc), follow `SectorNativeCommands::dispatch` and look for the matching case in [world_commands.cpp](src/sector/commands/world_commands.cpp).

### Matching the original binaries

Unless marked TC or AP, function addresses refer to the Linux `X3FL_main` and Windows `X3FL.exe` builds from 4 November 2021. Windows AP addresses refer to the standalone 3.3 executable. Some names were cross-checked against [asvetliakov/x3-mod](https://github.com/asvetliakov/x3-mod).

`ORIGINAL_BEHAVIOR:` marks preserved behavior, `ORIGINAL_BUG:` a preserved bug and `ORIGINAL_DEVIATION:` a deliberate change. `[port]` marks platform differences and `[dead]` marks unreachable code.

</details>

## Build

For desktop builds, install CMake 3.20+, a C++20 compiler and development packages for zlib, libxml2 and [OpenAL Soft](https://openal-soft.org/). The default build also needs SDL 3.2+, Python 3.8+ and the shader tools for your platform.

| Platform | Renderer | Shader tools |
| --- | --- | --- |
| macOS (arm64) | Metal | `glslc`, `spirv-cross` |
| Linux (x86-64, i686) | Vulkan (experimental) | `glslc` |
| Windows (x64, x86) | Direct3D 12 (experimental) | `dxc` |
| Android 9+ (arm64) | Vulkan (experimental) | `glslc` from the NDK |

On **macOS and Linux**, install OpenSSL, libyaml and libjpeg development packages. For movies and voices, add `pkg-config` and the FFmpeg and libvorbisfile development packages.

All platforms use OpenAL Soft for playback. CMake looks for its package config and can also use `pkg-config` on macOS and Linux.

- **macOS with Homebrew** — Install `openal-soft` and add `-DOpenAL_ROOT="$(brew --prefix openal-soft)"` to the configure command below.
- **Windows binary distribution** — Extract the OpenAL Soft binary ZIP and add `-DOpenAL_ROOT="C:/path/to/openal-soft-1.25.2-bin"`. CMake selects the matching architecture and copies `OpenAL32.dll` beside `x3_game.exe`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

<details>
<summary>Optional builds for Direct3D 9 and precompiled Story programs</summary>

**Direct3D 9 on Windows.** Add `-DX3_D3D9=ON` to the first command for the Win32 launcher and DirectInput support. This build skips SDL, Python and the shader tools. It needs `d3dx9_37.dll` at runtime.

**Ahead-of-time Story compilation.** Add `-DX3_AOT_ASSETS="/path/to/X3 Terran Conflict"` to compile Story for every game found in a clean installation. For separate installations, pass the roots together, as in `-DX3_AOT_ASSETS="/path/to/FL;/path/to/AP"`. The first root containing each game supplies its programs. Keep the generated sources and executable local because they contain game data. Modified or missing compiled programs use the interpreter.

To check native command bindings and compare compiled and interpreted Story execution for all installed games, run the following from the repository root on macOS or Linux.

```sh
cmake --build build --target x3_story_bench --config Release --parallel
./build/x3_story_bench "/path/to/X3 Terran Conflict" --check
```

</details>

<details>
<summary>Build the Android APK</summary>

On macOS or Linux, install Python 3.12+, JDK 17+, CMake, Ninja, GNU Make, Perl and curl. Set `ANDROID_HOME` to an Android SDK with platform 35, build-tools 35.0.1 and NDK 28.2.13676358.

```sh
python3 android/build.py
```

The script downloads dependencies and builds `build/android/x3-arm64.apk`. Keep `build/android/debug.keystore` to sign updates.

</details>

## Run

Use the installation root containing `01.cat` and `01.dat` as the working directory. Select the game at launch. Without `-game`, the engine picks the first installed game in the order FL, AP, TC. Each expansion loads its own catalogs over the base game.

| Game | Option | Catalog directories | Steam app ID |
| --- | --- | --- | --- |
| Terran Conflict 3.4 | `-game tc` | Root only | `2820` |
| Albion Prelude 3.3 | `-game ap` | Root and `addon/` | `201310` |
| Farnham's Legacy 1.3 | `-game fl` | Root and `addon2/` | `483330` |

On **macOS and Linux**, use `-w` to point to the installation root. For example, launch Albion Prelude from the repository root with this command.

```sh
./build/x3_game -w "/path/to/X3 Terran Conflict" -game ap -window -skipintro
```

On **Windows**, start Steam and run `x3_game.exe` (in `build\Release` for Visual Studio). You'll need `steam_api64.dll` (x64) or `steam_api.dll` (x86), plus `SDL3.dll` for dynamic SDL builds.

If Steam launches the original game, see [Valve's setup instructions](https://partner.steamgames.com/doc/sdk/api#SteamAPI_RestartAppIfNecessary) and use the selected game's app ID.

On **Android**, install the APK on a device with multitouch support. Tap **Choose folder** and select the installation root. Once the launcher copies the game data, select the game and tap **Play**.

## Saves

By default, the engine keeps saves in **`save-reconstructed/`** in the selected game's profile. To continue an existing campaign, copy its `.sav` file there from the same game's `save/` directory. Each game has its own Story state and save layout.

FL supports original XSA3 saves. TC and AP can save and reload ordinary flight, but compatibility with original TC and AP campaigns is unverified. TC's Steam-based Dead Is Dead mode is unsupported. Long campaigns and saves made during cinematics have had less testing than ordinary flight.

To share the original game's slots, including autosaves, launch with **`-retailsaves`**. Omit the flag to switch back.

On **Android**, uninstalling the app deletes your profile. Back up your saves first.

<details>
<summary>Where to find your profile</summary>

The paths below use FL as an example. Substitute `X3TC` or `X3AP` for `X3FL` for the other games.

| Platform | Default profile |
| --- | --- |
| macOS | `~/Documents/EgoSoft/X3FL/` |
| Linux | `~/.config/EgoSoft/X3FL/` |
| Windows | `Documents\Egosoft\X3FL` |
| Android | `/sdcard/Android/data/org.x3reconstructed.game/files/EgoSoft/X3FL/` |

If `XDG_CONFIG_HOME` is set on macOS or Linux, look in `$XDG_CONFIG_HOME/EgoSoft/X3FL/`. macOS also checks for older profiles under `~/.config`.

</details>

## Fan project notice

> This is an unofficial fan project. It is not affiliated with, endorsed, or supported by Egosoft. Egosoft assumes no technical support or liability (e.g., for corrupted save games). Use at your own risk. All names, trademarks, and content related to X3: Terran Conflict, Albion Prelude and Farnham's Legacy are the property of Egosoft or their respective owners.

[Licensing](LICENSE.md) · [Egosoft fan content policy](https://www.egosoft.com/community/fanpolicy_en.php)
