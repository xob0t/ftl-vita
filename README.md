# FTL Recompiled for PS Vita

A native PS Vita port of **FTL: Faster Than Light**. It uses SDL3's GXM renderer, the Vita controls and the front touchscreen. The game runs on a physical Vita and in Vita3K.

**You'll need your own copy of FTL 1.6.9.** The VPK contains the executable and app metadata. It reads the artwork, sounds, text and other game data from your `ftl.dat`.

[Build the VPK](#build-the-vpk) · [Install](#install) · [Controls](#controls) · [Hardware tests](vita/README.md#hardware-benchmark) · [Switch guide](switch/README.md)

## Build the VPK

Use [VitaSDK 2026.08.1](https://vitasdk.org/vitasdk-web/downloads.html) with GCC 15.2 and the standard hard-float ABI. You'll also need CMake 3.25+, Ninja, Git, Bash, curl and tar. The older GCC 10.3 softfp toolchain lacks the C++23 library support this port uses.

Run these commands in Bash on Linux or Git Bash on Windows.

```sh
git clone https://github.com/xob0t/ftl-vita.git
cd ftl-vita
bash scripts/build-vita.sh
```

The first build fetches pinned dependencies. The output is **`build/vita/ftl.vpk`**. Set `VITASDK` to your SDK directory if the script can't find it. See the [build notes](vita/README.md#build) for platform defaults.

## Install

1. Find `ftl.dat` in your FTL installation. Check the game folder and its `data` subfolder.
2. Copy the file to **`ux0:data/ftl/ftl.dat`**. In Vita3K the equivalent path is `ux0/data/ftl/ftl.dat` under the emulator's storage folder.
3. Install `ftl.vpk` using VitaShell or Vita3K. Launch **FTL Recompiled** and select a language.

The title ID is `FTLV00001`. Settings, saves, the profile and `FTLRecomp.log` live alongside `ftl.dat`. Back up that folder before replacing a save. If the game starts directly in a battle, remove the optional `benchmark` file from the same folder with the game closed.

## Controls

All menus use native screen-aware gamepad focus with corner brackets and contextual PlayStation button prompts. Use the D-pad or left stick to navigate menus and adjust sliders, Cross to select, Circle to go back, L/R to switch tabs or pages, and Square to undo an upgrade level.

During flight, the left stick moves between rooms, crew and HUD controls, while the D-pad arms weapons 1–4, Triangle pauses, Square opens the star map, tap L cycles individual crew (jumping focus straight to their room), hold L selects all crew, R opens upgrades and Start opens the pause menu. Cross selects or cycles crew in a room (including boarders on enemy ships) or moves already-selected crew into an empty room; Circle also moves crew or disarms, and Select + Circle deselects crew. Hold Select for a contextual controls card or combine it with other buttons for chords (drones, autofire, cloak, battery and crew stations). The right stick acts as a free cursor for fine aiming (such as beams and individual doors), and the front touchscreen works at any time.

See the [full Vita controls](vita/README.md#controls) for the complete mapping.

## Performance

On a physical Vita at 444 MHz CPU and 222 MHz GPU, each of the three Hard Flagship encounters averaged **59.93–59.94 FPS** with audio on. Across 10,440 frames after loading and catch-up, one frame took longer than 25 ms. Each test started directly in a seeded battle. A full campaign can use more memory as additional artwork and music load.

Press **Select + Start** for the frame time and memory overlay. The [Vita notes](vita/README.md#sector-8-after-optimization) include cold-load times, memory usage and instructions for repeating the tests. The requested clocks increase battery use.

## Other platforms and credits

The [Switch guide](switch/README.md) covers the original Switch setup, controller layout and build. For a Linux desktop build, run `bash scripts/build-linux.sh` and place your copy of `ftl.dat` next to `build/Release/FTLRecomp`.

This fork builds on [axewoo's FTLRecomp-NX](https://github.com/axewoo/FTLRecomp-NX) and [EchoEclipseWolf's FTL-Recompiled](https://github.com/EchoEclipseWolf/FTL-Recompiled). Thanks to the VitaSDK, SDL3, FreeType, pugixml, nlohmann/json and stb contributors.

The source code is [MIT licensed](LICENSE). FTL and its game assets belong to [Subset Games](https://subsetgames.com/). Please keep your copy of `ftl.dat` private.
