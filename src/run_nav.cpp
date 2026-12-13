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
        auto& cont = add(screen, "tutorial:continue", tutorialContinueRect());
        cont.label = "Continue";
        cont.zone = NavZone::PlayerShip;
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
    screen.armed = armed;
    screen.selfOnlyAim = false;
    screen.enemyPresent = enemy_.present;
    if (aiming_ >= 0 && enemy_.present && aiming_ < int(ship_.weapons.size())) {
        const auto& bp = catalog_.equipment(ship_.weapons[std::size_t(aiming_)]);
        if (bp.type == "BEAM" && !enemy_.ship.rooms.empty()) {
            const float ox = enemyOriginX();
            const float oy = enemyOriginY();
            float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
            for (const auto& r : enemy_.ship.rooms) {
                minX = std::min(minX, ox + float(r.x));
                minY = std::min(minY, oy + float(r.y));
                maxX = std::max(maxX, ox + float(r.x + r.w));
                maxY = std::max(maxY, oy + float(r.y + r.h));
            }
            screen.beam.active = true;
            screen.beam.length = float(std::max(bp.length, 20));
            screen.beam.damage = bp.damage;
            screen.beam.enemyShields = enemy_.shields;
            screen.beam.enemyOrigin = {ox, oy};
            screen.beam.hullBounds = {minX, minY, maxX - minX, maxY - minY};
        }
    }
    if (const auto* doorSys = system(8); doorSys && doorSys->health > 0 && doorSys->power > 0) {
        screen.hasDoorControl = true;
        const float px = playerX() + ship_.horizontalShift;
        const float py = 170.f + ship_.verticalShift;
        screen.doors.reserve(ship_.doors.size());
        for (const auto& d : ship_.doors) {
            if (d.id < 0 || d.id >= int(doors_.size())) {
                continue;
            }
            const bool locked = doorLocked(d.id) || voyageDoorForcedTicks_.contains(d.id);
            screen.doors.push_back(
                {d.id,
                 d.roomA,
                 d.roomB,
                 {px + float(d.x) + (d.vertical ? 0.f : 17.f),
                  py + float(d.y) + (d.vertical ? 17.f : 0.f)},
                 d.vertical,
                 doors_[std::size_t(d.id)],
                 d.roomA < 0 || d.roomB < 0,
                 locked});
        }
    }
    const bool playerCrewSelected = std::ranges::any_of(crew_, [](const auto& member) {
        return member.selected && !member.intruder && member.health > 0 && !member.dead &&
               !member.dying && !member.controlled;
    });
    const bool boarderSelected =
        enemy_.present && std::ranges::any_of(crew_, [](const auto& member) {
            return member.selected && member.intruder && member.boardPositionValid &&
                   member.health > 0 && !member.dead && !member.dying && !member.controlled;
        });
    const auto living = crewRoster();
    std::vector<std::size_t> selectable;
    for (const auto idx : living) {
        const auto& c = crew_[idx];
        if (c.health > 0 && !c.dead && !c.dying && !c.controlled) {
            selectable.push_back(idx);
        }
    }
    const auto crewRoomId = [&](const RunCrew& member) -> std::string {
        if (member.intruder) {
            if (enemy_.present && member.boardPositionValid && member.boardRoom >= 0) {
                return "enemy:" + std::to_string(member.boardRoom);
            }
            return {};
        }
        return member.room >= 0 ? "room:" + std::to_string(member.room) : std::string{};
    };
    if (!selectable.empty()) {
        int selectedPos = -1;
        int selectedCount = 0;
        for (std::size_t i = 0; i < selectable.size(); ++i) {
            if (crew_[selectable[i]].selected) {
                selectedPos = int(i);
                ++selectedCount;
            }
        }
        const std::size_t nextIdx =
            selectedCount == 1 ? selectable[(std::size_t(selectedPos) + 1) % selectable.size()]
                               : selectable.front();
        screen.nextCrewFocus = crewRoomId(crew_[nextIdx]);
    }
    std::vector<std::size_t> selectedAll;
    for (const auto idx : selectable) {
        if (crew_[idx].selected) {
            selectedAll.push_back(idx);
        }
    }
    screen.allCrewSelected = !selectable.empty() && selectedAll.size() == selectable.size();
    const auto roomCrewLabel = [&](const std::vector<std::size_t>& inRoom,
                                   bool anySelectedOnShip,
                                   std::uint16_t& flags) -> const char* {
        if (!inRoom.empty()) {
            if (inRoom.size() > 1 &&
                (selectedAll == inRoom ||
                 (selectedAll.size() == 1 &&
                  std::ranges::find(inRoom, selectedAll.front()) != inRoom.end()))) {
                return "Cycle crew";
            }
            return "Select crew";
        }
        if (anySelectedOnShip) {
            return "Move crew";
        }
        flags |= NavItem::NoConfirm;
        return "";
    };
    // Rooms: Cross selects/cycles crew in the room (or moves selected crew
    // into an empty room), or targets it while a weapon or ability is armed;
    // Circle moves selected crew there or disarms.
    for (const auto& r : ship_.rooms) {
        const Rect rect{playerX() + ship_.horizontalShift + r.x,
                        170.f + ship_.verticalShift + r.y,
                        float(r.w),
                        float(r.h)};
        auto& room = add(screen, "room:" + std::to_string(r.id), rect, NavItem::RightClick);
        room.zone = NavZone::PlayerShip;
        if (!armed) {
            std::vector<std::size_t> inRoom;
            for (const auto idx : selectable) {
                if (!crew_[idx].intruder && crew_[idx].room == r.id) {
                    inRoom.push_back(idx);
                }
            }
            room.confirmTarget = "pad_room:" + std::to_string(r.id);
            room.label = roomCrewLabel(inRoom, playerCrewSelected, room.flags);
        } else {
            room.label = "Target";
        }
        room.secondaryLabel = armed ? "Disarm" : playerCrewSelected ? "Move crew" : "";
    }
    if (enemy_.present) {
        for (const auto& r : enemy_.ship.rooms) {
            auto& room = add(screen,
                             "enemy:" + std::to_string(r.id),
                             {enemyOriginX() + r.x, enemyOriginY() + r.y, float(r.w), float(r.h)},
                             NavItem::RightClick);
            room.zone = NavZone::EnemyShip;
            if (!armed) {
                std::vector<std::size_t> inRoom;
                for (const auto idx : selectable) {
                    if (crew_[idx].intruder && crew_[idx].boardPositionValid &&
                        crew_[idx].boardRoom == r.id) {
                        inRoom.push_back(idx);
                    }
                }
                room.confirmTarget = "pad_enemy_room:" + std::to_string(r.id);
                room.label = roomCrewLabel(inRoom, boarderSelected, room.flags);
            } else {
                room.label = "Target";
            }
            room.secondaryLabel = armed ? "Disarm" : boarderSelected ? "Move crew" : "";
        }
    }
    for (std::size_t i = 0; i < living.size(); ++i) {
        auto& item = add(screen, "crew:" + std::to_string(i), {10, 155.f + float(i) * 30, 86, 27});
        item.zone = NavZone::Hud;
        item.label = "Select";
        item.focusAfterConfirm = crewRoomId(crew_[living[i]]);
    }
    const float stationY = 154.f + float(living.size()) * 30;
    {
        auto& save = add(screen, "stations:save", {11, stationY - 4, 40, 40});
        save.zone = NavZone::Hud;
        save.label = "Save stations";
        auto& ret = add(screen, "stations:return", {52, stationY - 4, 40, 40});
        ret.zone = NavZone::Hud;
        ret.label = "Return to stations";
    }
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
            value.zone = NavZone::PowerRail;
            value.label = "Power up";
            value.secondaryLabel = "Power down";
        }
    }
    for (int id : {10, 12, 14, 15}) {
        if (system(id)) {
            auto& ab = add(screen, "ability:" + std::to_string(id), abilityButtonRect(id));
            ab.zone = NavZone::PowerRail;
            ab.label = "Activate";
        }
    }
    for (const auto& [id, first, second, firstLabel, secondLabel] :
         {std::tuple{9, "teleport:send", "teleport:return", "Teleport", "Recall"},
          std::tuple{8, "doors:close", "doors:open", "Close doors", "Open doors"}}) {
        if (system(id)) {
            const auto position = systemHudPosition(id);
            const SDL_FPoint button{position.x + 35, position.y - 36};
            auto& a = add(screen, first, {button.x + 10, button.y + 10, 20, 20});
            a.zone = NavZone::PowerRail;
            a.label = firstLabel;
            auto& b = add(screen, second, {button.x + 10, button.y + 33, 20, 20});
            b.zone = NavZone::PowerRail;
            b.label = secondLabel;
        }
    }
    if (system(3)) {
        const int sx = int(systemHudPosition(3).x + 32);
        for (int i = 0; i < ship_.weaponSlots; ++i) {
            const int dense = logicalArmamentIndex("weapon", i);
            const bool equipped = dense >= 0 && dense < int(weaponPower_.size());
            const bool powered = equipped && weaponPower_[std::size_t(dense)];
            const bool aimed = equipped && aiming_ == dense;
            auto& value = add(screen,
                              "weapon:" + std::to_string(i),
                              {float(sx + 16 + 97 * i), 623, 95, 39},
                              equipped ? NavItem::RightClick : NavItem::NoConfirm);
            value.zone = NavZone::PowerRail;
            value.label = !equipped ? ""
                          : !powered ? "Power up"
                          : aimed    ? "Aiming"
                                     : "Arm";
            value.secondaryLabel = powered ? "Power down" : "";
        }
        if (!tutorialOwned_) {
            auto& af = add(screen, "autofire", autofireRect());
            af.zone = NavZone::PowerRail;
            af.label = "Autofire";
        }
    }
    if (system(4)) {
        for (int slot = 0; slot < ship_.droneSlots; ++slot) {
            auto& value = add(screen,
                              "drone:" + std::to_string(slot),
                              {systemHudPosition(4).x + 48.f + 97.f * slot, 623, 95, 39},
                              NavItem::RightClick);
            value.zone = NavZone::PowerRail;
            value.label = "Toggle";
            value.secondaryLabel = "Power down";
        }
    }
    if (canOpenMap()) {
        auto& j = add(screen, "hud:jump", {524, 22, 99, 50});
        j.zone = NavZone::Hud;
        j.label = "Star map";
    }
    if (shipButtonActive()) {
        auto& s = add(screen, "hud:ship", {625, 22, 74, 55});
        s.zone = NavZone::Hud;
        s.label = "Ship";
    }
    if (hudStoreAvailable()) {
        auto& st = add(screen, "hud:store", hudStoreRect());
        st.zone = NavZone::Hud;
        st.label = "Store";
    }
    {
        auto& opt = add(screen, "hud:options", hudOptionsRect());
        opt.zone = NavZone::Hud;
        opt.label = "Menu";
    }
    // Build left-to-right 1D Power Rail order from all PowerRail items.
    std::vector<std::size_t> railIdx;
    for (std::size_t i = 0; i < screen.items.size(); ++i) {
        if (screen.items[i].zone == NavZone::PowerRail) {
            railIdx.push_back(i);
        }
    }
    std::ranges::sort(railIdx, [&](std::size_t a, std::size_t b) {
        const auto ca = screen.items[a].centre();
        const auto cb = screen.items[b].centre();
        if (std::abs(ca.x - cb.x) > 6.f) {
            return ca.x < cb.x;
        }
        return ca.y < cb.y;
    });
    for (const auto i : railIdx) {
        screen.powerRailIds.push_back(screen.items[i].id);
    }
    // Dynamic Hold-R Ability Radial Wheel: only installed & relevant actions.
    if (hudStoreAvailable()) {
        screen.radial.push_back({"radial:store", "Store", "store", "", true, false});
    }
    // Contextual Crystal Lockdown when any selected Crystal crew is ready.
    const bool crystalReady = std::ranges::any_of(crew_, [](const auto& c) {
        return c.selected && c.health > 0 && !c.dead && !c.dying && !c.controlled &&
               c.appearance.species == "crystal" && c.crystalPowerElapsed >= 50;
    });
    if (crystalReady) {
        screen.radial.push_back({"radial:lockdown", "Lockdown", "lockdown", "", true, false});
    }
    if (system(10)) {
        screen.radial.push_back({"radial:cloak", "Cloak", "activate_cloak", "", true, false});
    }
    if (system(12)) {
        screen.radial.push_back({"radial:battery", "Battery", "activate_battery", "", true, false});
    }
    if (system(15)) {
        screen.radial.push_back(
            {"radial:hack", "Hacking", "start_hacking", "", enemy_.present, abilityAim_ == "hack"});
    }
    if (system(14)) {
        screen.radial.push_back(
            {"radial:mind", "Mind Ctrl", "mindControl", "", enemy_.present, abilityAim_ == "mind"});
    }
    if (system(9)) {
        screen.radial.push_back({"radial:tele_send",
                                 "Teleport",
                                 "send_tele",
                                 "",
                                 enemy_.present,
                                 abilityAim_ == "teleport_send"});
        screen.radial.push_back({"radial:tele_ret",
                                 "Recall",
                                 "ret_tele",
                                 "",
                                 enemy_.present,
                                 abilityAim_ == "teleport_return"});
    }
    if (system(8)) {
        if (screen.hasDoorControl) {
            screen.radial.push_back(
                {"radial:vent_room", "Vent Room", "", "pad_vent_room", true, false});
            screen.radial.push_back(
                {"radial:room_doors", "Room Doors", "", "pad_door_mode", true, false});
        }
        screen.radial.push_back({"radial:doors_open", "Open Doors", "open", "", true, false});
        screen.radial.push_back({"radial:doors_close", "Close Doors", "close", "", true, false});
    }
    if (system(3) && !tutorialOwned_) {
        screen.radial.push_back({"radial:autofire", "Autofire", "autofire", "", true, autofire_});
    }
    if (screen.radial.size() < 8) {
        screen.radial.push_back(
            {"radial:save_stations", "Save Stn", "savePositions", "", true, false});
    }
    if (screen.radial.size() > 8) {
        screen.radial.resize(8);
    }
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
        std::vector<int> reachableBeacons;
        for (std::size_t index = 0; index < beacons.size(); ++index) {
            const auto& beacon = beacons[index];
            const bool connected =
                int(index) != graph_.current() &&
                std::ranges::find(neighbors, int(index)) != neighbors.end();
            const bool reachable = fuel_ > 0 && connected;
            const std::uint16_t flags =
                reachable ? 0 : (NavItem::NoConfirm | NavItem::DimFocus);
            auto& value = add(screen,
                              "beacon:" + std::to_string(index),
                              {385.f + beacon.x - 10, 123.f + beacon.y - 10, 20, 20},
                              flags);
            value.label = reachable ? "Jump" : "";
            if (reachable) {
                reachableBeacons.push_back(int(index));
            }
        }
        std::ranges::sort(reachableBeacons, [&](int a, int b) {
            if (beacons[std::size_t(a)].x != beacons[std::size_t(b)].x) {
                return beacons[std::size_t(a)].x < beacons[std::size_t(b)].x;
            }
            return beacons[std::size_t(a)].y < beacons[std::size_t(b)].y;
        });
        if (canWaitAtBeacon()) {
            add(screen, "map:wait", {730, 624, 100, 30}).label = "Wait";
        }
        if (fuel_ == 0) {
            add(screen, "map:distress", {956, 624, 116, 30}).label = "Distress";
        }
        if (fuel_ > 0 && beacons[graph_.current()].exit && sector_ < 8) {
            add(screen, "map:next_sector", nextSectorButtonRect()).label = "Next sector";
            screen.cycleFocusIds.push_back("map:next_sector");
        }
        for (int id : reachableBeacons) {
            screen.cycleFocusIds.push_back("beacon:" + std::to_string(id));
        }
        if (fuel_ == 0) {
            if (canWaitAtBeacon()) {
                screen.cycleFocusIds.push_back("map:wait");
            }
            screen.cycleFocusIds.push_back("map:distress");
        }
        if (screen.cycleFocusIds.size() > 1) {
            screen.tabLabel = "Reachable";
        }
        if (!tutorialOwned_) {
            // When out of fuel, map:distress occupies the cancel corner; Circle still closes.
            if (fuel_ > 0) {
                add(screen, "map:cancel", {932, 619, 130, 36});
            }
            screen.back = {NavBack::Kind::Key, "Escape"};
            screen.backLabel = "Close map";
        }
        screen.initial = !screen.cycleFocusIds.empty()
                             ? screen.cycleFocusIds.front()
                             : "beacon:" + std::to_string(graph_.current());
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
