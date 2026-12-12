# FTL Recompiled on PS Vita

This port builds the same C++ game as the Switch and desktop targets.
The VPK contains only the executable and app metadata.

## Build

Use [VitaSDK 2026.08.1](https://vitasdk.org/vitasdk-web/downloads.html) with the standard hard-float ABI and GCC 15.2.
This toolchain supports C++23 and `std::format`.
The older GCC 10.3 softfp toolchain lacks the required library support.
Install CMake 3.25 or newer, Ninja, Bash, Git, curl and tar.

Run this from the checkout in Git Bash or a Linux shell.

```sh
bash scripts/build-vita.sh
```

The script uses `VITASDK` if set.
On Windows it defaults to `%LOCALAPPDATA%\vita-port-kit\vitasdk-2026.08.1` and honors `VITA_PORT_KIT_HOME`.
On Linux it defaults to `/usr/local/vitasdk`.
Set `CMAKE_BUILD_PARALLEL_LEVEL` to change the default of six jobs.
The first build fetches the same pinned dependencies as the desktop build, including SDL 3.2.26.

## Install

1. Copy your own FTL 1.6.9 `ftl.dat` to `ux0:data/ftl/ftl.dat`. In Vita3K this is `ux0/data/ftl/ftl.dat` under the emulator's storage folder.
2. Install `build/vita/ftl.vpk` with VitaShell or Vita3K. The title ID is `FTLV00001`.
3. Launch **FTL Recompiled** and select a language. Settings, native saves, profile and `FTLRecomp.log` live in the same folder as the data file.

## Controls

Tap the front screen or use the left stick to select a target.
The right stick gives fine cursor control.
Tap Select to toggle between snap selection and free movement, or hold Select for help.

| Button | Action |
| --- | --- |
| Cross / Circle | Click or drag / right-click |
| Triangle / Square | Pause / jump map |
| L / R | Select all crew / upgrades |
| D-pad up, right, down, left | Weapons 1–4 |
| Start | Menu |
| Select + Cross | Shift-click |
| Select + L / R | Autofire / cloak |
| Select + Start | Toggle frame and memory overlay |

## Rendering and memory

SDL's GXM renderer draws at 1280×720 and scales the final target linearly to 960×540 with two black rows above and below.
The game reads artwork on demand, skipping the bulk prefetch of shared graphics and enemy hulls.
The overlay reports estimated RGBA texture payload, allocated newlib heap and free user RAM outside the heap.
These figures measure different pools and should not be added together.

The newlib heap is capped at 160 MiB to leave room for GXM and other system allocations.
Texture estimates exclude render targets, row padding and driver overhead.
In Vita3K the title used about 7 MiB of textures and 27 MiB of heap.
Starting a run and jumping into an encounter raised these to 37 MiB and 66 MiB.
The game's overlay measures guest allocations. Vita3K's own memory counter includes the host emulator.

### Remaining tests

* Measure a long run across sectors. Loaded images, music tracks and sound samples currently stay cached.
  If memory keeps growing, evict unused enemy hulls and backgrounds between encounters, invalidate cached mask stencils when evicting their source textures, and release music outside the current playlist after its voices finish fading.
* If texture use still spills into user RAM, downsample large backgrounds first while preserving logical dimensions and full-resolution text and UI.
  Check opaque backgrounds for RGB565 suitability before reducing color precision.
* Check small crew and weapon labels, frame pacing, audio and suspend/resume on hardware.
