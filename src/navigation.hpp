#pragma once
#include "render.hpp"
#include <cstdint>
#include <string>
#include <vector>

// Controller focus model. Each screen lists what a gamepad can focus, using
// the same rectangles its click handlers test, plus how Circle, L/R and the
// directional adjustments map onto the screen's existing actions. This has no
// original-game counterpart: the original is mouse and keyboard only.
namespace ftl {

enum class NavZone : std::uint8_t {
    Any,
    PlayerShip,
    EnemyShip,
    PowerRail,
    Hud,
};

struct RadialEntry {
    std::string id;
    std::string label;
    // Either hotkey (via Menu::padHotkey) or semantic (via Menu::semantic).
    std::string hotkey;
    std::string semantic;
    std::string iconPath;
    std::string badge;
    float progress = 0.f;
    bool enabled = true;
    bool active = false;
};

struct BeamAimInfo {
    bool active = false;
    float length = 0;
    int damage = 0;
    int enemyShields = 0;
    SDL_FPoint enemyOrigin{};
    Rect hullBounds{};
};

struct ShipDoorInfo {
    int id = -1;
    int roomA = -1;
    int roomB = -1;
    SDL_FPoint centre{};
    bool vertical = false;
    bool open = false;
    bool airlock = false;
    bool locked = false;
};

struct NavItem {
    enum Flag : std::uint16_t {
        // Cross does nothing here (a slider whose click would jump the value,
        // or a key binding that waits for a keyboard).
        NoConfirm = 1,
        // Cross picks the item up; the next Cross drops it on the focused
        // DropTarget, Circle puts it back.
        Draggable = 2,
        DropTarget = 4,
        // Square sends a right click here (refund an upgrade).
        Secondary = 8,
        // Flight HUD: Circle right-clicks the focused item (move crew, power
        // down, disarm).
        RightClick = 16,
        // Muted inspection focus (e.g. unreachable beacons on the star map).
        DimFocus = 32,
    };

    std::string id;
    Rect rect{};
    std::uint16_t flags = 0;
    NavZone zone = NavZone::Any;
    // Semantic targets for left and right on sliders and steppers. These
    // and the labels are literals: no allocation per frame.
    const char* left = "";
    const char* right = "";
    // Where Cross presses and releases, relative to the screen. Unset uses
    // the centre. Different points make a selection box (crew in a room).
    SDL_FPoint press{-1, -1};
    SDL_FPoint release{-1, -1};
    // Short prompt texts; empty uses the screen default.
    const char* label = "";
    const char* secondaryLabel = "";
    // Optional semantic target invoked by Cross instead of a raw pointer
    // click/drag ("click" normally, "shift" when Select/Shift is held).
    std::string confirmTarget;
    // Optional semantic target invoked by Square when Secondary is set
    // (instead of a right-click at the item's centre).
    std::string secondaryTarget;
    // Optional item ID to focus after confirming when Shift is not held.
    std::string focusAfterConfirm;
    // Compact 1-line OLED telemetry shown in the Focus Inspector Ribbon.
    std::string inspector;

    bool has(Flag flag) const {
        return (flags & flag) != 0;
    }

    SDL_FPoint centre() const {
        return {rect.x + rect.w / 2, rect.y + rect.h / 2};
    }
};

struct NavBack {
    enum class Kind : std::uint8_t {
        // Circle does nothing (main menu, events, game over).
        None,
        // Send a key through the menu's keyboard path (usually Escape).
        Key,
        // Invoke a semantic target.
        Semantic,
        // Right click at the focus (flight HUD).
        RightClick,
    };

    Kind kind = Kind::None;
    std::string value;
};

struct NavScreen {
    // Identifies the screen and layer. A change re-focuses: the remembered
    // item for this key, else `initial`, else the top-left item.
    std::string key;
    std::vector<NavItem> items;
    std::string initial;
    NavBack back;
    std::string backLabel = "Back";
    std::string confirmLabel = "Select";
    // Semantic targets for L and R.
    std::string tabPrevious;
    std::string tabNext;
    std::string tabLabel;
    // Ordered focus IDs cycled directly by L and R (e.g. reachable beacons).
    std::vector<std::string> cycleFocusIds;
    // Optional Triangle action in menus (e.g. +1 Reactor in Upgrades).
    std::string northTarget;
    std::string northLabel;
    // Flight HUD: focus target (room or enemy room) for the next crew cycle.
    std::string nextCrewFocus;
    // Flight HUD: ordered 1D Power Rail item IDs (left-to-right).
    std::vector<std::string> powerRailIds;
    // Flight HUD: installed abilities shown in the Hold-R radial wheel.
    std::vector<RadialEntry> radial;
    // Flight HUD: dual-stick beam aiming metadata when a BEAM weapon is armed.
    BeamAimInfo beam;
    // Flight HUD: player doors for room-centric door quick-toggle & Smart Vent.
    bool hasDoorControl = false;
    std::vector<ShipDoorInfo> doors;
    // Flight HUD state flags for focus zones, Neo-Tactical OLED, triage & salvo sync.
    bool armed = false;
    bool selfOnlyAim = false;
    bool enemyPresent = false;
    bool allCrewSelected = false;
    bool crewSelected = false;
    bool hasMedbay = false;
    bool hasRepairTarget = false;
    bool neoUi = false;
    bool salvoHold = false;
    int salvoReadyCount = 0;
    bool salvoFireReady = false;
    std::string salvoBanner;
    // The combat HUD: D-pad fires weapon shortcuts, face buttons and
    // shoulders are gameplay hotkeys, the left stick moves between rooms.
    bool flight = false;
    // Start opens the pause menu (flight) or closes it (pause menu).
    bool startOpensPause = false;
    bool startClosesPause = false;
    // Nothing to focus but any of Cross, Circle or Start sends `back`
    // (credits, notices that close on any key).
    bool passive = false;
    // The free cursor owns this screen (developer UI, animations).
    bool pointerOnly = false;
    // Never restore a remembered item: confirmations and event pages
    // always start on `initial`.
    bool noRestore = false;
    // Ignore Cross this long after the screen appears, so a held or
    // repeated press cannot confirm a dialog that just opened.
    double confirmDelay = 0.12;
    // Where the prompt strip goes.
    enum class Prompts : std::uint8_t {
        BottomRight,
        BottomCenter,
        BottomLeft,
        TopRight,
        TopLeft,
        Hidden
    };
    Prompts prompts = Prompts::BottomRight;
};
} // namespace ftl
