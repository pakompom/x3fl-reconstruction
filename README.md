# X3 Engine Reconstruction

One C++20 engine runs X3: Terran Conflict, Albion Prelude and Farnham's Legacy on macOS, Linux and Windows. The executable keeps the name `x3fl_game`. It loads each game's Story programs, missions, scripts and assets from your own installation.

It supports CAT/DAT mods and loose file overrides. Terran Conflict and Albion Prelude support is experimental. See [Saves](#saves) before importing a campaign.

This reconstruction was developed almost entirely by AI agents under human direction.

<details>
<summary>Reading the source</summary>

Start with the [game profiles](src/game/profile.hpp), [frame loop](src/client/game_loop.cpp) or [Story interpreter](src/story/runtime.cpp). Unless marked TC or AP, function addresses refer to the Linux `X3FL_main` and Windows `X3FL.exe` builds from 4 November 2021. Windows AP addresses refer to the standalone 3.3 executable. Some names were cross-checked against [asvetliakov/x3-mod](https://github.com/asvetliakov/x3-mod).

`ORIGINAL_BEHAVIOR:` marks preserved behavior, `ORIGINAL_BUG:` a preserved bug and `ORIGINAL_DEVIATION:` a deliberate change. `[port]` marks platform differences and `[dead]` marks unreachable code.

</details>

## Build

Install CMake 3.20+, a C++20 compiler and development packages for zlib and libxml2. The default build also needs SDL 3.2+, Python 3.8+ and the shader tools for your platform.

| Platform | Renderer | Shader tools |
| --- | --- | --- |
| macOS (arm64) | Metal | `glslc`, `spirv-cross` |
| Linux (x86-64, i686) | Vulkan (experimental) | `glslc` |
| Windows (x64, x86) | Direct3D 12 (experimental) | `dxc` |

On **macOS and Linux**, install OpenAL, OpenSSL, libyaml and libjpeg development packages. For movies and voices, add `pkg-config` and the FFmpeg and libvorbisfile development packages.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

<details>
<summary>Optional builds for Direct3D 9 and precompiled Story programs</summary>

**Direct3D 9 on Windows.** Add `-DX3FL_D3D9=ON` to the first command for the Win32 launcher and DirectInput support. This build skips SDL, Python and the shader tools. It needs `d3dx9_37.dll` at runtime.

**Ahead-of-time Story compilation.** Add `-DX3FL_AOT_ASSETS="/path/to/X3 Terran Conflict"` to compile Story for every game found in a clean installation. For separate installations, pass the roots together, as in `-DX3FL_AOT_ASSETS="/path/to/FL;/path/to/AP"`. The first root containing each game supplies its programs. Keep the generated sources and executable local because they contain game data. Modified or missing compiled programs use the interpreter.

To check native command bindings and compare compiled and interpreted Story execution for all installed games, run the following from the repository root on macOS or Linux.

```sh
cmake --build build --target x3fl_story_bench --config Release --parallel
./build/x3fl_story_bench "/path/to/X3 Terran Conflict" --check
```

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
./build/x3fl_game -w "/path/to/X3 Terran Conflict" -game ap -window -skipintro
```

On **Windows**, start Steam and run `x3fl_game.exe` (in `build\Release` for Visual Studio). You'll need `steam_api64.dll` (x64) or `steam_api.dll` (x86), plus `SDL3.dll` for dynamic SDL builds.

If Steam launches the original game, see [Valve's setup instructions](https://partner.steamgames.com/doc/sdk/api#SteamAPI_RestartAppIfNecessary) and use the selected game's app ID.

## Saves

By default, the engine keeps saves in **`save-reconstructed/`** in the selected game's profile. To continue an existing campaign, copy its `.sav` file there from the same game's `save/` directory. Each game has its own Story state and save layout.

FL supports original XSA3 saves. TC and AP can save and reload ordinary flight, but compatibility with original TC and AP campaigns is unverified. TC's Steam-based Dead Is Dead mode is unsupported. Long campaigns and saves made during cinematics have had less testing than ordinary flight.

To share the original game's slots, including autosaves, launch with **`-retailsaves`**. Omit the flag to switch back.

<details>
<summary>Where to find your profile</summary>

The paths below use FL as an example. Substitute `X3TC` or `X3AP` for `X3FL` for the other games.

| Platform | Default profile |
| --- | --- |
| macOS | `~/Documents/EgoSoft/X3FL/` |
| Linux | `~/.config/EgoSoft/X3FL/` |
| Windows | `Documents\Egosoft\X3FL` |

If `XDG_CONFIG_HOME` is set on macOS or Linux, look in `$XDG_CONFIG_HOME/EgoSoft/X3FL/`. macOS also checks for older profiles under `~/.config`.

</details>

## Fan project notice

> This is an unofficial fan project. It is not affiliated with, endorsed, or supported by Egosoft. Egosoft assumes no technical support or liability (e.g., for corrupted save games). Use at your own risk. All names, trademarks, and content related to X3: Terran Conflict, Albion Prelude and Farnham's Legacy are the property of Egosoft or their respective owners.

[Licensing](LICENSE.md) · [Egosoft fan content policy](https://www.egosoft.com/community/fanpolicy_en.php)
