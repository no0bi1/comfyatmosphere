# Comfy Atmosphere: unit shadows

Sun shadows of players and NPCs for the World of Warcraft 1.12 client. They fall on everything; the world itself
(trees, buildings, terrain) casts none of them. At night the moon casts them.

## Install

Needs VanillaFixes and DXVK's `d3d9.dll` in the client folder.

1. Build (below), then copy `comfyatmos.dll` and `comfyatmos.ini` to the client folder.
2. Add the line `comfyatmos.dll` to `dlls.txt`.
3. Copy the folder `addon/ComfyAtmosphere` to `Interface\AddOns`. It turns off the game's round blob shadows.
4. Start the game with `VanillaFixes.exe`.

## Settings

Edit `comfyatmos.ini` and press F11 in game to read it again. The log is `Logs\comfyatmos.log`.

## Build

Visual Studio 2022 and CMake. **32-bit only**: the 1.12 client is x86. Run `build.bat`, or:

```
cmake -B build -A Win32
cmake --build build --config Release
```

`comfyatmos.dll` is written to the project root.

## Licence

GPL-3.0. See [LICENSE](LICENSE).
