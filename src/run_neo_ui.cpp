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
// FTL 2 Authentic OLED Palette: Subset Games warm titanium-ivory hull plates +
// deep obsidian instrument wells + dark-teal header ink + electric status colors.
constexpr SDL_Color kPlateOuter{10, 14, 18, 255};
constexpr SDL_Color kPlateIvory{218, 226, 214, 252};
constexpr SDL_Color kPlateSteel{136, 150, 148, 245};
constexpr SDL_Color kWellDark{14, 20, 24, 246};
constexpr SDL_Color kWellDeep{10, 15, 19, 250};
constexpr SDL_Color kWellHover{24, 38, 44, 252};
constexpr SDL_Color kInkDark{18, 36, 40, 255};
constexpr SDL_Color kTextIvory{238, 244, 232, 255};
constexpr SDL_Color kTextMuted{148, 164, 162, 230};
constexpr SDL_Color kFtlGreen{92, 244, 114, 255};
constexpr SDL_Color kFtlShield{72, 184, 255, 255};
constexpr SDL_Color kFtlGold{248, 212, 76, 255};
constexpr SDL_Color kFtlAmber{255, 152, 52, 255};
constexpr SDL_Color kFtlRed{255, 76, 76, 255};
constexpr SDL_Color kFtlCyan{112, 236, 242, 255};
constexpr SDL_Color kFtlHack{207, 70, 253, 255};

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

void drawOutlinedBox(Renderer& renderer, Rect box, SDL_Color color) {
    renderer.fillRects({{box.x, box.y, box.w, 1.f},
                        {box.x, box.y + box.h - 1.f, box.w, 1.f},
                        {box.x, box.y + 1.f, 1.f, std::max(0.f, box.h - 2.f)},
                        {box.x + box.w - 1.f, box.y + 1.f, 1.f, std::max(0.f, box.h - 2.f)}},
                       color);
}

std::string compactArmamentTitle(std::string title) {
    if (const auto pos = title.find(" Mark "); pos != std::string::npos) {
        title.replace(pos, 6, " ");
    }
    if (const auto pos = title.find(" Mk."); pos != std::string::npos) {
        title.replace(pos, 4, " ");
    }
    return title;
}

const char* subsysShortTag(int id) {
    switch (id) {
    case 6:
        return "PLT";
    case 7:
        return "SNS";
    case 8:
        return "DRS";
    case 12:
        return "BAT";
    default:
        return "SYS";
    }
}

const char* abilityShortTag(int id) {
    switch (id) {
    case 10:
        return "CLK";
    case 11:
        return "ART";
    case 14:
        return "MND";
    case 15:
        return "HCK";
    default:
        return "ACT";
    }
}
} // namespace

// ---------------------------------------------------------------------------
// Single-Source-of-Truth Layout Helpers (Neo-Tactical FTL 2 vs Classic)
// ---------------------------------------------------------------------------

Rect Run::hudJumpRect() const {
    if (neoUi()) {
        return {508, 8, 108, 36};
    }
    return {524, 22, 99, 50};
}

Rect Run::hudShipRect() const {
    if (neoUi()) {
        return {620, 8, 60, 36};
    }
    return {625, 22, 74, 55};
}

Rect Run::crewSlotRect(std::size_t index) const {
    if (neoUi()) {
        return {8.f, 148.f + float(index) * 32.f, 108.f, 28.f};
    }
    return {10.f, 155.f + float(index) * 30.f, 86.f, 27.f};
}

Rect Run::stationButtonRect(bool save, std::size_t crewCount) const {
    if (neoUi()) {
        const float y = 148.f + float(crewCount) * 32.f + 4.f;
        return save ? Rect{8.f, y, 52.f, 24.f} : Rect{64.f, y, 52.f, 24.f};
    }
    const float stationY = 154.f + float(crewCount) * 30.f;
    return save ? Rect{11.f, stationY - 4.f, 40.f, 40.f}
                : Rect{52.f, stationY - 4.f, 40.f, 40.f};
}

Run::NeoDockLayout Run::computeNeoDockLayout() const {
    NeoDockLayout L{};
    constexpr float kDockY = 608.f;
    constexpr float kDockH = 80.f;
    constexpr float kCardY = 612.f;
    constexpr float kCardH = 72.f;

    // 1. Reactor Core (bottom-left, fixed 56x80)
    L.reactor = {8.f, kDockY, 56.f, kDockH};

    // Count installed systems & armaments to select spacious vs compact sizing.
    std::vector<int> mainSys;
    int abilityCols = 0;
    for (int id : {0, 1, 5, 13, 2, 9, 10, 11, 14, 15}) {
        if (system(id)) {
            mainSys.push_back(id);
            if (id == 9 || id == 10 || id == 11 || id == 14 || id == 15) {
                ++abilityCols;
            }
        }
    }
    const bool hasWeapons = system(3) != nullptr;
    const bool hasDrones = system(4) != nullptr;
    const int wpnSlots = hasWeapons ? std::clamp(ship_.weaponSlots, 0, 4) : 0;
    const int drnSlots = hasDrones ? std::clamp(ship_.droneSlots, 0, 3) : 0;
    const bool hasBattery = system(12) != nullptr;
    const bool hasDoors = system(8) != nullptr;

    // 2. Subsystems Bay (right-anchored to x = 1272)
    std::vector<int> subSys;
    for (int id : {6, 7, 8}) {
        if (system(id)) {
            subSys.push_back(id);
        }
    }
    const float subGap = 4.f;
    const float subCardW = 40.f;
    const float doorPadW = 48.f;
    const float batCardW = 48.f;
    float subInnerW = 0.f;
    int subPieces = 0;
    for (std::size_t i = 0; i < subSys.size(); ++i) {
        if (subPieces++ > 0) {
            subInnerW += subGap;
        }
        subInnerW += subCardW;
    }
    if (hasDoors) {
        if (subPieces++ > 0) {
            subInnerW += subGap;
        }
        subInnerW += doorPadW;
    }
    if (hasBattery) {
        if (subPieces++ > 0) {
            subInnerW += subGap;
        }
        subInnerW += batCardW;
    }
    if (subPieces > 0) {
        const float subDockW = subInnerW + 12.f;
        L.subsysDock = {1272.f - subDockW, kDockY, subDockW, kDockH};
        float cx = L.subsysDock.x + 6.f;
        for (int id : subSys) {
            L.systemRect[std::size_t(id)] = {cx, kCardY, subCardW, kCardH};
            cx += subCardW + subGap;
        }
        if (hasDoors) {
            L.doorsOpen = {cx, kCardY, doorPadW, 34.f};
            L.doorsClose = {cx, kCardY + 38.f, doorPadW, 34.f};
            cx += doorPadW + subGap;
        }
        if (hasBattery) {
            L.abilityRect[12] = {cx, kCardY, batCardW, 36.f};
            L.systemRect[12] = {cx, kCardY + 38.f, batCardW, 34.f};
        }
    }

    // Determine whether we need compact widths to fit simultaneous 4W + 3D + 6+ systems.
    const float rightLimit = L.subsysDock.w > 0.f ? L.subsysDock.x - 8.f : 1272.f;
    const float availSpan = rightLimit - 68.f;
    auto totalNeeded = [&](float sysW, float abW, float wCardW, float dCardW, float g) {
        float w = 0.f;
        if (!mainSys.empty()) {
            w += 12.f + float(mainSys.size()) * sysW + float(abilityCols) * (abW + 2.f) +
                 float(mainSys.size() - 1) * g;
        }
        if (hasWeapons) {
            if (w > 0.f) {
                w += 6.f;
            }
            w += 12.f + 32.f + (wpnSlots > 0 ? 4.f + float(wpnSlots) * wCardW +
                                                   float(wpnSlots - 1) * g
                                             : 0.f);
        }
        if (hasDrones) {
            if (w > 0.f) {
                w += 6.f;
            }
            w += 12.f + 32.f + (drnSlots > 0 ? 4.f + float(drnSlots) * dCardW +
                                                   float(drnSlots - 1) * g
                                             : 0.f);
        }
        return w;
    };

    float sysW = 44.f;
    float abW = 24.f;
    float wCardW = 96.f;
    float dCardW = 84.f;
    float gap = 4.f;
    if (totalNeeded(sysW, abW, wCardW, dCardW, gap) > availSpan) {
        sysW = 40.f;
        abW = 22.f;
        wCardW = 84.f;
        dCardW = 74.f;
        gap = 3.f;
    }
    if (totalNeeded(sysW, abW, wCardW, dCardW, gap) > availSpan) {
        sysW = 36.f;
        abW = 20.f;
        wCardW = 76.f;
        dCardW = 68.f;
        gap = 3.f;
    }

    float curX = 68.f;

    // 3. Main Systems Dock
    if (!mainSys.empty()) {
        float w = 12.f + float(mainSys.size()) * sysW + float(abilityCols) * (abW + 2.f) +
                  float(mainSys.size() - 1) * gap;
        L.systemsDock = {curX, kDockY, w, kDockH};
        float sx = curX + 6.f;
        for (int id : mainSys) {
            L.systemRect[std::size_t(id)] = {sx, kCardY, sysW, kCardH};
            sx += sysW;
            if (id == 9) {
                sx += 2.f;
                L.teleportSend = {sx, kCardY, abW, 34.f};
                L.teleportReturn = {sx, kCardY + 38.f, abW, 34.f};
                sx += abW;
            } else if (id == 10 || id == 11 || id == 14 || id == 15) {
                sx += 2.f;
                L.abilityRect[std::size_t(id)] = {sx, kCardY, abW, kCardH};
                sx += abW;
            }
            sx += gap;
        }
        curX = L.systemsDock.x + L.systemsDock.w + 6.f;
    }

    // 4. Weapons Deck (integrated system:3 spine + cards + footer AUTOFIRE)
    if (hasWeapons) {
        const float w =
            12.f + 32.f +
            (wpnSlots > 0 ? 4.f + float(wpnSlots) * wCardW + float(wpnSlots - 1) * gap : 0.f);
        L.weaponsDock = {curX, kDockY, w, kDockH};
        L.systemRect[3] = {curX + 6.f, kCardY, 32.f, kCardH};
        L.weaponCount = wpnSlots;
        float wx = curX + 6.f + 32.f + 4.f;
        for (int i = 0; i < wpnSlots; ++i) {
            L.weaponSlot[std::size_t(i)] = {wx, kCardY, wCardW, 52.f};
            wx += wCardW + gap;
        }
        const float afW = std::min(88.f, std::max(64.f, w - 120.f));
        L.autofire = {L.weaponsDock.x + L.weaponsDock.w - 6.f - afW, kDockY + 60.f, afW, 16.f};
        curX = L.weaponsDock.x + L.weaponsDock.w + 6.f;
    }

    // 5. Drones Deck (integrated system:4 spine + cards)
    if (hasDrones) {
        const float w =
            12.f + 32.f +
            (drnSlots > 0 ? 4.f + float(drnSlots) * dCardW + float(drnSlots - 1) * gap : 0.f);
        L.dronesDock = {curX, kDockY, w, kDockH};
        L.systemRect[4] = {curX + 6.f, kCardY, 32.f, kCardH};
        L.droneCount = drnSlots;
        float dx = curX + 6.f + 32.f + 4.f;
        for (int i = 0; i < drnSlots; ++i) {
            L.droneSlot[std::size_t(i)] = {dx, kCardY, dCardW, 52.f};
            dx += dCardW + gap;
        }
    }

    return L;
}

Rect Run::systemHitRect(int id) const {
    if (neoUi()) {
        if (id >= 0 && id < 16) {
            return computeNeoDockLayout().systemRect[std::size_t(id)];
        }
        return {};
    }
    const auto* source = system(id);
    if (!source) {
        return {};
    }
    const auto position = systemHudPosition(id);
    if (id == 6 || id == 7 || id == 8 || id == 12) {
        return {position.x + 18.f, position.y + 11.f, 28.f, 28.f};
    }
    return {position.x + 24.f,
            position.y + 8.f - 8.f * float(source->definition.power),
            16.f,
            8.f * float(source->definition.power) + 55.f};
}

Rect Run::teleportButtonRect(bool send) const {
    if (neoUi()) {
        const auto L = computeNeoDockLayout();
        return send ? L.teleportSend : L.teleportReturn;
    }
    const auto position = systemHudPosition(9);
    const SDL_FPoint button{position.x + 35.f, position.y - 36.f};
    return send ? Rect{button.x + 10.f, button.y + 10.f, 20.f, 20.f}
                : Rect{button.x + 10.f, button.y + 33.f, 20.f, 20.f};
}

Rect Run::doorMasterRect(bool closeAll) const {
    if (neoUi()) {
        const auto L = computeNeoDockLayout();
        return closeAll ? L.doorsClose : L.doorsOpen;
    }
    const auto position = systemHudPosition(8);
    const SDL_FPoint button{position.x + 35.f, position.y - 36.f};
    return closeAll ? Rect{button.x + 10.f, button.y + 33.f, 20.f, 20.f}
                    : Rect{button.x + 10.f, button.y + 10.f, 20.f, 20.f};
}

Rect Run::weaponSlotRect(int slot) const {
    if (neoUi()) {
        const auto L = computeNeoDockLayout();
        return (slot >= 0 && slot < L.weaponCount) ? L.weaponSlot[std::size_t(slot)] : Rect{};
    }
    const int sx = int(systemHudPosition(3).x + 32);
    return {float(sx + 16 + 97 * slot), 623.f, 95.f, 39.f};
}

Rect Run::droneSlotRect(int slot) const {
    if (neoUi()) {
        const auto L = computeNeoDockLayout();
        return (slot >= 0 && slot < L.droneCount) ? L.droneSlot[std::size_t(slot)] : Rect{};
    }
    return {systemHudPosition(4).x + 48.f + 97.f * float(slot), 623.f, 95.f, 39.f};
}

Rect Run::subsystemBackdropRect() const {
    if (neoUi()) {
        return computeNeoDockLayout().subsysDock;
    }
    return {1022.f, 655.f, 170.f + 3.f * subsystemHudSpacing(), 44.f};
}

// ---------------------------------------------------------------------------
// Edge Glow
// ---------------------------------------------------------------------------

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
        edge = {248, 212, 76, Uint8(115 + 55 * pulse)};
    } else if (critHull || hasBoarders) {
        edge = {255, 76, 76, Uint8(95 + 95 * pulse)};
    } else if (lowO2) {
        edge = {112, 236, 242, Uint8(85 + 75 * pulse)};
    }
    if (edge.a == 0) {
        return;
    }
    const float w = 4.f;
    renderer_.fillRects({{0, 0, 1280, w},
                         {0, 720 - w, 1280, w},
                         {0, 0, w, 720},
                         {1280 - w, 0, w, 720}},
                        edge);
}

// ---------------------------------------------------------------------------
// Top Flight Telemetry & Command Bar (Flush 2-Row FTL 2 Cockpit, y = 8..84)
// ---------------------------------------------------------------------------

void Run::renderNeoStatusHud() {
    auto& font = renderer_.font("fonts/JustinFont12Bold.font");
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const bool hullBright = hudWarnings_[0].running && hudWarnings_[0].flash <= .330000015f;
    const SDL_Color hullCol = hull_ <= 9    ? kFtlRed
                              : hull_ <= 19 ? kFtlGold
                                            : kFtlGreen;

    // 1. Hull Armor Plate (Row 1: x=8..372, y=8..44)
    renderer_.neoPlate({8, 8, 364, 36}, hullBright ? kFtlRed : kPlateIvory,
                       hullBright ? SDL_Color{56, 14, 18, 248} : kWellDark, 6.f, 2.f, 2.f);
    // Signature FTL titanium-ivory left tab with dark-teal ink!
    renderer_.fill({12, 12, 58, 28}, hullBright ? kFtlRed : kPlateIvory);
    renderer_.text(sfont, "HULL", 41, 14, 1.f, kInkDark, true);
    const std::string hullNums = std::to_string(hull_) + "/" + std::to_string(ship_.hull);
    renderer_.text(sfont, hullNums, 41, 26, 1.f,
                   hull_ <= 9 && !hullBright ? SDL_Color{150, 18, 22, 255} : kInkDark, true);
    const int maxHull = std::max(1, ship_.hull);
    const float barX = 76.f;
    const float barW = 288.f;
    const float step = barW / float(maxHull);
    const float segW = std::max(4.f, std::floor(step - 2.f));
    std::vector<Rect> litSegs;
    std::vector<Rect> dimSegs;
    litSegs.reserve(std::size_t(maxHull));
    dimSegs.reserve(std::size_t(maxHull));
    for (int i = 0; i < maxHull; ++i) {
        const Rect seg{std::floor(barX + float(i) * step), 16.f, segW, 20.f};
        if (i < hull_) {
            litSegs.push_back(seg);
        } else {
            dimSegs.push_back(seg);
        }
    }
    renderer_.fillRects(dimSegs, {34, 46, 52, 200});
    renderer_.fillRects(litSegs, hullCol);

    // 2. Scrap Module (Row 1: x=376..504, y=8..44)
    const float scrapAge =
        scrapFailureAnimation_ > 0 && animation_ >= scrapFailureAnimation_ - 1
            ? (float(animation_ - (scrapFailureAnimation_ - 1)) + uiFraction_) * Time::step
            : -1.f;
    const bool scrapFailed =
        scrapAge >= 0 && scrapAge < 1.98f && std::fmod(scrapAge, .66000003f) <= .330000015f;
    renderer_.neoPlate({376, 8, 128, 36}, scrapFailed ? kFtlRed : kPlateIvory,
                       scrapFailed ? SDL_Color{62, 16, 18, 248} : kWellDark, 6.f, 2.f, 2.f);
    renderer_.fill({380, 12, 52, 28}, scrapFailed ? kFtlRed : kFtlGold);
    renderer_.text(sfont, "SCRAP", 406, 20, 1.f, kInkDark, true);
    const std::string scrapStr = std::to_string(scrap_);
    renderer_.text(font, scrapStr, 496.f - renderer_.measure(font, scrapStr), 16.f, 1.f,
                   scrapFailed ? kFtlRed : kTextIvory);

    // 3. FTL JUMP / SHIP / STORE / MENU Command Cluster (Flush Row 1: y=8..44)
    const auto jumpRect = hudJumpRect();
    const bool jumpHov = jumpRect.contains(mouseX_, mouseY_);
    const bool charged = ftlCharge_ >= 85.f;
    const bool jumpReady = canOpenMap() && charged && fuel_ > 0;
    const bool pltOk = system(6) && system(6)->health > 0 && system(6)->power > 0;
    const bool engOk = system(1) && system(1)->health > 0 && system(1)->power > 0;
    const bool ftlBlocked = !charged && (!pltOk || !engOk);
    if (jumpReady) {
        const SDL_Color jCol = jumpHov ? SDL_Color{255, 232, 118, 255} : kFtlGold;
        renderer_.neoPlate(jumpRect, jCol, jCol, 6.f, 2.f, 0.f);
        renderer_.text(font, "JUMP", jumpRect.x + jumpRect.w * 0.5f, jumpRect.y + 9.f, 1.f,
                       kInkDark, true);
    } else {
        renderer_.neoPlate(jumpRect, ftlBlocked ? kFtlRed : kPlateIvory, kWellDark, 6.f, 2.f, 2.f);
        renderer_.text(sfont,
                       charged && fuel_ == 0 ? "NO FUEL" : (ftlBlocked ? "NO FTL" : "FTL"),
                       jumpRect.x + 8.f, jumpRect.y + 6.f, 1.f,
                       ftlBlocked || (charged && fuel_ == 0) ? kFtlRed : kPlateIvory);
        // Twin mini status dots for Piloting (PLT) and Engines (ENG)
        renderer_.fill({jumpRect.x + jumpRect.w - 32.f, jumpRect.y + 8.f, 10.f, 8.f},
                       pltOk ? kFtlGreen : kFtlRed);
        renderer_.fill({jumpRect.x + jumpRect.w - 18.f, jumpRect.y + 8.f, 10.f, 8.f},
                       engOk ? kFtlGreen : kFtlRed);
        renderer_.neoBar({jumpRect.x + 8.f, jumpRect.y + 22.f, jumpRect.w - 16.f, 8.f},
                         std::clamp(ftlCharge_ / 85.f, 0.f, 1.f),
                         ftlBlocked ? kFtlRed : kFtlCyan,
                         {28, 38, 44, 230},
                         {92, 110, 114, 180});
    }

    const auto shipRect = hudShipRect();
    const bool shipHov = shipButtonActive() && shipRect.contains(mouseX_, mouseY_);
    renderer_.neoPlate(shipRect,
                       !shipButtonActive() ? kPlateSteel : (shipHov ? kFtlGold : kPlateIvory),
                       shipHov ? kWellHover : kWellDark, 6.f, 2.f, 2.f);
    renderer_.text(sfont, "SHIP", shipRect.x + shipRect.w * 0.5f, shipRect.y + 12.f, 1.f,
                   shipButtonActive() ? (shipHov ? kFtlGold : kTextIvory) : kTextMuted, true);

    if (hudStoreAvailable()) {
        const auto storeRect = hudStoreRect();
        const bool storeHov = storeRect.contains(mouseX_, mouseY_);
        renderer_.neoPlate(storeRect, storeHov ? kFtlGold : kFtlGreen,
                           storeHov ? SDL_Color{28, 56, 44, 250} : SDL_Color{14, 34, 28, 248}, 6.f,
                           2.f, 2.f);
        renderer_.text(sfont, "STORE", storeRect.x + storeRect.w * 0.5f, storeRect.y + 12.f, 1.f,
                       storeHov ? kFtlGold : kFtlGreen, true);
    }

    const auto optRect = hudOptionsRect();
    const bool optHov = optRect.contains(mouseX_, mouseY_);
    renderer_.neoPlate(optRect, optHov ? kFtlGold : kPlateSteel,
                       optHov ? kWellHover : kWellDark, 6.f, 2.f, 2.f);
    renderer_.text(sfont, "MENU", optRect.x + optRect.w * 0.5f, optRect.y + 12.f, 1.f,
                   optHov ? kFtlGold : kTextIvory, true);

    // 4. Shields Gauge (Row 2: x=8..144, y=48..84)
    const auto* shieldSys = system(0);
    const bool shieldHacked = shieldSys && shieldSys->hackActive && shieldSys->hackLevel > 1;
    const bool shieldBright = hudWarnings_[1].running && hudWarnings_[1].flash <= .330000015f;
    const int maxBubbles = shieldSys ? std::min(4, shieldSys->power / 2) : 0;
    const int activeBubbles = std::clamp(shieldBubbles_, 0, 4);
    renderer_.neoPlate({8, 48, 136, 36},
                       shieldHacked   ? kFtlHack
                       : shieldBright ? kFtlRed
                                      : kPlateIvory,
                       kWellDark, 6.f, 2.f, 2.f);
    renderer_.fill({12, 52, 42, 28}, shieldHacked ? kFtlHack : kPlateIvory);
    renderer_.text(sfont, "SHLD", 33, 60, 1.f, kInkDark, true);
    for (int i = 0; i < 4; ++i) {
        const float cx = 66.f + float(i) * 20.f;
        const float cy = 62.f;
        const bool lit = i < activeBubbles;
        const bool cap = i < maxBubbles;
        const SDL_Color outer = lit   ? (shieldHacked ? kFtlHack : kFtlShield)
                                : cap ? SDL_Color{70, 118, 148, 225}
                                      : SDL_Color{36, 46, 54, 180};
        neoCircle(renderer_, cx, cy, 7.f, outer);
        if (lit) {
            neoCircle(renderer_, cx - 1.5f, cy - 1.5f, 2.5f, {225, 248, 255, 240});
        } else {
            neoCircle(renderer_, cx, cy, 4.5f, kWellDark);
        }
    }
    if (superShields_ > 0) {
        const int cap = std::max(5, superShields_);
        const float bw = 76.f / float(cap);
        for (int i = 0; i < superShields_; ++i) {
            renderer_.fill({58.f + float(i) * bw, 75.f, std::max(4.f, bw - 2.f), 4.f}, kFtlGreen);
        }
    } else if (shieldSys && shieldCharge_ > 0.f) {
        renderer_.neoBar({58.f, 75.f, 76.f, 4.f}, std::clamp(shieldCharge_ / 5.f, 0.f, 1.f),
                         shieldHacked ? kFtlHack : kFtlShield, {24, 34, 42, 220}, {0, 0, 0, 0});
    }

    // 5. Unified Resources Plate: FUEL | MSL | DRN (Row 2: x=148..372, y=48..84)
    renderer_.neoPlate({148, 48, 224, 36}, kPlateIvory, kWellDark, 6.f, 2.f, 2.f);
    const std::array<std::tuple<const char*, int, bool>, 3> res{{
        {"FUEL", fuel_, fuel_ <= 2},
        {"MSL", missiles_, missiles_ == 0},
        {"DRN", parts_, parts_ == 0 && system(4) != nullptr},
    }};
    for (int i = 0; i < 3; ++i) {
        const float cx = 152.f + float(i) * 72.f;
        const auto& [label, val, low] = res[std::size_t(i)];
        if (low) {
            renderer_.fill({cx, 52.f, 70.f, 28.f}, {66, 18, 22, 235});
        }
        if (i > 0) {
            renderer_.fill({cx - 1.f, 52.f, 2.f, 28.f}, {90, 104, 106, 210});
        }
        renderer_.text(sfont, label, cx + 6.f, 54.f, 1.f, low ? kFtlRed : kTextMuted);
        const std::string valStr = std::to_string(val);
        renderer_.text(font, valStr, cx + 64.f - renderer_.measure(font, valStr), 57.f, 1.f,
                       low ? kFtlRed : kTextIvory);
    }

    // 6. Evade & O2 Telemetry tucked cleanly under Scrap (Row 2: x=376..504, y=48..84)
    const int evade = evasion(0);
    const int o2 = int(std::round(oxygen_));
    const bool lowO2 = system(2) && o2 < 45;
    renderer_.neoPlate({376, 48, 128, 36},
                       evadeShiftActive_ ? kFtlCyan : (lowO2 ? kFtlRed : kPlateIvory),
                       lowO2 ? SDL_Color{56, 16, 20, 245} : kWellDark, 6.f, 2.f, 2.f);
    renderer_.fill({439.f, 52.f, 2.f, 28.f}, {90, 104, 106, 210});
    renderer_.text(sfont, evadeShiftActive_ ? "EVD+" : "EVD", 384.f, 52.f, 1.f,
                   evadeShiftActive_ ? kFtlCyan : kTextMuted);
    const std::string evdStr = std::to_string(evade) + "%";
    renderer_.text(sfont, evdStr, 434.f - renderer_.measure(sfont, evdStr), 66.f, 1.f,
                   evadeShiftActive_ ? kFtlCyan : (evade == 0 ? kFtlRed : kTextIvory));
    renderer_.text(sfont, "O2", 446.f, 52.f, 1.f, lowO2 ? kFtlRed : kTextMuted);
    const std::string o2Str = std::to_string(o2) + "%";
    renderer_.text(sfont, o2Str, 496.f - renderer_.measure(sfont, o2Str), 66.f, 1.f,
                   lowO2 ? kFtlRed : kTextIvory);
}

// ---------------------------------------------------------------------------
// Left Crew Rail (x = 8..116, y = 148..)
// ---------------------------------------------------------------------------

void Run::renderNeoCrewHud() {
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const auto living = crewRoster();
    const int medbayRoom = system(5) ? system(5)->definition.room : -1;
    const bool blink = (animation_ % 40) < 20;
    for (std::size_t i = 0; i < living.size(); ++i) {
        const auto& c = crew_[living[i]];
        const Rect card = crewSlotRect(i);
        const bool hov = card.contains(mouseX_, mouseY_);
        const int maxHp =
            std::max(1, int(crewMaximumHealth(c.appearance.species) + c.healthBoost));
        const float hpRatio = std::clamp(float(c.health) / float(maxHp), 0.f, 1.f);
        const bool critical = c.health > 0 && hpRatio <= 0.30f;
        const bool potential = !c.selected && (crewBoxPointed_ == int(i) || crewPointerHit(c));
        const SDL_Color hpCol = critical         ? kFtlRed
                                : hpRatio < 0.6f ? kFtlGold
                                                 : kFtlGreen;
        const SDL_Color bezel = (c.dead || c.dying) ? kFtlCyan
                                : c.controlled      ? kFtlHack
                                : c.selected        ? kFtlGreen
                                : (critical && blink) ? kFtlRed
                                : (hov || potential) ? kFtlGold
                                                     : kPlateIvory;
        const SDL_Color well = c.selected            ? SDL_Color{16, 46, 32, 248}
                               : (critical && blink) ? SDL_Color{56, 16, 20, 248}
                               : hov                 ? kWellHover
                                                     : kWellDark;
        renderer_.neoPlate(card, bezel, well, 4.f, 1.5f, 1.5f);

        // Portrait sprite via painter_
        const float offset = c.appearance.species == "crystal" ? 2.f : 0.f;
        painter_.crewSprite(c.appearance, card.x + offset, card.y - 2.f, 1, false);

        // Name + crisp 5px HP bar
        renderer_.text(sfont, c.appearance.name, card.x + 34.f, card.y + 4.f, 1.f,
                       c.selected ? kFtlGreen : kTextIvory);
        renderer_.neoBar({card.x + 34.f, card.y + 18.f, 54.f, 5.f}, hpRatio, hpCol,
                         {26, 34, 40, 230}, {0, 0, 0, 0});

        // Clean geometric status pip (Boarding / Fighting / Low O2 / Healing / Repair)
        const float px = card.x + card.w - 10.f;
        const float py = card.y + card.h * 0.5f;
        const bool roomLowO2 =
            !c.intruder && roomOxygen_.contains(c.room) && roomOxygen_.at(c.room) < 25.f;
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
            renderer_.polygon({{px + 4.f, py}, {px - 3.f, py - 4.f}, {px - 3.f, py + 4.f}},
                              kFtlHack);
        } else if (fighting) {
            renderer_.polygon({{px, py - 4.f}, {px + 4.f, py}, {px, py + 4.f}, {px - 4.f, py}},
                              kFtlRed);
        } else if (roomLowO2 && blink) {
            neoCircle(renderer_, px, py, 3.5f, kFtlCyan);
        } else if (healing) {
            renderer_.fillRects({{px - 1.f, py - 4.f, 2.f, 8.f}, {px - 4.f, py - 1.f, 8.f, 2.f}},
                                kFtlGreen);
        } else if (repairing) {
            renderer_.fill({px - 3.f, py - 3.f, 6.f, 6.f}, kFtlGold);
        }
    }

    // Twin SAVE / STNS pills matching the 108px rail width
    const Rect saveRect = stationButtonRect(true, living.size());
    const Rect retRect = stationButtonRect(false, living.size());
    const bool saveHov = saveRect.contains(mouseX_, mouseY_);
    const bool retHov = retRect.contains(mouseX_, mouseY_);
    renderer_.neoPlate(saveRect, saveHov ? kFtlGold : kPlateSteel,
                       saveHov ? kWellHover : kWellDark, 4.f, 1.5f, 1.5f);
    renderer_.text(sfont, "SAVE", saveRect.x + saveRect.w * 0.5f, saveRect.y + 6.f, 1.f,
                   saveHov ? kFtlGold : kTextIvory, true);
    renderer_.neoPlate(retRect, retHov ? kFtlGold : kPlateIvory,
                       retHov ? kWellHover : kWellDark, 4.f, 1.5f, 1.5f);
    renderer_.text(sfont, "STNS", retRect.x + retRect.w * 0.5f, retRect.y + 6.f, 1.f,
                   retHov ? kFtlGold : kTextIvory, true);
}

// ---------------------------------------------------------------------------
// Unified FTL 2 Bottom Command Deck (y = 608..688, h = 80px — Zero Bitmaps!)
// ---------------------------------------------------------------------------

void Run::renderNeoBottomDeck() {
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const auto L = computeNeoDockLayout();

    // Shared batched rectangles for all power cells across Reactor + Systems + Subsystems.
    std::vector<Rect> greenCells;
    std::vector<Rect> whiteCells;
    std::vector<Rect> cyanCells;
    std::vector<Rect> hackCells;
    std::vector<Rect> redCells;
    std::vector<Rect> repairCells;
    std::vector<Rect> amberFrames;
    std::vector<Rect> emptyFrames;
    std::vector<Rect> ionFrames;
    std::vector<Rect> dmgFrames;
    greenCells.reserve(64);
    emptyFrames.reserve(48);

    const auto pushFrame = [](std::vector<Rect>& dst, Rect b) {
        dst.push_back({b.x, b.y, b.w, 1.f});
        dst.push_back({b.x, b.y + b.h - 1.f, b.w, 1.f});
        dst.push_back({b.x, b.y + 1.f, 1.f, std::max(0.f, b.h - 2.f)});
        dst.push_back({b.x + b.w - 1.f, b.y + 1.f, 1.f, std::max(0.f, b.h - 2.f)});
    };

    const auto drawSystemIcon = [&](const RunSystem& source, float cx, float cy, float size) {
        const int id = source.definition.id;
        const bool disabled = source.health <= 0;
        const std::string suffix =
            disabled                                        ? "_red1.png"
            : source.health < source.definition.power       ? "_orange1.png"
            : source.hackActive && source.hackLevel > 1     ? "_green1.png"
            : source.ion > 0                                ? "_blue1.png"
            : (source.power > 0 || id == 6 || id == 7 || id == 8 || id == 12) ? "_green1.png"
                                                                              : "_grey1.png";
        std::string path = "img/icons/s_" + source.definition.name + suffix;
        if (!archive_.contains(path)) {
            path = "img/icons/s_" + source.definition.name + "_green1.png";
        }
        auto& tex = renderer_.image(path);
        const SDL_Color tint = (source.hackActive && source.hackLevel > 1)
                                   ? kFtlHack
                                   : SDL_Color{255, 255, 255, 255};
        // FTL's 64x64 s_* system icons carry ~17px transparent padding around a 30x30 glyph.
        const Rect src = (tex.w == 64 && tex.h == 64)
                             ? Rect{17.f, 17.f, 30.f, 30.f}
                             : Rect{0.f, 0.f, float(tex.w), float(tex.h)};
        renderer_.sprite(tex,
                         {std::round(cx - size * 0.5f), std::round(cy - size * 0.5f), size, size},
                         src, 0.f, tint);
    };

    const auto drawPowerCell = [&](const RunSystem& source, int bar, Rect box) {
        const bool disabled = source.health <= 0;
        const int power = std::min(source.power, source.definition.power);
        const bool damaged = disabled || bar >= source.health;
        const bool battery = bar >= source.power - source.batteryPower - source.bonusPower &&
                             bar < source.power - source.bonusPower;
        const bool bonus = bar >= source.power - source.bonusPower && bar < source.power;
        const bool capped = bar >= systemCapacity(source) && !damaged;

        if (damaged) {
            pushFrame(dmgFrames, box);
            if (bar == source.health && source.repair > 0.f) {
                const float pw = std::floor(box.w * std::clamp(source.repair / 100.f, 0.f, 1.f));
                if (pw > 0.f) {
                    repairCells.push_back({box.x + box.w - pw, box.y, pw, box.h});
                }
            }
        } else if (capped) {
            pushFrame(ionFrames, box);
        } else if (bar < power) {
            if (source.hackActive && source.hackLevel > 1) {
                hackCells.push_back(box);
            } else if (source.ion > 0) {
                cyanCells.push_back(box);
            } else if (bonus) {
                whiteCells.push_back(box);
            } else {
                greenCells.push_back(box);
            }
            if (battery) {
                pushFrame(amberFrames, box);
            }
            if (bar == source.health - 1 && source.fireDamage > 0.f) {
                const float fw = std::floor(box.w * std::clamp(source.fireDamage / 100.f, 0.f, 1.f));
                if (fw > 0.f) {
                    redCells.push_back({box.x, box.y, fw, box.h});
                }
            }
        } else {
            pushFrame(emptyFrames, box);
        }
    };

    // -----------------------------------------------------------------------
    // 1. Reactor Core (x = 8..64, y = 608..688)
    // -----------------------------------------------------------------------
    {
        int usedReactor = 0;
        int usedBattery = 0;
        for (const auto& s : systems_) {
            const int id = s.definition.id;
            if ((id < 6 || id > 8) && id != 12) {
                usedReactor += s.power - s.batteryPower - s.bonusPower;
                usedBattery += s.batteryPower;
            }
        }
        const int effCap = reactorCapacity();
        const int cap = std::max(0, ship_.reactor);
        const int avail = std::max(0, effCap - usedReactor);
        const int batCap = batteryPower();
        const int batAvail = std::max(0, batCap - usedBattery);
        const bool storm = effCap < cap;
        renderer_.neoPlate(L.reactor,
                           battery_.active ? kFtlGold : (storm ? kFtlCyan : kPlateIvory),
                           kWellDark, 6.f, 2.f, 2.f);
        renderer_.fill({L.reactor.x + 4.f, L.reactor.y + 4.f, L.reactor.w - 8.f, 16.f},
                       battery_.active ? kFtlGold : kPlateIvory);
        const std::string pwrHdr =
            battery_.active ? (std::to_string(avail) + "+" + std::to_string(batAvail))
                            : (std::to_string(avail) + "/" + std::to_string(cap));
        renderer_.text(sfont, pwrHdr, L.reactor.x + L.reactor.w * 0.5f, L.reactor.y + 6.f, 1.f,
                       kInkDark, true);

        const int totalBars = std::min(26, cap + batCap);
        const int cols = 2;
        const int rows = std::max(1, (totalBars + cols - 1) / cols);
        const float areaX = L.reactor.x + 6.f;
        const float areaY = L.reactor.y + 23.f;
        const float areaH = L.reactor.h - 28.f;
        const float pitch = std::min(8.f, std::floor(areaH / float(rows)));
        const float barH = std::max(2.f, pitch - (pitch >= 6.f ? 2.f : 1.f));
        const float barW = 20.f;
        for (int i = 0; i < totalBars; ++i) {
            const int col = i % cols;
            const int row = i / cols;
            const float bx = areaX + float(col) * (barW + 4.f);
            const float by = areaY + areaH - float(row + 1) * pitch;
            const Rect box{bx, by, barW, barH};
            if (i < cap) {
                if (i >= effCap) {
                    pushFrame(ionFrames, box);
                } else if (i < avail) {
                    greenCells.push_back(box);
                } else {
                    pushFrame(emptyFrames, box);
                }
            } else {
                const int bi = i - cap;
                if (bi < batAvail) {
                    greenCells.push_back(box);
                    pushFrame(amberFrames, box);
                } else {
                    pushFrame(amberFrames, box);
                }
            }
        }
    }

    // -----------------------------------------------------------------------
    // 2. Main Systems Dock (x = 68..dynamic, y = 608..688)
    // -----------------------------------------------------------------------
    if (L.systemsDock.w > 0.f) {
        renderer_.neoPlate(L.systemsDock, kPlateIvory, kWellDark, 6.f, 2.f, 2.f);
        for (int id : {0, 1, 5, 13, 2, 9, 10, 11, 14, 15}) {
            const auto* source = system(id);
            if (!source) {
                continue;
            }
            const Rect r = L.systemRect[std::size_t(id)];
            const bool hov = r.contains(mouseX_, mouseY_);
            const bool damaged = source->health < source->definition.power;
            const bool destroyed = source->health <= 0;
            const SDL_Color tileBorder = destroyed       ? kFtlRed
                                         : source->ion > 0 ? kFtlCyan
                                         : hov           ? kFtlGold
                                                         : SDL_Color{56, 72, 76, 220};
            renderer_.neoPanel(r, hov ? kWellHover : kWellDeep, tileBorder, 3.f, hov ? 1.5f : 1.f);

            // Top micro-status: Manning star / Ion / Fire
            if (source->onFire) {
                renderer_.fill({r.x + 4.f, r.y + 3.f, r.w - 8.f, 5.f}, kFtlRed);
            } else if (source->ion > 0) {
                renderer_.fill({r.x + 4.f, r.y + 3.f, r.w - 8.f, 5.f}, kFtlCyan);
            } else if (id == 0 || id == 1) {
                const SDL_Color mCol = source->manningLevel <= 0   ? SDL_Color{76, 92, 94, 180}
                                       : source->manningLevel >= 3 ? kFtlGold
                                       : source->manningLevel == 2 ? kFtlGreen
                                                                   : kTextIvory;
                const Rect dot{r.x + r.w - 9.f, r.y + 3.f, 6.f, 6.f};
                if (source->manningLevel > 0) {
                    renderer_.fill(dot, mCol);
                } else {
                    drawOutlinedBox(renderer_, dot, mCol);
                }
            }

            // Chunky power pips in upper well (y + 10 .. y + 46, h = 36px)
            const int maxP = std::max(1, source->definition.power);
            const float wellTop = r.y + 10.f;
            const float wellH = 36.f;
            if (maxP <= 4) {
                const float bw = r.w - 10.f;
                const float pitch = 9.f;
                for (int b = 0; b < maxP; ++b) {
                    const Rect box{r.x + 5.f, wellTop + wellH - float(b + 1) * pitch + 1.f, bw,
                                   6.f};
                    drawPowerCell(*source, b, box);
                }
            } else {
                // 5..8 power (Shields / Engines): 2 clean columns (for Shields each row = 1 bubble!)
                const float colW = std::floor((r.w - 10.f) * 0.5f);
                const float pitch = 9.f;
                for (int b = 0; b < maxP; ++b) {
                    const int col = b % 2;
                    const int row = b / 2;
                    const Rect box{r.x + 4.f + float(col) * (colW + 2.f),
                                   wellTop + wellH - float(row + 1) * pitch + 1.f, colW, 6.f};
                    drawPowerCell(*source, b, box);
                }
            }

            // System emblem centered cleanly at bottom
            drawSystemIcon(*source, r.x + r.w * 0.5f, r.y + r.h - 13.f, 22.f);

            // Integrated active-ability side trigger pads (Teleporter / Cloak / Art / Mind / Hack)
            const bool functioning = source->health > 0 && source->power > 0;
            const bool unlocked =
                source->ion <= 0 && (!source->hackActive || source->hackLevel <= 1);
            if (id == 9) {
                const bool barrier =
                    enemy_.superShields > 0 &&
                    std::ranges::find(ship_.augments, std::string("ZOLTAN_BYPASS")) ==
                        ship_.augments.end();
                const bool prepared = std::ranges::any_of(crew_, [&](const auto& member) {
                    return !member.dead && !member.dying && !member.intruder &&
                           !member.controlled && member.path.empty() &&
                           member.room == source->definition.room;
                });
                const bool sendReady =
                    functioning && unlocked && enemy_.present && !cloaked(1) && !barrier && prepared;
                const bool retReady =
                    functioning && unlocked && enemy_.present && !cloaked(1) && !barrier;
                const bool sSel = abilityAim_ == "teleport_send" ||
                                  L.teleportSend.contains(mouseX_, mouseY_);
                const bool rSel = abilityAim_ == "teleport_return" ||
                                  L.teleportReturn.contains(mouseX_, mouseY_);
                renderer_.neoPanel(L.teleportSend,
                                   sendReady ? (sSel ? kFtlGold : SDL_Color{22, 56, 46, 245})
                                             : kWellDeep,
                                   sendReady ? (sSel ? kFtlGold : kFtlGreen) : kPlateSteel, 3.f,
                                   1.5f);
                renderer_.text(sfont, "S", L.teleportSend.x + L.teleportSend.w * 0.5f,
                               L.teleportSend.y + 10.f, 1.f,
                               sendReady ? (sSel ? kInkDark : kFtlGreen) : kTextMuted, true);
                renderer_.neoPanel(L.teleportReturn,
                                   retReady ? (rSel ? kFtlGold : SDL_Color{20, 48, 60, 245})
                                            : kWellDeep,
                                   retReady ? (rSel ? kFtlGold : kFtlCyan) : kPlateSteel, 3.f,
                                   1.5f);
                renderer_.text(sfont, "R", L.teleportReturn.x + L.teleportReturn.w * 0.5f,
                               L.teleportReturn.y + 10.f, 1.f,
                               retReady ? (rSel ? kInkDark : kFtlCyan) : kTextMuted, true);
            } else if (id == 10 || id == 11 || id == 14 || id == 15) {
                const Rect ab = L.abilityRect[std::size_t(id)];
                bool active = false;
                bool ready = false;
                bool aiming = false;
                float frac = 0.f;
                if (id == 10) {
                    active = cloak_.active;
                    ready = functioning && unlocked && !cloak_.active && cloak_.cooldown <= 0;
                    frac = active && cloak_.duration > 0 ? 1.f - cloak_.elapsed / cloak_.duration
                                                         : 0.f;
                } else if (id == 14) {
                    active = mind_.active;
                    ready = functioning && unlocked && !mind_.active && mind_.cooldown <= 0 &&
                            enemy_.present && hostile_;
                    aiming = abilityAim_ == "mind";
                    frac = active && mind_.duration > 0 ? 1.f - mind_.elapsed / mind_.duration
                                                        : 0.f;
                } else if (id == 15) {
                    active = hacking_.active;
                    aiming = abilityAim_ == "hack";
                    if (hackingTarget_ >= 0) {
                        ready = functioning && unlocked && !hacking_.active &&
                                hacking_.cooldown <= 0 && hackingDrone_.delivered;
                        frac = active && hacking_.duration > 0
                                   ? 1.f - hacking_.elapsed / hacking_.duration
                                   : 0.f;
                    } else {
                        ready = functioning && unlocked && parts_ > 0 && enemy_.present && hostile_;
                    }
                } else if (id == 11) {
                    const auto& bp = catalog_.equipment(source->definition.weapon);
                    const float cd = source->artillery.cooldown > 0
                                         ? source->artillery.cooldown
                                         : std::max(.1f, bp.cooldown);
                    frac = std::clamp(source->artillery.charge / cd, 0.f, 1.f);
                    active = functioning;
                }
                const bool abHov = ab.contains(mouseX_, mouseY_);
                const SDL_Color border = aiming  ? kFtlGold
                                         : active ? kFtlCyan
                                         : ready  ? (abHov ? kFtlGold : kFtlGreen)
                                                  : kPlateSteel;
                renderer_.neoPanel(ab,
                                   ready && abHov ? SDL_Color{48, 44, 16, 245} : kWellDeep, border,
                                   3.f, 1.5f);
                if (frac > 0.f) {
                    const float fh = std::round((ab.h - 20.f) * std::clamp(frac, 0.f, 1.f));
                    renderer_.fill({ab.x + 4.f, ab.y + ab.h - 4.f - fh, ab.w - 8.f, fh},
                                   id == 11 ? kTextIvory : kFtlCyan);
                }
                renderer_.text(sfont, abilityShortTag(id), ab.x + ab.w * 0.5f, ab.y + 4.f, 1.f,
                               aiming || (ready && abHov) ? kFtlGold
                               : active                   ? kFtlCyan
                               : ready                    ? kFtlGreen
                                                          : kTextMuted,
                               true);
            }
            (void)damaged;
        }
    }

    // -----------------------------------------------------------------------
    // 3. Weapons Deck (Integrated system:3 spine + cards + AUTOFIRE)
    // -----------------------------------------------------------------------
    if (L.weaponsDock.w > 0.f) {
        const auto* wpnSys = system(3);
        const bool anySalvoReady = std::ranges::any_of(
            combatWeapons_, [](const auto& w) { return w.salvoHold && w.chargeLevel > 0; });
        renderer_.neoPlate(L.weaponsDock,
                           salvoHoldMode_ ? (anySalvoReady ? kFtlGold : kFtlCyan) : kPlateIvory,
                           kWellDark, 6.f, 2.f, 2.f);

        // Integrated Weapons Power Spine (system:3)
        if (wpnSys) {
            const Rect r = L.systemRect[3];
            const bool hov = r.contains(mouseX_, mouseY_);
            renderer_.neoPanel(r, hov ? kWellHover : kWellDeep,
                               hov ? kFtlGold : SDL_Color{56, 72, 76, 220}, 3.f, hov ? 1.5f : 1.f);
            const int maxP = std::max(1, wpnSys->definition.power);
            const float wellTop = r.y + 8.f;
            const float wellH = 36.f;
            if (maxP <= 4) {
                for (int b = 0; b < maxP; ++b) {
                    drawPowerCell(*wpnSys, b,
                                  {r.x + 4.f, wellTop + wellH - float(b + 1) * 9.f + 1.f,
                                   r.w - 8.f, 6.f});
                }
            } else {
                const float colW = std::floor((r.w - 8.f) * 0.5f);
                for (int b = 0; b < maxP; ++b) {
                    drawPowerCell(*wpnSys, b,
                                  {r.x + 3.f + float(b % 2) * (colW + 2.f),
                                   wellTop + wellH - float(b / 2 + 1) * 9.f + 1.f, colW, 6.f});
                }
            }
            drawSystemIcon(*wpnSys, r.x + r.w * 0.5f, r.y + r.h - 13.f, 20.f);
        }

        // Weapon Cards
        for (int i = 0; i < L.weaponCount; ++i) {
            const Rect card = L.weaponSlot[std::size_t(i)];
            const int dense = logicalArmamentIndex("weapon", i);
            const bool equipped = dense >= 0 && dense < int(ship_.weapons.size());
            const bool hov = card.contains(mouseX_, mouseY_);
            if (!equipped) {
                renderer_.neoPanel(card, {12, 18, 22, 210}, {58, 72, 76, 150}, 3.f, 1.f);
                continue;
            }
            const bool powered = dense < int(weaponPower_.size()) && weaponPower_[std::size_t(dense)];
            const bool aimed = aiming_ == dense;
            const auto& bp = catalog_.equipment(ship_.weapons[std::size_t(dense)]);
            const auto& cw = combatWeapons_[std::size_t(dense)];
            const bool targeted = cw.targetRoom >= 0;
            const bool staged = cw.salvoHold && cw.chargeLevel > 0;
            const bool ready = powered && cw.chargeLevel > 0;
            const float chargeRatio =
                cw.chargeLevel > 0 ? 1.f
                : cw.cooldown > 0  ? std::clamp(cw.charge / cw.cooldown, 0.f, 1.f)
                                   : 0.f;

            const SDL_Color border = aimed    ? kFtlGold
                                     : staged ? kFtlCyan
                                     : ready  ? kFtlGreen
                                     : hov    ? kPlateIvory
                                     : powered ? SDL_Color{120, 146, 144, 220}
                                               : SDL_Color{56, 70, 74, 190};
            const SDL_Color bg = aimed    ? SDL_Color{52, 44, 16, 246}
                                 : staged ? SDL_Color{14, 48, 56, 246}
                                 : ready  ? SDL_Color{16, 44, 26, 244}
                                 : hov    ? kWellHover
                                          : kWellDeep;
            renderer_.neoPanel(card, bg, border, 3.f, (aimed || staged || hov) ? 1.5f : 1.f);

            // Power pips along left inner rail
            const int reqPwr = std::clamp(bp.power, 1, 4);
            for (int p = 0; p < reqPwr; ++p) {
                const Rect pip{card.x + 4.f, card.y + 38.f - float(p) * 8.f, 5.f, 6.f};
                if (powered) {
                    greenCells.push_back(pip);
                } else {
                    pushFrame(emptyFrames, pip);
                }
            }

            // Compact Title (up to 2 crisp lines)
            const std::string title = compactArmamentTitle(
                bp.title.reference ? texts_.get(bp.title.value, locale_) : bp.title.value);
            const auto lines = renderer_.wrappedLines(sfont, title, card.w - 22.f, 1.f, false);
            for (std::size_t li = 0; li < std::min<std::size_t>(2, lines.size()); ++li) {
                renderer_.text(sfont, lines[li], card.x + 12.f, card.y + 4.f + float(li) * 12.f,
                               1.f, powered ? kTextIvory : kTextMuted);
            }

            // D-pad shortcut arrow (Up / Right / Down / Left) in bottom-right above charge bar
            const float dx = card.x + card.w - 8.f;
            const float dy = card.y + 33.f;
            const SDL_Color dCol = aimed ? kFtlGold : (powered ? kPlateIvory : kTextMuted);
            if (i == 0) {
                renderer_.polygon({{dx, dy - 4.f}, {dx + 4.f, dy + 3.f}, {dx - 4.f, dy + 3.f}}, dCol);
            } else if (i == 1) {
                renderer_.polygon({{dx + 4.f, dy}, {dx - 3.f, dy - 4.f}, {dx - 3.f, dy + 4.f}}, dCol);
            } else if (i == 2) {
                renderer_.polygon({{dx, dy + 4.f}, {dx + 4.f, dy - 3.f}, {dx - 4.f, dy - 3.f}}, dCol);
            } else {
                renderer_.polygon({{dx - 4.f, dy}, {dx + 3.f, dy - 4.f}, {dx + 3.f, dy + 4.f}}, dCol);
            }

            // Prominent bottom OLED charge bar (h = 6px)
            const SDL_Color barCol = staged   ? kFtlCyan
                                     : targeted ? (cw.autofire ? kFtlGold : kFtlRed)
                                     : ready  ? kFtlGreen
                                              : kTextIvory;
            renderer_.neoBar({card.x + 4.f, card.y + card.h - 9.f, card.w - 8.f, 6.f},
                             powered ? chargeRatio : 0.f, barCol, {24, 34, 40, 235}, {0, 0, 0, 0});
        }

        // Weapons Deck Footer: Ivory WEAPONS cap + SALVO badge + AUTOFIRE pill
        const float footY = L.weaponsDock.y + 60.f;
        renderer_.fill({L.weaponsDock.x + 42.f, footY, 64.f, 16.f}, kPlateIvory);
        renderer_.text(sfont, "WEAPONS", L.weaponsDock.x + 74.f, footY + 2.f, 1.f, kInkDark, true);
        if (salvoHoldMode_) {
            renderer_.fill({L.weaponsDock.x + 110.f, footY, 54.f, 16.f},
                           anySalvoReady ? kFtlGold : kFtlCyan);
            renderer_.text(sfont, "SALVO", L.weaponsDock.x + 137.f, footY + 2.f, 1.f, kInkDark,
                           true);
        }
        if (!tutorialOwned_) {
            const bool afHov = L.autofire.contains(mouseX_, mouseY_);
            if (autofire_) {
                renderer_.fill(L.autofire, afHov ? SDL_Color{255, 232, 118, 255} : kFtlGold);
                renderer_.text(sfont, "AUTOFIRE", L.autofire.x + L.autofire.w * 0.5f,
                               L.autofire.y + 2.f, 1.f, kInkDark, true);
            } else {
                renderer_.neoPanel(L.autofire, afHov ? kWellHover : kWellDeep,
                                   afHov ? kFtlGold : kPlateSteel, 3.f, 1.f);
                renderer_.text(sfont, "AUTOFIRE", L.autofire.x + L.autofire.w * 0.5f,
                               L.autofire.y + 2.f, 1.f, afHov ? kFtlGold : kTextMuted, true);
            }
        }
    }

    // -----------------------------------------------------------------------
    // 4. Drones Deck (Integrated system:4 spine + cards — replaces classic bitmaps!)
    // -----------------------------------------------------------------------
    if (L.dronesDock.w > 0.f) {
        const auto* drnSys = system(4);
        renderer_.neoPlate(L.dronesDock, kPlateIvory, kWellDark, 6.f, 2.f, 2.f);
        if (drnSys) {
            const Rect r = L.systemRect[4];
            const bool hov = r.contains(mouseX_, mouseY_);
            renderer_.neoPanel(r, hov ? kWellHover : kWellDeep,
                               hov ? kFtlGold : SDL_Color{56, 72, 76, 220}, 3.f, hov ? 1.5f : 1.f);
            const int maxP = std::max(1, drnSys->definition.power);
            const float wellTop = r.y + 8.f;
            const float wellH = 36.f;
            if (maxP <= 4) {
                for (int b = 0; b < maxP; ++b) {
                    drawPowerCell(*drnSys, b,
                                  {r.x + 4.f, wellTop + wellH - float(b + 1) * 9.f + 1.f,
                                   r.w - 8.f, 6.f});
                }
            } else {
                const float colW = std::floor((r.w - 8.f) * 0.5f);
                for (int b = 0; b < maxP; ++b) {
                    drawPowerCell(*drnSys, b,
                                  {r.x + 3.f + float(b % 2) * (colW + 2.f),
                                   wellTop + wellH - float(b / 2 + 1) * 9.f + 1.f, colW, 6.f});
                }
            }
            drawSystemIcon(*drnSys, r.x + r.w * 0.5f, r.y + r.h - 13.f, 20.f);
        }

        for (int i = 0; i < L.droneCount; ++i) {
            const Rect card = L.droneSlot[std::size_t(i)];
            const int dense = logicalArmamentIndex("drone", i);
            const bool equipped = dense >= 0 && dense < int(ship_.drones.size());
            const bool hov = card.contains(mouseX_, mouseY_);
            if (!equipped) {
                renderer_.neoPanel(card, {12, 18, 22, 210}, {58, 72, 76, 150}, 3.f, 1.f);
                continue;
            }
            const auto& bp = catalog_.equipment(ship_.drones[std::size_t(dense)]);
            const auto& cd = combatDrones_[std::size_t(dense)];
            const bool rebuilding = !cd.powered && cd.rebuildTimer > 0.f;
            const SDL_Color border = rebuilding ? kFtlRed
                                     : cd.powered ? kFtlGreen
                                     : hov        ? kFtlGold
                                                  : SDL_Color{58, 72, 76, 195};
            renderer_.neoPanel(card,
                               cd.powered ? SDL_Color{16, 44, 28, 244}
                                          : (hov ? kWellHover : kWellDeep),
                               border, 3.f, (cd.powered || hov) ? 1.5f : 1.f);
            const int reqPwr = std::clamp(bp.power, 1, 4);
            for (int p = 0; p < reqPwr; ++p) {
                const Rect pip{card.x + 4.f, card.y + 38.f - float(p) * 8.f, 5.f, 6.f};
                if (cd.powered) {
                    greenCells.push_back(pip);
                } else {
                    pushFrame(emptyFrames, pip);
                }
            }
            const std::string title = compactArmamentTitle(
                bp.title.reference ? texts_.get(bp.title.value, locale_) : bp.title.value);
            const auto lines = renderer_.wrappedLines(sfont, title, card.w - 16.f, 1.f, false);
            for (std::size_t li = 0; li < std::min<std::size_t>(2, lines.size()); ++li) {
                renderer_.text(sfont, lines[li], card.x + 12.f, card.y + 4.f + float(li) * 12.f,
                               1.f, cd.powered ? kTextIvory : kTextMuted);
            }
            const char* tag = rebuilding ? "REBLD" : (cd.powered ? "ON" : "OFF");
            renderer_.text(sfont, tag, card.x + card.w * 0.5f + 4.f, card.y + card.h - 14.f, 1.f,
                           rebuilding ? kFtlRed : (cd.powered ? kFtlGreen : kTextMuted), true);
        }

        const float footY = L.dronesDock.y + 60.f;
        renderer_.fill({L.dronesDock.x + 42.f, footY, 56.f, 16.f}, kPlateIvory);
        renderer_.text(sfont, "DRONES", L.dronesDock.x + 70.f, footY + 2.f, 1.f, kInkDark, true);
    }

    // -----------------------------------------------------------------------
    // 5. Subsystems & Vita Quick-Door Bay (Right-anchored to x = 1272)
    // -----------------------------------------------------------------------
    if (L.subsysDock.w > 0.f) {
        renderer_.neoPlate(L.subsysDock, kPlateIvory, kWellDark, 6.f, 2.f, 2.f);

        for (int id : {6, 7, 8}) {
            const auto* source = system(id);
            if (!source) {
                continue;
            }
            const Rect r = L.systemRect[std::size_t(id)];
            const bool hov = r.contains(mouseX_, mouseY_);
            const bool unmannedPilot = id == 6 && source->manningLevel <= 0;
            const SDL_Color border = source->health <= 0 ? kFtlRed
                                     : unmannedPilot     ? kFtlAmber
                                     : hov               ? kFtlGold
                                                         : SDL_Color{56, 72, 76, 220};
            renderer_.neoPanel(r, hov ? kWellHover : kWellDeep, border, 3.f, hov ? 1.5f : 1.f);

            // Top short tag (PLT / SNS / DRS) + manning/boost dot
            renderer_.text(sfont, subsysShortTag(id), r.x + 4.f, r.y + 3.f, 1.f,
                           unmannedPilot ? kFtlAmber : kTextIvory);
            if (source->manningLevel > 0) {
                const SDL_Color mCol = (id == 7 || id == 8)        ? kFtlCyan
                                       : source->manningLevel >= 3 ? kFtlGold
                                       : source->manningLevel == 2 ? kFtlGreen
                                                                   : kTextIvory;
                renderer_.fill({r.x + r.w - 8.f, r.y + 4.f, 5.f, 5.f}, mCol);
            } else if (unmannedPilot) {
                renderer_.text(sfont, "!", r.x + r.w - 7.f, r.y + 3.f, 1.f, kFtlRed, true);
            }

            // Crisp 20x20 FTL system icon centered
            drawSystemIcon(*source, r.x + r.w * 0.5f, r.y + 34.f, 20.f);

            // Chunky horizontal level pips along bottom (max 3 + optional cyan +1 boost pip)
            const int maxL = std::clamp(source->definition.power, 1, 3);
            const bool boosted = (id == 7 || id == 8) && source->manningLevel > 0 &&
                                 source->health > 0 && source->ion <= 0;
            const int slots = maxL + (boosted ? 1 : 0);
            const float pipW = std::floor((r.w - 8.f - float(slots - 1) * 2.f) / float(slots));
            for (int b = 0; b < maxL; ++b) {
                const Rect box{r.x + 4.f + float(b) * (pipW + 2.f), r.y + r.h - 11.f, pipW, 7.f};
                drawPowerCell(*source, b, box);
            }
            if (boosted) {
                cyanCells.push_back(
                    {r.x + 4.f + float(maxL) * (pipW + 2.f), r.y + r.h - 11.f, pipW, 7.f});
            }
        }

        // Fat thumb-friendly Door Master Pad (OPEN / SEAL — 48x34 each!)
        if (system(8)) {
            const auto* drs = system(8);
            const bool doorsOk = drs->health > 0 && drs->power > 0 && drs->ion <= 0;
            const bool openHov = L.doorsOpen.contains(mouseX_, mouseY_);
            const bool closeHov = L.doorsClose.contains(mouseX_, mouseY_);
            renderer_.neoPanel(L.doorsOpen,
                               doorsOk ? (openHov ? SDL_Color{62, 46, 16, 248}
                                                  : SDL_Color{28, 34, 38, 246})
                                       : kWellDeep,
                               doorsOk ? (openHov ? kFtlGold : kFtlAmber) : kPlateSteel, 3.f,
                               1.5f);
            renderer_.text(sfont, "OPEN", L.doorsOpen.x + L.doorsOpen.w * 0.5f,
                           L.doorsOpen.y + 10.f, 1.f,
                           doorsOk ? (openHov ? kFtlGold : kTextIvory) : kTextMuted, true);

            renderer_.neoPanel(L.doorsClose,
                               doorsOk ? (closeHov ? SDL_Color{18, 52, 54, 248}
                                                   : SDL_Color{22, 34, 38, 246})
                                       : kWellDeep,
                               doorsOk ? (closeHov ? kFtlGold : kFtlCyan) : kPlateSteel, 3.f,
                               1.5f);
            renderer_.text(sfont, "SEAL", L.doorsClose.x + L.doorsClose.w * 0.5f,
                           L.doorsClose.y + 10.f, 1.f,
                           doorsOk ? (closeHov ? kFtlGold : kTextIvory) : kTextMuted, true);
        }

        // Backup Battery (id=12): Top clickable BAT trigger + bottom level pips
        if (const auto* bat = system(12)) {
            const bool unlocked = bat->health > 0 && bat->ion <= 0 &&
                                  (!bat->hackActive || bat->hackLevel <= 1);
            const bool ready = unlocked && !battery_.active && battery_.cooldown <= 0;
            const bool abHov = L.abilityRect[12].contains(mouseX_, mouseY_);
            const float frac = battery_.active && battery_.duration > 0
                                   ? 1.f - battery_.elapsed / battery_.duration
                                   : 0.f;
            renderer_.neoPanel(L.abilityRect[12],
                               battery_.active ? SDL_Color{56, 44, 14, 248}
                               : ready && abHov ? SDL_Color{48, 44, 16, 246}
                                                : kWellDeep,
                               battery_.active ? kFtlGold : (ready ? kFtlGreen : kPlateSteel), 3.f,
                               1.5f);
            renderer_.text(sfont, "BAT", L.abilityRect[12].x + L.abilityRect[12].w * 0.5f,
                           L.abilityRect[12].y + 5.f, 1.f,
                           battery_.active ? kFtlGold : (ready ? kFtlGreen : kTextMuted), true);
            renderer_.neoBar({L.abilityRect[12].x + 4.f, L.abilityRect[12].y + 22.f,
                              L.abilityRect[12].w - 8.f, 8.f},
                             battery_.active ? frac : (ready ? 1.f : 0.f),
                             battery_.active ? kFtlGold : kFtlGreen, {24, 32, 38, 230},
                             {0, 0, 0, 0});

            const Rect br = L.systemRect[12];
            renderer_.neoPanel(br, kWellDeep, SDL_Color{56, 72, 76, 220}, 3.f, 1.f);
            drawSystemIcon(*bat, br.x + 14.f, br.y + br.h * 0.5f, 18.f);
            const int maxL = std::clamp(bat->definition.power, 1, 2);
            for (int b = 0; b < maxL; ++b) {
                drawPowerCell(*bat, b, {br.x + 26.f, br.y + 18.f - float(b) * 10.f, 16.f, 7.f});
            }
        }
    }

    // Flush batched power cells in ~8 GPU calls total!
    if (!emptyFrames.empty()) {
        renderer_.fillRects(emptyFrames, {148, 164, 162, 165});
    }
    if (!ionFrames.empty()) {
        renderer_.fillRects(ionFrames, kFtlCyan);
    }
    if (!dmgFrames.empty()) {
        renderer_.fillRects(dmgFrames, kFtlRed);
    }
    if (!greenCells.empty()) {
        renderer_.fillRects(greenCells, kFtlGreen);
    }
    if (!whiteCells.empty()) {
        renderer_.fillRects(whiteCells, kTextIvory);
    }
    if (!cyanCells.empty()) {
        renderer_.fillRects(cyanCells, kFtlCyan);
    }
    if (!hackCells.empty()) {
        renderer_.fillRects(hackCells, kFtlHack);
    }
    if (!repairCells.empty()) {
        renderer_.fillRects(repairCells, kFtlGold);
    }
    if (!redCells.empty()) {
        renderer_.fillRects(redCells, kFtlRed);
    }
    if (!amberFrames.empty()) {
        renderer_.fillRects(amberFrames, kFtlAmber);
    }
}

void Run::renderNeoWeaponDeck(int /*x*/) {
    // Handled inside renderNeoBottomDeck() so Systems, Weapons, Drones, and Subsystems
    // share one pixel-snapped horizontal deck with zero overlap.
}

// ---------------------------------------------------------------------------
// Event Dialog (FTL 2 Titanium-Ivory Frame + Telemetry Header + [BLUE] Pills)
// ---------------------------------------------------------------------------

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
    const Rect panel{320.f + float(frameX) + offset, 132.f, float(frameWidth + 14), 408.f};
    renderer_.fill({0, 0, 1280, 720}, {0, 4, 8, 120});
    renderer_.neoPlate(panel, kPlateIvory, kWellDark, 8.f, 2.f, 2.f);

    // Signature ivory header strip with live resource telemetry in dark-teal ink
    const std::string stats = "HULL " + std::to_string(hull_) + "/" + std::to_string(ship_.hull) +
                              "   |   SCRAP " + std::to_string(scrap_) + "   |   FUEL " +
                              std::to_string(fuel_) + "   |   MSL " + std::to_string(missiles_) +
                              "   |   DRN " + std::to_string(parts_);
    renderer_.fill({panel.x + 4.f, panel.y + 4.f, panel.w - 8.f, 22.f}, kPlateIvory);
    renderer_.text(sfont, stats, panel.x + panel.w * 0.5f, panel.y + 9.f, 1.f, kInkDark, true);

    float y = 170.f;
    for (const auto& line : eventLines()) {
        text(line, 352.f + offset, y, eventFontSize_, false, kTextIvory);
        y += textLineHeight(eventFontSize_, eventText_);
    }
    if (rewardWidth > 0 && rewardHeight > 0) {
        const int centerY = static_cast<int>(y + 30.f + 5.f);
        const float left = static_cast<float>(629 - rewardWidth / 2) + offset;
        const float top = static_cast<float>(centerY - rewardHeight / 2);
        const float width = static_cast<float>(rewardWidth + 5);
        const float height = static_cast<float>(rewardHeight);
        const float row = top + static_cast<float>(rewardHeight > 32 ? (rewardHeight - 32) / 2 : 0);
        renderer_.neoPlate({left, top, width, height}, kPlateSteel, kWellDeep, 6.f, 1.5f, 1.5f);
        if (pendingResources_.visible()) {
            resourceBox(pendingResources_, left, row + 16, true, kTextIvory, false);
        }
        drawRewardEntries(rewards, left, row, kTextIvory);
    }
    for (std::size_t index = 0; index < choices_.size(); ++index) {
        const float top = choiceRow(index);
        const float rowH = choiceHeight(index);
        const auto& choice = choices_[index];
        const Rect hit{352.f + offset, top - 10.f, 565.f, rowH};
        const bool focused = choice.enabled && hit.contains(mouseX_, mouseY_);
        if (focused || choice.blueChoice) {
            const SDL_Color barBg = focused
                                        ? (choice.blueChoice ? SDL_Color{16, 62, 82, 232}
                                                             : SDL_Color{56, 48, 16, 225})
                                        : SDL_Color{12, 36, 48, 175};
            const SDL_Color barBorder = focused
                                            ? (choice.blueChoice ? kFtlCyan : kFtlGold)
                                            : SDL_Color{58, 168, 220, 175};
            renderer_.neoPanel({hit.x - 8.f, hit.y + 1.f, hit.w + 16.f, rowH - 2.f}, barBg,
                               barBorder, 4.f, focused ? 1.5f : 1.f);
        }
        const SDL_Color color = !choice.enabled   ? SDL_Color{130, 142, 140, 210}
                                : focused         ? (choice.blueChoice ? SDL_Color{150, 245, 255, 255}
                                                                       : kFtlGold)
                                : choice.blueChoice ? SDL_Color{76, 214, 255, 255}
                                                    : kTextIvory;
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
            renderer_.neoPanel({textX - 2.f, textTop, 42.f, 18.f}, {14, 82, 115, 245}, kFtlCyan,
                               4.f, 1.f);
            renderer_.text(sfont, "BLUE", textX + 19.f, textTop + 3.f, 1.f, kTextIvory, true);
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
            renderer_.neoPanel({boxX, boxY, boxW, boxH}, kWellDeep, color, 4.f, 1.5f);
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

// ---------------------------------------------------------------------------
// Star Map Pursuit Planner (+1/+2/+3 Fleet Arcs + Cyan EXIT Path + Safe Badge)
// ---------------------------------------------------------------------------

void Run::renderPursuitPlanner() {
    if (!options_.pursuitPlanner || campaign_.active) {
        return;
    }
    const auto& beacons = graph_.beacons();
    const int baseMove = graph_.nextFleetMove();
    const float fleetBaseX = 971.f + float(graph_.dangerX());
    const float fleetY = float(graph_.dangerY()) - 375.f;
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
    int exitId = -1;
    for (std::size_t i = 0; i < beacons.size(); ++i) {
        if (beacons[i].exit) {
            exitId = int(i);
            break;
        }
    }
    TravelGraph simNext = graph_;
    simNext.advanceFleet();
    for (std::size_t i = 0; i < beacons.size(); ++i) {
        const auto& b = beacons[i];
        if (!b.fleet && !b.visited && (b.store || b.quest) && simNext.beacons()[i].fleet) {
            neoRing(renderer_, 385.f + float(b.x), 123.f + float(b.y), 14.f, 2.f, kFtlRed);
        }
    }
    const int hovered = hoveredBeacon();
    const int startNode = hovered >= 0 ? hovered : graph_.current();
    std::string badgeText;
    SDL_Color badgeCol = kFtlCyan;
    if (exitId >= 0 && startNode >= 0 && startNode < int(beacons.size())) {
        const auto path = graph_.shortestPath(startNode, exitId);
        if (!path.empty()) {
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
                                      {112, 236, 242, 195});
                }
            }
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
                badgeCol = extraMargin <= 1 ? kFtlGold : kFtlGreen;
            } else {
                badgeText = "EXIT " + std::to_string(jumpsToExit) +
                            (jumpsToExit == 1 ? " JUMP  |  FLEET DIVE!" : " JUMPS  |  FLEET DIVE!");
                badgeCol = kFtlRed;
            }
        }
    }
    renderer_.setClip(std::nullopt);
    if (!badgeText.empty()) {
        auto& font = renderer_.font("fonts/JustinFont12Bold.font");
        const float bw = renderer_.measure(font, badgeText) + 24.f;
        const float bx = std::round(1088.f - bw);
        const float by = 88.f;
        renderer_.neoPlate({bx, by, bw, 28.f}, badgeCol, kWellDeep, 6.f, 2.f, 2.f);
        renderer_.text(font, badgeText, bx + bw * 0.5f, by + 5.f, 1.f, badgeCol, true);
    }
}

// ---------------------------------------------------------------------------
// Store Loadout Comparison Dock
// ---------------------------------------------------------------------------

void Run::renderNeoStoreLoadout() {
    auto& font = renderer_.font("fonts/JustinFont12Bold.font");
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const float offset = std::max(283.f, managementPanelX()) - 340.f;
    const float x = 940.f + offset;
    const float y = 296.f;
    const float w = 328.f;
    const float h = 296.f;
    renderer_.neoPlate({x, y, w, h}, kPlateIvory, kWellDark, 8.f, 2.f, 2.f);
    renderer_.fill({x + 4.f, y + 4.f, w - 8.f, 24.f}, kPlateIvory);
    renderer_.text(font, "YOUR LOADOUT", x + 12.f, y + 7.f, 1.f, kInkDark);
    const std::string pwrTag = "FREE PWR: " + std::to_string(availablePower());
    renderer_.text(sfont, pwrTag, x + w - 12.f - renderer_.measure(sfont, pwrTag), y + 10.f, 1.f,
                   kInkDark);

    float cy = y + 36.f;
    renderer_.text(sfont,
                   "WEAPONS (" + std::to_string(ship_.weapons.size()) + "/" +
                       std::to_string(ship_.weaponSlots) + ")",
                   x + 14.f, cy, 1.f, kTextMuted);
    cy += 16.f;
    for (int i = 0; i < ship_.weaponSlots; ++i) {
        if (i < int(ship_.weapons.size())) {
            const auto& bp = catalog_.equipment(ship_.weapons[std::size_t(i)]);
            const std::string title = compactArmamentTitle(
                bp.title.reference ? texts_.get(bp.title.value, locale_) : bp.title.value);
            std::string spec = std::to_string(bp.power) + "P ";
            if (bp.type == "BEAM") {
                spec += std::to_string(bp.damage) + "B ";
            } else {
                spec += std::to_string(std::max(1, bp.shots)) + "x" + std::to_string(bp.damage) +
                        " ";
            }
            spec += std::to_string(int(std::round(bp.cooldown))) + "s";
            renderer_.text(sfont, title, x + 16.f, cy, 1.f, kTextIvory);
            renderer_.text(sfont, spec, x + w - 14.f - renderer_.measure(sfont, spec), cy, 1.f,
                           kFtlGold);
        } else {
            renderer_.text(sfont, "- Empty Slot -", x + 16.f, cy, 1.f, {95, 115, 115, 175});
        }
        cy += 17.f;
    }

    cy += 6.f;
    renderer_.text(sfont,
                   "DRONES (" + std::to_string(ship_.drones.size()) + "/" +
                       std::to_string(ship_.droneSlots) + ")",
                   x + 14.f, cy, 1.f, kTextMuted);
    cy += 16.f;
    for (int i = 0; i < ship_.droneSlots; ++i) {
        if (i < int(ship_.drones.size())) {
            const auto& bp = catalog_.equipment(ship_.drones[std::size_t(i)]);
            const std::string title = compactArmamentTitle(
                bp.title.reference ? texts_.get(bp.title.value, locale_) : bp.title.value);
            const std::string spec = std::to_string(bp.power) + "P";
            renderer_.text(sfont, title, x + 16.f, cy, 1.f, kTextIvory);
            renderer_.text(sfont, spec, x + w - 14.f - renderer_.measure(sfont, spec), cy, 1.f,
                           kFtlCyan);
        } else {
            renderer_.text(sfont, "- Empty Slot -", x + 16.f, cy, 1.f, {95, 115, 115, 175});
        }
        cy += 17.f;
    }

    cy += 6.f;
    renderer_.text(sfont,
                   "AUGMENTS (" + std::to_string(ship_.augments.size()) + "/3)",
                   x + 14.f, cy, 1.f, kTextMuted);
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

// ---------------------------------------------------------------------------
// Pause Menu Vita Battery & Clock Telemetry Pill
// ---------------------------------------------------------------------------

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
        (cachedPct >= 0 && cachedPct <= 15 && !cachedCharging) ? kFtlRed
        : cachedCharging                                       ? kFtlGreen
                                                               : kPlateIvory;
    const float pw = renderer_.measure(font, status) + 24.f;
    const float px = std::round(1272.f - pw);
    const float py = 40.f;
    renderer_.neoPlate({px, py, pw, 28.f}, col, kWellDeep, 6.f, 2.f, 2.f);
    renderer_.text(font, status, px + pw * 0.5f, py + 5.f, 1.f, col, true);
#endif
}

} // namespace ftl
