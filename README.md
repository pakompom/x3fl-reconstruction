# X3FL Engine Reconstruction

This C++20 engine runs [X3: Farnham's Legacy](https://store.steampowered.com/app/483330/X3_Farnhams_Legacy/) 1.3 on macOS, Linux and Windows. It loads the game data, missions and scripts from your own installation.

It supports CAT/DAT mods, loose file overrides and original XSA3 saves. Long campaigns and saves made during cinematics have had less testing than ordinary flight.

This reconstruction was developed almost entirely by AI agents under human direction.

<details>
<summary>Reading the source</summary>

Start with the [frame loop](client/game_loop.cpp) or the [Story interpreter](story/runtime.cpp). Function addresses refer to the Linux `X3FL_main` and Windows `X3FL.exe` builds from 4 November 2021. Some names were cross-checked against [asvetliakov/x3-mod](https://github.com/asvetliakov/x3-mod).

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

**Ahead-of-time Story compilation.** Add `-DX3FL_AOT_ASSETS="/path/to/X3 Terran Conflict"` to compile Story from a clean installation. Keep the generated sources and executable local because they contain game data. The engine falls back to the interpreter for modified programs.

</details>

## Run

Use the game folder containing `01.cat` and `addon2/` as the working directory.

On **macOS and Linux**, run these commands from the repository root with your game path.

```sh
engine="$PWD/build/x3fl_game"
(cd "/path/to/X3 Terran Conflict" && "$engine" -window -skipintro)
```

On **Windows**, start Steam and run `x3fl_game.exe` (in `build\Release` for Visual Studio). You'll need `steam_api64.dll` (x64) or `steam_api.dll` (x86), plus `SDL3.dll` for dynamic SDL builds.

If Steam launches the original game, see [Valve's setup instructions](https://partner.steamgames.com/doc/sdk/api#SteamAPI_RestartAppIfNecessary) for app ID `483330`.

## Saves

By default, the engine keeps saves in **`save-reconstructed/`** in your X3FL profile. To continue an existing campaign, copy its `.sav` file there from `save/`.

To share the original game's slots, including autosaves, launch with **`-retailsaves`**. Omit the flag to switch back.

<details>
<summary>Where to find your X3FL profile</summary>

| Platform | Default profile |
| --- | --- |
| macOS | `~/Documents/EgoSoft/X3FL/` |
| Linux | `~/.config/EgoSoft/X3FL/` |
| Windows | `Documents\Egosoft\X3FL` |

If `XDG_CONFIG_HOME` is set on macOS or Linux, look in `$XDG_CONFIG_HOME/EgoSoft/X3FL/`. macOS also checks for older profiles under `~/.config`.

</details>

## Fan project notice

> This is an unofficial fan project. It is not affiliated with, endorsed, or supported by Egosoft. Egosoft assumes no technical support or liability (e.g., for corrupted save games). Use at your own risk. All names, trademarks, and content related to X3: Farnham's Legacy are the property of Egosoft or their respective owners.

[Licensing](LICENSE.md) · [Egosoft fan content policy](https://www.egosoft.com/community/fanpolicy_en.php)
