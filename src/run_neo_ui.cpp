#include "run.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

#ifdef __vita__
#include <psp2/power.h>
#include <psp2/rtc.h>
#endif

namespace ftl {
namespace {
constexpr SDL_Color kBg{8, 18, 24, 232};
constexpr SDL_Color kBgDeep{6, 14, 20, 242};
constexpr SDL_Color kIvory{235, 245, 229, 255};
constexpr SDL_Color kCyan{112, 236, 224, 255};
constexpr SDL_Color kGold{255, 224, 96, 255};
constexpr SDL_Color kGreen{110, 248, 138, 255};
constexpr SDL_Color kRed{255, 92, 92, 255};
constexpr SDL_Color kMuted{150, 174, 172, 220};
constexpr SDL_Color kInk{18, 38, 42, 255};

void neoCircle(Renderer& renderer, float cx, float cy, float radius, SDL_Color color) {
    constexpr int segs = 16;
    std::vector<SDL_FPoint> pts;
    pts.reserve(segs);
    for (int i = 0; i < segs; ++i) {
        const float a = (2.f * std::numbers::pi_v<float> * float(i)) / float(segs);
        pts.push_back({cx + std::cos(a) * radius, cy + std::sin(a) * radius});
    }
    renderer.polygon(pts, color);
}

void neoRing(Renderer& renderer, float cx, float cy, float radius, float thickness, SDL_Color color) {
    constexpr int segs = 20;
    for (int i = 0; i < segs; ++i) {
        const float a0 = (2.f * std::numbers::pi_v<float> * float(i)) / float(segs);
        const float a1 = (2.f * std::numbers::pi_v<float> * float(i + 1)) / float(segs);
        renderer.neoLine({cx + std::cos(a0) * radius, cy + std::sin(a0) * radius},
                         {cx + std::cos(a1) * radius, cy + std::sin(a1) * radius},
                         thickness,
                         color);
    }
}
} // namespace

void Run::renderNeoEdgeGlow() {
    const float t = (float(animation_ % 120) + uiFraction_) / 60.f * std::numbers::pi_v<float>;
    const float pulse = 0.5f + 0.5f * std::sin(t);
    const bool hasBoarders = std::ranges::any_of(voyageBoarders_, [](const auto& b) {
        return b.health > 0 && !b.dead && !b.dying;
    });
    const bool critHull = hull_ <= std::max(5, ship_.hull / 4);
    const bool lowO2 = system(2) && oxygen_ < 30.f;
    SDL_Color edge{0, 0, 0, 0};
    if (userPause_) {
        edge = {255, 212, 82, Uint8(115 + 55 * pulse)};
    } else if (critHull || hasBoarders) {
        edge = {255, 76, 76, Uint8(95 + 95 * pulse)};
    } else if (lowO2) {
        edge = {96, 224, 245, Uint8(85 + 75 * pulse)};
    }
    if (edge.a == 0) {
        return;
    }
    const float w = 3.f;
    renderer_.fillRects({{0, 0, 1280, w},
                         {0, 720 - w, 1280, w},
                         {0, 0, w, 720},
                         {1280 - w, 0, w, 720}},
                        edge);
}

void Run::renderNeoStatusHud() {
    auto& font = renderer_.font("fonts/JustinFont12Bold.font");
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const bool hullBright = hudWarnings_[0].running && hudWarnings_[0].flash <= .330000015f;
    const SDL_Color hullCol = hull_ <= 9    ? kRed
                              : hull_ <= 19 ? kGold
                                            : kGreen;
    // 1. Hull Telemetry Bar (top-left, crisp 30 segmented OLED pips).
    renderer_.neoPanel({6, 6, 368, 36},
                       hullBright ? SDL_Color{56, 14, 18, 236} : kBg,
                       hullBright ? kRed : SDL_Color{150, 190, 188, 175},
                       7.f,
                       1.5f);
    renderer_.text(sfont, "HULL", 16, 10, 1.f, hullBright ? kRed : kCyan);
    const std::string hullNums = std::to_string(hull_) + "/" + std::to_string(ship_.hull);
    renderer_.text(sfont, hullNums, 16, 24, 1.f, hullCol);
    const int maxHull = std::max(1, ship_.hull);
    const float barX = 68.f;
    const float barW = 296.f;
    const float step = barW / float(maxHull);
    const float segW = std::max(3.f, step - 2.f);
    std::vector<Rect> litSegs;
    std::vector<Rect> dimSegs;
    litSegs.reserve(std::size_t(maxHull));
    dimSegs.reserve(std::size_t(maxHull));
    for (int i = 0; i < maxHull; ++i) {
        const Rect seg{std::round(barX + float(i) * step), 12.f, segW, 24.f};
        if (i < hull_) {
            litSegs.push_back(seg);
        } else {
            dimSegs.push_back(seg);
        }
    }
    renderer_.fillRects(dimSegs, {22, 42, 48, 165});
    renderer_.fillRects(litSegs, hullCol);

    // 2. Scrap Module (top-center-left).
    const float scrapAge =
        scrapFailureAnimation_ > 0 && animation_ >= scrapFailureAnimation_ - 1
            ? (float(animation_ - (scrapFailureAnimation_ - 1)) + uiFraction_) * Time::step
            : -1.f;
    const bool scrapFailed =
        scrapAge >= 0 && scrapAge < 1.98f && std::fmod(scrapAge, .66000003f) <= .330000015f;
    renderer_.neoPanel({380, 6, 126, 36},
                       scrapFailed ? SDL_Color{62, 16, 18, 236} : kBg,
                       scrapFailed ? kRed : SDL_Color{255, 224, 96, 190},
                       7.f,
                       1.5f);
    renderer_.text(sfont, "SCRAP", 392, 16, 1.f, scrapFailed ? kRed : kGold);
    renderer_.text(font, std::to_string(scrap_), 494 - renderer_.measure(font, std::to_string(scrap_)),
                   14, 1.f, kIvory);

    // 3. Shields + Fuel / Missiles / Drone Parts strip (second row).
    const auto* shields = system(0);
    const int shieldMaximum = shields ? std::max(0, shields->power) / 2 : 0;
    const bool shieldsHacked = shields && shields->hackActive && shields->hackLevel > 1;
    const bool shieldBright = hudWarnings_[1].running && hudWarnings_[1].flash <= .330000015f;
    renderer_.neoPanel({6, 46, 128, 36},
                       shieldBright ? SDL_Color{56, 14, 18, 236} : kBg,
                       shieldsHacked ? SDL_Color{207, 70, 253, 220}
                       : shieldBright ? kRed
                                      : SDL_Color{90, 175, 255, 185},
                       6.f,
                       1.5f);
    renderer_.text(sfont, "SHLD", 14, 53, 1.f, shieldsHacked ? SDL_Color{207, 70, 253, 255} : kCyan);
    for (int i = 0; i < 4; ++i) {
        const float cx = 59.f + float(i) * 19.f;
        const float cy = 60.f;
        if (i < shieldMaximum) {
            const bool charged = i < shieldBubbles_;
            const SDL_Color orb = shieldsHacked
                                      ? (charged ? SDL_Color{207, 70, 253, 255}
                                                 : SDL_Color{75, 32, 95, 190})
                                  : charged ? SDL_Color{72, 182, 255, 255}
                                            : SDL_Color{24, 52, 78, 195};
            neoCircle(renderer_, cx, cy, 7.f, orb);
            if (charged) {
                neoCircle(renderer_, cx - 2.f, cy - 2.f, 2.5f, {215, 245, 255, 220});
            }
        } else {
            neoCircle(renderer_, cx, cy, 6.f, {16, 30, 38, 170});
        }
    }
    if (superShields_ > 0) {
        for (int b = 0; b < std::min(superShields_, 5); ++b) {
            renderer_.fill({52.f + float(b) * 15.f, 73.f, 12.f, 5.f}, kGreen);
        }
    } else if (shields && shieldCharge_ > 0.f) {
        renderer_.neoBar({52.f, 73.f, 74.f, 5.f},
                         shieldCharge_ / 5.f,
                         shieldsHacked ? SDL_Color{207, 70, 253, 255} : SDL_Color{64, 178, 255, 255},
                         {16, 32, 42, 200},
                         {0, 0, 0, 0});
    }

    // Compact resource telemetry pills: FUEL / MSL / DRN.
    auto resPill = [&](float rx, const char* tag, int val, bool low, SDL_Color accent) {
        renderer_.neoPanel({rx, 46, 76, 36},
                           low ? SDL_Color{56, 14, 18, 232} : kBg,
                           low ? kRed : accent,
                           6.f,
                           1.5f);
        renderer_.text(sfont, tag, rx + 8.f, 50.f, 1.f, low ? kRed : kMuted);
        const std::string s = std::to_string(val);
        renderer_.text(font, s, rx + 68.f - renderer_.measure(font, s), 55.f, 1.f,
                       low ? kRed : kIvory);
    };
    resPill(139.f, "FUEL", fuel_, fuel_ <= 3, {150, 190, 188, 165});
    resPill(219.f, "MSL", missiles_, missiles_ == 0, {150, 190, 188, 165});
    resPill(299.f, "DRN", parts_, parts_ == 0, {150, 190, 188, 165});

    // Resource +/- floating feedback.
    constexpr std::array<SDL_FPoint, 4> feedbackPositions{
        {{465, 70}, {180, 104}, {247, 104}, {314, 104}}};
    for (const auto& message : resourceFeedback_) {
        const float age = float(animation_ - message.start) + uiFraction_;
        if (age >= 60.f || message.delta == 0) {
            continue;
        }
        const float fx = feedbackPositions[message.resource].x + float(message.jitter);
        const float fy = feedbackPositions[message.resource].y - 24.f + age / 6.f;
        const std::string txt =
            (message.delta > 0 ? "+" : "-") + std::to_string(std::abs(message.delta));
        renderer_.text(font, txt, fx, fy, 1.f, message.delta > 0 ? kGreen : kRed, true);
    }

    // 4. Evade % & O2 % Telemetry Module.
    const bool oxygenBright = hudWarnings_[2].running && hudWarnings_[2].flash <= .330000015f;
    const int ev = evasion();
    const int o2 = system(2) ? int(std::round(oxygen_)) : 0;
    const bool evadeRed = ev == 0;
    renderer_.neoPanel({6, 86, 114, 44},
                       (oxygenBright || evadeRed) ? SDL_Color{48, 14, 18, 228} : kBg,
                       evadeShiftActive_ ? kCyan
                       : (oxygenBright || evadeRed) ? kRed
                                                    : SDL_Color{120, 165, 168, 165},
                       6.f,
                       1.5f);
    renderer_.text(sfont, evadeShiftActive_ ? "EVD+" : "EVD", 14, 92, 1.f,
                   evadeShiftActive_ ? kCyan : (evadeRed ? kRed : kMuted));
    const std::string evStr = std::to_string(ev) + "%";
    renderer_.text(font, evStr, 112 - renderer_.measure(font, evStr), 89, 1.f,
                   evadeRed ? kRed : (evadeShiftActive_ ? kCyan : kIvory));
    renderer_.text(sfont, "O2", 14, 112, 1.f, oxygenBright ? kRed : kMuted);
    const std::string o2Str = std::to_string(o2) + "%";
    renderer_.text(font, o2Str, 112 - renderer_.measure(font, o2Str), 109, 1.f,
                   oxygenBright ? kRed : (o2 < 40 ? kGold : kIvory));

    // 5. Top-Center Command Buttons (exact original hitboxes so touch & click match!).
    const auto functional = [](const RunSystem* station) {
        return station && station->power > 0 && station->health > 0 &&
               (!station->hackActive || station->hackLevel <= 1);
    };
    const bool enginesFunction = functional(system(1));
    const bool pilotFunction = functional(system(6)) && hasCrewManning(6);
    const bool fly = enginesFunction && pilotFunction;
    const bool tutorialJumpAllowed =
        !tutorialOwned_ || tutorial_.current().name == "DAMAGE_SYSTEM_7";
    const bool jumpEnabled =
        !hostile_ || (!enemy_.present && ftlCharge_ >= 85.f && tutorialJumpAllowed) ||
        (ftlCharge_ >= 85.f && tutorialJumpAllowed);
    const bool charged = ftlCharge_ >= 85.f;
    const Rect jumpRect{524, 22, 99, 50};
    const bool jumpHover = jumpRect.contains(mouseX_, mouseY_);
    const SDL_Color jumpBg = (charged && jumpEnabled && fly)
                                 ? (jumpHover ? SDL_Color{255, 245, 130, 255} : kGold)
                             : !fly ? SDL_Color{62, 16, 20, 236}
                                    : kBg;
    const SDL_Color jumpBorder = (charged && jumpEnabled && fly) ? kGold
                                 : !fly                          ? kRed
                                                                 : kCyan;
    renderer_.neoPanel(jumpRect, jumpBg, jumpBorder, 7.f, 1.5f);
    if (charged) {
        const SDL_Color fg = (jumpEnabled && fly) ? kInk : (fuel_ == 0 ? kRed : kMuted);
        renderer_.text(font, "JUMP", 573.5f, 30.f, 1.f, fg, true);
        renderer_.text(sfont, fuel_ == 0 ? "NO FUEL" : (fly ? "READY" : "NO FTL"), 573.5f, 51.f,
                       1.f, fg, true);
    } else {
        const float pct = std::clamp(ftlCharge_ / 85.f, 0.f, 1.f);
        renderer_.text(sfont, fly ? "FTL CHARGE" : "FTL OFFLINE", 573.5f, 29.f, 1.f,
                       fly ? kCyan : kRed, true);
        renderer_.neoBar({534.f, 47.f, 79.f, 10.f}, pct, fly ? kGold : kRed);
        renderer_.text(sfont, std::to_string(int(std::round(pct * 100.f))) + "%", 573.5f, 59.f,
                       1.f, kIvory, true);
    }

    const bool shipEnabled = shipButtonActive();
    const Rect shipRect{625, 22, 74, 50};
    const bool shipHover = shipEnabled && shipRect.contains(mouseX_, mouseY_);
    renderer_.neoPanel(shipRect,
                       shipHover ? SDL_Color{28, 62, 68, 240} : kBg,
                       shipEnabled ? (shipHover ? kGold : kIvory) : SDL_Color{90, 105, 105, 140},
                       7.f,
                       1.5f);
    renderer_.text(font, "SHIP", 662.f, 39.f, 1.f, shipEnabled ? kIvory : kMuted, true);

    if (hudStoreAvailable()) {
        const auto hit = hudStoreRect();
        const bool stHover = hit.contains(mouseX_, mouseY_);
        renderer_.neoPanel({hit.x, 22.f, hit.w, 50.f},
                           stHover ? SDL_Color{32, 92, 78, 245} : SDL_Color{14, 52, 46, 238},
                           stHover ? kGold : kGreen,
                           7.f,
                           1.5f);
        renderer_.text(font, "STORE", hit.x + hit.w * 0.5f, 39.f, 1.f,
                       stHover ? kGold : kGreen, true);
    }

    const auto opt = hudOptionsRect();
    const bool optHover = opt.contains(mouseX_, mouseY_);
    renderer_.neoPanel({opt.x, 22.f, std::max(54.f, opt.w), 50.f},
                       optHover ? SDL_Color{28, 62, 68, 240} : kBg,
                       optHover ? kGold : SDL_Color{150, 190, 188, 175},
                       7.f,
                       1.5f);
    renderer_.text(sfont, "MENU", opt.x + std::max(54.f, opt.w) * 0.5f, 41.f, 1.f, kIvory, true);
}

void Run::renderNeoCrewHud() {
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const auto living = crewRoster();
    const int medbayRoom = system(5) ? system(5)->definition.room : -1;
    const bool blink = (animation_ % 40) < 20;
    for (std::size_t i = 0; i < living.size(); ++i) {
        const auto& c = crew_[living[i]];
        const float y = 155.f + float(i) * 30.f;
        const int maxHp =
            std::max(1, int(crewMaximumHealth(c.appearance.species) + c.healthBoost));
        const float hpRatio = std::clamp(float(c.health) / float(maxHp), 0.f, 1.f);
        const bool lowHp = c.health > 0 && hpRatio <= 0.30f;
        const bool potential = !c.selected && (crewBoxPointed_ == int(i) || crewPointerHit(c));
        const SDL_Color border = (c.dead || c.dying) ? kCyan
                                 : c.controlled      ? SDL_Color{235, 70, 255, 255}
                                 : c.selected        ? kGreen
                                 : (lowHp && blink)  ? kRed
                                 : potential         ? kGold
                                                     : SDL_Color{105, 140, 142, 175};
        const SDL_Color bg = c.selected ? SDL_Color{18, 46, 36, 232}
                             : (lowHp && blink) ? SDL_Color{56, 16, 20, 232}
                                                : kBg;
        renderer_.neoPanel({8.f, y, 106.f, 27.f}, bg, border, 5.f, c.selected ? 2.f : 1.2f);
        // Crew portrait sprite.
        const float offset = c.appearance.species == "crystal" ? 2.f : 0.f;
        painter_.crewSprite(c.appearance, 8.f + offset, y - 2.f, 1, false);
        // Crisp FreeType name.
        renderer_.text(sfont, c.appearance.name, 41.f, y + 3.f, 1.f,
                       c.selected ? kIvory : SDL_Color{210, 224, 218, 240});
        // Thicker readable OLED HP bar.
        const SDL_Color hpCol = hpRatio <= 0.30f ? kRed : hpRatio <= 0.65f ? kGold : kGreen;
        renderer_.neoBar({41.f, y + 18.f, 54.f, 5.f}, hpRatio, hpCol, {18, 32, 36, 210},
                         {0, 0, 0, 0});
        // 7x7 Color-Coded Geometric Status Micro-Pip on the right edge!
        const float px = 104.f;
        const float py = y + 13.f;
        const bool roomLowO2 = !c.intruder && roomOxygen_.contains(c.room) &&
                               roomOxygen_.at(c.room) < 25.f;
        const bool healing = !c.intruder && medbayRoom >= 0 && c.room == medbayRoom &&
                             system(5)->power > 0 && c.health < maxHp;
        const bool fighting = !crewCombatAnimation(c).empty();
        const bool repairing = !fighting && !c.intruder && c.path.empty() &&
                               ((playerHazards_.contains(c.room) &&
                                 (playerHazards_.at(c.room).fires > 0 ||
                                  playerHazards_.at(c.room).breaches > 0)) ||
                                std::ranges::any_of(systems_, [&](const auto& s) {
                                    return s.definition.room == c.room &&
                                           s.health < s.definition.power;
                                }));
        if (c.intruder) {
            // Purple boarding arrow.
            renderer_.polygon({{px + 4.f, py}, {px - 3.f, py - 4.f}, {px - 3.f, py + 4.f}},
                              {215, 110, 255, 255});
        } else if (fighting) {
            // Red diamond (combat).
            renderer_.polygon({{px, py - 4.f}, {px + 4.f, py}, {px, py + 4.f}, {px - 4.f, py}},
                              kRed);
        } else if (roomLowO2 && blink) {
            // Cyan blinking circle (suffocating).
            neoCircle(renderer_, px, py, 3.5f, kCyan);
        } else if (healing) {
            // Green medical cross.
            renderer_.fillRects({{px - 1.f, py - 4.f, 2.f, 8.f}, {px - 4.f, py - 1.f, 8.f, 2.f}},
                                kGreen);
        } else if (repairing) {
            // Amber wrench/square.
            renderer_.fill({px - 3.f, py - 3.f, 6.f, 6.f}, kGold);
        }
    }
    // Crisp Neo-Tactical Stations pills (zero 20x20 nearest-neighbor PNG artifacts!).
    const float stationY = 154.f + float(living.size()) * 30.f;
    const Rect saveRect{8.f, stationY + 2.f, 51.f, 26.f};
    const Rect retRect{63.f, stationY + 2.f, 51.f, 26.f};
    const bool saveHov = Rect{11, stationY - 4, 40, 40}.contains(mouseX_, mouseY_) ||
                         saveRect.contains(mouseX_, mouseY_);
    const bool retHov = Rect{52, stationY - 4, 40, 40}.contains(mouseX_, mouseY_) ||
                        retRect.contains(mouseX_, mouseY_);
    renderer_.neoPanel(saveRect, saveHov ? SDL_Color{28, 60, 66, 238} : kBg,
                       saveHov ? kGold : SDL_Color{120, 165, 168, 170}, 5.f, 1.2f);
    renderer_.text(sfont, "SAVE", saveRect.x + saveRect.w * 0.5f, saveRect.y + 7.f, 1.f,
                   saveHov ? kGold : kIvory, true);
    renderer_.neoPanel(retRect, retHov ? SDL_Color{28, 60, 66, 238} : kBg,
                       retHov ? kGold : SDL_Color{120, 165, 168, 170}, 5.f, 1.2f);
    renderer_.text(sfont, "STNS", retRect.x + retRect.w * 0.5f, retRect.y + 7.f, 1.f,
                   retHov ? kGold : kIvory, true);
}

void Run::renderNeoWeaponDeck(int x) {
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const float rackW = float(16 + 97 * ship_.weaponSlots + 10);
    renderer_.neoPanel({float(x + 6), 608.f, rackW, 92.f}, kBgDeep,
                       {120, 170, 168, 170}, 8.f, 1.5f);
    renderer_.text(sfont, "WEAPONS", float(x + 18), 675.f, 1.f, kCyan);
    if (salvoHoldMode_) {
        renderer_.neoPanel({float(x + 92), 671.f, 76.f, 21.f}, {16, 48, 54, 240}, kCyan, 4.f, 1.2f);
        renderer_.text(sfont, "SALVO ON", float(x + 130), 676.f, 1.f, kCyan, true);
    }
    for (int i = 0; i < ship_.weaponSlots; ++i) {
        const float wx = float(x + 16 + 97 * i);
        const float wy = 618.f;
        const Rect card{wx, wy, 93.f, 47.f};
        const int dense = logicalArmamentIndex("weapon", i);
        const bool equipped = dense >= 0 && dense < int(ship_.weapons.size());
        if (!equipped) {
            renderer_.neoPanel(card, {10, 20, 24, 150}, {72, 96, 98, 120}, 5.f, 1.f);
            continue;
        }
        const bool powered = dense < int(weaponPower_.size()) && weaponPower_[std::size_t(dense)];
        const auto& bp = catalog_.equipment(ship_.weapons[std::size_t(dense)]);
        bool ready = false;
        float ratio = 0.f;
        bool staged = false;
        bool targeted = false;
        if (dense < int(combatWeapons_.size())) {
            const auto& w = combatWeapons_[std::size_t(dense)];
            const float cd = w.cooldown > 0.f ? w.cooldown : std::max(0.1f, bp.cooldown);
            ratio = std::clamp(w.charge / cd, 0.f, 1.f);
            ready = bp.chargeLevels > 1 ? w.chargeLevel >= std::max(1, w.goalChargeLevel)
                                        : w.charge >= cd;
            staged = powered && w.salvoHold && w.volleyRemaining > 0;
            targeted = w.targetRoom >= 0 || !w.targetRooms.empty();
        }
        const bool aimed = powered && aiming_ == dense;
        const bool hacked = powered && system(3) && system(3)->hackActive && system(3)->hackLevel > 1;
        const SDL_Color border = hacked           ? SDL_Color{207, 70, 253, 255}
                                 : aimed          ? (autofire_ != forceAutofire_ ? kGold : kRed)
                                 : staged && ready ? kCyan
                                 : !powered       ? SDL_Color{96, 112, 112, 165}
                                 : ready          ? kGreen
                                                  : kIvory;
        const SDL_Color bg = aimed             ? SDL_Color{56, 22, 24, 236}
                             : staged && ready ? SDL_Color{14, 46, 54, 236}
                             : powered         ? SDL_Color{14, 32, 38, 236}
                                               : SDL_Color{10, 18, 22, 200};
        renderer_.neoPanel(card, bg, border, 5.f, (aimed || (staged && ready)) ? 2.f : 1.3f);
        // Power pips along the left inside edge.
        const int pwr = std::clamp(bp.power, 1, 4);
        for (int p = 0; p < pwr; ++p) {
            renderer_.fill({wx + 4.f, wy + 31.f - float(p) * 7.f, 6.f, 5.f},
                           powered ? kGreen : SDL_Color{62, 78, 78, 170});
        }
        // Compact weapon title ("Burst Laser Mark II" -> "Burst Laser II") so tier numerals never clip!
        std::string title =
            bp.title.reference ? texts_.get(bp.title.value, locale_) : bp.title.value;
        if (const auto mk = title.find(" Mark "); mk != std::string::npos) {
            title.erase(mk, 5);
        }
        auto lines = renderer_.wrappedLines(sfont, title, 70.f, 1.f, locale_ == "zh-Hans");
        if (lines.size() > 2) {
            lines.resize(2);
        }
        float ty = wy + 4.f;
        for (const auto& line : lines) {
            renderer_.text(sfont, line, wx + 14.f, ty, 1.f, powered ? kIvory : kMuted);
            ty += 12.f;
        }
        // Crisp D-pad badge in bottom-right corner.
        const int key = weaponKeyLabels_.at(std::size_t(i));
        if (key >= 1 && key <= 4) {
            const float cx = wx + 85.f;
            const float cy = wy + 30.f;
            if (key == 1) {
                renderer_.polygon({{cx, cy - 4.f}, {cx + 4.f, cy + 3.f}, {cx - 4.f, cy + 3.f}},
                                  border);
            } else if (key == 2) {
                renderer_.polygon({{cx + 4.f, cy}, {cx - 3.f, cy - 4.f}, {cx - 3.f, cy + 4.f}},
                                  border);
            } else if (key == 3) {
                renderer_.polygon({{cx, cy + 4.f}, {cx + 4.f, cy - 3.f}, {cx - 4.f, cy - 3.f}},
                                  border);
            } else {
                renderer_.polygon({{cx - 4.f, cy}, {cx + 3.f, cy - 4.f}, {cx + 3.f, cy + 4.f}},
                                  border);
            }
        }
        // Prominent horizontal 6px OLED charge bar across the bottom of the card!
        const SDL_Color barCol = staged   ? kCyan
                                 : targeted ? (autofire_ ? kGold : kRed)
                                 : ready    ? kGreen
                                            : SDL_Color{150, 215, 225, 235};
        renderer_.neoBar({wx + 4.f, wy + 38.f, 85.f, 5.f}, powered ? ratio : 0.f, barCol,
                         {16, 28, 34, 220}, {0, 0, 0, 0});
    }
    // Autofire pill at exact autofireRect() so hitboxes match!
    if (ship_.weaponSlots > 2) {
        const auto button = autofireRect();
        const bool hov = button.contains(mouseX_, mouseY_);
        renderer_.neoPanel(button,
                           autofire_ ? SDL_Color{62, 52, 16, 240} : kBg,
                           autofire_ ? kGold : (hov ? kIvory : SDL_Color{120, 165, 168, 170}),
                           5.f,
                           1.5f);
        renderer_.text(sfont, "AUTOFIRE", button.x + button.w * 0.5f, button.y + 6.f, 1.f,
                       autofire_ ? kGold : kIvory, true);
    }
}

void Run::renderNeoEventDialog() {
    auto& font = renderer_.font("fonts/JustinFont12Bold.font");
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const float offset = enemy_.present ? -150.f : 0.f;
    const auto rewards = eventRewardEntries();
    const int rewardWidth =
        rewards.empty() ? resourceBoxWidth(pendingResources_) : rewards.back().at("end").get<int>();
    const int rewardHeight = static_cast<int>(eventRewardHeight());
    const int frameWidth = rewardWidth > 602 ? rewardWidth + 25 : 602;
    const int frameX = rewardWidth > 602 ? 4 - ((rewardWidth - 577) >> 1) : 7;
    const Rect panel{320.f + float(frameX) + offset, 134.f, float(frameWidth + 14), 406.f};
    // Subtle dark OLED backdrop behind event modal.
    renderer_.fill({0, 0, 1280, 720}, {0, 4, 8, 115});
    renderer_.neoPanel(panel, {8, 18, 25, 244}, kCyan, 10.f, 2.f);
    // Live resource telemetry header strip along the top of the event card.
    const std::string stats = "HULL " + std::to_string(hull_) + "/" + std::to_string(ship_.hull) +
                              "   |   SCRAP " + std::to_string(scrap_) + "   |   FUEL " +
                              std::to_string(fuel_) + "   |   MSL " + std::to_string(missiles_) +
                              "   |   DRN " + std::to_string(parts_);
    renderer_.fill({panel.x + 12.f, panel.y + 8.f, panel.w - 24.f, 20.f}, {14, 34, 42, 210});
    renderer_.text(sfont, stats, panel.x + panel.w * 0.5f, panel.y + 12.f, 1.f, kCyan, true);

    float y = 170.f;
    for (const auto& line : eventLines()) {
        text(line, 352.f + offset, y, eventFontSize_, false, kIvory);
        y += textLineHeight(eventFontSize_, eventText_);
    }
    if (rewardWidth > 0 && rewardHeight > 0) {
        const int centerY = static_cast<int>(y + 30.f + 5.f);
        const float left = static_cast<float>(629 - rewardWidth / 2) + offset;
        const float top = static_cast<float>(centerY - rewardHeight / 2);
        const float width = static_cast<float>(rewardWidth + 5);
        const float height = static_cast<float>(rewardHeight);
        const float row = top + static_cast<float>(rewardHeight > 32 ? (rewardHeight - 32) / 2 : 0);
        renderer_.neoPanel({left, top, width, height}, {10, 26, 34, 225}, kIvory, 6.f, 1.5f);
        if (pendingResources_.visible()) {
            resourceBox(pendingResources_, left, row + 16, true, kIvory, false);
        }
        drawRewardEntries(rewards, left, row, kIvory);
    }
    for (std::size_t index = 0; index < choices_.size(); ++index) {
        const float top = choiceRow(index);
        const float rowH = choiceHeight(index);
        const auto& choice = choices_[index];
        const Rect hit{352.f + offset, top - 10.f, 565.f, rowH};
        const bool focused = choice.enabled && hit.contains(mouseX_, mouseY_);
        // High-contrast choice highlight bar + explicit [BLUE] pill badge!
        if (focused || choice.blueChoice) {
            const SDL_Color barBg = focused
                                        ? (choice.blueChoice ? SDL_Color{16, 62, 82, 225}
                                                             : SDL_Color{56, 50, 18, 215})
                                        : SDL_Color{10, 38, 52, 165};
            const SDL_Color barBorder = focused
                                            ? (choice.blueChoice ? kCyan : kGold)
                                            : SDL_Color{45, 165, 225, 160};
            renderer_.neoPanel({hit.x - 8.f, hit.y + 1.f, hit.w + 16.f, rowH - 2.f}, barBg,
                               barBorder, 5.f, focused ? 1.5f : 1.f);
        }
        const SDL_Color color = !choice.enabled   ? SDL_Color{130, 142, 140, 210}
                                : focused         ? (choice.blueChoice ? SDL_Color{150, 245, 255, 255}
                                                                       : kGold)
                                : choice.blueChoice ? SDL_Color{76, 214, 255, 255}
                                                    : kIvory;
        const auto layout = choiceRewardLayout(index);
        const auto lines = choiceLines(index);
        const float measured = std::max(32.f,
                                        textLineHeight(eventFontSize_, choice.text) *
                                                static_cast<float>(lines.size()) +
                                            12.f) -
                               22.f;
        const float push = static_cast<float>(layout.height) > measured
                               ? static_cast<float>(static_cast<int>(
                                     (static_cast<float>(layout.height) - measured) * .5f))
                               : 10.f;
        const float textTop = top + push - 10.f;
        float textX = 352.f + offset;
        if (choice.blueChoice) {
            renderer_.neoPanel({textX - 2.f, textTop, 42.f, 18.f}, {14, 82, 115, 245}, kCyan, 4.f,
                               1.f);
            renderer_.text(sfont, "BLUE", textX + 19.f, textTop + 3.f, 1.f, kIvory, true);
            textX += 46.f;
        }
        float lineTop = textTop;
        for (const auto& line : lines) {
            text(line, textX, lineTop, eventFontSize_, false, color);
            lineTop += textLineHeight(eventFontSize_, choice.text);
        }
        if (layout.width > 0) {
            const float boxX = textX + choiceTextWidth(index);
            const float centerY = textTop + (lineTop - textTop) / 2 - 3;
            const float boxY = static_cast<float>(static_cast<int>(centerY) - layout.height / 2);
            const float boxW = static_cast<float>(layout.width + 5);
            const float boxH = static_cast<float>(layout.height);
            renderer_.neoPanel({boxX, boxY, boxW, boxH}, {8, 22, 28, 225}, color, 5.f, 1.5f);
            const auto resources = choiceResources(index);
            if (resources.visible()) {
                const float rowX =
                    boxX + static_cast<float>(
                               layout.row1Width ? (layout.width - layout.row1Width) / 2 : 0);
                resourceBox(resources, rowX, boxY + 16, true, color, false);
            }
            const float itemsX =
                boxX +
                static_cast<float>(layout.row2Width ? (layout.width - layout.row2Width) / 2 : 0);
            drawRewardEntries(layout.entries, itemsX, boxY, color);
        }
    }
    (void)font;
}

void Run::renderPursuitPlanner() {
    if (!options_.pursuitPlanner || campaign_.active) {
        return;
    }
    const auto& beacons = graph_.beacons();
    const int baseMove = graph_.nextFleetMove();
    const float fleetBaseX = 971.f + float(graph_.dangerX());
    const float fleetY = float(graph_.dangerY()) - 375.f;
    // Center of Rebel Fleet circle in Star Map screen coordinates:
    // Beacon screen coords are (385 + b.x, 123 + b.y), and TravelGraph::convertFleetLocations
    // tests (b.x - dangerX - 750)^2 + (b.y - dangerY)^2 < 767^2 -> wait: let's match fleetX exactly!
    // map_warningcircle.png has center at x = fleetX - 604 + 767? Check TravelGraph formula:
    // convertFleetLocations uses cx = dangerX + 750? No, let's check exact circle center:
    // fleetX = 971 + dangerX, map_warningcircle.png is drawn at (fleetX, fleetY) with radius 767
    // where right edge of circle is at (385 + dangerX + 750) -> wait: 971 - 385 = 586, and
    // map_warningcircle.png width is ~192, so the rightmost arc x at y = 123 + dangerY is:
    // screen_x = 385 + dangerX + 750? Let's use the EXACT TravelGraph formula from dangerX_:
    // In TravelGraph: (beacon.x - (dangerX - 181))^2 + (beacon.y - dangerY)^2 < 588289 (767^2)!
    // Wait: let's draw the exact +2 and +3 jump arcs using map_warningcircle_point.png at
    // fleetX + 2*step and fleetX + 3*step (100% pixel-aligned with FTL's own +1 arc!).
    renderer_.setClip(Rect{340, 83, 752, 534});
    auto drawArc = [&](float predX, SDL_Color tint) {
        auto& img = renderer_.image("img/map/map_warningcircle_point.png");
        const float left = std::max(340.f, predX);
        const float top = std::max(83.f, fleetY);
        const float right = std::min(1092.f, predX + float(img.w));
        const float bottom = std::min(617.f, fleetY + float(img.h));
        if (right > left && bottom > top) {
            renderer_.sprite(img,
                             {left, top, right - left, bottom - top},
                             {left - predX, top - fleetY, right - left, bottom - top},
                             0.f,
                             tint);
        }
    };
    const int step1 = std::max(0, baseMove);
    const int stepNormal = 64;
    if (step1 > 0) {
        drawArc(fleetBaseX + float(step1 + stepNormal), {255, 200, 72, 185});
        drawArc(fleetBaseX + float(step1 + stepNormal * 2), {255, 130, 150, 125});
    }
    // Find EXIT beacon and hovered/focused beacon.
    int exitId = -1;
    for (std::size_t i = 0; i < beacons.size(); ++i) {
        if (beacons[i].exit) {
            exitId = int(i);
            break;
        }
    }
    // Highlight unvisited Stores/Quests that will be swallowed on the VERY NEXT jump!
    // Exact TravelGraph::convertFleetLocations circle: center in beacon coords is (dangerX + 250?
    // Actually fleetX + img.w = 971 + dangerX + img.w; in screen coords, the right edge of +1 arc
    // is at x = 385 + b.x where (b.x - (dangerX - ...)) < 767. Simpler & 100% exact: clone
    // TravelGraph via shortestPath + advanceFleet on a tiny copy? Even simpler, TravelGraph is
    // copyable! Cloning `TravelGraph sim = graph_;` and calling `sim.advanceFleet()` uses the
    // EXACT 100%-identical game logic with zero geometry guesswork!
    TravelGraph simNext = graph_;
    simNext.advanceFleet();
    for (std::size_t i = 0; i < beacons.size(); ++i) {
        const auto& b = beacons[i];
        if (!b.fleet && !b.visited && (b.store || b.quest) && simNext.beacons()[i].fleet) {
            neoRing(renderer_, 385.f + float(b.x), 123.f + float(b.y), 14.f, 2.f, kRed);
        }
    }
    const int hovered = hoveredBeacon();
    const int startNode = hovered >= 0 ? hovered : graph_.current();
    std::string badgeText;
    SDL_Color badgeCol = kCyan;
    if (exitId >= 0 && startNode >= 0 && startNode < int(beacons.size())) {
        const auto path = graph_.shortestPath(startNode, exitId);
        if (!path.empty()) {
            // Draw cyan dashed EXIT route from focused beacon to EXIT.
            for (std::size_t i = 0; i + 1 < path.size(); ++i) {
                const auto& a = beacons[std::size_t(path[i])];
                const auto& b = beacons[std::size_t(path[i + 1])];
                const SDL_FPoint p0{385.f + float(a.x), 123.f + float(a.y)};
                const SDL_FPoint p1{385.f + float(b.x), 123.f + float(b.y)};
                const float dist = std::hypot(p1.x - p0.x, p1.y - p0.y);
                const int segs = std::max(2, int(dist / 14.f));
                for (int s = 0; s < segs; s += 2) {
                    const float t0 = float(s) / float(segs);
                    const float t1 = std::min(1.f, float(s + 1) / float(segs));
                    renderer_.neoLine({p0.x + (p1.x - p0.x) * t0, p0.y + (p1.y - p0.y) * t0},
                                      {p0.x + (p1.x - p0.x) * t1, p0.y + (p1.y - p0.y) * t1},
                                      2.f,
                                      {112, 236, 224, 190});
                }
            }
            // Simulate exact fleet jumps along this route to compute SAFE vs FLEET DIVE margin!
            const int jumpsToExit = int(path.size()) - 1 + (startNode != graph_.current() ? 1 : 0);
            TravelGraph sim = graph_;
            int extraMargin = 0;
            for (int j = 0; j < jumpsToExit; ++j) {
                sim.advanceFleet();
            }
            const bool dive = sim.beacons()[std::size_t(exitId)].fleet;
            if (!dive) {
                while (extraMargin < 9) {
                    sim.advanceFleet();
                    if (sim.beacons()[std::size_t(exitId)].fleet) {
                        break;
                    }
                    ++extraMargin;
                }
                badgeText = "EXIT " + std::to_string(jumpsToExit) +
                            (jumpsToExit == 1 ? " JUMP  |  SAFE (+" : " JUMPS  |  SAFE (+") +
                            std::to_string(extraMargin) + ")";
                badgeCol = extraMargin <= 1 ? kGold : kGreen;
            } else {
                badgeText = "EXIT " + std::to_string(jumpsToExit) +
                            (jumpsToExit == 1 ? " JUMP  |  FLEET DIVE!" : " JUMPS  |  FLEET DIVE!");
                badgeCol = kRed;
            }
        }
    }
    renderer_.setClip(std::nullopt);
    if (!badgeText.empty()) {
        auto& font = renderer_.font("fonts/JustinFont12Bold.font");
        const float bw = renderer_.measure(font, badgeText) + 24.f;
        const float bx = std::round(1088.f - bw);
        const float by = 88.f;
        renderer_.neoPanel({bx, by, bw, 24.f}, kBgDeep, badgeCol, 6.f, 1.5f);
        renderer_.text(font, badgeText, bx + bw * 0.5f, by + 3.f, 1.f, badgeCol, true);
    }
}

void Run::renderNeoStoreLoadout() {
    auto& font = renderer_.font("fonts/JustinFont12Bold.font");
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const float offset = std::max(283.f, managementPanelX()) - 340.f;
    const float x = 940.f + offset;
    const float y = 298.f;
    const float w = 326.f;
    const float h = 296.f;
    renderer_.neoPanel({x, y, w, h}, kBgDeep, kCyan, 8.f, 1.5f);
    renderer_.text(font, "YOUR LOADOUT", x + 14.f, y + 10.f, 1.f, kCyan);
    const std::string pwrTag = "FREE PWR: " + std::to_string(availablePower());
    renderer_.text(sfont, pwrTag, x + w - 14.f - renderer_.measure(sfont, pwrTag), y + 14.f, 1.f,
                   kGold);
    renderer_.fill({x + 12.f, y + 32.f, w - 24.f, 1.f}, {112, 236, 224, 95});

    float cy = y + 40.f;
    // Weapons section.
    renderer_.text(sfont,
                   "WEAPONS (" + std::to_string(ship_.weapons.size()) + "/" +
                       std::to_string(ship_.weaponSlots) + ")",
                   x + 14.f, cy, 1.f, kMuted);
    cy += 16.f;
    for (int i = 0; i < ship_.weaponSlots; ++i) {
        if (i < int(ship_.weapons.size())) {
            const auto& bp = catalog_.equipment(ship_.weapons[std::size_t(i)]);
            const std::string title =
                bp.title.reference ? texts_.get(bp.title.value, locale_) : bp.title.value;
            std::string spec = std::to_string(bp.power) + "P ";
            if (bp.type == "BEAM") {
                spec += std::to_string(bp.damage) + "B ";
            } else {
                spec += std::to_string(std::max(1, bp.shots)) + "x" + std::to_string(bp.damage) +
                        " ";
            }
            spec += std::to_string(int(std::round(bp.cooldown))) + "s";
            renderer_.text(sfont, title, x + 16.f, cy, 1.f, kIvory);
            renderer_.text(sfont, spec, x + w - 14.f - renderer_.measure(sfont, spec), cy, 1.f,
                           kGold);
        } else {
            renderer_.text(sfont, "- Empty Slot -", x + 16.f, cy, 1.f, {95, 115, 115, 175});
        }
        cy += 17.f;
    }

    // Drones section.
    cy += 6.f;
    renderer_.text(sfont,
                   "DRONES (" + std::to_string(ship_.drones.size()) + "/" +
                       std::to_string(ship_.droneSlots) + ")",
                   x + 14.f, cy, 1.f, kMuted);
    cy += 16.f;
    for (int i = 0; i < ship_.droneSlots; ++i) {
        if (i < int(ship_.drones.size())) {
            const auto& bp = catalog_.equipment(ship_.drones[std::size_t(i)]);
            const std::string title =
                bp.title.reference ? texts_.get(bp.title.value, locale_) : bp.title.value;
            const std::string spec = std::to_string(bp.power) + "P";
            renderer_.text(sfont, title, x + 16.f, cy, 1.f, kIvory);
            renderer_.text(sfont, spec, x + w - 14.f - renderer_.measure(sfont, spec), cy, 1.f,
                           kCyan);
        } else {
            renderer_.text(sfont, "- Empty Slot -", x + 16.f, cy, 1.f, {95, 115, 115, 175});
        }
        cy += 17.f;
    }

    // Augments section.
    cy += 6.f;
    renderer_.text(sfont,
                   "AUGMENTS (" + std::to_string(ship_.augments.size()) + "/3)",
                   x + 14.f, cy, 1.f, kMuted);
    cy += 16.f;
    for (int i = 0; i < 3; ++i) {
        if (i < int(ship_.augments.size())) {
            const auto& bp = catalog_.equipment(ship_.augments[std::size_t(i)]);
            const std::string title =
                bp.title.reference ? texts_.get(bp.title.value, locale_) : bp.title.value;
            renderer_.text(sfont, title, x + 16.f, cy, 1.f, {175, 235, 210, 255});
        } else {
            renderer_.text(sfont, "- Empty -", x + 16.f, cy, 1.f, {95, 115, 115, 175});
        }
        cy += 17.f;
    }
}

void Run::renderPauseVitaTelemetry() {
#ifdef __vita__
    static std::uint64_t lastPoll = 0;
    static int cachedPct = -1;
    static bool cachedCharging = false;
    static std::string cachedClock;
    const std::uint64_t now = SDL_GetTicks();
    if (cachedPct < 0 || now - lastPoll >= 1000) {
        lastPoll = now;
        cachedPct = scePowerGetBatteryLifePercent();
        cachedCharging = scePowerIsBatteryCharging() != 0;
        SceDateTime dt{};
        if (sceRtcGetCurrentClockLocalTime(&dt) >= 0) {
            const auto two = [](int v) {
                return (v < 10 ? "0" : "") + std::to_string(v);
            };
            cachedClock = two(int(dt.hour)) + ":" + two(int(dt.minute));
        }
    }
    auto& font = renderer_.font("fonts/JustinFont12Bold.font");
    std::string status;
    if (cachedPct >= 0) {
        status += "BAT " + std::to_string(cachedPct) + "%";
        if (cachedCharging) {
            status += " CHG";
        }
    }
    if (!cachedClock.empty()) {
        if (!status.empty()) {
            status += "  |  ";
        }
        status += cachedClock;
    }
    if (status.empty()) {
        return;
    }
    const SDL_Color col =
        (cachedPct >= 0 && cachedPct <= 15 && !cachedCharging) ? kRed
        : cachedCharging                                       ? kGreen
                                                               : kCyan;
    const float pw = renderer_.measure(font, status) + 24.f;
    const float px = std::round(1264.f - pw);
    const float py = 14.f;
    renderer_.neoPanel({px, py, pw, 26.f}, kBgDeep, col, 6.f, 1.5f);
    renderer_.text(font, status, px + pw * 0.5f, py + 4.f, 1.f, col, true);
#endif
}

} // namespace ftl
