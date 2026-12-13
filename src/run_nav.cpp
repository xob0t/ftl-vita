// Gamepad focus for a run: picks the layer that owns input in the same order
// as Run::click, and lists the flight HUD, star map, events and game over.
// Panels, the store and equipment slots live beside their click handlers.
#include "run.hpp"

namespace ftl {
namespace {
NavItem& add(NavScreen& screen, std::string id, Rect rect, std::uint16_t flags = 0) {
    NavItem value;
    value.id = std::move(id);
    value.rect = rect;
    value.flags = flags;
    screen.items.push_back(std::move(value));
    return screen.items.back();
}
} // namespace

void Run::tutorialNavigation(NavScreen& screen) const {
    if (!tutorialOwned_ || !tutorial_.running() || event_ || jumpTicks_ > 0 || arrivalTicks_ > 0) {
        return;
    }
    if (tutorial_.canContinue(tutorialObservation())) {
        add(screen, "tutorial:continue", tutorialContinueRect()).label = "Continue";
        screen.initial = "tutorial:continue";
    }
    // Each lesson starts on its continue button when it has one.
    screen.key += ":tutorial:" + std::to_string(tutorial_.index()) +
                  (tutorial_.canContinue(tutorialObservation()) ? "c" : "");
}

void Run::flightNavigation(NavScreen& screen) const {
    screen.key = "run:flight";
    screen.flight = true;
    screen.startOpensPause = true;
    screen.back = {NavBack::Kind::RightClick, {}};
    const bool armed = aiming_ >= 0 || !abilityAim_.empty();
    const bool crewSelected = std::ranges::any_of(crew_, [](const auto& member) {
        return member.selected && !member.intruder && member.health > 0;
    });
    // Rooms: Cross selects the crew inside (a selection box over the room),
    // or targets it while a weapon or ability is armed; Circle moves the
    // selected crew there.
    for (const auto& r : ship_.rooms) {
        const Rect rect{playerX() + ship_.horizontalShift + r.x,
                        170.f + ship_.verticalShift + r.y,
                        float(r.w),
                        float(r.h)};
        auto& room = add(screen, "room:" + std::to_string(r.id), rect, NavItem::RightClick);
        if (!armed) {
            room.press = {rect.x + 3, rect.y + 3};
            room.release = {rect.x + rect.w - 3, rect.y + rect.h - 3};
            room.label = "Select crew";
        } else {
            room.label = "Target";
        }
        room.secondaryLabel = armed ? "Disarm" : crewSelected ? "Move crew" : "";
    }
    if (enemy_.present) {
        for (const auto& r : enemy_.ship.rooms) {
            auto& room = add(screen,
                             "enemy:" + std::to_string(r.id),
                             {enemyOriginX() + r.x, enemyOriginY() + r.y, float(r.w), float(r.h)},
                             NavItem::RightClick);
            room.label = armed ? "Target" : "Select";
            room.secondaryLabel = armed ? "Disarm" : "";
        }
    }
    const auto living = crewRoster();
    for (std::size_t i = 0; i < living.size(); ++i) {
        add(screen, "crew:" + std::to_string(i), {10, 155.f + float(i) * 30, 86, 27}).label =
            "Select";
    }
    const float stationY = 154.f + float(living.size()) * 30;
    add(screen, "stations:save", {11, stationY - 4, 40, 40}).label = "Save stations";
    add(screen, "stations:return", {52, stationY - 4, 40, 40}).label = "Return to stations";
    for (int id : {0, 1, 5, 13, 2, 9, 10, 11, 14, 15, 3, 4}) {
        if (const auto* source = system(id)) {
            const auto position = systemHudPosition(id);
            auto& value = add(screen,
                              "system:" + std::to_string(id),
                              {position.x + 24,
                               position.y + 8 - 8.f * source->definition.power,
                               16,
                               8.f * source->definition.power + 55},
                              NavItem::RightClick);
            value.label = "Power up";
            value.secondaryLabel = "Power down";
        }
    }
    for (int id : {10, 12, 14, 15}) {
        if (system(id)) {
            add(screen, "ability:" + std::to_string(id), abilityButtonRect(id)).label = "Activate";
        }
    }
    for (const auto& [id, first, second] :
         {std::tuple{9, "teleport:send", "teleport:return"},
          std::tuple{8, "doors:open", "doors:close"}}) {
        if (system(id)) {
            const auto position = systemHudPosition(id);
            const SDL_FPoint button{position.x + 35, position.y - 36};
            add(screen, first, {button.x + 10, button.y + 10, 20, 20});
            add(screen, second, {button.x + 10, button.y + 33, 20, 20});
        }
    }
    if (system(3)) {
        const int sx = int(systemHudPosition(3).x + 32);
        for (int i = 0; i < ship_.weaponSlots; ++i) {
            auto& value = add(screen,
                              "weapon:" + std::to_string(i),
                              {float(sx + 16 + 97 * i), 623, 95, 39},
                              NavItem::RightClick);
            value.label = aiming_ == logicalArmamentIndex("weapon", i) && aiming_ >= 0 ? "Disarm"
                                                                                       : "Arm";
            value.secondaryLabel = "Power down";
        }
        if (!tutorialOwned_) {
            add(screen, "autofire", autofireRect()).label = "Autofire";
        }
    }
    if (system(4)) {
        for (int slot = 0; slot < ship_.droneSlots; ++slot) {
            auto& value = add(screen,
                              "drone:" + std::to_string(slot),
                              {systemHudPosition(4).x + 48.f + 97.f * slot, 623, 95, 39},
                              NavItem::RightClick);
            value.label = "Toggle";
            value.secondaryLabel = "Power down";
        }
    }
    if (canOpenMap()) {
        add(screen, "hud:jump", {524, 22, 99, 50}).label = "Star map";
    }
    if (shipButtonActive()) {
        add(screen, "hud:ship", {625, 22, 74, 55}).label = "Ship";
    }
    if (hudStoreAvailable()) {
        add(screen, "hud:store", hudStoreRect()).label = "Store";
    }
    add(screen, "hud:options", hudOptionsRect()).label = "Menu";
    // Start on a room the crew stands in.
    for (const auto index : living) {
        const auto& member = crew_[index];
        if (!member.intruder && member.room >= 0) {
            screen.initial = "room:" + std::to_string(member.room);
            break;
        }
    }
    tutorialNavigation(screen);
}

NavScreen Run::navigation() const {
    NavScreen screen;
    // The bottom edge holds the system and subsystem HUD.
    screen.prompts = NavScreen::Prompts::TopRight;
    if (!open_) {
        screen.key = "run:closed";
        screen.pointerOnly = true;
        return screen;
    }
    if (devUiOpen_) {
        screen.key = "run:developer";
        screen.pointerOnly = true;
        screen.prompts = NavScreen::Prompts::Hidden;
        return screen;
    }
    if (!panel_.empty()) {
        if (panel_ == "store") {
            storeNavigation(screen);
        } else {
            voyageNavigation(screen);
        }
        tutorialNavigation(screen);
        return screen;
    }
    if (defeated_) {
        const std::array<const char*, 5> targets{"gameover_stats",
                                                 "gameover_restart",
                                                 "gameover_hangar",
                                                 "gameover_menu",
                                                 "gameover_quit"};
        for (int i = 0; i < 5; ++i) {
            add(screen, targets[std::size_t(i)], gameOverButton(i));
        }
        screen.key = "run:gameover";
        screen.initial = "gameover_stats";
        screen.noRestore = true;
        screen.confirmDelay = .5;
        screen.prompts = NavScreen::Prompts::BottomCenter;
        return screen;
    }
    if (jumpTicks_ > 0 || arrivalTicks_ > 0) {
        screen.key = "run:jumping";
        screen.pointerOnly = true;
        screen.prompts = NavScreen::Prompts::Hidden;
        return screen;
    }
    if (mapOpen_) {
        screen.key = "run:map:" + std::to_string(sector_) + ":" + std::to_string(graph_.current());
        if (distressWaitTicks_ > 0) {
            screen.key += ":waiting";
            screen.pointerOnly = true;
            screen.prompts = NavScreen::Prompts::Hidden;
            return screen;
        }
        const auto& beacons = graph_.beacons();
        const auto& neighbors = beacons.at(graph_.current()).neighbors;
        for (std::size_t index = 0; index < beacons.size(); ++index) {
            const auto& beacon = beacons[index];
            const bool reachable =
                int(index) != graph_.current() &&
                (fuel_ == 0 || std::ranges::find(neighbors, int(index)) != neighbors.end());
            auto& value = add(screen,
                              "beacon:" + std::to_string(index),
                              {385.f + beacon.x - 10, 123.f + beacon.y - 10, 20, 20},
                              reachable ? 0 : NavItem::NoConfirm);
            value.label = "Jump";
        }
        if (canWaitAtBeacon()) {
            add(screen, "map:wait", {730, 624, 100, 30});
        }
        if (fuel_ == 0) {
            add(screen, "map:distress", {956, 624, 116, 30});
        }
        if (fuel_ > 0 && beacons[graph_.current()].exit && sector_ < 8) {
            add(screen, "map:next_sector", nextSectorButtonRect());
        }
        if (!tutorialOwned_) {
            add(screen, "map:cancel", {932, 619, 130, 36});
            screen.back = {NavBack::Kind::Key, "Escape"};
            screen.backLabel = "Close map";
        }
        screen.initial = "beacon:" + std::to_string(graph_.current());
        screen.noRestore = true;
        screen.confirmDelay = .25;
        screen.prompts = NavScreen::Prompts::TopRight;
        return screen;
    }
    if (event_) {
        screen.key = "run:event:" + std::to_string(eventChoiceOpenedUiTick_) + ":" +
                     std::to_string(choices_.size()) + ":" + std::to_string(eventText_.size());
        for (std::size_t index = 0; index < choices_.size(); ++index) {
            auto& value = add(screen,
                              "choice:" + std::to_string(index),
                              {enemy_.present ? 202.f : 352.f,
                               choiceRow(index) - 10,
                               565,
                               choiceHeight(index)},
                              choices_[index].enabled ? 0 : NavItem::NoConfirm);
            value.label = "Choose";
            if (screen.initial.empty() && choices_[index].enabled) {
                screen.initial = value.id;
            }
        }
        screen.noRestore = true;
        screen.confirmDelay = .3;
        return screen;
    }
    flightNavigation(screen);
    return screen;
}
} // namespace ftl
