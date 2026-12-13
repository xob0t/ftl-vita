#include "controller.hpp"
#include "render.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace ftl {
namespace {
// Stick deflection that counts as a directional push.
constexpr float stickPush = 0.5f;
constexpr float deadZone = 0.18f;
// Directional repeat: first delay, then steady rate.
constexpr double firstRepeat = 0.36;
constexpr double repeatRate = 0.1;
// Select held this long without a chord shows the controls card.
constexpr double helpDelay = 0.35;
// Free cursor speed (logical pixels per second at full deflection).
constexpr float cursorSpeed = 650;
constexpr float cursorBoost = 2.2f;

// FTL's ivory text, dark teal ink and selection yellow.
constexpr SDL_Color ivory{235, 245, 229, 255};
constexpr SDL_Color teal{25, 49, 51, 255};
constexpr SDL_Color shadow{8, 20, 22, 235};
constexpr SDL_Color yellow{255, 230, 94, 255};

float curve(float value) {
    if (std::abs(value) < deadZone) {
        return 0;
    }
    const float scaled = (std::abs(value) - deadZone) / (1 - deadZone);
    return std::copysign(std::min(scaled * scaled, 1.f), value);
}

float distanceTo(const Rect& r, float x, float y) {
    const float dx = std::max({r.x - x, 0.f, x - (r.x + r.w)});
    const float dy = std::max({r.y - y, 0.f, y - (r.y + r.h)});
    return std::hypot(dx, dy);
}

void disc(Renderer& renderer, float cx, float cy, float radius, SDL_Color color) {
    // A unit circle computed once; drawing runs on the main thread only.
    constexpr int sides = 16;
    static const auto unit = [] {
        std::array<SDL_FPoint, sides> result{};
        for (int i = 0; i < sides; ++i) {
            const float angle = float(i) * 2 * std::numbers::pi_v<float> / sides;
            result[std::size_t(i)] = {std::cos(angle), std::sin(angle)};
        }
        return result;
    }();
    static std::vector<SDL_FPoint> points(sides);
    for (int i = 0; i < sides; ++i) {
        points[std::size_t(i)] = {cx + radius * unit[std::size_t(i)].x,
                                  cy + radius * unit[std::size_t(i)].y};
    }
    renderer.polygon(points, color);
}

void bar(Renderer& renderer, SDL_FPoint from, SDL_FPoint to, float width, SDL_Color color) {
    const float length = std::hypot(to.x - from.x, to.y - from.y);
    const float nx = -(to.y - from.y) / length * width / 2;
    const float ny = (to.x - from.x) / length * width / 2;
    renderer.polygon({{from.x + nx, from.y + ny},
                      {to.x + nx, to.y + ny},
                      {to.x - nx, to.y - ny},
                      {from.x - nx, from.y - ny}},
                     color);
}

void frame(Renderer& renderer, Rect r, float width, SDL_Color color) {
    renderer.fill({r.x, r.y, r.w, width}, color);
    renderer.fill({r.x, r.y + r.h - width, r.w, width}, color);
    renderer.fill({r.x, r.y + width, width, r.h - 2 * width}, color);
    renderer.fill({r.x + r.w - width, r.y + width, width, r.h - 2 * width}, color);
}

void corners(Renderer& renderer, Rect r, float arm, float width, SDL_Color color) {
    const float right = r.x + r.w;
    const float bottom = r.y + r.h;
    renderer.fill({r.x, r.y, arm, width}, color);
    renderer.fill({r.x, r.y, width, arm}, color);
    renderer.fill({right - arm, r.y, arm, width}, color);
    renderer.fill({right - width, r.y, width, arm}, color);
    renderer.fill({r.x, bottom - width, arm, width}, color);
    renderer.fill({r.x, bottom - arm, width, arm}, color);
    renderer.fill({right - arm, bottom - width, arm, width}, color);
    renderer.fill({right - width, bottom - arm, width, arm}, color);
}

const char* buttonName(PadStyle style, PadButton button) {
    const bool ps = style == PadStyle::PlayStation;
    const bool nintendo = style == PadStyle::Nintendo;
    switch (button) {
    case PadButton::Confirm:
        return ps ? "Cross" : "A";
    case PadButton::Cancel:
        return ps ? "Circle" : "B";
    case PadButton::North:
        return ps ? "Triangle" : nintendo ? "X" : "Y";
    case PadButton::West:
        return ps ? "Square" : nintendo ? "Y" : "X";
    case PadButton::L:
        return ps || nintendo ? "L" : "LB";
    case PadButton::R:
        return ps || nintendo ? "R" : "RB";
    case PadButton::Start:
        return ps ? "Start" : nintendo ? "+" : "Menu";
    case PadButton::Select:
        return ps ? "Select" : nintendo ? "-" : "View";
    case PadButton::Shift:
        return nintendo ? "ZL" : "LT";
    default:
        return "";
    }
}
} // namespace

Controller::Controller(PadStyle style, bool padFirst)
    : style_(style), device_(padFirst ? Device::Pad : Device::Pointer) {}

void Controller::pointerActivity(float x, float y) {
    x_ = x;
    y_ = y;
    device_ = Device::Pointer;
    focusVisible_ = false;
    cursorActive_ = true;
}

bool Controller::hidesPointer() const {
    return device_ == Device::Pad && ((focusVisible_ && hasFocusItem_) || passive_) && !pointerOnly_;
}

int Controller::find(const NavScreen& screen, const std::string& id) const {
    if (id.empty()) {
        return -1;
    }
    for (std::size_t i = 0; i < screen.items.size(); ++i) {
        if (screen.items[i].id == id) {
            return int(i);
        }
    }
    return -1;
}

int Controller::neighbour(const std::vector<NavItem>& items, int from, int dx, int dy,
                          const std::vector<bool>* allowed) {
    const Rect& a = items[std::size_t(from)].rect;
    const float acx = a.x + a.w / 2;
    const float acy = a.y + a.h / 2;
    // Items wholly past the edge in that direction win over items that only
    // have their centre ahead, so Left from a button never climbs to a wide
    // row above it. The second pass keeps overlapping layouts reachable.
    int best = -1;
    float bestScore = 0;
    bool bestBeyond = false;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (int(i) == from || (allowed && !(*allowed)[i])) {
            continue;
        }
        const Rect& b = items[i].rect;
        const float bcx = b.x + b.w / 2;
        const float bcy = b.y + b.h / 2;
        float ahead = 0;
        float gap = 0;
        // How far b's near edge starts past a's near edge.
        float lead = 0;
        float lowA = 0, highA = 0, lowB = 0, highB = 0, centreA = 0, centreB = 0;
        if (dx != 0) {
            ahead = (bcx - acx) * float(dx);
            gap = dx > 0 ? b.x - (a.x + a.w) : a.x - (b.x + b.w);
            lead = dx > 0 ? b.x + b.w - (a.x + a.w) : a.x - b.x;
            lowA = a.y, highA = a.y + a.h, lowB = b.y, highB = b.y + b.h;
            centreA = acy, centreB = bcy;
        } else {
            ahead = (bcy - acy) * float(dy);
            gap = dy > 0 ? b.y - (a.y + a.h) : a.y - (b.y + b.h);
            lead = dy > 0 ? b.y + b.h - (a.y + a.h) : a.y - b.y;
            lowA = a.x, highA = a.x + a.w, lowB = b.x, highB = b.x + b.w;
            centreA = acx, centreB = bcx;
        }
        if (ahead <= 1 || lead <= 1) {
            continue;
        }
        // Never stop on a box that encloses the current one.
        if (b.x <= a.x && b.y <= a.y && b.x + b.w >= a.x + a.w && b.y + b.h >= a.y + a.h) {
            continue;
        }
        const bool beyond = gap >= -2;
        if (bestBeyond && !beyond) {
            continue;
        }
        const float along = std::max(gap, 0.f);
        const float across = std::max(0.f, std::max(lowA, lowB) - std::min(highA, highB));
        // Stay within a wide cone: nothing far off to the side, and nothing
        // diagonal that overlaps the current box on the movement axis.
        if (across > std::max(along, 40.f) * 3 || (!beyond && across > 0)) {
            continue;
        }
        const float score = along + across * 2.5f + std::abs(centreB - centreA) * 0.15f;
        if (best < 0 || (beyond && !bestBeyond) || score < bestScore) {
            best = int(i);
            bestScore = score;
            bestBeyond = beyond;
        }
    }
    return best;
}

void Controller::moveTo(SDL_FPoint point, std::vector<PadAction>& actions) {
    x_ = point.x;
    y_ = point.y;
    lastMove_ = point;
    actions.push_back(PadAction::at(PadAction::Type::Move, point.x, point.y));
}

SDL_FPoint Controller::target(const NavScreen& screen) const {
    const int index = focusVisible_ ? find(screen, focus_) : -1;
    if (index >= 0) {
        return screen.items[std::size_t(index)].centre();
    }
    return {x_, y_};
}

void Controller::enterScreen(const NavScreen& screen, std::vector<PadAction>& actions) {
    if (!screenKey_.empty() && !focus_.empty() && !screenNoRestore_) {
        memory_[screenKey_] = focus_;
    }
    screenKey_ = screen.key;
    screenNoRestore_ = screen.noRestore;
    screenAge_ = 0;
    focus_.clear();
    if (carrying_ || carryPending_) {
        carrying_ = carryPending_ = false;
        actions.push_back(PadAction::at(PadAction::Type::CancelPointer, 0, 0));
    }
    // A direction held across the change must be released first.
    directionLocked_ = heldDx_ != 0 || heldDy_ != 0;
    if (screen.items.empty() || screen.pointerOnly) {
        focusVisible_ = false;
        return;
    }
    std::string wanted;
    if (!screen.noRestore) {
        const auto remembered = memory_.find(screen.key);
        if (remembered != memory_.end() && find(screen, remembered->second) >= 0) {
            wanted = remembered->second;
        }
    }
    if (wanted.empty() && find(screen, screen.initial) >= 0) {
        wanted = screen.initial;
    }
    if (wanted.empty()) {
        // The top-left item, reading order.
        const NavItem* best = nullptr;
        for (const auto& item : screen.items) {
            if (item.has(NavItem::NoConfirm) && screen.items.size() > 1) {
                continue;
            }
            if (!best || item.rect.y + 4 < best->rect.y ||
                (std::abs(item.rect.y - best->rect.y) <= 4 && item.rect.x < best->rect.x)) {
                best = &item;
            }
        }
        wanted = best ? best->id : screen.items.front().id;
    }
    focus_ = wanted;
    focusRect_ = screen.items[std::size_t(find(screen, wanted))].rect;
    if (device_ == Device::Pad) {
        focusVisible_ = true;
        moveTo(screen.items[std::size_t(find(screen, wanted))].centre(), actions);
    }
}

void Controller::ensureFocus(const NavScreen& screen) {
    if (screen.items.empty() || screen.pointerOnly) {
        hasFocusItem_ = false;
        return;
    }
    int index = find(screen, focus_);
    if (index < 0) {
        // The focused item went away (bought, closed): take the nearest one.
        const float cx = focusRect_.x + focusRect_.w / 2;
        const float cy = focusRect_.y + focusRect_.h / 2;
        float best = 0;
        for (std::size_t i = 0; i < screen.items.size(); ++i) {
            const float d = distanceTo(screen.items[i].rect, cx, cy);
            if (index < 0 || d < best) {
                index = int(i);
                best = d;
            }
        }
        focus_ = screen.items[std::size_t(index)].id;
    }
    focusRect_ = screen.items[std::size_t(index)].rect;
    hasFocusItem_ = true;
}

void Controller::navigate(const NavScreen& screen,
                          int dx,
                          int dy,
                          std::vector<PadAction>& actions) {
    if (screen.items.empty() || screen.pointerOnly) {
        return;
    }
    device_ = Device::Pad;
    if (!focusVisible_) {
        // Show the focus first. After the cursor was used, resume from the
        // item under it (else the nearest); otherwise from the screen's own
        // remembered or initial item.
        int index = cursorActive_ ? -1 : find(screen, focus_);
        if (index < 0) {
            float best = 0;
            for (std::size_t i = 0; i < screen.items.size(); ++i) {
                const float d = distanceTo(screen.items[i].rect, x_, y_);
                if (index < 0 || d < best) {
                    index = int(i);
                    best = d;
                }
            }
        }
        focusVisible_ = true;
        cursorActive_ = false;
        focus_ = screen.items[std::size_t(index)].id;
        focusRect_ = screen.items[std::size_t(index)].rect;
        moveTo(screen.items[std::size_t(index)].centre(), actions);
        return;
    }
    const int current = find(screen, focus_);
    if (current < 0) {
        return;
    }
    const auto& item = screen.items[std::size_t(current)];
    if (const char* adjust = dx < 0 ? item.left : dx > 0 ? item.right : "";
        *adjust != 0 && !carrying_) {
        actions.push_back(PadAction::named(PadAction::Type::Semantic, adjust, "click"));
        return;
    }
    std::vector<bool> allowed;
    if (carrying_) {
        allowed.resize(screen.items.size());
        for (std::size_t i = 0; i < screen.items.size(); ++i) {
            allowed[i] = screen.items[i].has(NavItem::DropTarget) ||
                         screen.items[i].id == carrySource_;
        }
    }
    const int next = neighbour(screen.items, current, dx, dy, carrying_ ? &allowed : nullptr);
    if (next >= 0) {
        focus_ = screen.items[std::size_t(next)].id;
        focusRect_ = screen.items[std::size_t(next)].rect;
        moveTo(screen.items[std::size_t(next)].centre(), actions);
    }
}

void Controller::back(const NavScreen& screen, std::vector<PadAction>& actions) {
    switch (screen.back.kind) {
    case NavBack::Kind::None:
        break;
    case NavBack::Kind::Key:
        actions.push_back(PadAction::named(PadAction::Type::Key, screen.back.value));
        break;
    case NavBack::Kind::Semantic:
        actions.push_back(PadAction::named(PadAction::Type::Semantic, screen.back.value, "click"));
        break;
    case NavBack::Kind::RightClick: {
        const auto point = target(screen);
        actions.push_back(PadAction::at(PadAction::Type::RightClick, point.x, point.y));
        break;
    }
    }
}

std::vector<PadAction> Controller::update(const PadInput& input,
                                          double seconds,
                                          const NavScreen& screen) {
    std::vector<PadAction> actions;
    time_ += seconds;
    if (!input.connected) {
        if (confirmHeld_ || carrying_) {
            actions.push_back(PadAction::at(PadAction::Type::CancelPointer, 0, 0));
        }
        confirmHeld_ = carrying_ = carryPending_ = false;
        lHeld_ = -1;
        lAllFired_ = false;
        previous_ = {};
        help_ = false;
        selectHeld_ = -1;
        prompts_.clear();
        return actions;
    }
    const auto pressed = [&](PadButton b) {
        return input.held(b) && !previous_.held(b);
    };
    const auto released = [&](PadButton b) {
        return !input.held(b) && previous_.held(b);
    };
    if (screen.key != screenKey_) {
        enterScreen(screen, actions);
    } else {
        screenAge_ += seconds;
    }
    ensureFocus(screen);
    flight_ = screen.flight;
    passive_ = screen.passive;
    pointerOnly_ = screen.pointerOnly;
    promptPlace_ = screen.prompts;

    // Select is the chord modifier; held alone it shows the controls card.
    const bool select = input.held(PadButton::Select);
    const bool shift = select || input.held(PadButton::Shift);
    if (select) {
        selectHeld_ = selectHeld_ < 0 ? 0 : selectHeld_ + seconds;
    } else {
        selectHeld_ = -1;
        chorded_ = false;
    }
    const auto chord = [&](PadButton b) {
        if (select && pressed(b)) {
            chorded_ = true;
            return true;
        }
        return false;
    };

    // Performance overlay: Select + Start, or ZL + ZR + right stick click.
    bool startUsed = false;
    if (chord(PadButton::Start)) {
        perfToggle_ = true;
        startUsed = true;
    }
    bool rightStickUsed = false;
    if (input.held(PadButton::Shift) && input.boost && pressed(PadButton::RightStick)) {
        perfToggle_ = true;
        perfCombo_ = true;
        rightStickUsed = true;
    }
    if (!input.held(PadButton::RightStick)) {
        perfCombo_ = false;
    }

    // Free cursor on the right stick.
    {
        const float speed = cursorSpeed * (input.boost ? cursorBoost : 1.f) *
                            float(std::min(seconds, 1.0 / 30));
        const float mx = curve(input.rightX);
        const float my = curve(input.rightY);
        if (mx != 0 || my != 0) {
            device_ = Device::Pad;
            focusVisible_ = false;
            cursorActive_ = true;
            x_ = std::clamp(x_ + mx * speed, 0.f, 1279.f);
            y_ = std::clamp(y_ + my * speed, 0.f, 719.f);
            lastMove_ = {x_, y_};
            actions.push_back(PadAction::at(PadAction::Type::Move, x_, y_));
        }
    }

    // Directions: the D-pad (outside the flight HUD) and the left stick.
    int dx = 0;
    int dy = 0;
    if (!screen.flight && !select) {
        dx = input.held(PadButton::Right) - input.held(PadButton::Left);
        dy = input.held(PadButton::Down) - input.held(PadButton::Up);
        if (dx != 0 && dy != 0) {
            dy = 0;
        }
    }
    if (dx == 0 && dy == 0 && std::hypot(input.leftX, input.leftY) > stickPush) {
        if (std::abs(input.leftX) > std::abs(input.leftY)) {
            dx = input.leftX > 0 ? 1 : -1;
        } else {
            dy = input.leftY > 0 ? 1 : -1;
        }
    }
    if (dx == 0 && dy == 0) {
        directionLocked_ = false;
        heldDx_ = heldDy_ = 0;
    } else if (!directionLocked_) {
        if (dx != heldDx_ || dy != heldDy_) {
            heldDx_ = dx;
            heldDy_ = dy;
            repeatLeft_ = firstRepeat;
            navigate(screen, dx, dy, actions);
        } else {
            repeatLeft_ -= seconds;
            if (repeatLeft_ <= 0) {
                repeatLeft_ = std::max(repeatLeft_ + repeatRate, 0.02);
                navigate(screen, dx, dy, actions);
            }
        }
    } else {
        heldDx_ = dx;
        heldDy_ = dy;
    }

    // Keep the pointer on the focused item as layouts move (crew list).
    if (device_ == Device::Pad && focusVisible_ && hasFocusItem_) {
        const SDL_FPoint centre{focusRect_.x + focusRect_.w / 2, focusRect_.y + focusRect_.h / 2};
        if (std::abs(centre.x - lastMove_.x) > .5f || std::abs(centre.y - lastMove_.y) > .5f) {
            if (!confirmHeld_ || carrying_) {
                moveTo(centre, actions);
            }
        }
    }

    const int focusIndex = focusVisible_ ? find(screen, focus_) : -1;
    const NavItem* item = focusIndex >= 0 ? &screen.items[std::size_t(focusIndex)] : nullptr;
    const auto jumpFocus = [&](const std::string& id) {
        const int idx = find(screen, id);
        if (idx >= 0) {
            device_ = Device::Pad;
            focus_ = id;
            focusRect_ = screen.items[std::size_t(idx)].rect;
            focusVisible_ = true;
            cursorActive_ = false;
            hasFocusItem_ = true;
            moveTo(screen.items[std::size_t(idx)].centre(), actions);
        }
    };

    // Cross.
    if (pressed(PadButton::Confirm)) {
        device_ = Device::Pad;
        if (select) {
            chorded_ = true;
        }
        if (screen.passive) {
            back(screen, actions);
        } else if (screenAge_ >= screen.confirmDelay || screen.pointerOnly) {
            if (carrying_) {
                if (item && (item->has(NavItem::DropTarget) || item->id == carrySource_)) {
                    const auto point = item->centre();
                    moveTo(point, actions);
                    actions.push_back(PadAction::at(PadAction::Type::LeftUp, point.x, point.y));
                    carrying_ = false;
                }
            } else if (item && item->has(NavItem::NoConfirm)) {
                // Sliders and key bindings: left and right do the work.
            } else if (item && !item->confirmTarget.empty()) {
                actions.push_back(PadAction::named(
                    PadAction::Type::Semantic, item->confirmTarget, shift ? "shift" : "click"));
                if (!shift && !item->focusAfterConfirm.empty()) {
                    jumpFocus(item->focusAfterConfirm);
                }
            } else {
                SDL_FPoint point{x_, y_};
                if (item) {
                    point = item->press.x >= 0 ? item->press : item->centre();
                    moveTo(point, actions);
                }
                actions.push_back(
                    PadAction::at(PadAction::Type::LeftDown, point.x, point.y, shift));
                confirmHeld_ = true;
                pressShift_ = shift;
                pressScreen_ = screenKey_;
                pressItem_ = item ? item->id : std::string{};
                pressFocusAfter_ = item ? item->focusAfterConfirm : std::string{};
                carryPending_ = item && item->has(NavItem::Draggable);
            }
        }
    } else if (released(PadButton::Confirm)) {
        if (confirmHeld_) {
            confirmHeld_ = false;
            if (screenKey_ != pressScreen_) {
                // The press changed the screen: never click the new one.
                actions.push_back(PadAction::at(PadAction::Type::CancelPointer, 0, 0));
                carryPending_ = false;
            } else if (carryPending_ && item && item->id == pressItem_) {
                carrying_ = true;
                carrySource_ = pressItem_;
                carryPending_ = false;
            } else {
                carryPending_ = false;
                SDL_FPoint point = target(screen);
                if (item && item->id == pressItem_ && item->release.x >= 0) {
                    point = item->release;
                }
                if (point.x != x_ || point.y != y_) {
                    moveTo(point, actions);
                }
                actions.push_back(PadAction::at(PadAction::Type::LeftUp, point.x, point.y));
                if (!pressShift_ && !pressFocusAfter_.empty()) {
                    jumpFocus(pressFocusAfter_);
                }
            }
            pressFocusAfter_.clear();
        }
    }

    // Circle: put back, abort a held press, right click in flight, else back.
    if (screen.flight && chord(PadButton::Cancel)) {
        device_ = Device::Pad;
        actions.push_back(PadAction::named(PadAction::Type::Semantic, "pad_crew_clear", "click"));
    } else if (pressed(PadButton::Cancel) && !chord(PadButton::Cancel)) {
        device_ = Device::Pad;
        if (carrying_) {
            carrying_ = false;
            actions.push_back(PadAction::at(PadAction::Type::CancelPointer, 0, 0));
        } else if (confirmHeld_) {
            confirmHeld_ = false;
            carryPending_ = false;
            pressFocusAfter_.clear();
            actions.push_back(PadAction::at(PadAction::Type::CancelPointer, 0, 0));
        } else if (screen.passive) {
            back(screen, actions);
        } else if (screen.flight || (item && item->has(NavItem::RightClick)) ||
                   (screen.pointerOnly && screen.back.kind == NavBack::Kind::RightClick)) {
            const auto point = target(screen);
            actions.push_back(PadAction::at(PadAction::Type::RightClick, point.x, point.y));
        } else {
            back(screen, actions);
        }
    }

    // Start.
    if (pressed(PadButton::Start) && !startUsed) {
        device_ = Device::Pad;
        if (screen.passive) {
            back(screen, actions);
        } else if (screen.startOpensPause) {
            actions.push_back(PadAction::named(PadAction::Type::Semantic, "panel:pause", "click"));
        } else if (screen.startClosesPause) {
            actions.push_back(PadAction::named(PadAction::Type::Key, "Escape"));
        }
    }

    const auto hotkey = [&](const char* name) {
        actions.push_back(PadAction::named(PadAction::Type::Hotkey, name));
    };
    if (screen.flight) {
        // Weapons on the D-pad; Select + D-pad: drones 1-3, return to stations.
        constexpr std::array<std::pair<PadButton, const char*>, 4> weapons{
            {{PadButton::Up, "weapon1"},
             {PadButton::Right, "weapon2"},
             {PadButton::Down, "weapon3"},
             {PadButton::Left, "weapon4"}}};
        constexpr std::array<std::pair<PadButton, const char*>, 4> chorded{
            {{PadButton::Up, "drone1"},
             {PadButton::Right, "drone2"},
             {PadButton::Down, "drone3"},
             {PadButton::Left, "loadPositions"}}};
        for (std::size_t i = 0; i < weapons.size(); ++i) {
            if (chord(weapons[i].first)) {
                hotkey(chorded[i].second);
            } else if (pressed(weapons[i].first) && !select) {
                hotkey(weapons[i].second);
            }
        }
        if (chord(PadButton::L)) {
            hotkey("autofire");
            lHeld_ = -1;
            lAllFired_ = true;
        } else if (pressed(PadButton::L)) {
            actions.push_back(
                PadAction::named(PadAction::Type::Semantic, "pad_crew_cycle", "click"));
            if (!screen.nextCrewFocus.empty()) {
                jumpFocus(screen.nextCrewFocus);
            }
            lHeld_ = 0;
            lAllFired_ = false;
        } else if (input.held(PadButton::L) && !select && !lAllFired_ && lHeld_ >= 0) {
            lHeld_ += seconds;
            if (lHeld_ >= 0.28) {
                hotkey("crew_all");
                lAllFired_ = true;
            }
        } else if (!input.held(PadButton::L)) {
            lHeld_ = -1;
            lAllFired_ = false;
        }
        if (chord(PadButton::R)) {
            hotkey("activate_cloak");
        } else if (pressed(PadButton::R)) {
            hotkey("ship_info");
        }
        if (chord(PadButton::West)) {
            hotkey("activate_battery");
        } else if (pressed(PadButton::West)) {
            hotkey("jump");
        }
        if (chord(PadButton::North)) {
            hotkey("savePositions");
        } else if (pressed(PadButton::North)) {
            hotkey("pause");
        }
        if (pressed(PadButton::LeftStick)) {
            hotkey("autofire");
        }
        if (pressed(PadButton::RightStick) && !rightStickUsed && !perfCombo_) {
            hotkey("activate_cloak");
        }
    } else {
        lHeld_ = -1;
        lAllFired_ = false;
        const auto cycleBy = [&](int delta) {
            if (screen.cycleFocusIds.empty()) {
                return;
            }
            int pos = -1;
            for (std::size_t i = 0; i < screen.cycleFocusIds.size(); ++i) {
                if (screen.cycleFocusIds[i] == focus_) {
                    pos = int(i);
                    break;
                }
            }
            const int n = int(screen.cycleFocusIds.size());
            const int next = pos < 0 ? (delta > 0 ? 0 : n - 1) : (pos + delta + n) % n;
            jumpFocus(screen.cycleFocusIds[std::size_t(next)]);
        };
        if (pressed(PadButton::L) && !select) {
            if (!screen.cycleFocusIds.empty()) {
                cycleBy(-1);
            } else if (!screen.tabPrevious.empty()) {
                actions.push_back(
                    PadAction::named(PadAction::Type::Semantic, screen.tabPrevious, "click"));
            }
        }
        if (pressed(PadButton::R) && !select) {
            if (!screen.cycleFocusIds.empty()) {
                cycleBy(1);
            } else if (!screen.tabNext.empty()) {
                actions.push_back(
                    PadAction::named(PadAction::Type::Semantic, screen.tabNext, "click"));
            }
        }
        if (pressed(PadButton::North) && !select && !screen.northTarget.empty()) {
            actions.push_back(
                PadAction::named(PadAction::Type::Semantic, screen.northTarget, "click"));
        }
        if (pressed(PadButton::West) && !select && item && item->has(NavItem::Secondary)) {
            if (!item->secondaryTarget.empty()) {
                actions.push_back(
                    PadAction::named(PadAction::Type::Semantic, item->secondaryTarget, "click"));
            } else {
                const auto point = item->centre();
                actions.push_back(PadAction::at(PadAction::Type::RightClick, point.x, point.y));
            }
        }
    }
    if (select && !chorded_ && (input.held(PadButton::L) || input.held(PadButton::R) ||
                                input.held(PadButton::Confirm))) {
        chorded_ = true;
    }
    help_ = select && !chorded_ && selectHeld_ >= helpDelay;
    // Any button counts as pad use for prompts.
    for (std::size_t b = 0; b < padButtonCount; ++b) {
        if (input.buttons[b] && !previous_.buttons[b]) {
            device_ = Device::Pad;
        }
    }
    previous_ = input;
    const int finalFocus = focusVisible_ ? find(screen, focus_) : -1;
    hasFocusItem_ = finalFocus >= 0;
    focusDim_ = finalFocus >= 0 && screen.items[std::size_t(finalFocus)].has(NavItem::DimFocus);
    if (finalFocus >= 0) {
        focusRect_ = screen.items[std::size_t(finalFocus)].rect;
    }
    buildPrompts(screen);
    return actions;
}

void Controller::buildPrompts(const NavScreen& screen) {
    prompts_.clear();
    if (device_ != Device::Pad || screen.pointerOnly) {
        return;
    }
    const int index = focusVisible_ ? find(screen, focus_) : -1;
    const NavItem* item = index >= 0 ? &screen.items[std::size_t(index)] : nullptr;
    if (carrying_) {
        prompts_.push_back({PadButton::Confirm, "Drop"});
        prompts_.push_back({PadButton::Cancel, "Put back"});
        return;
    }
    if (screen.passive) {
        prompts_.push_back({PadButton::Confirm, screen.backLabel});
        return;
    }
    if (item && !item->has(NavItem::NoConfirm)) {
        prompts_.push_back(
            {PadButton::Confirm, *item->label ? std::string(item->label) : screen.confirmLabel});
    } else if (!item && !screen.flight) {
        prompts_.push_back({PadButton::Confirm, "Click"});
    }
    if (item && (*item->left || *item->right)) {
        prompts_.push_back({PadButton::Left, "Adjust", PadButton::Right});
    }
    if (item && item->has(NavItem::Secondary) && !screen.flight) {
        prompts_.push_back({PadButton::West,
                            *item->secondaryLabel ? item->secondaryLabel : "Undo"});
    }
    if (!screen.northTarget.empty() && !screen.flight) {
        prompts_.push_back(
            {PadButton::North, screen.northLabel.empty() ? "Action" : screen.northLabel});
    }
    if (screen.flight) {
        if (item && *item->secondaryLabel) {
            prompts_.push_back({PadButton::Cancel, item->secondaryLabel});
        }
        prompts_.push_back({PadButton::Select, "Help"});
        return;
    }
    if (!screen.tabNext.empty() || !screen.tabPrevious.empty() ||
        screen.cycleFocusIds.size() > 1) {
        prompts_.push_back(
            {PadButton::L, screen.tabLabel.empty() ? "Tab" : screen.tabLabel, PadButton::R});
    }
    if (screen.back.kind != NavBack::Kind::None) {
        prompts_.push_back({PadButton::Cancel, screen.backLabel});
    }
}

float Controller::glyphWidth(Renderer& renderer, PadButton button) const {
    switch (button) {
    case PadButton::L:
    case PadButton::R:
        return style_ == PadStyle::Xbox ? 26 : 20;
    case PadButton::Start:
    case PadButton::Select:
        if (style_ == PadStyle::PlayStation) {
            auto& font = renderer.font("fonts/JustinFont12Bold.font");
            return std::round(
                renderer.measure(font, button == PadButton::Start ? "START" : "SELECT", .8f) + 8);
        }
        return 20;
    case PadButton::Shift:
        return 26;
    default:
        return 18;
    }
}

void Controller::drawGlyph(Renderer& renderer, PadButton button, float x, float y) const {
    auto& font = renderer.font("fonts/JustinFont12Bold.font");
    const float w = glyphWidth(renderer, button);
    const float cx = x + w / 2;
    const float cy = y;
    const auto label = [&](const char* value) {
        renderer.text(font, value, cx, cy - float(font.height) / 2 - 1, 1, teal, true);
    };
    if (button == PadButton::Left || button == PadButton::Right || button == PadButton::Up ||
        button == PadButton::Down) {
        // A D-pad arrow.
        disc(renderer, cx, cy, 9, ivory);
        const float s = button == PadButton::Left || button == PadButton::Up ? -1.f : 1.f;
        if (button == PadButton::Left || button == PadButton::Right) {
            renderer.polygon({{cx + 5 * s, cy}, {cx - 3 * s, cy - 5}, {cx - 3 * s, cy + 5}}, teal);
        } else {
            renderer.polygon({{cx, cy + 5 * s}, {cx + 5, cy - 3 * s}, {cx - 5, cy - 3 * s}}, teal);
        }
        return;
    }
    if (button == PadButton::L || button == PadButton::R || button == PadButton::Start ||
        button == PadButton::Select || button == PadButton::Shift) {
        renderer.fill({x, cy - 8, w, 16}, ivory);
        renderer.fill({x + 1, cy - 9, w - 2, 1}, ivory);
        renderer.fill({x + 1, cy + 8, w - 2, 1}, ivory);
        const char* name = buttonName(style_, button);
        if (style_ == PadStyle::PlayStation &&
            (button == PadButton::Start || button == PadButton::Select)) {
            name = button == PadButton::Start ? "START" : "SELECT";
            renderer.text(font, name, cx, cy - float(font.height) / 2 * .8f, .8f, teal, true);
            return;
        }
        label(name);
        return;
    }
    disc(renderer, cx, cy, 9, ivory);
    if (style_ != PadStyle::PlayStation) {
        label(buttonName(style_, button));
        return;
    }
    switch (button) {
    case PadButton::Confirm:
        bar(renderer, {cx - 4.5f, cy - 4.5f}, {cx + 4.5f, cy + 4.5f}, 2.4f, teal);
        bar(renderer, {cx - 4.5f, cy + 4.5f}, {cx + 4.5f, cy - 4.5f}, 2.4f, teal);
        break;
    case PadButton::Cancel:
        disc(renderer, cx, cy, 5.5f, teal);
        disc(renderer, cx, cy, 3.3f, ivory);
        break;
    case PadButton::North:
        renderer.polygon({{cx, cy - 6}, {cx + 6, cy + 4.5f}, {cx - 6, cy + 4.5f}}, teal);
        renderer.polygon({{cx, cy - 2.2f}, {cx + 2.9f, cy + 2.6f}, {cx - 2.9f, cy + 2.6f}},
                         ivory);
        break;
    case PadButton::West:
        renderer.fill({cx - 5, cy - 5, 10, 10}, teal);
        renderer.fill({cx - 3, cy - 3, 6, 6}, ivory);
        break;
    default:
        break;
    }
}

void Controller::draw(Renderer& renderer) const {
    if (device_ != Device::Pad) {
        return;
    }
    renderer.setClip(std::nullopt);
    renderer.setTint(1);
    renderer.setTransform();
    if (focusVisible_ && hasFocusItem_ && !pointerOnly_ && !help_) {
        const float pulse = .5f + .5f * float(std::sin(time_ * 5));
        // Brackets just outside the box: an ivory stroke inside a dark
        // edge reads on the pale buttons and the dark hull alike.
        const float pad = focusDim_ ? 4.f : (5 + pulse);
        const Rect r{focusRect_.x - pad,
                     focusRect_.y - pad,
                     focusRect_.w + pad * 2,
                     focusRect_.h + pad * 2};
        const float arm = std::clamp(std::min(r.w, r.h) / 3, 7.f, 16.f);
        if (focusDim_) {
            frame(renderer, r, 1, {160, 178, 174, 90});
            corners(renderer, {r.x - 1, r.y - 1, r.w + 2, r.h + 2}, arm + 2, 4, {12, 26, 28, 150});
            corners(renderer, r, arm, 2, {170, 188, 184, 185});
        } else {
            frame(renderer, r, 1, {235, 245, 229, Uint8(60 + 60 * pulse)});
            corners(renderer, {r.x - 2, r.y - 2, r.w + 4, r.h + 4}, arm + 4, 7, shadow);
            corners(renderer, r, arm, 3, carrying_ ? yellow : ivory);
        }
    }
    auto& font = renderer.font("fonts/JustinFont12Bold.font");
    if (!prompts_.empty() && !help_ && promptPlace_ != NavScreen::Prompts::Hidden) {
        // Measure only when the prompts change.
        if (measured_ != prompts_) {
            measured_ = prompts_;
            textWidths_.clear();
            promptWidth_ = 8;
            for (const auto& p : prompts_) {
                const float t = renderer.measure(font, p.text);
                textWidths_.push_back(t);
                promptWidth_ += glyphWidth(renderer, p.button) +
                                (p.pair != PadButton::Count ? glyphWidth(renderer, p.pair) + 2 : 0) +
                                5 + t + 14;
            }
            promptWidth_ -= 6;
        }
        const float width = promptWidth_;
        const auto& textWidths = textWidths_;
        const float height = 22;
        float x = 1276 - width;
        float y = 720 - height - 2;
        switch (promptPlace_) {
        case NavScreen::Prompts::BottomCenter:
            x = std::round(640 - width / 2);
            break;
        case NavScreen::Prompts::BottomLeft:
            x = 4;
            break;
        case NavScreen::Prompts::TopRight:
            y = 2;
            break;
        case NavScreen::Prompts::TopLeft:
            x = 4;
            y = 2;
            break;
        default:
            break;
        }
        renderer.fill({x, y, width, height}, {12, 26, 28, 215});
        frame(renderer, {x, y, width, height}, 1, {235, 245, 229, 90});
        float cursor = x + 8;
        const float mid = y + height / 2;
        for (std::size_t i = 0; i < prompts_.size(); ++i) {
            const auto& p = prompts_[i];
            drawGlyph(renderer, p.button, cursor, mid);
            cursor += glyphWidth(renderer, p.button);
            if (p.pair != PadButton::Count) {
                cursor += 2;
                drawGlyph(renderer, p.pair, cursor, mid);
                cursor += glyphWidth(renderer, p.pair);
            }
            cursor += 5;
            renderer.text(font, p.text, cursor, mid - float(font.height) / 2 - 1, 1, ivory);
            cursor += textWidths[i] + 14;
        }
    }
    if (!help_) {
        return;
    }
    const auto name = [&](PadButton b) {
        return std::string(buttonName(style_, b));
    };
    using Row = std::pair<std::string, std::string>;
    std::vector<Row> rows;
    const std::string select = name(PadButton::Select);
    if (flight_) {
        rows = {{"Left stick", "Move between rooms, crew and controls"},
                {"Right stick", "Free cursor for fine aim (beams, doors)"},
                {name(PadButton::Confirm), "Select/cycle crew, move, target, power"},
                {name(PadButton::Cancel), "Move crew here / power down / disarm"},
                {"D-pad up, right, down, left", "Weapons 1, 2, 3, 4"},
                {name(PadButton::North), "Pause"},
                {name(PadButton::West), "Star map"},
                {name(PadButton::L) + " (tap / hold)  " + name(PadButton::R),
                 "Cycle or all crew / ship upgrades"},
                {name(PadButton::Start), "Menu"},
                {select + " + " + name(PadButton::L) + " / " + name(PadButton::R),
                 "Autofire / cloak"},
                {select + " + D-pad", "Drones 1-3 / return to stations"},
                {select + " + " + name(PadButton::West) + " / " + name(PadButton::North),
                 "Battery / save stations"},
                {select + " + " + name(PadButton::Confirm) + " / " + name(PadButton::Cancel),
                 "Shift-select / deselect crew"},
                {select + " + " + name(PadButton::Start), "Performance overlay"}};
    } else {
        rows = {{"D-pad / left stick", "Move between items"},
                {"Left / right", "Adjust sliders, change column"},
                {"Right stick", "Free cursor"},
                {name(PadButton::Confirm), "Select (pick up and drop equipment)"},
                {name(PadButton::Cancel), "Back / cancel"},
                {name(PadButton::West), "Undo an upgrade level"},
                {name(PadButton::L) + " / " + name(PadButton::R), "Previous / next tab"},
                {select + " + " + name(PadButton::Start), "Performance overlay"}};
    }
#if defined(__vita__) || defined(__SWITCH__)
    rows.push_back({"Touch screen", "Tap to click, drag to move"});
#endif
    rows.push_back({select + " (hold)", "This card"});
    const float height = 92 + 28 * float(rows.size());
    const float top = std::round(360 - height / 2);
    renderer.windowFrame({270, top, 740, height});
    renderer.text(font, "CONTROLS", 640, top + 22, 2, ivory, true);
    float y = top + 72;
    for (const auto& [left, right] : rows) {
        renderer.text(font, left, 305, y, 1, yellow);
        renderer.text(font, right, 625, y, 1, ivory);
        y += 28;
    }
}
} // namespace ftl
