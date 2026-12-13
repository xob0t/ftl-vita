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
    screen.neoUi = neoUi();
    screen.salvoHold = salvoHoldMode_;
    const bool armed = aiming_ >= 0 || !abilityAim_.empty();
    screen.armed = armed;
    screen.selfOnlyAim = false;
    screen.enemyPresent = enemy_.present;
    // Live Hold-Fire Salvo Sync summary for OLED combat telemetry pill.
    if (enemy_.present) {
        int stagedCount = 0;
        int readyCount = 0;
        int stagedShots = 0;
        int stagedBeamDmg = 0;
        float maxLeftSec = 0.f;
        for (std::size_t i = 0; i < combatWeapons_.size() && i < ship_.weapons.size(); ++i) {
            if (i >= weaponPower_.size() || !weaponPower_[i]) {
                continue;
            }
            const auto& w = combatWeapons_[i];
            if (!w.salvoHold || w.volleyRemaining <= 0) {
                continue;
            }
            const auto& bp = catalog_.equipment(ship_.weapons[i]);
            ++stagedCount;
            if (w.chargeLevel > 0) {
                ++readyCount;
            } else if (w.cooldown > 0.f) {
                maxLeftSec = std::max(maxLeftSec, std::max(0.f, w.cooldown - w.charge));
            }
            if (bp.type == "BEAM") {
                stagedBeamDmg += std::max(1, bp.damage);
            } else {
                stagedShots += std::max(1, bp.shots);
            }
        }
        screen.salvoReadyCount = readyCount;
        screen.salvoFireReady = stagedCount > 0 && readyCount == stagedCount;
        if (stagedCount > 0) {
            std::string summary;
            if (stagedShots > 0) {
                summary += std::to_string(stagedShots) + (stagedShots == 1 ? " SHOT" : " SHOTS");
            }
            if (stagedBeamDmg > 0) {
                if (!summary.empty()) {
                    summary += " + ";
                }
                summary += std::to_string(stagedBeamDmg) + "-DMG BEAM";
            }
            if (readyCount == stagedCount) {
                screen.salvoBanner = "SALVO READY: " + summary + "  vs  " +
                                     std::to_string(enemy_.shields) + " SHLD";
            } else {
                const int tenths = int(std::round(maxLeftSec * 10.f));
                screen.salvoBanner = "SALVO SYNC: " + std::to_string(readyCount) + "/" +
                                     std::to_string(stagedCount) + " READY  (" +
                                     std::to_string(tenths / 10) + "." +
                                     std::to_string(tenths % 10) + "s)";
            }
        } else if (salvoHoldMode_) {
            screen.salvoBanner = "SALVO HOLD ON  -  Aim weapons to stage volley";
        }
    }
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
        int medbayRoom = -1;
        if (const auto* med = system(5)) {
            medbayRoom = med->definition.room;
        }
        std::optional<std::size_t> critIdx;
        if (selectedCount != 1) {
            float lowestPct = 0.30f;
            for (const auto idx : selectable) {
                const auto& c = crew_[idx];
                const float maxHp =
                    std::max(1.f, float(crewMaximumHealth(c.appearance.species) + c.healthBoost));
                const float pct = float(c.health) / maxHp;
                if (pct < lowestPct && !c.intruder && c.room != medbayRoom &&
                    c.targetRoom != medbayRoom) {
                    lowestPct = pct;
                    critIdx = idx;
                }
            }
        }
        const std::size_t nextIdx =
            critIdx.has_value()
                ? *critIdx
                : (selectedCount == 1
                       ? selectable[(std::size_t(selectedPos) + 1) % selectable.size()]
                       : selectable.front());
        screen.nextCrewFocus = crewRoomId(crew_[nextIdx]);
    }
    screen.crewSelected = playerCrewSelected || boarderSelected;
    screen.hasMedbay = system(5) != nullptr;
    screen.hasRepairTarget =
        std::ranges::any_of(systems_, [](const auto& s) {
            return s.health < s.definition.power;
        }) ||
        std::ranges::any_of(playerHazards_, [](const auto& kv) {
            return kv.second.fires > 0 || kv.second.breaches > 0;
        });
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
    const auto sysTitle = [](int id) -> std::string {
        switch (id) {
        case 0: return "SHIELDS";
        case 1: return "ENGINES";
        case 2: return "OXYGEN";
        case 3: return "WEAPONS";
        case 4: return "DRONES";
        case 5: return "MEDBAY";
        case 6: return "PILOTING";
        case 7: return "SENSORS";
        case 8: return "DOORS";
        case 9: return "TELEPORTER";
        case 10: return "CLOAKING";
        case 11: return "ARTILLERY";
        case 12: return "BATTERY";
        case 13: return "CLONE BAY";
        case 14: return "MIND CTRL";
        case 15: return "HACKING";
        default: return "SYSTEM";
        }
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
        std::vector<std::size_t> inRoom;
        for (const auto idx : selectable) {
            if (!crew_[idx].intruder && crew_[idx].room == r.id) {
                inRoom.push_back(idx);
            }
        }
        if (!armed) {
            room.confirmTarget = "pad_room:" + std::to_string(r.id);
            room.label = roomCrewLabel(inRoom, playerCrewSelected, room.flags);
        } else {
            room.label = "Target";
        }
        room.secondaryLabel = armed ? "Disarm" : playerCrewSelected ? "Move crew" : "";
        // Build compact 1-line OLED Focus Inspector telemetry.
        std::string info;
        for (const auto& s : systems_) {
            if (s.definition.room == r.id) {
                info = sysTitle(s.definition.id) + " Lv" + std::to_string(s.power) + "/" +
                       std::to_string(s.definition.power);
                if (s.health < s.definition.power) {
                    info += s.health == 0 ? " [BROKEN]" : " [DMG]";
                }
                if (s.ion > 0) {
                    info += " [ION]";
                }
                break;
            }
        }
        if (info.empty()) {
            info = "ROOM " + std::to_string(r.id + 1);
        }
        if (!inRoom.empty()) {
            const auto& c = crew_[inRoom.front()];
            const int maxHp = crewMaximumHealth(c.appearance.species) + c.healthBoost;
            info += "  |  " + c.appearance.name + " " + std::to_string(std::max(1, int(c.health))) +
                    "/" + std::to_string(maxHp);
            if (inRoom.size() > 1) {
                info += " (+" + std::to_string(inRoom.size() - 1) + ")";
            }
        }
        if (auto oit = roomOxygen_.find(r.id); oit != roomOxygen_.end() && oit->second < 99.f) {
            info += "  |  O2 " + std::to_string(std::max(0, int(std::round(oit->second)))) + "%";
        }
        if (auto hit = playerHazards_.find(r.id); hit != playerHazards_.end()) {
            if (hit->second.fires > 0) {
                info += "  |  FIRE!";
            }
            if (hit->second.breaches > 0) {
                info += "  |  BREACH!";
            }
        }
        room.inspector = std::move(info);
    }
    if (enemy_.present) {
        for (const auto& r : enemy_.ship.rooms) {
            auto& room = add(screen,
                             "enemy:" + std::to_string(r.id),
                             {enemyOriginX() + r.x, enemyOriginY() + r.y, float(r.w), float(r.h)},
                             NavItem::RightClick);
            room.zone = NavZone::EnemyShip;
            std::vector<std::size_t> inRoom;
            for (const auto idx : selectable) {
                if (crew_[idx].intruder && crew_[idx].boardPositionValid &&
                    crew_[idx].boardRoom == r.id) {
                    inRoom.push_back(idx);
                }
            }
            if (!armed) {
                room.confirmTarget = "pad_enemy_room:" + std::to_string(r.id);
                room.label = roomCrewLabel(inRoom, boarderSelected, room.flags);
            } else {
                room.label = "Target";
            }
            room.secondaryLabel = armed ? "Disarm" : boarderSelected ? "Move crew" : "";
            std::string info = "ENEMY";
            for (const auto& s : enemy_.systems) {
                if (s.definition.room == r.id) {
                    info = "ENEMY " + sysTitle(s.definition.id) + " Lv" +
                           std::to_string(s.health) + "/" + std::to_string(s.definition.power);
                    break;
                }
            }
            if (!inRoom.empty()) {
                const auto& c = crew_[inRoom.front()];
                const int maxHp = crewMaximumHealth(c.appearance.species) + c.healthBoost;
                info += "  |  " + c.appearance.name + " " +
                        std::to_string(std::max(1, int(c.health))) + "/" + std::to_string(maxHp);
            }
            room.inspector = std::move(info);
        }
    }
    for (std::size_t i = 0; i < living.size(); ++i) {
        auto& item = add(screen, "crew:" + std::to_string(i), crewSlotRect(i));
        item.zone = NavZone::Hud;
        item.label = "Select";
        item.focusAfterConfirm = crewRoomId(crew_[living[i]]);
    }
    if (const Rect r = stationButtonRect(true, living.size()); r.w > 0.f && r.h > 0.f) {
        auto& save = add(screen, "stations:save", r);
        save.zone = NavZone::Hud;
        save.label = "Save stations";
    }
    if (const Rect r = stationButtonRect(false, living.size()); r.w > 0.f && r.h > 0.f) {
        auto& ret = add(screen, "stations:return", r);
        ret.zone = NavZone::Hud;
        ret.label = "Return to stations";
    }
    for (int id : {0, 1, 5, 13, 2, 9, 10, 11, 14, 15, 3, 4}) {
        if (const auto* source = system(id)) {
            auto& value = add(screen, "system:" + std::to_string(id), systemHitRect(id),
                              NavItem::RightClick);
            value.zone = NavZone::PowerRail;
            value.label = "Power up";
            value.secondaryLabel = "Power down";
            std::string info = sysTitle(id) + "  Lv" + std::to_string(source->power) + "/" +
                               std::to_string(source->definition.power);
            if (id == 0) {
                const int b = source->power / 2;
                info += " (" + std::to_string(b) + (b == 1 ? " Barrier)" : " Barriers)");
            } else if (id == 1) {
                info += " (" + std::to_string(evasion(0)) + "% Evade)";
            } else if (id == 2) {
                info += " (O2 " + std::to_string(int(std::round(oxygen_))) + "%)";
            }
            if (manned(id)) {
                info += "  |  Manned";
            }
            if (source->health < source->definition.power) {
                info += source->health == 0 ? "  |  DESTROYED" : "  |  DAMAGED";
            }
            if (source->ion > 0) {
                info += "  |  IONED";
            }
            info += "  |  Free Reactor: " + std::to_string(availablePower());
            value.inspector = std::move(info);
        }
    }
    for (int id : {10, 12, 14, 15}) {
        if (system(id)) {
            auto& ab = add(screen, "ability:" + std::to_string(id), abilityButtonRect(id));
            ab.zone = NavZone::PowerRail;
            ab.label = "Activate";
        }
    }
    if (system(9)) {
        auto& a = add(screen, "teleport:send", teleportButtonRect(true));
        a.zone = NavZone::PowerRail;
        a.label = "Teleport";
        auto& b = add(screen, "teleport:return", teleportButtonRect(false));
        b.zone = NavZone::PowerRail;
        b.label = "Recall";
    }
    if (system(8)) {
        if (const Rect r = doorMasterRect(false); r.w > 0.f && r.h > 0.f) {
            auto& openBtn = add(screen, "doors:open", r);
            openBtn.zone = NavZone::PowerRail;
            openBtn.label = "Open doors";
        }
        if (const Rect r = doorMasterRect(true); r.w > 0.f && r.h > 0.f) {
            auto& closeBtn = add(screen, "doors:close", r);
            closeBtn.zone = NavZone::PowerRail;
            closeBtn.label = "Close doors";
        }
    }
    if (system(3)) {
        for (int i = 0; i < ship_.weaponSlots; ++i) {
            const int dense = logicalArmamentIndex("weapon", i);
            const bool equipped = dense >= 0 && dense < int(weaponPower_.size());
            const bool powered = equipped && weaponPower_[std::size_t(dense)];
            const bool aimed = equipped && aiming_ == dense;
            auto& value = add(screen,
                              "weapon:" + std::to_string(i),
                              weaponSlotRect(i),
                              equipped ? NavItem::RightClick : NavItem::NoConfirm);
            value.zone = NavZone::PowerRail;
            value.label = !equipped ? ""
                          : !powered ? "Power up"
                          : aimed    ? "Aiming"
                                     : "Arm";
            value.secondaryLabel = powered ? "Power down" : "";
            if (equipped && dense < int(ship_.weapons.size())) {
                const auto& bp = catalog_.equipment(ship_.weapons[std::size_t(dense)]);
                const std::string title =
                    bp.title.reference ? texts_.get(bp.title.value, locale_) : bp.title.value;
                std::string info = title + "  |  " + std::to_string(bp.power) + " Pwr";
                if (bp.type == "BEAM") {
                    info += "  |  " + std::to_string(bp.damage) + " Dmg Beam";
                } else {
                    info += "  |  " + std::to_string(std::max(1, bp.shots)) + "x" +
                            std::to_string(bp.damage) + " Dmg";
                }
                if (bp.cooldown > 0) {
                    info += "  |  " + std::to_string(int(std::round(bp.cooldown))) + "s";
                }
                if (dense < int(combatWeapons_.size())) {
                    const auto& w = combatWeapons_[std::size_t(dense)];
                    if (w.salvoHold && w.chargeLevel > 0) {
                        info += "  |  STAGED";
                    } else if (powered && w.chargeLevel > 0) {
                        info += "  |  READY";
                    }
                }
                value.inspector = std::move(info);
            }
        }
        if (!tutorialOwned_) {
            if (const Rect r = autofireRect(); r.w > 0.f && r.h > 0.f) {
                auto& af = add(screen, "autofire", r);
                af.zone = NavZone::PowerRail;
                af.label = "Autofire";
            }
        }
    }
    if (system(4)) {
        for (int slot = 0; slot < ship_.droneSlots; ++slot) {
            auto& value = add(screen,
                              "drone:" + std::to_string(slot),
                              droneSlotRect(slot),
                              NavItem::RightClick);
            value.zone = NavZone::PowerRail;
            value.label = "Toggle";
            value.secondaryLabel = "Power down";
        }
    }
    if (canOpenMap()) {
        if (const Rect r = hudJumpRect(); r.w > 0.f && r.h > 0.f) {
            auto& j = add(screen, "hud:jump", r);
            j.zone = NavZone::Hud;
            j.label = "Star map";
        }
    }
    if (shipButtonActive()) {
        if (const Rect r = hudShipRect(); r.w > 0.f && r.h > 0.f) {
            auto& s = add(screen, "hud:ship", r);
            s.zone = NavZone::Hud;
            s.label = "Ship";
        }
    }
    if (hudStoreAvailable()) {
        if (const Rect r = hudStoreRect(); r.w > 0.f && r.h > 0.f) {
            auto& st = add(screen, "hud:store", r);
            st.zone = NavZone::Hud;
            st.label = "Store";
        }
    }
    if (const Rect r = hudOptionsRect(); r.w > 0.f && r.h > 0.f) {
        auto& opt = add(screen, "hud:options", r);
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
    // Dynamic Hold-R Ability Radial Wheel: real FTL system icons, compact 1-word labels
    // that never cross spokes, and live cooldown/active/ready status badges.
    auto addRadial = [&](std::string id,
                         std::string label,
                         std::string hotkey,
                         std::string semantic,
                         std::string iconPath,
                         std::string badge,
                         float progress,
                         bool enabled,
                         bool active) {
        if (screen.radial.size() < 8) {
            screen.radial.push_back({std::move(id),
                                     std::move(label),
                                     std::move(hotkey),
                                     std::move(semantic),
                                     std::move(iconPath),
                                     std::move(badge),
                                     progress,
                                     enabled,
                                     active});
        }
    };
    if (hudStoreAvailable()) {
        addRadial("radial:store", "Store", "store", "", "img/icons/s_piloting_green1.png", "OPEN",
                  1.f, true, false);
    }
    const bool crystalReady = std::ranges::any_of(crew_, [](const auto& c) {
        return c.selected && c.health > 0 && !c.dead && !c.dying && !c.controlled &&
               c.appearance.species == "crystal" && c.crystalPowerElapsed >= 50;
    });
    if (crystalReady) {
        addRadial("radial:lockdown", "Lockdown", "lockdown", "", "img/icons/s_doors_green1.png",
                  "RDY", 1.f, true, false);
    }
    if (const auto* cl = system(10)) {
        const bool ready = cl->power > 0 && cl->health > 0 && cl->ion <= 0 && !cloak_.active;
        const std::string badge = cloak_.active ? "ACT"
                                  : cl->ion > 0 ? std::to_string(cl->ion * 5) + "s"
                                  : ready       ? "RDY"
                                                : "OFF";
        addRadial("radial:cloak", "Cloak", "activate_cloak", "", "img/icons/s_cloak_green1.png",
                  badge, ready ? 1.f : 0.f, cl->power > 0 && cl->health > 0, cloak_.active);
    }
    if (const auto* bat = system(12)) {
        const bool ready = bat->health > 0 && bat->ion <= 0 && !battery_.active;
        const std::string badge = battery_.active ? "ACT"
                                  : bat->ion > 0  ? std::to_string(bat->ion * 5) + "s"
                                  : ready         ? "RDY"
                                                  : "OFF";
        addRadial("radial:battery", "Battery", "activate_battery", "",
                  "img/icons/s_battery_green1.png", badge, ready ? 1.f : 0.f, bat->health > 0,
                  battery_.active);
    }
    if (const auto* hk = system(15)) {
        const bool hasParts = parts_ > 0 || hackingDrone_.deployed;
        const std::string badge = !hasParts               ? "0 DRN"
                                  : hk->ion > 0           ? std::to_string(hk->ion * 5) + "s"
                                  : abilityAim_ == "hack" ? "AIM"
                                  : hk->power > 0         ? "RDY"
                                                          : "OFF";
        addRadial("radial:hack", "Hack", "start_hacking", "", "img/icons/s_hack_green1.png", badge,
                  (enemy_.present && hasParts && hk->power > 0) ? 1.f : 0.f,
                  enemy_.present && hasParts, abilityAim_ == "hack");
    }
    if (const auto* mc = system(14)) {
        const std::string badge = mc->ion > 0             ? std::to_string(mc->ion * 5) + "s"
                                  : abilityAim_ == "mind" ? "AIM"
                                  : mc->power > 0         ? "RDY"
                                                          : "OFF";
        addRadial("radial:mind", "Mind", "mindControl", "", "img/icons/s_mind_green1.png", badge,
                  (enemy_.present && mc->power > 0) ? 1.f : 0.f, enemy_.present,
                  abilityAim_ == "mind");
    }
    if (const auto* tp = system(9)) {
        const std::string badge = tp->ion > 0 ? std::to_string(tp->ion * 5) + "s"
                                  : tp->power > 0 ? "RDY"
                                                  : "OFF";
        addRadial("radial:tele_send", "Send", "send_tele", "", "img/icons/s_teleporter_green1.png",
                  badge, tp->power > 0 ? 1.f : 0.f, enemy_.present && tp->power > 0,
                  abilityAim_ == "teleport_send");
        addRadial("radial:tele_ret", "Recall", "ret_tele", "", "img/icons/s_teleporter_green1.png",
                  badge, tp->power > 0 ? 1.f : 0.f, enemy_.present && tp->power > 0,
                  abilityAim_ == "teleport_return");
    }
    if (system(3) && !tutorialOwned_) {
        if (screen.salvoReadyCount > 0) {
            addRadial("radial:salvo_fire", "Fire!", "", "pad_salvo_fire",
                      "img/icons/s_weapons_green1.png", "RDY", 1.f, true, true);
        } else {
            addRadial("radial:salvo", "Salvo", "", "pad_salvo_toggle",
                      "img/icons/s_weapons_green1.png", salvoHoldMode_ ? "ON" : "OFF",
                      salvoHoldMode_ ? 1.f : 0.f, true, salvoHoldMode_);
        }
    }
    if (system(1)) {
        addRadial("radial:evade", "Evade+", "", "pad_evade_shift", "img/icons/s_engines_green1.png",
                  evadeShiftActive_ ? "ON" : "OFF", evadeShiftActive_ ? 1.f : 0.f, true,
                  evadeShiftActive_);
    }
    if (system(8) && screen.hasDoorControl) {
        addRadial("radial:vent_room", "Vent", "", "pad_vent_room", "img/icons/s_oxygen_green1.png",
                  "BFS", 1.f, true, false);
        addRadial("radial:room_doors", "Doors", "", "pad_door_mode", "img/icons/s_doors_green1.png",
                  "MAP", 1.f, true, false);
    }
    if (screen.hasMedbay && screen.radial.size() < 8) {
        addRadial("radial:medbay", "Medbay", "", "pad_crew_medbay", "img/icons/s_medbay_green1.png",
                  "HEAL", 1.f, true, false);
    }
    if (screen.hasRepairTarget && screen.radial.size() < 8) {
        addRadial("radial:repair", "Repair", "", "pad_crew_repair", "img/icons/s_piloting_green1.png",
                  "FIX", 1.f, true, true);
    }
    if (system(8) && screen.radial.size() < 8) {
        addRadial("radial:doors_open", "OpenAll", "open", "", "img/icons/s_doors_green1.png", "",
                  0.f, true, false);
        addRadial("radial:doors_close", "SealAll", "close", "", "img/icons/s_doors_green1.png", "",
                  0.f, true, false);
    }
    if (system(3) && !tutorialOwned_ && screen.radial.size() < 8) {
        addRadial("radial:autofire", "Auto", "autofire", "", "img/icons/s_weapons_green1.png",
                  autofire_ ? "ON" : "OFF", autofire_ ? 1.f : 0.f, true, autofire_);
    }
    if (screen.radial.size() < 8) {
        addRadial("radial:save_stations", "SaveStn", "savePositions", "",
                  "img/icons/s_sensors_green1.png", "", 0.f, true, false);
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
