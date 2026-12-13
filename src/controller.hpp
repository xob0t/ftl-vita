#pragma once
#include "navigation.hpp"
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

// Gamepad focus controller. It reads a device-independent pad snapshot, the
// current screen's NavScreen, and returns menu actions. It never touches SDL
// devices, so automation can drive it with synthetic input on any platform.
namespace ftl {
class Renderer;

enum class PadButton : std::uint8_t {
    Confirm,   // Cross / A
    Cancel,    // Circle / B
    North,     // Triangle / X (Nintendo) / Y (Xbox)
    West,      // Square / Y (Nintendo) / X (Xbox)
    L,
    R,
    Start,
    Select,
    Up,
    Down,
    Left,
    Right,
    LeftStick,
    RightStick,
    // ZL / left trigger on pads that have one. Shift-click like Select.
    Shift,
    Count
};

constexpr std::size_t padButtonCount = std::size_t(PadButton::Count);

struct PadInput {
    bool connected = false;
    std::array<bool, padButtonCount> buttons{};
    // Raw stick positions, -1..1, down and right positive.
    float leftX = 0;
    float leftY = 0;
    float rightX = 0;
    float rightY = 0;
    // ZR / right trigger held: a faster free cursor.
    bool boost = false;
    // Vita opt-in Rear Touch Evade Shift trigger.
    bool rearEvade = false;

    bool held(PadButton button) const {
        return buttons[std::size_t(button)];
    }
};

enum class PadStyle : std::uint8_t { PlayStation, Nintendo, Xbox };

struct PadAction {
    enum class Type : std::uint8_t {
        Move,
        LeftDown,
        LeftUp,
        RightClick,
        // A key through the keyboard path (Escape).
        Key,
        // A named hotkey action ("weapon1"), independent of keyboard bindings.
        Hotkey,
        // A semantic target with an action ("click").
        Semantic,
        // Drop a held press without clicking.
        CancelPointer,
    };

    Type type = Type::Move;
    float x = 0;
    float y = 0;
    std::string value;
    std::string action;
    bool shift = false;

    static PadAction at(Type type, float x, float y, bool shift = false) {
        PadAction value;
        value.type = type;
        value.x = x;
        value.y = y;
        value.shift = shift;
        return value;
    }

    static PadAction named(Type type, std::string value, std::string action = {}) {
        PadAction result;
        result.type = type;
        result.value = std::move(value);
        result.action = std::move(action);
        return result;
    }
};

class Controller {
public:
    explicit Controller(PadStyle style = PadStyle::PlayStation, bool padFirst = false);

    void style(PadStyle style) {
        if (style_ != style) {
            style_ = style;
            measured_.clear();
        }
    }

    PadStyle style() const {
        return style_;
    }

    void classicMode(bool classic) {
        classicMode_ = classic;
    }

    bool classicMode() const {
        return classicMode_;
    }

    void promptStyle(int style) {
        if (promptStyle_ != style) {
            promptStyle_ = style;
            measured_.clear();
        }
    }

    void swapConfirmCancel(bool swap) {
        if (swapConfirmCancel_ != swap) {
            swapConfirmCancel_ = swap;
            measured_.clear();
        }
    }

    // One frame: compares the snapshot with the previous one and returns the
    // actions to apply. `screen` describes the screen as it is now.
    std::vector<PadAction> update(const PadInput& input, double seconds, const NavScreen& screen);

    // A mouse or touch moved or pressed: hide the focus until the next
    // directional input and keep the free cursor where the pointer is.
    void pointerActivity(float x, float y);

    // Whether the game should skip its own arrow pointer this frame.
    bool hidesPointer() const;
    // True while a press or a picked-up item is held, as a held mouse button.
    bool leftHeld() const {
        return confirmHeld_ || carrying_;
    }

    bool takePerfToggle() {
        return std::exchange(perfToggle_, false);
    }

    // Draws the focus brackets, beam preview and door badges (call BEFORE
    // game tooltips so tooltips always read above focus brackets).
    void drawFocus(Renderer& renderer) const;
    // Draws HUD overlays: Hold-L strip, Hold-R radial, prompts and visual
    // controls diagram (call AFTER the frame).
    void drawOverlay(Renderer& renderer) const;
    // Convenience wrapper calling drawFocus() then drawOverlay().
    void draw(Renderer& renderer) const;

    // For tests and the automation protocol.
    const std::string& focus() const {
        return focus_;
    }

    const std::string& screenKey() const {
        return screenKey_;
    }

    bool focusVisible() const {
        return focusVisible_;
    }

    bool carrying() const {
        return carrying_;
    }

    bool helpVisible() const {
        return help_;
    }

    NavZone activeZone() const {
        return activeZone_;
    }

    bool lStripVisible() const {
        return lStripVisible_;
    }

    bool radialOpen() const {
        return radialOpen_;
    }

    int radialIndex() const {
        return radialIndex_;
    }

    bool beamMode() const {
        return beamMode_;
    }

    int beamRoomsHit() const {
        return beamRoomsHit_;
    }

    bool doorMode() const {
        return doorMode_;
    }

    int doorFocusId() const {
        return doorFocusId_;
    }

    bool suppressesTooltips() const {
        if (radialOpen_ || lStripVisible_ || doorMode_ || beamMode_ || help_) {
            return true;
        }
        return neoUi_ && flight_ && device_ == Device::Pad && focusVisible_;
    }

    SDL_FPoint cursor() const {
        return {x_, y_};
    }

    struct Prompt {
        PadButton button;
        std::string text;
        // Draw as a pair (L/R, left/right).
        PadButton pair = PadButton::Count;

        bool operator==(const Prompt&) const = default;
    };

    const std::vector<Prompt>& prompts() const {
        return prompts_;
    }

    // Spatial neighbour of `from` in a direction (dx, dy is one of the four
    // unit directions) among `items`, or -1. Exposed for tests.
    static int neighbour(const std::vector<NavItem>& items, int from, int dx, int dy,
                         const std::vector<bool>* allowed = nullptr);

private:
    enum class Device : std::uint8_t { Pad, Pointer };

    PadStyle style_;
    Device device_;
    PadInput previous_;
    float x_ = 640;
    float y_ = 360;
    double time_ = 0;
    std::string screenKey_;
    bool screenNoRestore_ = false;
    double screenAge_ = 0;
    std::string focus_;
    Rect focusRect_{};
    bool focusVisible_ = false;
    // The mouse, touch or right stick placed the cursor since the focus was
    // last shown, so the next direction resumes from the cursor.
    bool cursorActive_ = false;
    std::map<std::string, std::string> memory_;
    // Directional repeat.
    int heldDx_ = 0;
    int heldDy_ = 0;
    double repeatLeft_ = 0;
    bool directionLocked_ = false;
    // Cross press bookkeeping.
    bool confirmHeld_ = false;
    bool pressShift_ = false;
    std::string pressScreen_;
    std::string pressItem_;
    std::string pressFocusAfter_;
    bool carryPending_ = false;
    bool carrying_ = false;
    std::string carrySource_;
    // L button on flight HUD: tap cycles crew, hold opens L command strip.
    double lHeld_ = -1;
    bool lAllFired_ = false;
    bool lChorded_ = false;
    bool lStripVisible_ = false;
    bool allCrewSelected_ = false;
    // R button on flight HUD: tap toggles 1D Power Rail, hold opens Ability Radial Wheel.
    double rHeld_ = -1;
    bool rChorded_ = false;
    bool radialOpen_ = false;
    bool radialFired_ = false;
    int radialIndex_ = -1;
    std::vector<RadialEntry> radialItems_;
    // Console-native flight focus zones & auto-target snap.
    bool classicMode_ = false;
    int promptStyle_ = 0; // 0 = Full, 1 = Compact, 2 = Off
    bool swapConfirmCancel_ = false;
    NavZone activeZone_ = NavZone::PlayerShip;
    bool wasArmed_ = false;
    bool enemyPresent_ = false;
    std::string lastPlayerFocus_;
    std::string lastEnemyFocus_;
    std::string lastRailFocus_;
    // Dual-stick beam aiming mode.
    bool beamMode_ = false;
    SDL_FPoint beamOrigin_{};
    float beamAngle_ = 0.6f;
    BeamAimInfo beamInfo_{};
    std::vector<Rect> beamEnemyRooms_;
    int beamRoomsHit_ = 0;
    // Room-center radial stick door control (hold Square on player room or pick from Radial).
    bool doorMode_ = false;
    bool doorHoldMode_ = false;
    double squareHeld_ = -1;
    bool squareHoldFired_ = false;
    std::vector<ShipDoorInfo> shipDoors_;
    Rect doorRoomRect_{};
    int doorFocusId_ = -1;
    int doorModeRoom_ = -1;
    int doorAimedId_ = -1;
    int doorLastToggledId_ = -1;
    int doorFlashId_ = -1;
    float doorFlashTimer_ = 0.f;
    float doorStickX_ = 0.f;
    float doorStickY_ = 0.f;
    // Eased focus brackets, radial bloom, Neo-Tactical OLED inspector & salvo banner.
    Rect visualFocusRect_{};
    bool hasVisualFocus_ = false;
    float radialAnim_ = 0.f;
    float zoneFlash_ = 0.f;
    bool neoUi_ = false;
    bool crewSelected_ = false;
    bool hasMedbay_ = false;
    bool hasRepairTarget_ = false;
    bool salvoHold_ = false;
    int salvoReadyCount_ = 0;
    bool salvoFireReady_ = false;
    std::string salvoBanner_;
    std::string focusInspector_;
    // Select: tap toggles help, hold peeks help, chord with other buttons.
    double selectHeld_ = -1;
    bool chorded_ = false;
    bool help_ = false;
    bool helpLocked_ = false;
    bool perfToggle_ = false;
    bool perfCombo_ = false;
    SDL_FPoint lastMove_{-1, -1};
    // Drawing state captured from the last update.
    std::vector<Prompt> prompts_;
    mutable std::vector<Prompt> measured_;
    mutable int measuredStyle_ = -1;
    mutable std::vector<float> textWidths_;
    mutable float promptWidth_ = 0;
    NavScreen::Prompts promptPlace_ = NavScreen::Prompts::BottomRight;
    bool flight_ = false;
    bool hasFocusItem_ = false;
    bool focusDim_ = false;
    bool passive_ = false;
    bool pointerOnly_ = false;

    int find(const NavScreen& screen, const std::string& id) const;
    void enterScreen(const NavScreen& screen, std::vector<PadAction>& actions);
    void ensureFocus(const NavScreen& screen);
    void navigate(const NavScreen& screen, int dx, int dy, std::vector<PadAction>& actions);
    void moveTo(SDL_FPoint point, std::vector<PadAction>& actions);
    SDL_FPoint target(const NavScreen& screen) const;
    void back(const NavScreen& screen, std::vector<PadAction>& actions);
    void buildPrompts(const NavScreen& screen);
    void drawGlyph(Renderer& renderer, PadButton button, float x, float y) const;
    float glyphWidth(Renderer& renderer, PadButton button) const;
};
} // namespace ftl
