#include "controller.hpp"
#include "render.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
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
constexpr float beamOriginSpeed = 270;

bool segmentHitsRect(SDL_FPoint a, SDL_FPoint b, const Rect& r) {
    float t0 = 0.f;
    float t1 = 1.f;
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const auto clip = [&](float p, float q) {
        if (std::abs(p) < 1e-6f) {
            return q >= 0.f;
        }
        const float t = q / p;
        if (p < 0.f) {
            if (t > t1) {
                return false;
            }
            if (t > t0) {
                t0 = t;
            }
        } else {
            if (t < t0) {
                return false;
            }
            if (t < t1) {
                t1 = t;
            }
        }
        return true;
    };
    const float x0 = r.x + 1.f;
    const float y0 = r.y + 1.f;
    const float x1 = r.x + r.w - 1.f;
    const float y1 = r.y + r.h - 1.f;
    return clip(-dx, a.x - x0) && clip(dx, x1 - a.x) && clip(-dy, a.y - y0) && clip(dy, y1 - a.y);
}

int parseRoomId(const std::string& id) {
    if (id.starts_with("room:")) {
        return std::stoi(id.substr(5));
    }
    return -1;
}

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
    if (screen.flight && !classicMode_) {
        const auto z = screen.items[std::size_t(find(screen, wanted))].zone;
        activeZone_ = (z == NavZone::EnemyShip || z == NavZone::PowerRail) ? z : NavZone::PlayerShip;
        if (activeZone_ == NavZone::PlayerShip) {
            lastPlayerFocus_ = wanted;
        }
        wasArmed_ = screen.armed;
    }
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
    const bool useFilter = carrying_ || (screen.flight && !classicMode_);
    if (screen.flight && !classicMode_ && activeZone_ == NavZone::PowerRail) {
        if (dy < 0) {
            // Pushing up off the 1D Power Rail returns directly to the ship.
            const NavZone dest =
                (screen.armed && screen.enemyPresent && !screen.selfOnlyAim) ? NavZone::EnemyShip
                                                                             : NavZone::PlayerShip;
            activeZone_ = dest;
            const std::string& mem =
                dest == NavZone::EnemyShip ? lastEnemyFocus_ : lastPlayerFocus_;
            int destIdx = find(screen, mem);
            if (destIdx < 0) {
                for (std::size_t i = 0; i < screen.items.size(); ++i) {
                    if (screen.items[i].zone == dest) {
                        destIdx = int(i);
                        break;
                    }
                }
            }
            if (destIdx >= 0) {
                focus_ = screen.items[std::size_t(destIdx)].id;
                focusRect_ = screen.items[std::size_t(destIdx)].rect;
                moveTo(screen.items[std::size_t(destIdx)].centre(), actions);
            }
            return;
        }
        if (dx != 0 && !screen.powerRailIds.empty()) {
            int pos = -1;
            for (std::size_t i = 0; i < screen.powerRailIds.size(); ++i) {
                if (screen.powerRailIds[i] == focus_) {
                    pos = int(i);
                    break;
                }
            }
            const int n = int(screen.powerRailIds.size());
            const int nextPos =
                pos < 0 ? 0 : std::clamp(pos + (dx > 0 ? 1 : -1), 0, n - 1);
            const int nextIdx = find(screen, screen.powerRailIds[std::size_t(nextPos)]);
            if (nextIdx >= 0) {
                focus_ = screen.items[std::size_t(nextIdx)].id;
                focusRect_ = screen.items[std::size_t(nextIdx)].rect;
                lastRailFocus_ = focus_;
                moveTo(screen.items[std::size_t(nextIdx)].centre(), actions);
            }
        }
        return;
    }
    if (carrying_) {
        allowed.resize(screen.items.size());
        for (std::size_t i = 0; i < screen.items.size(); ++i) {
            allowed[i] = screen.items[i].has(NavItem::DropTarget) ||
                         screen.items[i].id == carrySource_;
        }
    } else if (screen.flight && !classicMode_) {
        allowed.resize(screen.items.size());
        for (std::size_t i = 0; i < screen.items.size(); ++i) {
            allowed[i] = screen.items[i].zone == activeZone_;
        }
    }
    const int next = neighbour(screen.items, current, dx, dy, useFilter ? &allowed : nullptr);
    if (next >= 0) {
        focus_ = screen.items[std::size_t(next)].id;
        focusRect_ = screen.items[std::size_t(next)].rect;
        if (screen.flight && !classicMode_) {
            if (activeZone_ == NavZone::PlayerShip) {
                lastPlayerFocus_ = focus_;
            } else if (activeZone_ == NavZone::EnemyShip) {
                lastEnemyFocus_ = focus_;
            }
        }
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
        lChorded_ = false;
        lStripVisible_ = false;
        rHeld_ = -1;
        rChorded_ = false;
        radialOpen_ = false;
        radialFired_ = false;
        radialIndex_ = -1;
        beamMode_ = false;
        beamRoomsHit_ = 0;
        doorMode_ = false;
        squareHeld_ = -1;
        squareHoldFired_ = false;
        shipDoors_.clear();
        doorFocusId_ = -1;
        doorModeRoom_ = -1;
        hasVisualFocus_ = false;
        radialAnim_ = 0.f;
        zoneFlash_ = 0.f;
        focusInspector_.clear();
        salvoBanner_.clear();
        previous_ = {};
        help_ = false;
        helpLocked_ = false;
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
    enemyPresent_ = screen.enemyPresent;
    allCrewSelected_ = screen.allCrewSelected;

    // Select is the chord modifier; tap toggles help, hold peeks help.
    const bool select = input.held(PadButton::Select);
    const bool shift = select || input.held(PadButton::Shift);
    bool helpDismissed = false;
    if (helpLocked_ && (pressed(PadButton::Cancel) || pressed(PadButton::Select))) {
        helpLocked_ = false;
        helpDismissed = true;
        if (pressed(PadButton::Select)) {
            chorded_ = true;
        }
    }
    if (select) {
        selectHeld_ = selectHeld_ < 0 ? 0 : selectHeld_ + seconds;
    } else {
        if (previous_.held(PadButton::Select) && !chorded_ && !helpDismissed &&
            selectHeld_ >= 0 && selectHeld_ < helpDelay) {
            helpLocked_ = true;
        }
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

    const auto jumpFocus = [&](const std::string& id) {
        const int idx = find(screen, id);
        if (idx >= 0) {
            device_ = Device::Pad;
            focus_ = id;
            focusRect_ = screen.items[std::size_t(idx)].rect;
            focusVisible_ = true;
            cursorActive_ = false;
            hasFocusItem_ = true;
            if (screen.flight && !classicMode_) {
                const auto z = screen.items[std::size_t(idx)].zone;
                if (z == NavZone::PlayerShip || z == NavZone::EnemyShip || z == NavZone::PowerRail) {
                    activeZone_ = z;
                    if (z == NavZone::PlayerShip) {
                        lastPlayerFocus_ = id;
                    } else if (z == NavZone::EnemyShip) {
                        lastEnemyFocus_ = id;
                    } else if (z == NavZone::PowerRail) {
                        lastRailFocus_ = id;
                    }
                }
            }
            moveTo(screen.items[std::size_t(idx)].centre(), actions);
        }
    };
    const auto jumpToZone = [&](NavZone zone) {
        activeZone_ = zone;
        const std::string& mem = zone == NavZone::EnemyShip ? lastEnemyFocus_
                                 : zone == NavZone::PowerRail ? lastRailFocus_
                                                              : lastPlayerFocus_;
        if (!mem.empty() && find(screen, mem) >= 0) {
            jumpFocus(mem);
            return;
        }
        if (zone == NavZone::PowerRail && !screen.powerRailIds.empty()) {
            jumpFocus(screen.powerRailIds.front());
            return;
        }
        for (const auto& entry : screen.items) {
            if (entry.zone == zone) {
                jumpFocus(entry.id);
                return;
            }
        }
    };
    const auto pickInitialDoor = [&](int roomId) -> int {
        int fallback = -1;
        for (const auto& d : screen.doors) {
            if (d.roomA == roomId || d.roomB == roomId) {
                if (!d.locked) {
                    return d.id;
                }
                if (fallback < 0) {
                    fallback = d.id;
                }
            }
        }
        if (fallback >= 0) {
            return fallback;
        }
        return screen.doors.empty() ? -1 : screen.doors.front().id;
    };
    const auto enterDoorMode = [&](int roomId, bool holdMode) {
        if (!screen.hasDoorControl || screen.doors.empty()) {
            return;
        }
        int resolvedRoom = roomId;
        if (resolvedRoom < 0) {
            for (const auto& d : screen.doors) {
                if (d.roomA >= 0) {
                    resolvedRoom = d.roomA;
                    break;
                }
                if (d.roomB >= 0) {
                    resolvedRoom = d.roomB;
                    break;
                }
            }
        }
        if (resolvedRoom < 0) {
            return;
        }
        doorMode_ = true;
        doorHoldMode_ = holdMode;
        doorModeRoom_ = resolvedRoom;
        shipDoors_ = screen.doors;
        doorFocusId_ = pickInitialDoor(resolvedRoom);
        doorAimedId_ = -1;
        doorLastToggledId_ = -1;
        doorFlashId_ = -1;
        doorFlashTimer_ = 0.f;
        doorStickX_ = 0.f;
        doorStickY_ = 0.f;
        const int rIdx = find(screen, "room:" + std::to_string(resolvedRoom));
        if (rIdx >= 0) {
            doorRoomRect_ = screen.items[std::size_t(rIdx)].rect;
        } else {
            doorRoomRect_ = focusRect_;
        }
        // Only lock directions if the stick/D-pad is already deflected at entry
        // (e.g. entering from Hold-R Radial); neutral stick can flick immediately.
        const bool dpadHeld = input.held(PadButton::Left) || input.held(PadButton::Right) ||
                              input.held(PadButton::Up) || input.held(PadButton::Down);
        directionLocked_ = std::hypot(input.leftX, input.leftY) >= 0.30f || dpadHeld;
    };
    const auto fireRadial = [&](int idx) {
        if (idx < 0 || idx >= int(screen.radial.size())) {
            return;
        }
        const auto& entry = screen.radial[std::size_t(idx)];
        if (!entry.enabled) {
            return;
        }
        if (entry.semantic == "pad_door_mode") {
            if (screen.hasDoorControl) {
                if (activeZone_ != NavZone::PlayerShip) {
                    jumpToZone(NavZone::PlayerShip);
                }
                int rid = parseRoomId(focus_);
                if (rid < 0) {
                    rid = parseRoomId(lastPlayerFocus_);
                }
                enterDoorMode(rid, false);
            }
            return;
        }
        if (entry.semantic == "pad_vent_room") {
            int rid = parseRoomId(focus_);
            if (rid < 0) {
                rid = parseRoomId(lastPlayerFocus_);
            }
            if (rid >= 0) {
                actions.push_back(PadAction::named(
                    PadAction::Type::Semantic, "pad_vent_room:" + std::to_string(rid), "click"));
            }
            return;
        }
        if (!entry.hotkey.empty()) {
            actions.push_back(PadAction::named(PadAction::Type::Hotkey, entry.hotkey));
        } else if (!entry.semantic.empty()) {
            actions.push_back(PadAction::named(PadAction::Type::Semantic, entry.semantic, "click"));
        }
    };

    // Console-native flight zone maintenance, auto-target snap, dual-stick beam & door mode.
    const bool nativeFlight = screen.flight && !classicMode_;
    if (nativeFlight) {
        if (activeZone_ == NavZone::Any || activeZone_ == NavZone::Hud) {
            activeZone_ = NavZone::PlayerShip;
        }
        if (activeZone_ == NavZone::EnemyShip && !screen.enemyPresent) {
            jumpToZone(NavZone::PlayerShip);
        }
        if (screen.armed && !wasArmed_) {
            doorMode_ = false;
            if (screen.enemyPresent && !screen.selfOnlyAim) {
                jumpToZone(NavZone::EnemyShip);
            } else if (screen.selfOnlyAim) {
                jumpToZone(NavZone::PlayerShip);
            }
        }
        wasArmed_ = screen.armed;

        // Dual-stick beam aiming state.
        beamInfo_ = screen.beam;
        beamEnemyRooms_.clear();
        if (screen.beam.active) {
            for (const auto& entry : screen.items) {
                if (entry.zone == NavZone::EnemyShip) {
                    beamEnemyRooms_.push_back(entry.rect);
                }
            }
            if (!beamMode_) {
                beamMode_ = true;
                doorMode_ = false;
                activeZone_ = NavZone::EnemyShip;
                const int fi = find(screen, focus_);
                if (fi >= 0 && screen.items[std::size_t(fi)].zone == NavZone::EnemyShip) {
                    beamOrigin_ = screen.items[std::size_t(fi)].centre();
                } else {
                    beamOrigin_ = {screen.beam.hullBounds.x + screen.beam.hullBounds.w * 0.35f,
                                   screen.beam.hullBounds.y + screen.beam.hullBounds.h * 0.4f};
                }
                constexpr float pi = 3.14159265358979323846f;
                int bestHits = -1;
                float bestAng = 0.55f;
                for (int k = 0; k < 16; ++k) {
                    const float ang = (2.f * pi * float(k)) / 16.f;
                    const SDL_FPoint end{beamOrigin_.x + std::cos(ang) * screen.beam.length,
                                         beamOrigin_.y + std::sin(ang) * screen.beam.length};
                    int hits = 0;
                    for (const auto& r : beamEnemyRooms_) {
                        if (segmentHitsRect(beamOrigin_, end, r)) {
                            ++hits;
                        }
                    }
                    if (hits > bestHits) {
                        bestHits = hits;
                        bestAng = ang;
                    }
                }
                beamAngle_ = bestAng;
            }
        } else {
            beamMode_ = false;
            beamRoomsHit_ = 0;
        }
        if (doorMode_) {
            if (!screen.hasDoorControl || screen.doors.empty()) {
                doorMode_ = false;
                doorHoldMode_ = false;
                shipDoors_.clear();
                doorFocusId_ = -1;
                doorAimedId_ = -1;
                doorLastToggledId_ = -1;
            } else {
                shipDoors_ = screen.doors;
                const int rIdx = find(screen, "room:" + std::to_string(doorModeRoom_));
                if (rIdx >= 0) {
                    doorRoomRect_ = screen.items[std::size_t(rIdx)].rect;
                }
                const auto foundDoor = std::ranges::find_if(shipDoors_, [&](const ShipDoorInfo& d) {
                    return d.id == doorFocusId_ &&
                           (d.roomA == doorModeRoom_ || d.roomB == doorModeRoom_);
                });
                if (foundDoor == shipDoors_.end()) {
                    doorFocusId_ = pickInitialDoor(doorModeRoom_);
                }
            }
        } else {
            doorHoldMode_ = false;
            shipDoors_.clear();
            doorFocusId_ = -1;
            doorAimedId_ = -1;
            doorLastToggledId_ = -1;
        }
    } else {
        wasArmed_ = false;
        lStripVisible_ = false;
        radialOpen_ = false;
        radialIndex_ = -1;
        radialFired_ = false;
        beamMode_ = false;
        beamRoomsHit_ = 0;
        doorMode_ = false;
        doorHoldMode_ = false;
        squareHeld_ = -1;
        squareHoldFired_ = false;
        shipDoors_.clear();
        doorFocusId_ = -1;
        doorAimedId_ = -1;
        doorLastToggledId_ = -1;
    }

    // Track L/R hold states for console-native flight chords & radial wheel.
    bool lModifier = false;
    bool rModifier = false;
    const bool prevRadialOpen = radialOpen_;
    const int prevRadialIndex = radialIndex_;
    if (nativeFlight) {
        if (chord(PadButton::L)) {
            lHeld_ = -1;
            lChorded_ = true;
            actions.push_back(PadAction::named(PadAction::Type::Hotkey, "autofire"));
        } else if (pressed(PadButton::L) && !select) {
            lHeld_ = 0;
            lChorded_ = false;
        } else if (input.held(PadButton::L) && !select && lHeld_ >= 0) {
            lHeld_ += seconds;
        }
        lModifier = input.held(PadButton::L) && !select && lHeld_ >= 0;
        lStripVisible_ = lModifier && lHeld_ >= 0.14;

        if (chord(PadButton::R)) {
            rHeld_ = -1;
            rChorded_ = true;
            actions.push_back(PadAction::named(PadAction::Type::Hotkey, "activate_cloak"));
        } else if (pressed(PadButton::R) && !select) {
            rHeld_ = 0;
            rChorded_ = false;
            radialIndex_ = -1;
            radialFired_ = false;
        } else if (input.held(PadButton::R) && !select && rHeld_ >= 0) {
            rHeld_ += seconds;
        }
        rModifier = input.held(PadButton::R) && !select && rHeld_ >= 0;
        const float lsMag = std::hypot(input.leftX, input.leftY);
        radialItems_ = screen.radial;
        radialOpen_ = rModifier && !screen.radial.empty() && (rHeld_ >= 0.14 || lsMag > 0.35f);
        if (radialOpen_) {
            if (lsMag > 0.35f) {
                constexpr float pi = 3.14159265358979323846f;
                float ang = std::atan2(input.leftY, input.leftX) + pi * 0.5f;
                if (ang < 0) {
                    ang += 2.f * pi;
                }
                const int n = int(screen.radial.size());
                radialIndex_ = int(std::floor((ang / (2.f * pi)) * float(n) + 0.5f)) % n;
                rChorded_ = true;
            } else if (lsMag < 0.25f) {
                radialIndex_ = -1;
            }
        } else if (!rModifier) {
            radialIndex_ = -1;
        }
    } else {
        rHeld_ = -1;
        rChorded_ = false;
        radialOpen_ = false;
        radialFired_ = false;
        radialIndex_ = -1;
    }

    // Dual-stick beam aiming: Left Stick glides origin inside enemy hull,
    // Right Stick smoothly aims 360° beam angle.
    if (nativeFlight && beamMode_ && !radialOpen_ && !lModifier && !helpLocked_) {
        const float dt = float(std::min(seconds, 1.0 / 30));
        const float lx = curve(input.leftX);
        const float ly = curve(input.leftY);
        if (lx != 0 || ly != 0) {
            device_ = Device::Pad;
            focusVisible_ = true;
            beamOrigin_.x = std::clamp(beamOrigin_.x + lx * beamOriginSpeed * dt,
                                       beamInfo_.hullBounds.x,
                                       beamInfo_.hullBounds.x + beamInfo_.hullBounds.w);
            beamOrigin_.y = std::clamp(beamOrigin_.y + ly * beamOriginSpeed * dt,
                                       beamInfo_.hullBounds.y,
                                       beamInfo_.hullBounds.y + beamInfo_.hullBounds.h);
        }
        const float rMag = std::hypot(input.rightX, input.rightY);
        if (rMag > 0.25f) {
            device_ = Device::Pad;
            focusVisible_ = true;
            beamAngle_ = std::atan2(input.rightY, input.rightX);
        }
        const SDL_FPoint end{beamOrigin_.x + std::cos(beamAngle_) * beamInfo_.length,
                             beamOrigin_.y + std::sin(beamAngle_) * beamInfo_.length};
        int hits = 0;
        for (const auto& r : beamEnemyRooms_) {
            if (segmentHitsRect(beamOrigin_, end, r)) {
                ++hits;
            }
        }
        beamRoomsHit_ = hits;
    } else {
        // Free cursor on the right stick.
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

    // Room-Center Radial Stick Door Control: deflect Left Stick (or D-pad) from
    // the focused room's center toward any bordering wall to instantly toggle that door.
    if (nativeFlight && doorMode_ && !radialOpen_ && !lModifier && !helpLocked_) {
        float lx = input.leftX;
        float ly = input.leftY;
        float mag = std::hypot(lx, ly);
        if (mag < 0.28f && !select) {
            const int ddx = input.held(PadButton::Right) - input.held(PadButton::Left);
            const int ddy = input.held(PadButton::Down) - input.held(PadButton::Up);
            if (ddx != 0 || ddy != 0) {
                lx = float(ddx);
                ly = float(ddy);
                mag = std::hypot(lx, ly);
                if (mag > 0.f) {
                    lx /= mag;
                    ly /= mag;
                    mag = 1.f;
                }
            }
        }
        doorStickX_ = lx;
        doorStickY_ = ly;
        if (mag < 0.28f) {
            directionLocked_ = false;
            doorAimedId_ = -1;
            doorLastToggledId_ = -1;
        } else if (!directionLocked_ && mag >= 0.45f) {
            constexpr float pi = 3.14159265358979323846f;
            const SDL_FPoint rc{doorRoomRect_.x + doorRoomRect_.w * 0.5f,
                                doorRoomRect_.y + doorRoomRect_.h * 0.5f};
            const float stickAng = std::atan2(ly, lx);
            const ShipDoorInfo* best = nullptr;
            float bestDiff = 1.28f; // ~73 deg generous cone from room center
            for (const auto& sd : shipDoors_) {
                if (sd.roomA != doorModeRoom_ && sd.roomB != doorModeRoom_) {
                    continue;
                }
                const float doorAng = std::atan2(sd.centre.y - rc.y, sd.centre.x - rc.x);
                float diff = doorAng - stickAng;
                while (diff > pi) {
                    diff -= 2.f * pi;
                }
                while (diff < -pi) {
                    diff += 2.f * pi;
                }
                const float adiff = std::abs(diff);
                if (adiff < bestDiff) {
                    bestDiff = adiff;
                    best = &sd;
                }
            }
            if (best) {
                device_ = Device::Pad;
                doorAimedId_ = best->id;
                doorFocusId_ = best->id;
                if (best->id != doorLastToggledId_) {
                    doorLastToggledId_ = best->id;
                    if (!best->locked) {
                        actions.push_back(PadAction::named(
                            PadAction::Type::Semantic,
                            "pad_toggle_door:" + std::to_string(best->id),
                            "click"));
                        doorFlashId_ = best->id;
                        doorFlashTimer_ = 0.28f;
                    }
                }
            }
        }
    }

    // Directions: the D-pad (outside the flight HUD) and the left stick
    // (suppressed while Radial, Dual-Stick Beam Mode, or Room Door Radial owns the left stick).
    int dx = 0;
    int dy = 0;
    if (!radialOpen_ && !beamMode_ && !(nativeFlight && doorMode_)) {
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
    }
    if (!(nativeFlight && doorMode_)) {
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

    // Cross.
    if (nativeFlight && lModifier && pressed(PadButton::Confirm)) {
        device_ = Device::Pad;
        lChorded_ = true;
        actions.push_back(PadAction::named(PadAction::Type::Hotkey, "loadPositions"));
    } else if (nativeFlight && radialOpen_ && pressed(PadButton::Confirm)) {
        device_ = Device::Pad;
        if (radialIndex_ >= 0 && !radialFired_) {
            fireRadial(radialIndex_);
            radialFired_ = true;
            rChorded_ = true;
        }
    } else if (nativeFlight && beamMode_ && pressed(PadButton::Confirm) && !helpLocked_) {
        device_ = Device::Pad;
        const float lx1 = beamOrigin_.x - beamInfo_.enemyOrigin.x;
        const float ly1 = beamOrigin_.y - beamInfo_.enemyOrigin.y;
        const float lx2 = lx1 + std::cos(beamAngle_) * beamInfo_.length;
        const float ly2 = ly1 + std::sin(beamAngle_) * beamInfo_.length;
        const std::string spec = "pad_fire_beam:" + std::to_string(lx1) + "," +
                                 std::to_string(ly1) + "," + std::to_string(lx2) + "," +
                                 std::to_string(ly2);
        actions.push_back(PadAction::named(PadAction::Type::Semantic, spec, "click"));
    } else if (nativeFlight && doorMode_ && pressed(PadButton::Confirm) && !helpLocked_) {
        // Cross in Room Door Radial cleanly opens all bordering doors if any are closed,
        // or seals all bordering doors if all are already open.
        device_ = Device::Pad;
        bool anyClosed = false;
        for (const auto& sd : shipDoors_) {
            if ((sd.roomA == doorModeRoom_ || sd.roomB == doorModeRoom_) && !sd.locked &&
                !sd.open) {
                anyClosed = true;
                break;
            }
        }
        for (const auto& sd : shipDoors_) {
            if ((sd.roomA == doorModeRoom_ || sd.roomB == doorModeRoom_) && !sd.locked) {
                if ((anyClosed && !sd.open) || (!anyClosed && sd.open)) {
                    actions.push_back(PadAction::named(
                        PadAction::Type::Semantic,
                        "pad_toggle_door:" + std::to_string(sd.id),
                        "click"));
                }
            }
        }
        doorFlashId_ = -2;
        doorFlashTimer_ = 0.28f;
    } else if (nativeFlight && !screen.armed && activeZone_ == NavZone::EnemyShip &&
               screen.salvoReadyCount > 0 && item && item->has(NavItem::NoConfirm) &&
               pressed(PadButton::Confirm) && !helpLocked_ && !select) {
        // 1-tap coordinated salvo release when focused on an enemy room with staged weapons ready.
        device_ = Device::Pad;
        actions.push_back(PadAction::named(PadAction::Type::Semantic, "pad_salvo_fire", "click"));
    } else if (pressed(PadButton::Confirm) && !helpLocked_) {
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
            } else if (!pressItem_.empty() && (!item || item->id != pressItem_)) {
                // Focus moved to a different item while holding Cross: cancel
                // rather than confirming the newly focused item on release.
                carryPending_ = false;
                actions.push_back(PadAction::at(PadAction::Type::CancelPointer, 0, 0));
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

    // Circle: put back, abort a held press, exit Door Mode, right click in flight, else back.
    if (helpDismissed) {
        // Consumed dismissing the toggled controls card.
    } else if (nativeFlight && doorMode_ && pressed(PadButton::Cancel)) {
        device_ = Device::Pad;
        doorMode_ = false;
        doorHoldMode_ = false;
    } else if (nativeFlight && lModifier && pressed(PadButton::Cancel)) {
        device_ = Device::Pad;
        lChorded_ = true;
        actions.push_back(
            PadAction::named(PadAction::Type::Semantic, "pad_crew_toggle_all", "click"));
    } else if (screen.flight && chord(PadButton::Cancel)) {
        device_ = Device::Pad;
        actions.push_back(PadAction::named(PadAction::Type::Semantic, "pad_crew_clear", "click"));
    } else if (pressed(PadButton::Cancel) && !chord(PadButton::Cancel) && !radialOpen_) {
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
        } else if (nativeFlight && activeZone_ == NavZone::PowerRail && !screen.armed &&
                   (!item || !item->has(NavItem::RightClick))) {
            jumpToZone(NavZone::PlayerShip);
        } else if (screen.flight || (item && item->has(NavItem::RightClick)) ||
                   (screen.pointerOnly && screen.back.kind == NavBack::Kind::RightClick)) {
            const auto point = target(screen);
            actions.push_back(PadAction::at(PadAction::Type::RightClick, point.x, point.y));
            if (nativeFlight && screen.armed && activeZone_ == NavZone::EnemyShip) {
                jumpToZone(NavZone::PlayerShip);
            }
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
        // Weapons on the D-pad; R + D-pad (console native) or Select + D-pad:
        // drones 1-3 and autofire / return to stations.
        constexpr std::array<std::pair<PadButton, const char*>, 4> weapons{
            {{PadButton::Up, "weapon1"},
             {PadButton::Right, "weapon2"},
             {PadButton::Down, "weapon3"},
             {PadButton::Left, "weapon4"}}};
        constexpr std::array<std::pair<PadButton, const char*>, 4> selectChorded{
            {{PadButton::Up, "drone1"},
             {PadButton::Right, "drone2"},
             {PadButton::Down, "drone3"},
             {PadButton::Left, "loadPositions"}}};
        constexpr std::array<std::pair<PadButton, const char*>, 4> rChorded{
            {{PadButton::Up, "drone1"},
             {PadButton::Right, "drone2"},
             {PadButton::Down, "drone3"},
             {PadButton::Left, "autofire"}}};
        for (std::size_t i = 0; i < weapons.size(); ++i) {
            if (chord(weapons[i].first)) {
                hotkey(selectChorded[i].second);
            } else if (nativeFlight && rModifier && pressed(weapons[i].first)) {
                rChorded_ = true;
                hotkey(rChorded[i].second);
            } else if (nativeFlight && lModifier && pressed(weapons[i].first)) {
                lChorded_ = true;
                static constexpr std::array<const char*, 4> lDpadSem{
                    "pad_crew_medbay", "pad_evade_shift", "pad_crew_repair", "pad_salvo_toggle"};
                actions.push_back(
                    PadAction::named(PadAction::Type::Semantic, lDpadSem[i], "click"));
            } else if (pressed(weapons[i].first) && !select && !rModifier && !lModifier &&
                       !doorMode_) {
                hotkey(weapons[i].second);
            }
        }
        if (nativeFlight) {
            // Release L: tap cycles crew & focuses their room.
            if (released(PadButton::L) && lHeld_ >= 0) {
                if (!lChorded_) {
                    actions.push_back(
                        PadAction::named(PadAction::Type::Semantic, "pad_crew_cycle", "click"));
                    if (!screen.nextCrewFocus.empty()) {
                        jumpFocus(screen.nextCrewFocus);
                    }
                }
                lHeld_ = -1;
                lChorded_ = false;
                lStripVisible_ = false;
            }
            // Release R: activate radial selection if highlighted, else tap toggles 1D Power Rail.
            if (released(PadButton::R) && rHeld_ >= 0) {
                if (prevRadialOpen && prevRadialIndex >= 0 && !radialFired_) {
                    fireRadial(prevRadialIndex);
                } else if (!rChorded_ && rHeld_ < 0.25) {
                    if (activeZone_ != NavZone::PowerRail) {
                        jumpToZone(NavZone::PowerRail);
                    } else {
                        jumpToZone(screen.armed && screen.enemyPresent && !screen.selfOnlyAim
                                       ? NavZone::EnemyShip
                                       : NavZone::PlayerShip);
                    }
                }
                rHeld_ = -1;
                rChorded_ = false;
                radialOpen_ = false;
                radialFired_ = false;
                radialIndex_ = -1;
            }
            // Face buttons with L modifier vs normal flight (Square tap flips ship / opens map;
            // hold Square on a player room opens Room-Center Radial Stick Door Control).
            if (chord(PadButton::West)) {
                squareHeld_ = -1;
                squareHoldFired_ = false;
                hotkey("activate_battery");
            } else if (lModifier && pressed(PadButton::West)) {
                lChorded_ = true;
                squareHeld_ = -1;
                squareHoldFired_ = false;
                hotkey("jump");
            } else if (doorMode_ && !doorHoldMode_ && pressed(PadButton::West)) {
                // Tapping Square in latched Door Radial exits cleanly.
                doorMode_ = false;
                doorHoldMode_ = false;
                squareHeld_ = -1;
                squareHoldFired_ = true;
            } else if (doorMode_ && doorHoldMode_ && released(PadButton::West)) {
                // Releasing held Square immediately exits Room Door Radial (zero mode-trapping).
                doorMode_ = false;
                doorHoldMode_ = false;
                squareHeld_ = -1;
                squareHoldFired_ = false;
            } else if (pressed(PadButton::West) && !select && !radialOpen_) {
                squareHeld_ = 0;
                squareHoldFired_ = false;
            } else if (input.held(PadButton::West) && !select && !lModifier && !radialOpen_ &&
                       squareHeld_ >= 0 && !squareHoldFired_) {
                squareHeld_ += seconds;
                if (squareHeld_ >= 0.22) {
                    if (activeZone_ == NavZone::PowerRail) {
                        actions.push_back(PadAction::named(
                            PadAction::Type::Semantic, "pad_power_preset_save", "click"));
                        squareHoldFired_ = true;
                    } else if (screen.hasDoorControl && activeZone_ == NavZone::PlayerShip &&
                               parseRoomId(focus_) >= 0) {
                        enterDoorMode(parseRoomId(focus_), true);
                        squareHoldFired_ = true;
                    }
                }
            } else if (released(PadButton::West) && squareHeld_ >= 0) {
                if (!squareHoldFired_) {
                    if (activeZone_ == NavZone::PowerRail) {
                        actions.push_back(PadAction::named(
                            PadAction::Type::Semantic, "pad_power_preset_swap", "click"));
                    } else if (screen.enemyPresent) {
                        jumpToZone(activeZone_ == NavZone::EnemyShip ? NavZone::PlayerShip
                                                                     : NavZone::EnemyShip);
                        zoneFlash_ = 1.f;
                    } else {
                        hotkey("jump");
                    }
                }
                squareHeld_ = -1;
                squareHoldFired_ = false;
            }
            if (chord(PadButton::North)) {
                hotkey("savePositions");
            } else if (lModifier && pressed(PadButton::North)) {
                lChorded_ = true;
                hotkey("ship_info");
            } else if (doorMode_ && pressed(PadButton::North)) {
                if (doorModeRoom_ >= 0) {
                    actions.push_back(PadAction::named(
                        PadAction::Type::Semantic,
                        "pad_vent_room:" + std::to_string(doorModeRoom_),
                        "click"));
                }
            } else if (pressed(PadButton::North) && !select && !radialOpen_) {
                hotkey("pause");
            }
        } else {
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
        }
        if (pressed(PadButton::LeftStick)) {
            hotkey("autofire");
        }
        if (pressed(PadButton::RightStick) && !rightStickUsed && !perfCombo_) {
            hotkey("activate_cloak");
        }
        if (input.rearEvade && !previous_.rearEvade) {
            actions.push_back(
                PadAction::named(PadAction::Type::Semantic, "pad_evade_shift", "click"));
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
        if (pressed(PadButton::L) && !select && !carrying_ && !carryPending_) {
            if (!screen.cycleFocusIds.empty()) {
                cycleBy(-1);
            } else if (!screen.tabPrevious.empty()) {
                actions.push_back(
                    PadAction::named(PadAction::Type::Semantic, screen.tabPrevious, "click"));
            }
        }
        if (pressed(PadButton::R) && !select && !carrying_ && !carryPending_) {
            if (!screen.cycleFocusIds.empty()) {
                cycleBy(1);
            } else if (!screen.tabNext.empty()) {
                actions.push_back(
                    PadAction::named(PadAction::Type::Semantic, screen.tabNext, "click"));
            }
        }
        if (pressed(PadButton::North) && !select && !carrying_ && !carryPending_ &&
            !screen.northTarget.empty()) {
            actions.push_back(
                PadAction::named(PadAction::Type::Semantic, screen.northTarget, "click"));
        }
        if (pressed(PadButton::West) && !select && !carrying_ && !carryPending_ && item &&
            item->has(NavItem::Secondary)) {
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
    help_ = helpLocked_ || (select && !chorded_ && selectHeld_ >= helpDelay);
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
    neoUi_ = screen.neoUi;
    crewSelected_ = screen.crewSelected;
    hasMedbay_ = screen.hasMedbay;
    hasRepairTarget_ = screen.hasRepairTarget;
    salvoHold_ = screen.salvoHold;
    salvoReadyCount_ = screen.salvoReadyCount;
    salvoFireReady_ = screen.salvoFireReady;
    salvoBanner_ = screen.salvoBanner;
    focusInspector_ =
        finalFocus >= 0 ? screen.items[std::size_t(finalFocus)].inspector : std::string{};
    if (finalFocus >= 0) {
        focusRect_ = screen.items[std::size_t(finalFocus)].rect;
        const float dt = float(std::min(seconds, 1.0 / 30.0));
        if (!hasVisualFocus_) {
            visualFocusRect_ = focusRect_;
            hasVisualFocus_ = true;
        } else {
            const float alpha = 1.f - std::exp(-28.f * dt);
            auto lerpSnap = [&](float cur, float goal) {
                const float next = cur + (goal - cur) * alpha;
                return std::abs(goal - next) < 0.6f ? goal : next;
            };
            visualFocusRect_.x = lerpSnap(visualFocusRect_.x, focusRect_.x);
            visualFocusRect_.y = lerpSnap(visualFocusRect_.y, focusRect_.y);
            visualFocusRect_.w = lerpSnap(visualFocusRect_.w, focusRect_.w);
            visualFocusRect_.h = lerpSnap(visualFocusRect_.h, focusRect_.h);
        }
    } else {
        hasVisualFocus_ = false;
    }
    const float animDt = float(std::min(seconds, 1.0 / 30.0));
    if (radialOpen_) {
        radialAnim_ = std::min(1.f, radialAnim_ + animDt / 0.07f);
    } else {
        radialAnim_ = 0.f;
    }
    zoneFlash_ = std::max(0.f, zoneFlash_ - animDt * 5.f);
    doorFlashTimer_ = std::max(0.f, doorFlashTimer_ - animDt);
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
        if (!classicMode_ && beamMode_) {
            prompts_.clear();
            prompts_.push_back({PadButton::Confirm, "Fire beam"});
            prompts_.push_back({PadButton::Cancel, "Disarm"});
            prompts_.push_back({PadButton::Select, "Help"});
            return;
        }
        if (!classicMode_ && doorMode_) {
            prompts_.clear();
            prompts_.push_back({PadButton::Left, "Flick wall", PadButton::Right});
            prompts_.push_back({PadButton::Confirm, "All room"});
            prompts_.push_back({PadButton::North, "Vent"});
            prompts_.push_back({doorHoldMode_ ? PadButton::West : PadButton::Cancel,
                                doorHoldMode_ ? "Release" : "Done"});
            return;
        }
        if (item && *item->secondaryLabel) {
            prompts_.push_back({PadButton::Cancel, item->secondaryLabel});
        }
        if (!classicMode_) {
            if (activeZone_ == NavZone::PowerRail) {
                prompts_.push_back({PadButton::Left, "Step", PadButton::Right});
                prompts_.push_back({PadButton::West, "Preset"});
                prompts_.push_back({PadButton::R, "Exit rail"});
            } else {
                if (activeZone_ == NavZone::EnemyShip && screen.salvoReadyCount > 0 &&
                    !screen.armed) {
                    prompts_.push_back({PadButton::Confirm, "Fire Salvo"});
                }
                prompts_.push_back(
                    {PadButton::West, screen.enemyPresent ? "Flip ship" : "Star map"});
                prompts_.push_back({PadButton::R, "Power / Wheel"});
            }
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
                renderer.measure(font, button == PadButton::Start ? "START" : "SELECT", .92f) + 8);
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
            renderer.text(font, name, cx, cy - float(font.height) / 2 * .92f, .92f, teal, true);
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
    PadButton visual = button;
    if (swapConfirmCancel_) {
        if (visual == PadButton::Confirm) {
            visual = PadButton::Cancel;
        } else if (visual == PadButton::Cancel) {
            visual = PadButton::Confirm;
        }
    }
    switch (visual) {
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
    drawFocus(renderer);
    drawOverlay(renderer);
}

void Controller::drawFocus(Renderer& renderer) const {
    if (device_ != Device::Pad) {
        return;
    }
    renderer.setClip(std::nullopt);
    renderer.setTint(1);
    renderer.setTransform();
    if (focusVisible_ && hasFocusItem_ && !pointerOnly_ && !help_ && !beamMode_ && !doorMode_) {
        const float pulse = .5f + .5f * float(std::sin(time_ * 5));
        const Rect baseRect = hasVisualFocus_ ? visualFocusRect_ : focusRect_;
        // Snap eased brackets to integer logical coordinates so 1px strokes never shimmer.
        const float pad = focusDim_ ? 4.f : 5.f;
        const Rect r{std::round(baseRect.x - pad),
                     std::round(baseRect.y - pad),
                     std::round(baseRect.w + pad * 2),
                     std::round(baseRect.h + pad * 2)};
        const float arm = std::clamp(std::floor(std::min(r.w, r.h) / 3), 7.f, 16.f);
        if (focusDim_) {
            frame(renderer, r, 1, {160, 178, 174, 90});
            corners(renderer, {r.x - 1, r.y - 1, r.w + 2, r.h + 2}, arm + 2, 4, {12, 26, 28, 150});
            corners(renderer, r, arm, 2, {170, 188, 184, 185});
        } else {
            SDL_Color accent = carrying_ ? yellow : ivory;
            if (flight_ && !classicMode_ && !carrying_) {
                if (doorMode_) {
                    accent = {112, 236, 224, 255};
                } else if (activeZone_ == NavZone::EnemyShip) {
                    accent = {255, 205, 84, 255};
                } else if (activeZone_ == NavZone::PowerRail) {
                    accent = {112, 236, 224, 255};
                }
            }
            frame(renderer, r, 1, {accent.r, accent.g, accent.b, Uint8(65 + 70 * pulse)});
            corners(renderer, {r.x - 2, r.y - 2, r.w + 4, r.h + 4}, arm + 4, 7, shadow);
            corners(renderer,
                    r,
                    arm,
                    3,
                    {accent.r, accent.g, accent.b, Uint8(215 + 40 * pulse)});
        }
    }
    auto& font = renderer.font("fonts/JustinFont12Bold.font");
    // Dual-stick beam aiming live preview: highlight every intersected enemy room,
    // draw beam segment + origin reticle + room/damage badge.
    if (flight_ && !classicMode_ && beamMode_ && !help_) {
        const SDL_FPoint end{beamOrigin_.x + std::cos(beamAngle_) * beamInfo_.length,
                             beamOrigin_.y + std::sin(beamAngle_) * beamInfo_.length};
        int hits = 0;
        for (const auto& er : beamEnemyRooms_) {
            if (segmentHitsRect(beamOrigin_, end, er)) {
                ++hits;
                renderer.fill(er, {255, 195, 48, 88});
                frame(renderer, er, 2, {255, 226, 96, 235});
            }
        }
        bar(renderer, beamOrigin_, end, 5.f, {255, 140, 28, 220});
        bar(renderer, beamOrigin_, end, 2.f, {255, 248, 196, 255});
        disc(renderer, beamOrigin_.x, beamOrigin_.y, 5.f, {255, 230, 94, 255});
        disc(renderer, beamOrigin_.x, beamOrigin_.y, 2.5f, teal);
        const int perRoom = std::max(0, beamInfo_.damage - beamInfo_.enemyShields);
        const int totalDmg = hits * perRoom;
        std::string badge;
        if (hits == 0) {
            badge = "NO ROOMS  (L-Stick move / R-Stick aim)";
        } else if (perRoom <= 0) {
            badge = std::to_string(hits) + (hits == 1 ? " ROOM - BLOCKED BY SHIELDS"
                                                      : " ROOMS - BLOCKED BY SHIELDS");
        } else {
            badge = std::to_string(hits) + (hits == 1 ? " ROOM - " : " ROOMS - ") +
                    std::to_string(totalDmg) + " DMG";
        }
        const float bw = renderer.measure(font, badge) + 20;
        const float bx = std::clamp(
            std::round(beamInfo_.hullBounds.x + beamInfo_.hullBounds.w * 0.5f - bw * 0.5f),
            8.f,
            1272.f - bw);
        const float by = std::max(60.f, std::round(beamInfo_.hullBounds.y - 34.f));
        renderer.fill({bx, by, bw, 24}, {10, 24, 28, 232});
        const SDL_Color col =
            hits > 0 && perRoom > 0 ? yellow : SDL_Color{255, 130, 110, 255};
        frame(renderer, {bx, by, bw, 24}, 2, col);
        renderer.text(font, badge, bx + bw * 0.5f, by + 3, 1, col, true);
    }
    // Room-Center Radial Stick Door Control: soft spotlight dim, glowing room frame,
    // thick radial spokes from room center to every bordering door, live aim ray,
    // and large OPEN/SHUT/AIRLOCK nodes + brushed silver badge.
    if (flight_ && !classicMode_ && doorMode_ && !help_) {
        const float pulse = .5f + .5f * float(std::sin(time_ * 7));
        const SDL_FPoint rc{std::round(doorRoomRect_.x + doorRoomRect_.w * 0.5f),
                            std::round(doorRoomRect_.y + doorRoomRect_.h * 0.5f)};
        renderer.fill({0, 0, 1280, 720}, {0, 4, 8, 92});
        // Subtle glowing highlight around the active room.
        const Rect rr{std::round(doorRoomRect_.x),
                      std::round(doorRoomRect_.y),
                      std::round(doorRoomRect_.w),
                      std::round(doorRoomRect_.h)};
        renderer.fill(rr, {252, 220, 82, 24});
        frame(renderer, {rr.x - 2.f, rr.y - 2.f, rr.w + 4.f, rr.h + 4.f}, 2.f,
              {252, 220, 82, Uint8(195 + 55 * pulse)});

        const ShipDoorInfo* badgeDoor = nullptr;
        const bool flashAll = doorFlashTimer_ > 0.f && doorFlashId_ == -2;
        for (const auto& sd : shipDoors_) {
            if (sd.roomA != doorModeRoom_ && sd.roomB != doorModeRoom_) {
                continue;
            }
            const bool isAimed = sd.id == doorAimedId_;
            const bool isFlashed =
                doorFlashTimer_ > 0.f && (sd.id == doorFlashId_ || flashAll);
            const bool hot = isAimed || isFlashed;
            if (isAimed || (isFlashed && !badgeDoor)) {
                badgeDoor = &sd;
            }
            const float dx = std::round(sd.centre.x);
            const float dy = std::round(sd.centre.y);
            const SDL_Color col = sd.locked    ? SDL_Color{140, 148, 154, 210}
                                  : sd.airlock ? (sd.open ? SDL_Color{255, 112, 72, 255}
                                                          : SDL_Color{245, 182, 74, 245})
                                  : sd.open    ? SDL_Color{108, 246, 232, 250}
                                               : SDL_Color{226, 238, 232, 235};
            const SDL_Color spokeCol = hot ? yellow : SDL_Color{col.r, col.g, col.b, 200};
            // Radial spoke from room center to bordering door.
            bar(renderer, rc, {dx, dy}, hot ? 6.f : 4.f, {0, 0, 0, 175});
            bar(renderer, rc, {dx, dy}, hot ? 3.5f : 2.f, spokeCol);

            // Large readable door node (filled core = OPEN, hollow dark core = SHUT).
            const float rOuter = hot ? 14.f + 1.5f * pulse : 11.5f;
            disc(renderer, dx, dy, rOuter + 2.f, shadow);
            disc(renderer, dx, dy, rOuter, hot ? yellow : col);
            if (sd.open) {
                disc(renderer, dx, dy, rOuter - 4.5f, {255, 252, 235, 255});
            } else {
                disc(renderer, dx, dy, rOuter - 4.f, {16, 24, 30, 255});
                disc(renderer, dx, dy, 2.5f, col);
            }
        }
        // Live stick aim ray from room center.
        const float smag = std::hypot(doorStickX_, doorStickY_);
        if (smag >= 0.22f) {
            const float rayLen = std::min(36.f, 16.f + smag * 22.f);
            const SDL_FPoint tip{rc.x + (doorStickX_ / smag) * rayLen,
                                 rc.y + (doorStickY_ / smag) * rayLen};
            bar(renderer, rc, tip, 4.5f, shadow);
            bar(renderer, rc, tip, 2.5f, yellow);
            disc(renderer, tip.x, tip.y, 3.5f, yellow);
        }
        // Room center hub.
        disc(renderer, rc.x, rc.y, 9.5f, shadow);
        disc(renderer, rc.x, rc.y, 7.5f, yellow);
        disc(renderer, rc.x, rc.y, 4.f, {18, 26, 32, 255});

        // Clean brushed silver-steel status badge floating above the room.
        const std::string tag =
            !badgeDoor           ? "ROOM DOORS  -  FLICK STICK"
            : badgeDoor->locked  ? "LOCKED"
            : badgeDoor->airlock ? (badgeDoor->open ? "AIRLOCK OPEN" : "AIRLOCK SHUT")
            : badgeDoor->open    ? "DOOR OPEN"
                                 : "DOOR SHUT";
        const SDL_Color tagCol =
            !badgeDoor           ? yellow
            : badgeDoor->locked  ? SDL_Color{185, 192, 198, 255}
            : badgeDoor->airlock ? SDL_Color{255, 162, 74, 255}
            : badgeDoor->open    ? SDL_Color{112, 246, 232, 255}
                                 : ivory;
        const float tw = std::round(renderer.measure(font, tag) + 24.f);
        const float tx = std::clamp(std::round(rc.x - tw * 0.5f), 12.f, 1268.f - tw);
        const float ty = std::max(102.f, std::round(rr.y - 36.f));
        renderer.ftlChrome({tx, ty, tw, 26.f}, tagCol, tagCol, 6.f, {64, 76, 84, 230},
                           {28, 36, 42, 244});
        renderer.text(font, tag, tx + tw * 0.5f,
                      std::round(ty + 13.f - float(font.height) * 0.5f), 1.f, tagCol, true);
    }
}

void Controller::drawOverlay(Renderer& renderer) const {
    if (device_ != Device::Pad) {
        return;
    }
    renderer.setClip(std::nullopt);
    renderer.setTint(1);
    renderer.setTransform();
    auto& font = renderer.font("fonts/JustinFont12Bold.font");
    // Painted FTL Salvo Sync Telemetry Pill (clears y=568 flight pill and y=604 Bottom Deck).
    if (flight_ && !classicMode_ && !help_ && !radialOpen_ && !doorMode_ && !beamMode_ &&
        !salvoBanner_.empty()) {
        const SDL_Color sCol = salvoFireReady_ ? yellow : SDL_Color{118, 238, 242, 255};
        const float sw = renderer.measure(font, salvoBanner_) + 28.f;
        const float anchorX = enemyPresent_ ? 400.f : 640.f;
        const float sx = std::clamp(std::round(anchorX - sw * 0.5f), 152.f, 1270.f - sw);
        const float sy = 536.f;
        renderer.ftlChrome({sx, sy, sw, 26.f}, sCol, sCol, 6.f, {64, 76, 84, 224},
                           {30, 38, 44, 240});
        renderer.text(font, salvoBanner_, sx + sw * 0.5f,
                      std::round(sy + 13.f - float(font.height) * 0.5f), 1.f, sCol, true);
    }
    // Hold-L command strip (clears taller y=6..94 Top Telemetry Bar; brushed silver-steel chrome).
    if (flight_ && !classicMode_ && lStripVisible_ && !help_) {
        const std::array<std::pair<PadButton, const char*>, 4> entries{
            {{PadButton::North, "Upgrades"},
             {PadButton::West, "Star map"},
             {PadButton::Confirm, "Stations"},
             {PadButton::Cancel, allCrewSelected_ ? "Deselect" : "All crew"}}};
        float total = 18;
        std::array<float, 4> widths{};
        for (std::size_t i = 0; i < entries.size(); ++i) {
            widths[i] = renderer.measure(font, entries[i].second);
            total += glyphWidth(renderer, entries[i].first) + 5 + widths[i] + 18;
        }
        total -= 6;
        const float h = 30;
        const float bx = std::round(640 - total / 2);
        const float by = 100;
        renderer.ftlChrome({bx, by, total, h}, {228, 238, 232, 240}, {162, 198, 206, 200}, 7.f,
                           {68, 80, 88, 234}, {30, 38, 44, 244});
        float cx = bx + 12;
        const float mid = by + h / 2;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            drawGlyph(renderer, entries[i].first, cx, mid);
            cx += glyphWidth(renderer, entries[i].first) + 5;
            renderer.text(font, entries[i].second, cx,
                          std::round(mid - float(font.height) * 0.5f), 1, ivory);
            cx += widths[i] + 18;
        }
        const std::string sub = "D-pad: Up Medbay - Right Evade+ - Down Repair - Left Salvo";
        const float sw = renderer.measure(font, sub) + 24.f;
        const float sx = std::round(640.f - sw * 0.5f);
        renderer.ftlChrome({sx, by + h + 4.f, sw, 24.f}, {204, 218, 216, 205},
                           {142, 174, 184, 150}, 6.f, {58, 68, 76, 224}, {26, 34, 40, 238});
        renderer.text(font, sub, 640.f,
                      std::round(by + h + 16.f - float(font.height) * 0.5f), 1.f,
                      {206, 228, 226, 242}, true);
    }
    // First-Party OLED Hold-R 8-way Ability Radial Wheel with real system icons & badges.
    if (flight_ && !classicMode_ && radialOpen_ && !radialItems_.empty() && !help_) {
        constexpr float pi = 3.14159265358979323846f;
        const float bloom = 0.86f + 0.14f * (1.f - (1.f - radialAnim_) * (1.f - radialAnim_));
        const float cx = 640.f;
        const float cy = 344.f;
        const float outerR = 152.f * bloom;
        const float innerR = 46.f * bloom;
        const int n = int(radialItems_.size());
        const float slice = (2.f * pi) / float(n);
        // Soft dark OLED backdrop dim so the wheel pops with crisp contrast.
        renderer.fill({0, 0, 1280, 720}, {0, 4, 8, Uint8(135 * radialAnim_)});
        disc(renderer, cx, cy, outerR + 5.f, {112, 236, 224, 130});
        disc(renderer, cx, cy, outerR + 3.f, {8, 18, 24, 242});
        // Highlighted wedge.
        if (radialIndex_ >= 0 && radialIndex_ < n) {
            const float a0 = -pi * 0.5f + slice * (float(radialIndex_) - 0.5f);
            const float a1 = a0 + slice;
            const bool en = radialItems_[std::size_t(radialIndex_)].enabled;
            const SDL_Color fillCol = en ? SDL_Color{255, 215, 84, 92}
                                         : SDL_Color{140, 140, 140, 50};
            std::vector<SDL_FPoint> wedge;
            wedge.reserve(10);
            wedge.push_back({cx, cy});
            constexpr int steps = 8;
            for (int s = 0; s <= steps; ++s) {
                const float a = a0 + (a1 - a0) * (float(s) / float(steps));
                wedge.push_back({cx + std::cos(a) * outerR, cy + std::sin(a) * outerR});
            }
            renderer.polygon(wedge, fillCol);
            // Outer accent arc on selected wedge.
            for (int s = 0; s < steps; ++s) {
                const float pa = a0 + (a1 - a0) * (float(s) / float(steps));
                const float pb = a0 + (a1 - a0) * (float(s + 1) / float(steps));
                bar(renderer,
                    {cx + std::cos(pa) * (outerR + 2.f), cy + std::sin(pa) * (outerR + 2.f)},
                    {cx + std::cos(pb) * (outerR + 2.f), cy + std::sin(pb) * (outerR + 2.f)},
                    3.f,
                    en ? yellow : SDL_Color{150, 150, 150, 180});
            }
        }
        // Spoke dividers.
        for (int i = 0; i < n; ++i) {
            const float a = -pi * 0.5f + slice * (float(i) - 0.5f);
            bar(renderer,
                {cx + std::cos(a) * innerR, cy + std::sin(a) * innerR},
                {cx + std::cos(a) * outerR, cy + std::sin(a) * outerR},
                1.5f,
                {112, 236, 224, 95});
        }
        disc(renderer, cx, cy, innerR + 1.5f, {112, 236, 224, 175});
        disc(renderer, cx, cy, innerR, {12, 28, 34, 248});
        const char* centerText =
            (radialIndex_ >= 0 && radialIndex_ < n)
                ? radialItems_[std::size_t(radialIndex_)].label.c_str()
                : "TACTICAL";
        renderer.text(font, centerText, cx, cy - float(font.height) / 2 - 5, 1.f, yellow, true);
        if (radialIndex_ >= 0 && radialIndex_ < n &&
            !radialItems_[std::size_t(radialIndex_)].badge.empty()) {
            const auto& b = radialItems_[std::size_t(radialIndex_)].badge;
            renderer.text(font, b, cx, cy + 7.f, 1.f, {112, 236, 224, 240}, true);
        }
        // Wedge icons, compact 1-word labels, and status badges.
        const float itemR = (innerR + outerR) * 0.53f;
        for (int i = 0; i < n; ++i) {
            const auto& entry = radialItems_[std::size_t(i)];
            const float a = -pi * 0.5f + slice * float(i);
            const float lx = std::round(cx + std::cos(a) * itemR);
            const float ly = std::round(cy + std::sin(a) * itemR);
            const bool sel = i == radialIndex_;
            const SDL_Color col = !entry.enabled ? SDL_Color{120, 138, 136, 175}
                                  : sel          ? yellow
                                  : entry.active ? SDL_Color{110, 245, 185, 255}
                                                 : ivory;
            if (!entry.iconPath.empty()) {
                auto& icon = renderer.image(entry.iconPath);
                const float iw = 26.f;
                const float ih = 26.f;
                const SDL_Color icCol = !entry.enabled ? SDL_Color{125, 140, 140, 165}
                                        : sel          ? yellow
                                        : entry.active ? SDL_Color{110, 245, 185, 255}
                                                       : SDL_Color{225, 242, 236, 240};
                const Rect src = (icon.w == 64 && icon.h == 64)
                                     ? Rect{17.f, 17.f, 30.f, 30.f}
                                     : Rect{0.f, 0.f, float(icon.w), float(icon.h)};
                renderer.sprite(icon, {lx - iw * 0.5f, ly - 24.f, iw, ih}, src, 0.f, icCol);
            }
            renderer.text(font, entry.label, lx, ly + 1.f, 1.f, col, true);
            if (!entry.badge.empty()) {
                const SDL_Color bCol = entry.active       ? SDL_Color{110, 245, 185, 255}
                                       : !entry.enabled   ? SDL_Color{195, 100, 95, 210}
                                       : entry.badge == "RDY" || entry.badge == "ON"
                                           ? SDL_Color{112, 236, 224, 240}
                                           : SDL_Color{192, 208, 206, 225};
                renderer.text(font, entry.badge, lx, ly + 17.f, 0.85f, bCol, true);
            }
        }
        // Footer hint for R + D-pad drones & autofire.
        const std::string foot = "D-pad: Drones 1-3 / Autofire   -   Release R to activate";
        const float fw = renderer.measure(font, foot, 1.f) + 26;
        const float fx = std::round(cx - fw / 2);
        const float fy = cy + outerR + 14;
        renderer.ftlChrome({fx, fy, fw, 26}, {220, 234, 230, 225}, {178, 214, 214, 195}, 6.f,
                           {64, 76, 84, 218}, {30, 38, 44, 236});
        renderer.text(font, foot, cx, std::round(fy + 13.f - float(font.height) * 0.5f), 1.f,
                      ivory, true);
    }
    // Crisp, readable floating painted FTL silver pill in Flight (JustinFont12Bold, zero micro-text).
    const bool useFlightPill = neoUi_ && flight_ && !help_;
    if (useFlightPill) {
        if (!radialOpen_ && !lStripVisible_ && promptStyle_ != 2 &&
            promptPlace_ != NavScreen::Prompts::Hidden) {
            const SDL_Color zoneCol =
                doorMode_                           ? SDL_Color{252, 220, 82, 255}
                : activeZone_ == NavZone::EnemyShip ? SDL_Color{252, 220, 82, 255}
                : activeZone_ == NavZone::PowerRail ? SDL_Color{118, 238, 242, 255}
                                                    : SDL_Color{216, 230, 224, 248};
            const std::size_t maxShown = std::min<std::size_t>(
                prompts_.size(), doorMode_ ? 4 : (promptStyle_ == 1 ? 2 : 3));
            std::vector<float> pw(maxShown, 0.f);
            float promptsW = 0.f;
            for (std::size_t i = 0; i < maxShown; ++i) {
                const auto& p = prompts_[i];
                pw[i] = renderer.measure(font, p.text);
                promptsW += glyphWidth(renderer, p.button) +
                            (p.pair != PadButton::Count ? glyphWidth(renderer, p.pair) + 2.f : 0.f) +
                            5.f + pw[i] + (i + 1 < maxShown ? 14.f : 0.f);
            }
            const bool showInfo =
                !doorMode_ && focusVisible_ && hasFocusItem_ && !focusInspector_.empty();
            const float infoW =
                showInfo ? std::min(380.f, renderer.measure(font, focusInspector_)) : 0.f;
            const float totalW =
                22.f + (showInfo ? 14.f + infoW + (maxShown > 0 ? 18.f : 0.f) : 0.f) + promptsW;
            if (totalW > 26.f) {
                const float h = 28.f;
                const float anchorX = enemyPresent_ ? 408.f : 640.f;
                const float px =
                    std::clamp(std::round(anchorX - totalW * 0.5f), 152.f, 1270.f - totalW);
                const float py = 568.f;
                renderer.ftlChrome({px, py, totalW, h}, zoneCol,
                                   {zoneCol.r, zoneCol.g, zoneCol.b, 175}, 6.f,
                                   {68, 78, 86, 224}, {30, 38, 44, 240});
                const float mid = py + h * 0.5f;
                float cursor = px + 11.f;
                if (showInfo) {
                    renderer.fill({cursor, mid - 3.5f, 7.f, 7.f}, zoneCol);
                    cursor += 14.f;
                    renderer.setClip(Rect{cursor, py, infoW + 2.f, h});
                    renderer.text(font, focusInspector_, cursor,
                                  std::round(mid - float(font.height) * 0.5f), 1.f, ivory);
                    renderer.setClip(std::nullopt);
                    cursor += infoW;
                    if (maxShown > 0) {
                        renderer.fill({cursor + 8.f, py + 5.f, 1.f, h - 10.f},
                                      {168, 190, 192, 135});
                        cursor += 18.f;
                    }
                }
                for (std::size_t i = 0; i < maxShown; ++i) {
                    const auto& p = prompts_[i];
                    drawGlyph(renderer, p.button, cursor, mid);
                    cursor += glyphWidth(renderer, p.button);
                    if (p.pair != PadButton::Count) {
                        cursor += 2.f;
                        drawGlyph(renderer, p.pair, cursor, mid);
                        cursor += glyphWidth(renderer, p.pair);
                    }
                    cursor += 5.f;
                    renderer.text(font, p.text, cursor,
                                  std::round(mid - float(font.height) * 0.5f), 1.f, ivory);
                    cursor += pw[i] + 14.f;
                }
            }
        }
    } else if (!prompts_.empty() && !help_ && promptPlace_ != NavScreen::Prompts::Hidden &&
               promptStyle_ != 2) {
        const std::size_t maxShown =
            promptStyle_ == 1 ? std::min<std::size_t>(prompts_.size(), 3) : prompts_.size();
        // Measure only when the prompts or promptStyle change.
        if (measured_ != prompts_ || measuredStyle_ != promptStyle_) {
            measured_ = prompts_;
            measuredStyle_ = promptStyle_;
            textWidths_.clear();
            promptWidth_ = 12;
            for (std::size_t i = 0; i < prompts_.size(); ++i) {
                const auto& p = prompts_[i];
                const float t = renderer.measure(font, p.text);
                textWidths_.push_back(t);
                if (i < maxShown) {
                    promptWidth_ +=
                        glyphWidth(renderer, p.button) +
                        (p.pair != PadButton::Count ? glyphWidth(renderer, p.pair) + 2 : 0) + 5 +
                        t + 14;
                }
            }
            promptWidth_ -= 4;
        }
        const float width = promptWidth_;
        const auto& textWidths = textWidths_;
        const float height = 28;
        float x = 1270 - width;
        float y = 710 - height;
        switch (promptPlace_) {
        case NavScreen::Prompts::BottomCenter:
            x = std::round(640 - width / 2);
            break;
        case NavScreen::Prompts::BottomLeft:
            x = 10;
            break;
        case NavScreen::Prompts::TopRight:
            y = 10;
            break;
        case NavScreen::Prompts::TopLeft:
            x = 10;
            y = 10;
            break;
        default:
            break;
        }
        renderer.ftlChrome({x, y, width, height}, {224, 236, 230, 226}, {178, 214, 214, 175}, 6.f,
                           {64, 76, 84, 212}, {30, 38, 44, 230});
        float cursor = x + 10;
        const float mid = y + height / 2;
        for (std::size_t i = 0; i < maxShown; ++i) {
            const auto& p = prompts_[i];
            drawGlyph(renderer, p.button, cursor, mid);
            cursor += glyphWidth(renderer, p.button);
            if (p.pair != PadButton::Count) {
                cursor += 2;
                drawGlyph(renderer, p.pair, cursor, mid);
                cursor += glyphWidth(renderer, p.pair);
            }
            cursor += 5;
            renderer.text(font, p.text, cursor, std::round(mid - float(font.height) * 0.5f), 1,
                          ivory);
            cursor += textWidths[i] + 14;
        }
    }
    if (!help_) {
        return;
    }
    // Visual controller diagram card: crisp geometric Vita layout + left/right columns.
    const SDL_Color cyan{112, 236, 224, 255};
    const SDL_Color muted{175, 195, 190, 230};
    renderer.windowFrame({96, 62, 1088, 596});
    renderer.text(font,
                  style_ == PadStyle::PlayStation ? "PS VITA CONTROLS" : "CONTROLLER GUIDE",
                  640,
                  80,
                  2,
                  ivory,
                  true);
    renderer.text(font,
                  classicMode_ ? "Classic Mode  -  Tap SELECT or Circle to close"
                               : "Console Native  -  Tap SELECT or Circle to close",
                  640,
                  118,
                  1,
                  cyan,
                  true);
    // Center handheld silhouette (x=485..795, y=152..302).
    const Rect body{485, 152, 310, 148};
    renderer.fill(body, {16, 36, 42, 235});
    frame(renderer, body, 2, {180, 210, 205, 190});
    // L and R shoulder caps.
    renderer.fill({505, 134, 62, 18}, cyan);
    renderer.fill({713, 134, 62, 18}, cyan);
    renderer.text(font, "L", 536, 137, 1.f, teal, true);
    renderer.text(font, "R", 744, 137, 1.f, teal, true);
    // Screen.
    const Rect scr{554, 168, 172, 98};
    renderer.fill(scr, {8, 22, 26, 255});
    frame(renderer, scr, 1, {112, 236, 224, 160});
    renderer.text(font, "TOUCH /", 640, 194, 1.f, cyan, true);
    renderer.text(font, "2-FINGER R-CLICK", 640, 218, 1.f, muted, true);
    // D-pad (left upper).
    renderer.fill({513, 182, 10, 28}, ivory);
    renderer.fill({504, 191, 28, 10}, ivory);
    // Left stick (left lower).
    disc(renderer, 524, 248, 13, {40, 72, 76, 255});
    disc(renderer, 524, 248, 9, yellow);
    // Right face buttons (right upper).
    disc(renderer, 758, 182, 6, ivory); // Triangle
    disc(renderer, 772, 196, 6, ivory); // Circle
    disc(renderer, 758, 210, 6, ivory); // Cross
    disc(renderer, 744, 196, 6, ivory); // Square
    // Right stick (right lower).
    disc(renderer, 756, 248, 13, {40, 72, 76, 255});
    disc(renderer, 756, 248, 9, yellow);
    // SELECT / START pills.
    renderer.fill({572, 274, 56, 18}, ivory);
    renderer.fill({652, 274, 56, 18}, ivory);
    renderer.text(font, "SEL", 600, 274, 1.f, teal, true);
    renderer.text(font, "STA", 680, 274, 1.f, teal, true);

    auto section = [&](const char* title, float sx, float sy) {
        renderer.text(font, title, sx, sy, 1, cyan);
        renderer.fill({sx, sy + 20, 330, 1}, {112, 236, 224, 110});
    };
    auto row = [&](float sx, float sy, const char* key, const char* desc) {
        renderer.text(font, key, sx, sy, 1, yellow);
        renderer.text(font, desc, sx + 128, sy, 1, ivory);
    };

    // Left column: Left Hand (Crew, Zones, Weapons, L-Commands).
    section("LEFT HAND  (COMBAT)", 128, 152);
    row(128, 180, "L-Stick", "Rooms in active ship");
    row(128, 206, "D-Pad", "Weapons 1-4 (auto-aim)");
    row(128, 232, "L (tap)", "Cycle crew & room");
    row(128, 258, "L + Tri / Sq", "Upgrades / Star Map");
    row(128, 284, "L + X / O", "Stations / All Crew");

    // Right column: Right Hand (Actions, Aim, Power Rail, Radial).
    section("RIGHT HAND  (COMBAT)", 822, 152);
    row(822, 180, "R-Stick", "Beam angle / Cursor");
    row(822, 206, "Cross / O", "Act, cycle / Move, -Pwr");
    row(822, 232, "Triangle", "Pause / Unpause");
    row(822, 258, "Square", "Flip ship (Hold: Doors)");
    row(822, 284, "R tap / hold", "Power Rail / Radial");

    // Lower two columns: Special Modes & Menus.
    section("BEAMS, DOORS & RADIAL", 128, 342);
    row(128, 370, "Dual-Stick", "L moves, R aims beam");
    row(128, 396, "Room Doors", "Hold Sq + Flick Stick");
    row(128, 422, "Smart Vent", "Tri in Door Mode / Wheel");
    row(128, 448, "Hold R+Dpad", "Drones 1-3 & Autofire");
    row(128, 474, "Start", "Pause Menu");

    section("STAR MAP, STORE & MENUS", 660, 342);
    row(660, 370, "Map L / R", "Cycle reachable beacons");
    row(660, 396, "Store Sq", "1-tap Quick Sell");
    row(660, 422, "Equip Sq", "1-tap Equip / To Cargo");
    row(660, 448, "Upgrade Tri", "+1 Reactor (Sq: Undo)");
    row(660, 474, "Sel + Start", "FPS / RAM Perf Overlay");

    // Footer tip bar.
    renderer.fill({128, 526, 1024, 104}, {12, 28, 32, 210});
    frame(renderer, {128, 526, 1024, 104}, 1, {235, 245, 229, 85});
    renderer.text(font,
                  "TIP: Zone focus colors - Ivory = Your Ship   Gold = Enemy Ship   Cyan = 1D Power Rail",
                  640,
                  542,
                  1,
                  ivory,
                  true);
    renderer.text(font,
                  "Select + Cross = Multi-select crew room   -   Select + Circle = Deselect all crew",
                  640,
                  572,
                  1,
                  muted,
                  true);
    renderer.text(font,
                  "Customize Auto-Pause, Confirm button (X/O), Touch & Rear Touch anytime in Options",
                  640,
                  600,
                  1,
                  cyan,
                  true);
}
} // namespace ftl
