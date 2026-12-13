#include "gamepad.hpp"
#include "log.hpp"
#include <algorithm>
#ifdef __SWITCH__
#include <switch.h>
#endif
#ifdef __vita__
#include <psp2/touch.h>
#endif

namespace ftl {
namespace {
#if !defined(__vita__) && !defined(__SWITCH__)
// Face buttons are found by their printed label, so A is the confirm button on
// Nintendo, Xbox and PlayStation (Cross) layouts alike.
SDL_GamepadButton labelled(SDL_Gamepad* pad, SDL_GamepadButtonLabel a, SDL_GamepadButtonLabel b) {
    for (const auto button : {SDL_GAMEPAD_BUTTON_SOUTH,
                              SDL_GAMEPAD_BUTTON_EAST,
                              SDL_GAMEPAD_BUTTON_WEST,
                              SDL_GAMEPAD_BUTTON_NORTH}) {
        const auto label = SDL_GetGamepadButtonLabel(pad, button);
        if (label == a || label == b) {
            return button;
        }
    }
    return SDL_GAMEPAD_BUTTON_INVALID;
}
#endif
} // namespace

void GamepadDevice::init() {
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        logging::warning("gamepad", "gamepad init failed: {}", SDL_GetError());
        return;
    }
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (ids != nullptr) {
        if (count > 0) {
            open(ids[0]);
        }
        SDL_free(ids);
    }
}

void GamepadDevice::shutdown() {
    if (pad_ != nullptr) {
        SDL_CloseGamepad(pad_);
        pad_ = nullptr;
    }
}

void GamepadDevice::open(SDL_JoystickID id) {
    if (pad_ != nullptr) {
        return;
    }
    pad_ = SDL_OpenGamepad(id);
    if (pad_ != nullptr) {
        logging::info("gamepad", "using {}", SDL_GetGamepadName(pad_));
#ifdef __vita__
        padId_ = id;
        readPad();
#endif
    }
}

#ifdef __vita__
// Polling every binding individually takes about 1 ms/frame on Vita. Seed
// the state on open/resume, then consume SDL's mapped changes until the next poll.
void GamepadDevice::readPad() {
    for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; ++i) {
        buttons_[i] = SDL_GetGamepadButton(pad_, SDL_GamepadButton(i));
    }
    for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i) {
        axes_[i] = SDL_GetGamepadAxis(pad_, SDL_GamepadAxis(i));
    }
}
#endif

void GamepadDevice::handleEvent(const SDL_Event& event) {
#ifdef __vita__
    if (pad_) {
        if ((event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
             event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) &&
            event.gbutton.which == padId_ && event.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) {
            buttons_[event.gbutton.button] = event.gbutton.down;
        } else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && event.gaxis.which == padId_ &&
                   event.gaxis.axis < SDL_GAMEPAD_AXIS_COUNT) {
            axes_[event.gaxis.axis] = event.gaxis.value;
        } else if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED ||
                   event.type == SDL_EVENT_GAMEPAD_REMAPPED) {
            readPad();
        }
    }
#endif
    if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
        open(event.gdevice.which);
    } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED && pad_ != nullptr &&
               SDL_GetGamepadID(pad_) == event.gdevice.which) {
        shutdown();
    }
}

PadStyle GamepadDevice::style() const {
#ifdef __vita__
    return PadStyle::PlayStation;
#elif defined(__SWITCH__)
    return PadStyle::Nintendo;
#else
    if (pad_ == nullptr) {
        return PadStyle::Xbox;
    }
    switch (SDL_GetGamepadType(pad_)) {
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5:
        return PadStyle::PlayStation;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return PadStyle::Nintendo;
    default:
        return PadStyle::Xbox;
    }
#endif
}

void GamepadDevice::setRearTouchMode(int mode) {
    rearTouchMode_ = mode;
#ifdef __vita__
    if (mode != 0 && !rearTouchInitialized_) {
        sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
        rearTouchInitialized_ = true;
    } else if (mode == 0 && rearTouchInitialized_) {
        sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_STOP);
        rearTouchInitialized_ = false;
    }
#endif
}

PadInput GamepadDevice::read() {
    PadInput input;
    if (pad_ == nullptr) {
        return input;
    }
    input.connected = true;
#if defined(__vita__)
    const auto button = [&](SDL_GamepadButton b) {
        return buttons_[b];
    };
    const auto axis = [&](SDL_GamepadAxis a) {
        return axes_[a];
    };
    const auto confirm =
        swapConfirmCancel_ ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH;
    const auto cancel =
        swapConfirmCancel_ ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST;
    const auto north = SDL_GAMEPAD_BUTTON_NORTH;
    const auto west = SDL_GAMEPAD_BUTTON_WEST;
#else
    const auto button = [&](SDL_GamepadButton b) {
        return b != SDL_GAMEPAD_BUTTON_INVALID && SDL_GetGamepadButton(pad_, b);
    };
    const auto axis = [&](SDL_GamepadAxis a) {
        return SDL_GetGamepadAxis(pad_, a);
    };
#ifdef __SWITCH__
    // sdl3-nx reports Xbox labels for the Joy-Cons, so use Nintendo positions.
    const auto confirm = SDL_GAMEPAD_BUTTON_EAST;
    const auto cancel = SDL_GAMEPAD_BUTTON_SOUTH;
    const auto north = SDL_GAMEPAD_BUTTON_NORTH;
    const auto west = SDL_GAMEPAD_BUTTON_WEST;
#else
    const auto confirm = labelled(pad_, SDL_GAMEPAD_BUTTON_LABEL_A, SDL_GAMEPAD_BUTTON_LABEL_CROSS);
    const auto cancel = labelled(pad_, SDL_GAMEPAD_BUTTON_LABEL_B, SDL_GAMEPAD_BUTTON_LABEL_CIRCLE);
    // Pause on the top face button, the map on the left one, by position.
    const auto north = SDL_GAMEPAD_BUTTON_NORTH;
    const auto west = SDL_GAMEPAD_BUTTON_WEST;
#endif
#endif
    const auto set = [&](PadButton to, bool value) {
        input.buttons[std::size_t(to)] = value;
    };
    set(PadButton::Confirm, button(confirm));
    set(PadButton::Cancel, button(cancel));
    set(PadButton::North, button(north));
    set(PadButton::West, button(west));
    set(PadButton::L, button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER));
    set(PadButton::R, button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER));
    set(PadButton::Start, button(SDL_GAMEPAD_BUTTON_START));
    set(PadButton::Select, button(SDL_GAMEPAD_BUTTON_BACK));
    set(PadButton::Up, button(SDL_GAMEPAD_BUTTON_DPAD_UP));
    set(PadButton::Down, button(SDL_GAMEPAD_BUTTON_DPAD_DOWN));
    set(PadButton::Left, button(SDL_GAMEPAD_BUTTON_DPAD_LEFT));
    set(PadButton::Right, button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT));
    set(PadButton::LeftStick, button(SDL_GAMEPAD_BUTTON_LEFT_STICK));
    set(PadButton::RightStick, button(SDL_GAMEPAD_BUTTON_RIGHT_STICK));
    set(PadButton::Shift, axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16000);
    input.boost = axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16000;
    input.leftX = axis(SDL_GAMEPAD_AXIS_LEFTX) / 32767.f;
    input.leftY = axis(SDL_GAMEPAD_AXIS_LEFTY) / 32767.f;
    input.rightX = axis(SDL_GAMEPAD_AXIS_RIGHTX) / 32767.f;
    input.rightY = axis(SDL_GAMEPAD_AXIS_RIGHTY) / 32767.f;
#ifdef __vita__
    if (rearTouchMode_ != 0 && rearTouchInitialized_) {
        SceTouchData back{};
        if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &back, 1) > 0 && back.reportNum > 0) {
            if (rearTouchMode_ == 2) {
                input.boost = true;
            } else if (rearTouchMode_ == 3) {
                input.rearEvade = true;
            } else if (rearTouchMode_ == 1) {
                for (unsigned i = 0; i < back.reportNum; ++i) {
                    if (back.report[i].x < 960) {
                        set(PadButton::LeftStick, true);
                    } else {
                        set(PadButton::RightStick, true);
                    }
                }
            }
        }
    }
#endif
    return input;
}

std::vector<TouchAction> GamepadDevice::pollTouch() {
    std::vector<TouchAction> actions;
#ifdef __SWITCH__
    // sdl3-nx turns off touch-to-mouse and reports finger-down as finger-up,
    // so read the touch screen directly. Its coordinates are already 1280x720.
    HidTouchScreenState state{};
    if (hidGetTouchScreenStates(&state, 1) == 0) {
        return actions;
    }
    if (state.count > 0) {
        const float x = std::clamp(float(state.touches[0].x), 0.f, 1279.f);
        const float y = std::clamp(float(state.touches[0].y), 0.f, 719.f);
        if (!touchHeld_) {
            touchHeld_ = true;
            touchX_ = x;
            touchY_ = y;
            actions.push_back({TouchAction::Type::Move, x, y});
            actions.push_back({TouchAction::Type::Down, x, y});
        } else if (x != touchX_ || y != touchY_) {
            touchX_ = x;
            touchY_ = y;
            actions.push_back({TouchAction::Type::Move, x, y});
        }
    } else if (touchHeld_) {
        touchHeld_ = false;
        actions.push_back({TouchAction::Type::Up, touchX_, touchY_});
    }
#endif
    return actions;
}
} // namespace ftl
