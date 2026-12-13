# FTL Recompiled on PS Vita

This port builds the same C++ game as the Switch and desktop targets.
The VPK contains only the executable and app metadata.

## Build

Use [VitaSDK 2026.08.1](https://vitasdk.org/vitasdk-web/downloads.html) with the standard hard-float ABI and GCC 15.2.
This toolchain supports C++23 and `std::format`.
The older GCC 10.3 softfp toolchain lacks the required library support.
Install CMake 3.25 or newer, Ninja, Bash, Git, curl, tar, and Python 3 with Pillow (`pip install pillow`) to generate the LiveArea PNGs.

Run this from the checkout in Git Bash or a Linux shell.

```sh
bash scripts/build-vita.sh
```

The script uses `VITASDK` if set.
On Windows it defaults to `%LOCALAPPDATA%\vita-port-kit\vitasdk-2026.08.1` and honors `VITA_PORT_KIT_HOME`.
On Linux it defaults to `/usr/local/vitasdk`.
Set `CMAKE_BUILD_PARALLEL_LEVEL` to change the default of six jobs.
The first build fetches the same pinned dependencies as the desktop build (including SDL 3.2.26) and runs `scripts/fetch-vita-livearea.py` to download official Steam FTL artwork (AppID `212680`) into `build/vita/steam-art-cache/` and compose 8-bit indexed LiveArea assets (`icon0.png`, `bg.png`, `startup.png`) without storing copyrighted artwork in the repository. Offline builds fall back to minimal procedural frames.

## Install

1. Copy your own FTL 1.6.9 `ftl.dat` to `ux0:data/ftl/ftl.dat`. In Vita3K this is `ux0/data/ftl/ftl.dat` under the emulator's storage folder.
2. Install `build/vita/ftl.vpk` with VitaShell or Vita3K. The title ID is `FTLV00001`.
3. Launch **FTL Recompiled** and select a language. Settings, native saves, profile and `FTLRecomp.log` live in the same folder as the data file.

## Controls

All menus and flight screens use native screen-aware gamepad focus with color-coded corner brackets (Ivory on your ship, Gold on the enemy ship, Cyan on the 1D power rail), contextual PlayStation button prompts, and a visual **PS Vita Controls Diagram** (tap **Select** to toggle, or hold **Select** to peek).
Confirmations always start on the safe option (Cancel/No), focus is remembered when backing out of menus, and gameplay hotkeys only trigger on the flight HUD.
Use the right stick for beam aiming or a free precision cursor, or tap, drag, and two-finger tap (right-click) on the front touchscreen at any time; touch hides focus brackets until the next D-pad or stick input.

All Vita-specific UI and ergonomics can be customized in **Options → VITA CONTROLS** (UI Style: Neo-Tactical / Classic, Control Style: Console Native / Classic, Confirm Button: Cross / Circle, Front Touch: Hybrid / Pad Only, Rear Touch: Off / Autofire+Cloak / Cursor Boost / Evade Shift, Button Prompts: Full / Compact / Off, Smart Auto-Pause: Off / Combat Start / Tactical, and Pursuit Planner: On / Off).

### Menus and panels

| Button | Action |
| --- | --- |
| D-pad / left stick | Move focus between items; left/right adjusts sliders or changes column |
| Cross | Select (in Equipment and Store Sell: pick up and drop) |
| Circle | Back one layer / cancel / put carried item back |
| L / R | Switch tabs or pages; in Star Map cycles only reachable beacons |
| Square | Undo a pending upgrade level; quick-sell in Store Sell; 1-tap equip/swap in Equipment |
| Triangle | Buy +1 Reactor bar in Upgrades |
| Start | Resume from the pause menu |
| Right stick | Free cursor |
| Select (tap / hold) | Toggle / peek the visual PS Vita Controls Diagram |

### Flight HUD (Console Native)

| Button | Action |
| --- | --- |
| Left stick | Move focus within the active ship zone (locked inside your ship or enemy ship so rooms never spill into HUD buttons) |
| Square (tap / hold) | Flip focus between Your Ship ↔ Enemy Ship in combat (opens Star Map out of combat) / hold on a player room to open **Room-Center Radial Doors** |
| Right stick | Aim beam sweep angle (360° with live room-intersection & damage preview) or free precision cursor |
| Cross | Select/cycle crew in a room (including boarders), move selected crew into an empty room, fire/target (1-tap beam fire), or power up |
| Circle | Move crew to focused room / power down / disarm / cancel mode |
| D-pad up, right, down, left | Arm weapons 1–4 (auto-snaps focus to Enemy Ship) |
| Triangle | Tactical pause / unpause (also Smart Vent Room inside Door Mode) |
| L (tap) | Cycle individual crew (prioritizing critical `<30% HP` crew) and jump focus straight to their room |
| L (hold) + Triangle / Square / Cross / Circle | Quick command strip: Upgrades / Star Map / Return to Stations / Select All Crew (or Deselect) |
| L (hold) + D-pad up / right / down / left | Emergency triage & combat chords: Send to Medbay / 1-Tap Evade Shift / Send to Repair / Hold-Fire Salvo Sync |
| R (tap) | Enter/exit the **1D Power Rail** (Cyan brackets; Left/Right steps across systems, Cross/Circle adds/removes power, Square swaps **Power Presets**, Triangle saves preset) |
| R (hold) + Left Stick | **8-Way OLED Ability Radial Wheel** (live icons & status badges: Cloak, Hack, Mind Control, Teleport, Battery, Salvo Sync, Evade Shift, Smart Vent, Doors, Open/Seal All, Medbay, Autofire, Save Stations, Lockdown) |
| R (hold) + D-pad | Toggle Drones 1–3 (Up/Right/Down) and Autofire (Left) |
| Room-Center Radial Doors (hold Square ≥ 0.22 s on player room, or Radial "Doors") | Flick the Left Stick (or D-pad) from the room's center toward any bordering wall to immediately toggle that exact door; Cross opens/seals all bordering doors of the room cleanly; Triangle triggers **BFS Smart Vent** (press again to seal); release Square (or press Circle in latched Radial mode) to exit |
| Start | Pause menu (with live battery % and local clock telemetry on Vita) |
| Select (tap / hold) | Toggle / peek the visual PS Vita Controls Diagram |
| Select + Cross / Circle | Shift-select (multi-select crew room) / deselect all crew |
| Select + Start | Toggle frame time and memory overlay |

Desktop builds include a deterministic controller navigation suite (`tests/controller_test.py`, 31 tests) that exercises these flows over `--automation-json` without requiring hardware or a Vita SDK.

## Rendering and memory

SDL's GXM renderer draws directly into a native 960×540 target (logical 1280×720 at exact 0.75× scale) and blits 1:1 nearest to 960×544 with two black rows above and below, avoiding full-frame bilinear blur.
The default **Vita Handheld UI** (original brushed silver-steel FTL chrome with real `ftl.dat` iconography and zero `JustinFont8` micro-text in flight) draws enlarged, 5-inch-readable Status, Crew Rail, Reactor, Systems, Weapon/Drone Cards, Subsystems, Event Dialogs, Store Loadout Comparison Dock, and the Star Map Pursuit Planner (`+1/+2/+3` Rebel Fleet arcs and cyan shortest path to EXIT). Fine UI icons, status glyphs, and hand-painted ship hulls (`img/ship/`, `img/ships_glow/`) opt into linear filtering (`Texture::vitaLinear`), and ship room walls/interior tile lines snap to exact physical Vita pixel widths (`2 px` / `1 px`) so geometry never shimmers or drops at `0.75×` scale.
Proportional UI, body, crew, weapon, option, tooltip, and controller-overlay fonts (`JustinFont*`, `c&c*`) — including scaled 2×/3× titles like ship names in Hangar and Upgrades — are rendered natively at exact 1:1 Vita OLED pixels via FreeType using `fonts/zh-Hans/black.ttf` from `ftl.dat`, while retro pixel-art headlines and numerals (`HL1`, `HL2`, `num_font`) use a `2×` integer-upscaled sharp-bilinear atlas.
Pressing the Vita sleep button or switching to LiveArea automatically triggers a suspend-safe tactical pause and atomic checkpoint save via `scePowerRegisterCallback` and `SDL_EVENT_WILL_ENTER_BACKGROUND`.
At startup the game requests 444 MHz CPU, 222 MHz GPU and 166 MHz GPU crossbar clocks through VitaSDK. It leaves higher settings alone. These clocks increase battery use.
The game prefetches common combat effects and indicators. Enemy hulls, backgrounds and menus load on demand.
The first playback of an effect can be delayed while a worker decodes it. Subsequent plays use cached PCM.

The Vita build caches successful texture and renderer checks on the main thread.
When updating SDL, verify that all renderer and texture registrations and removals still happen in SDL_render.c.
The Vita CMake settings redirect registry calls in that file only.

The overlay reports estimated RGBA texture payload, allocated newlib heap and free user RAM outside the heap.
These figures measure different pools and should not be added together.

The newlib heap is capped at 160 MiB to leave room for GXM and other system allocations.
Texture estimates exclude render targets, row padding and driver overhead.
In Vita3K the title used about 7 MiB of textures and 27 MiB of heap.
Starting a run and jumping into an encounter raised these to 37 MiB and 66 MiB.
The game's overlay measures guest allocations. Vita3K's own memory counter includes the host emulator.

## Hardware benchmark

1. With the game closed, create a text file named `ux0:data/ftl/benchmark`. Leave it empty for the original Rebel encounter. For a Sector 8 test, write `flagship1`, `flagship2` or `flagship3` as the first word.
2. Launch the game. It starts the selected battle unpaused with saves and settings persistence disabled.
3. Wait for `ux0:data/ftl/frames.csv`. The game buffers 30 samples for the original test or 60 for the Flagship. Allow about 50 or 85 seconds respectively. It also logs heap, texture usage and audio counters in `FTLRecomp.log`.
4. Close the game and remove `benchmark` to restore normal startup.

The first two samples include loading and simulation catch-up. Keep these in the report and compare the remaining samples for sustained performance. Check that `active` stays at 1 and copy the results before starting the next test. Leave the overlay off during comparisons.

Each Flagship test starts independently on Hard with Advanced Edition enabled. The Kestrel has eight crew, a level 25 reactor, four shield bubbles and four weapons on autofire. The boss starts with its original crew in the rooms that remain in that phase. No damage carries over from previous phases. The test includes the normal boss AI, power surges and first-use asset loads. It does not measure memory accumulated over a full campaign.

On a physical Vita at 444/222/166 MHz, the packaged build at `a7a7050` took 2.33 seconds to present the first combat frame. The next sample included a 346 ms catch-up frame.
The following 28.03 seconds of active combat averaged 59.94 FPS over 1,680 presentations. The longest frame took 20.63 ms, with zero frames above 25 ms.
At the end of the run the game reported 22.3 MiB of textures and 65.5 MiB of heap. This fixture skips the ordinary first-launch menu and loads a single encounter, so memory use can be higher in a full run.

### Sector 8 baseline

The physical Vita ran each phase once at 444/222/166 MHz with audio enabled and the in-game overlay off. The first combat frame took 2.65–2.70 seconds, followed by a catch-up frame of 704–737 ms. All 58 subsequent samples per phase reported an active gameplay clock. Average FPS is total presentations divided by elapsed time. The low is the slowest roughly one-second sample. Memory figures are end-of-test readings.

| Phase | Frames | Average FPS | Low FPS | Worst frame | Frames over 25 ms | Heap | Textures |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 2,908 | 49.6 | 24.8 | 82 ms | 181 | 87.1 MiB | 26.1 MiB |
| 2 | 1,800 | 30.4 | 10.8 | 103 ms | 1,475 | 82.4 MiB | 25.7 MiB |
| 3 | 2,496 | 42.4 | 33.6 | 223 ms | 848 | 85.1 MiB | 27.6 MiB |

Phase 2 averaged 15.3 ms of simulation, 15.4 ms of drawing and 0.9 ms of presentation per frame. Phases 1 and 2 both slowed sharply around 17, 36 and 56 seconds after warm-up.

Phase 3 includes a 223 ms frame in the last sample, when the Kestrel reached zero hull. The game stayed running and reported no audio failures across all three tests.

### Vita combat optimizations

The Vita renderer now clips beams against shields in one-pixel strips and sends the triangles to GXM. The shield edge is piecewise linear at that spacing. Software rendering still uses the per-pixel mask. The Vita build also batches wall rectangles by ship, caches image lookups for the current language, and prefetches common combat effects and status indicators.

Crew AI reuses room connectivity counts and oxygen totals within each pass. Crew and slot checks discard irrelevant drones before querying their blueprints. The Vita build reuses up to 1.02 MiB of small allocation payloads, and tracks mapped SDL gamepad events between full reads on connection, focus gain and remapping. The simulation rate and the number of surge drones are unchanged.

The Vita build uses `-O3` on hot paths. Keep `-fno-tree-vectorize` on `run_combat.cpp` with GCC 15.2. The vectorized build repeatedly crashed in `Run::advanceCombatAi` during phase 2. A hardware dump showed a load through a null pointer before the loop's empty-range check.

### Sector 8 after optimization

Build `d7214d6` ran all three phases on the same physical Vita at 444/222/166 MHz with audio on and the overlay off. Each phase ran independently. All 58 samples after loading and catch-up had an active gameplay clock. The last two columns give the longest frames in the two excluded samples. No audio failures were reported.

| Phase | Frames | Average FPS | Low FPS | Worst frame | Frames over 25 ms | Heap | Textures | Load | Catch-up |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 3,480 | 59.94 | 59.93 | 24.69 ms | 0 | 86.2 MiB | 28.2 MiB | 2.59 s | 466 ms |
| 2 | 3,480 | 59.93 | 59.47 | 25.27 ms | 1 | 83.1 MiB | 27.3 MiB | 2.56 s | 436 ms |
| 3 | 3,480 | 59.94 | 59.94 | 21.05 ms | 0 | 86.3 MiB | 27.2 MiB | 2.54 s | 417 ms |

Phase 2 averaged 3.76 ms of simulation, 7.05 ms of drawing and 5.58 ms of presentation per frame, including the display wait. The 25.27 ms frame occurred in the first measured second. Phase 3 ended with one hull point left. Its timed window did not include the destruction sequence seen in the baseline. These figures characterize active combat in the seeded encounters, and exclude the rest of the campaign.

After the console-native UX upgrades and native FreeType OLED font overhaul (`1680cfe`), re-running phase 2 on the same Vita with the focus brackets, prompt strip, and new text active averaged **59.94 FPS** across 3,481 frames (`3.77 ms` update, `7.32 ms` draw, `5.13 ms` present, `22.25 ms` worst frame, `0` frames over 25 ms, `92.3 MiB` heap, `29.7 MiB` textures, `0` audio failures).

With the full **Neo-Tactical OLED UI** enabled (OLED Status/Crew/Weapon Deck, Focus Inspector Ribbon, Salvo Sync, Ship-Wide Door Mode, sharp-filtered UI icons, and scaled 1:1 FreeType headers), re-running phase 2 on the same physical Vita averaged **59.92 FPS** across 3,480 frames (`3.79 ms` update, `8.16 ms` draw, `4.13 ms` present, `25.84 ms` worst frame, `1` frame over 25 ms, `91.1 MiB` heap, `26.6 MiB` textures, `0` audio failures).

### Remaining tests

* Measure a long run across sectors. Loaded images, music tracks and sound samples currently stay cached.
  If memory keeps growing, evict unused enemy hulls and backgrounds between encounters, invalidate cached mask stencils when evicting their source textures, and release music outside the current playlist after its voices finish fading.
* If texture use still spills into user RAM, downsample large backgrounds first while preserving logical dimensions and full-resolution text and UI.
  Check opaque backgrounds for RGB565 suitability before reducing color precision.
* Check audio timing by ear and suspend/resume on hardware.
