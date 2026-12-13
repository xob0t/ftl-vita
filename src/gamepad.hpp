#pragma once
#include "controller.hpp"
#include <SDL3/SDL.h>
#include <vector>

// Native gamepad device. This has no original-game counterpart: the original
// is mouse and keyboard only. It reads the platform's pad into a
// device-independent PadInput for the focus Controller, and on Switch reads
// the touch screen directly.
namespace ftl {

struct TouchAction {
    enum class Type { Move, Down, Up };
    Type type;
    float x;
    float y;
};

class GamepadDevice {
public:
    // Call after SDL_Init. Opens any gamepad already connected.
    void init();
    void shutdown();
    // Feed every SDL event: handles hot-plugging and, on Vita, keeps the
    // button state from SDL's mapped events instead of polling.
    void handleEvent(const SDL_Event& event);
    // The pad as it is now (connected=false when there is none).
    PadInput read();
    // Button labels to show for the open pad.
    PadStyle style() const;

    bool connected() const {
        return pad_ != nullptr;
    }

    void setSwapConfirmCancel(bool swap) {
        swapConfirmCancel_ = swap;
    }

    void setRearTouchMode(int mode);

    // Switch: touches since the last call, in logical 1280x720 coordinates.
    std::vector<TouchAction> pollTouch();

    bool touchHeld() const {
        return touchHeld_;
    }

private:
    SDL_Gamepad* pad_ = nullptr;
    bool swapConfirmCancel_ = false;
    int rearTouchMode_ = 0;
    bool touchHeld_ = false;
    float touchX_ = 0;
    float touchY_ = 0;
#ifdef __vita__
    SDL_JoystickID padId_ = 0;
    bool buttons_[SDL_GAMEPAD_BUTTON_COUNT] = {};
    Sint16 axes_[SDL_GAMEPAD_AXIS_COUNT] = {};
    bool rearTouchInitialized_ = false;
    void readPad();
#endif
    void open(SDL_JoystickID id);
};
} // namespace ftl
