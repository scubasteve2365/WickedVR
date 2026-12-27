# No Rest for the Wicked VR

A seated gamepad VR mod for No Rest for the Wicked on Steam. You look down on the game as an open miniature world in front of you. Both eyes are drawn from the same game frame.

**Work in progress.** There is no release to download yet.

## What it does

- True stereo: each eye is drawn by the game's own renderer.
- A mod menu in the headset, styled after the game's settings screen, for world size and distance, resolution, HUD placement and more.
- The HUD floats on its own panel. Each part of it can be moved, sized or hidden.
- The right stick turns the view around your hero.
- Cutscenes and full-screen menus show on a window fixed in the room.
- The mod keeps the game offline: it refuses the game's internet connections, so there is no co-op.

## What you need

- The Steam version of No Rest for the Wicked (made for build 22928553)
- A PC VR headset with an OpenXR runtime, such as SteamVR or Virtual Desktop
- A gamepad. An Xbox pad is the standard. Hold both sticks in for half a second to open the mod menu, or press **Insert** on the keyboard.
- **PS5 DualSense: support added, but not tested with a real controller.** If the mod menu doesn't open, press Insert on the keyboard, and please open an issue with your mod log (`WickedVR.log` in the game folder) and whether you use USB or Bluetooth. No rumble and no trigger effects from the DualSense.

## How it works

- `proxy`: a `winhttp.dll` that Windows loads with the game. It passes every call to the real one and starts the mod.
- `native`: the game side. Everything in the game is found by name at run time, and all those names are in `native/GameNames.h`. Only drawing, camera, input and settings are touched, never the game's simulation.
- `xr`: the OpenXR side, on its own thread, and the drawing of the mod menu.

## Building from source

You need Visual Studio's C++ tools with CMake, the Khronos [OpenXR loader](https://github.com/KhronosGroup/OpenXR-SDK-Source/releases) 1.1.65 for Windows, [MinHook](https://github.com/TsudaKageyu/minhook) source, [Dear ImGui](https://github.com/ocornut/imgui) 1.93, and the fonts Marcellus SC (`MarcellusSC-Regular.ttf`) and Jost (saved as `Jost.ttf`) in one folder.

```
cmake -S . -B out -A x64 -DOPENXR_DIR=<OpenXR loader folder> -DMINHOOK_DIR=<MinHook folder> -DIMGUI_DIR=<imgui folder> -DFONTS_DIR=<fonts folder>
cmake --build out --config Release
```

The output lands in `..\build`.

## Credits

Started from Ori and the Will of the Wisps VR (same author, MIT). Built with the Khronos OpenXR loader (Apache-2.0), MinHook by Tsuda Kageyu (BSD-2), Dear ImGui by Omar Cornut (MIT), and the fonts Marcellus SC and Jost (OFL). See `THIRD-PARTY-NOTICES.txt`.

MIT licensed, by scubasteve2365. This is a fan mod, not made or approved by Moon Studios. It contains no game files.
