# FTL Recompiled for PS Vita

A native PS Vita port of **FTL: Faster Than Light**. It uses SDL3's GXM renderer, the Vita controls and the front touchscreen. The game runs on a physical Vita and in Vita3K.

**You'll need your own copy of FTL 1.6.9.** The VPK contains the executable and app metadata. It reads the artwork, sounds, text and other game data from your `ftl.dat`.

[Build the VPK](#build-the-vpk) · [Install](#install) · [Controls](#controls) · [Hardware tests](vita/README.md#hardware-benchmark) · [Switch guide](switch/README.md)

## Build the VPK

Use [VitaSDK 2026.08.1](https://vitasdk.org/vitasdk-web/downloads.html) with GCC 15.2 and the standard hard-float ABI. You'll also need CMake 3.25+, Ninja, Git, Bash, curl, tar, and Python 3 with Pillow (`pip install pillow`) for generating the LiveArea PNGs. The older GCC 10.3 softfp toolchain lacks the C++23 library support this port uses.

Run these commands in Bash on Linux or Git Bash on Windows.

```sh
git clone https://github.com/xob0t/ftl-vita.git
cd ftl-vita
bash scripts/build-vita.sh
```

The first build fetches pinned dependencies and downloads official Steam FTL artwork (`scripts/fetch-vita-livearea.py`, AppID `212680`, with an offline fallback) into the build directory to compose the Vita LiveArea bubble (`icon0.png`), background (`bg.png`), and start gate (`startup.png`). The output is **`build/vita/ftl.vpk`**. Set `VITASDK` to your SDK directory if the script can't find it. See the [build notes](vita/README.md#build) for platform defaults.

## Install

1. Find `ftl.dat` in your FTL installation. Check the game folder and its `data` subfolder.
2. Copy the file to **`ux0:data/ftl/ftl.dat`**. In Vita3K the equivalent path is `ux0/data/ftl/ftl.dat` under the emulator's storage folder.
3. Install `ftl.vpk` using VitaShell or Vita3K. Launch **FTL Recompiled** and select a language.

The title ID is `FTLV00001`. Settings, saves, the profile and `FTLRecomp.log` live alongside `ftl.dat`. Back up that folder before replacing a save. If the game starts directly in a battle, remove the optional `benchmark` file from the same folder with the game closed.

## Controls & Vita UI

On PS Vita, **Neo-Tactical OLED UI** is enabled by default (toggleable back to **Classic** at any time in **Options → VITA CONTROLS**). It replaces downscaled 1280×720 HUD chrome with native 960×544 chamfered OLED panels, exact 1:1 FreeType typography (including scaled headers), sharp-filtered UI icons, an OLED Focus Inspector Ribbon, edge-glow status cues, a Store Loadout Comparison Dock, an interactive **Star Map Pursuit Planner** (`+1/+2/+3` Rebel Fleet arcs, cyan shortest path to EXIT, and jump margin badge), Pause Menu battery/clock telemetry, and suspend-safe auto-pause & checkpoint save.

All menus and flight screens use console-native gamepad focus with eased color-coded corner brackets (Ivory on your ship, Gold on the enemy ship, Cyan on the 1D power rail), contextual PlayStation prompts, and a visual **PS Vita Controls Diagram** (tap **Select**). Menus support D-pad/left-stick navigation, Cross/Circle confirm/back (swappable in Options), L/R tab switching and reachable-beacon cycling on the Star Map, Square quick-sell/quick-equip/undo, and Triangle `+1 Reactor` in Upgrades.

During combat, the left stick stays locked inside the active ship zone while **Square** flips between your ship and the enemy ship (or opens the Star Map out of combat), **D-pad** arms weapons 1–4 and auto-snaps to the enemy ship, **Right stick** aims beam sweeps with live room/damage previews (1-tap Cross to fire) or acts as a free cursor, **tap L** cycles crew (prioritizing critical `<30% HP` crew) and focuses their room, **hold L** opens the quick command strip (plus `L + D-pad` quick chords for Send to Medbay, Evade Shift, Send to Repair, and Hold-Fire Salvo Sync), **tap R** toggles the 1D Power Rail (with 2-slot **Power Presets**), **hold R** opens the 8-way OLED Ability Radial Wheel (with live icons, status badges, **Salvo Sync**, **Evade Shift**, **Smart Vent**, and `R + D-pad` for Drones 1–3 and Autofire), and **hold Square** on a player room opens **Ship-Wide Spatial Door Mode** (glide door-to-door across the whole ship with Left Stick/D-pad, Cross toggles the focused door, Square toggles all doors of that room, Triangle triggers BFS Smart Vent). Smart Auto-Pause, Pursuit Planner, front touch (including 2-finger right-click), and opt-in rear touch (including **Evade Shift**) are configurable in **Options → VITA CONTROLS**.

See the [full Vita controls](vita/README.md#controls) for the complete mapping.

## Performance

On a physical Vita at 444 MHz CPU and 222 MHz GPU, each of the three Hard Flagship encounters averaged **59.93–59.94 FPS** with audio on; with the full **Neo-Tactical OLED UI**, native 1:1 FreeType fonts, sharp UI icons, and controller overlay active, Flagship Phase 2 averaged **59.92 FPS** across 3,480 frames (`8.16 ms` avg draw, `25.84 ms` worst frame, `1` frame over 25 ms, `91.1 MiB` heap, `26.6 MiB` textures). Each test started directly in a seeded battle. A full campaign can use more memory as additional artwork and music load.

Press **Select + Start** for the frame time and memory overlay. The [Vita notes](vita/README.md#sector-8-after-optimization) include cold-load times, memory usage and instructions for repeating the tests. The requested clocks increase battery use.

## Other platforms and credits

The [Switch guide](switch/README.md) covers the original Switch setup, controller layout and build. For a Linux desktop build, run `bash scripts/build-linux.sh` and place your copy of `ftl.dat` next to `build/Release/FTLRecomp`.

This fork builds on [axewoo's FTLRecomp-NX](https://github.com/axewoo/FTLRecomp-NX) and [EchoEclipseWolf's FTL-Recompiled](https://github.com/EchoEclipseWolf/FTL-Recompiled). Thanks to the VitaSDK, SDL3, FreeType, pugixml, nlohmann/json and stb contributors.

The source code is [MIT licensed](LICENSE). FTL and its game assets belong to [Subset Games](https://subsetgames.com/). Please keep your copy of `ftl.dat` private.
