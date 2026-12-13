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
// Authentic Original FTL Silver-Steel Palette: cool brushed metallic slate-silver
// glass, bright silver-ivory bevel borders, soft ice-silver glow, real FTL icons.
constexpr SDL_Color kBorderCream{228, 238, 232, 238};
constexpr SDL_Color kBorderSoft{176, 190, 192, 200};
constexpr SDL_Color kGlowCyan{178, 214, 214, 255};
constexpr SDL_Color kGlassTop{66, 78, 86, 208};
constexpr SDL_Color kGlassBot{30, 38, 44, 228};
constexpr SDL_Color kGlassAlertTop{108, 36, 40, 224};
constexpr SDL_Color kGlassAlertBot{48, 16, 20, 238};
constexpr SDL_Color kGlassReadyTop{42, 78, 66, 216};
constexpr SDL_Color kGlassReadyBot{22, 44, 38, 232};
constexpr SDL_Color kGlassGoldTop{245, 224, 96, 245};
constexpr SDL_Color kGlassGoldBot{214, 174, 46, 250};
constexpr SDL_Color kInkDark{28, 44, 48, 255};
constexpr SDL_Color kTextIvory{240, 246, 236, 255};
constexpr SDL_Color kTextMuted{178, 192, 194, 225};
constexpr SDL_Color kFtlGreen{96, 246, 118, 255};
constexpr SDL_Color kFtlShield{72, 184, 255, 255};
constexpr SDL_Color kFtlGold{252, 220, 82, 255};
constexpr SDL_Color kFtlAmber{255, 156, 56, 255};
constexpr SDL_Color kFtlRed{255, 82, 82, 255};
constexpr SDL_Color kFtlCyan{128, 236, 244, 255};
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

std::string compactArmamentTitle(std::string title) {
    if (const auto pos = title.find(" Mark "); pos != std::string::npos) {
        title.replace(pos, 6, " ");
    }
    if (const auto pos = title.find(" Mk."); pos != std::string::npos) {
        title.replace(pos, 4, " ");
    }
    return title;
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
// Single-Source-of-Truth Layout Helpers (Controller-First Vita vs Classic PC)
// ---------------------------------------------------------------------------

Rect Run::hudJumpRect() const {
    if (neoUi()) {
        return {460.f, 8.f, 108.f, 34.f};
    }
    return {524, 22, 99, 50};
}

Rect Run::hudShipRect() const {
    // Replaced by L + Triangle on Vita controller-first HUD.
    if (neoUi()) {
        return {};
    }
    return {625, 22, 74, 55};
}

Rect Run::crewSlotRect(std::size_t index) const {
    if (neoUi()) {
        return {10.f, 148.f + float(index) * 32.f, 108.f, 28.f};
    }
    return {10.f, 155.f + float(index) * 30.f, 86.f, 27.f};
}

Rect Run::stationButtonRect(bool save, std::size_t crewCount) const {
    // Replaced by L + Cross (Return) & Hold-R Radial (Save Stations) on Vita.
    if (neoUi()) {
        return {};
    }
    const float stationY = 154.f + float(crewCount) * 30.f;
    return save ? Rect{11.f, stationY - 4.f, 40.f, 40.f}
                : Rect{52.f, stationY - 4.f, 40.f, 40.f};
}

Run::NeoDockLayout Run::computeNeoDockLayout() const {
    NeoDockLayout L{};
    constexpr float kDockY = 620.f;
    constexpr float kDockH = 84.f;
    constexpr float kCardY = 624.f;
    constexpr float kCardH = 76.f;

    // 1. Reactor Core (bottom-left, compact 56x84)
    L.reactor = {10.f, kDockY, 56.f, kDockH};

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

    // 2. Compact Subsystems Pod (right-anchored to x = 1270 — NO clunky PC door buttons!)
    // Piloting, Sensors, Doors (+ Battery trigger when installed) as pure icon status tiles.
    std::vector<int> subSys;
    for (int id : {6, 7, 8}) {
        if (system(id)) {
            subSys.push_back(id);
        }
    }
    const float subGap = 4.f;
    const float subCardW = 40.f;
    const float batCardW = 48.f;
    float subInnerW = 0.f;
    int subPieces = 0;
    for (std::size_t i = 0; i < subSys.size(); ++i) {
        if (subPieces++ > 0) {
            subInnerW += subGap;
        }
        subInnerW += subCardW;
    }
    if (hasBattery) {
        if (subPieces++ > 0) {
            subInnerW += subGap;
        }
        subInnerW += batCardW;
    }
    if (subPieces > 0) {
        const float subDockW = subInnerW + 12.f;
        L.subsysDock = {1270.f - subDockW, kDockY, subDockW, kDockH};
        float cx = L.subsysDock.x + 6.f;
        for (int id : subSys) {
            L.systemRect[std::size_t(id)] = {cx, kCardY, subCardW, kCardH};
            cx += subCardW + subGap;
        }
        if (hasBattery) {
            L.abilityRect[12] = {cx, kCardY, batCardW, 38.f};
            L.systemRect[12] = {cx, kCardY + 40.f, batCardW, 36.f};
        }
    }

    // Dynamic horizontal sizing across Systems + Weapons + Drones
    const float rightLimit = L.subsysDock.w > 0.f ? L.subsysDock.x - 10.f : 1270.f;
    const float availSpan = rightLimit - 74.f;
    auto totalNeeded = [&](float sysW, float abW, float wCardW, float dCardW, float g) {
        float w = 0.f;
        if (!mainSys.empty()) {
            w += 12.f + float(mainSys.size()) * sysW + float(abilityCols) * (abW + 2.f) +
                 float(mainSys.size() - 1) * g;
        }
        if (hasWeapons) {
            if (w > 0.f) {
                w += 8.f;
            }
            w += 12.f + 34.f +
                 (wpnSlots > 0 ? 4.f + float(wpnSlots) * wCardW + float(wpnSlots - 1) * g : 0.f);
        }
        if (hasDrones) {
            if (w > 0.f) {
                w += 8.f;
            }
            w += 12.f + 34.f +
                 (drnSlots > 0 ? 4.f + float(drnSlots) * dCardW + float(drnSlots - 1) * g : 0.f);
        }
        return w;
    };

    float sysW = 46.f;
    float abW = 26.f;
    float wCardW = 104.f;
    float dCardW = 88.f;
    float gap = 4.f;
    if (totalNeeded(sysW, abW, wCardW, dCardW, gap) > availSpan) {
        sysW = 42.f;
        abW = 24.f;
        wCardW = 92.f;
        dCardW = 78.f;
        gap = 4.f;
    }
    if (totalNeeded(sysW, abW, wCardW, dCardW, gap) > availSpan) {
        sysW = 38.f;
        abW = 22.f;
        wCardW = 82.f;
        dCardW = 72.f;
        gap = 3.f;
    }

    float curX = 74.f;

    // 3. Main Systems Tray
    if (!mainSys.empty()) {
        const float w = 12.f + float(mainSys.size()) * sysW + float(abilityCols) * (abW + 2.f) +
                        float(mainSys.size() - 1) * gap;
        L.systemsDock = {curX, kDockY, w, kDockH};
        float sx = curX + 6.f;
        for (int id : mainSys) {
            L.systemRect[std::size_t(id)] = {sx, kCardY, sysW, kCardH};
            sx += sysW;
            if (id == 9) {
                sx += 2.f;
                L.teleportSend = {sx, kCardY, abW, 36.f};
                L.teleportReturn = {sx, kCardY + 40.f, abW, 36.f};
                sx += abW;
            } else if (id == 10 || id == 11 || id == 14 || id == 15) {
                sx += 2.f;
                L.abilityRect[std::size_t(id)] = {sx, kCardY, abW, kCardH};
                sx += abW;
            }
            sx += gap;
        }
        curX = L.systemsDock.x + L.systemsDock.w + 8.f;
    }

    // 4. Weapons Deck (NO giant PC AUTOFIRE button — controlled by R+Left / Radial!)
    if (hasWeapons) {
        const float w =
            12.f + 34.f +
            (wpnSlots > 0 ? 4.f + float(wpnSlots) * wCardW + float(wpnSlots - 1) * gap : 0.f);
        L.weaponsDock = {curX, kDockY, w, kDockH};
        L.systemRect[3] = {curX + 6.f, kCardY, 34.f, kCardH};
        L.weaponCount = wpnSlots;
        float wx = curX + 6.f + 34.f + 4.f;
        for (int i = 0; i < wpnSlots; ++i) {
            L.weaponSlot[std::size_t(i)] = {wx, kCardY + 2.f, wCardW, 68.f};
            wx += wCardW + gap;
        }
        curX = L.weaponsDock.x + L.weaponsDock.w + 8.f;
    }

    // 5. Drones Deck
    if (hasDrones) {
        const float w =
            12.f + 34.f +
            (drnSlots > 0 ? 4.f + float(drnSlots) * dCardW + float(drnSlots - 1) * gap : 0.f);
        L.dronesDock = {curX, kDockY, w, kDockH};
        L.systemRect[4] = {curX + 6.f, kCardY, 34.f, kCardH};
        L.droneCount = drnSlots;
        float dx = curX + 6.f + 34.f + 4.f;
        for (int i = 0; i < drnSlots; ++i) {
            L.droneSlot[std::size_t(i)] = {dx, kCardY + 2.f, dCardW, 68.f};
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
    // Replaced by Hold-Square Ship-Wide Spatial Door Mode & Hold-R Radial on Vita.
    if (neoUi()) {
        return {};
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
// Subtle OLED Edge Glow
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
        edge = {252, 220, 82, Uint8(80 + 45 * pulse)};
    } else if (critHull || hasBoarders) {
        edge = {255, 76, 76, Uint8(90 + 90 * pulse)};
    } else if (lowO2) {
        edge = {112, 236, 242, Uint8(75 + 65 * pulse)};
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

// ---------------------------------------------------------------------------
// Top Telemetry Bar — Painted FTL Glass + Real Icons, ZERO PC Buttons!
// ---------------------------------------------------------------------------

void Run::renderNeoStatusHud() {
    auto& font = renderer_.font("fonts/JustinFont12Bold.font");
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const bool hullBright = hudWarnings_[0].running && hudWarnings_[0].flash <= .330000015f;
    const SDL_Color hullCol = hull_ <= 9    ? kFtlRed
                              : hull_ <= 19 ? kFtlGold
                                            : kFtlGreen;

    // 1. Painted Hull Telemetry Pod (x=10..356, y=8..42)
    renderer_.ftlChrome({10, 8, 346, 34}, hullBright ? kFtlRed : kBorderCream,
                        hullBright ? kFtlRed : kGlowCyan, 7.f,
                        hullBright ? kGlassAlertTop : kGlassTop,
                        hullBright ? kGlassAlertBot : kGlassBot);
    const std::string hullNums = std::to_string(hull_);
    renderer_.text(font, hullNums, 32.f, 16.f, 1.f, hullCol, true);
    const int maxHull = std::max(1, ship_.hull);
    const float barX = 56.f;
    const float barW = 290.f;
    const float step = barW / float(maxHull);
    const float segW = std::max(4.f, std::floor(step - 2.f));
    for (int i = 0; i < maxHull; ++i) {
        const Rect seg{std::floor(barX + float(i) * step), 15.f, segW, 20.f};
        renderer_.ftlPip(seg, hullCol, i < hull_);
    }

    // 2. Scrap Pod with REAL FTL Scrap Icon (x=362..454, y=8..42)
    const float scrapAge =
        scrapFailureAnimation_ > 0 && animation_ >= scrapFailureAnimation_ - 1
            ? (float(animation_ - (scrapFailureAnimation_ - 1)) + uiFraction_) * Time::step
            : -1.f;
    const bool scrapFailed =
        scrapAge >= 0 && scrapAge < 1.98f && std::fmod(scrapAge, .66000003f) <= .330000015f;
    renderer_.ftlChrome({362, 8, 92, 34}, scrapFailed ? kFtlRed : kBorderCream,
                        scrapFailed ? kFtlRed : kGlowCyan, 7.f,
                        scrapFailed ? kGlassAlertTop : kGlassTop,
                        scrapFailed ? kGlassAlertBot : kGlassBot);
    {
        auto& scIcon = renderer_.image("img/ui_icons/icon_scrap.png");
        renderer_.sprite(scIcon, {368, 11, 28, 28}, {0, 0, float(scIcon.w), float(scIcon.h)}, 0.f,
                         scrapFailed ? kFtlRed : kFtlGold);
    }
    const std::string scrapStr = std::to_string(scrap_);
    renderer_.text(font, scrapStr, 446.f - renderer_.measure(font, scrapStr), 16.f, 1.f,
                   scrapFailed ? kFtlRed : kTextIvory);

    // 3. FTL Drive Gauge with REAL FTL loading bars & pilot/engine icons (x=460..568, y=8..42)
    const auto jumpRect = hudJumpRect();
    const bool jumpHov = jumpRect.contains(mouseX_, mouseY_);
    const bool charged = ftlCharge_ >= 85.f;
    const bool pltOk = system(6) && system(6)->health > 0 && system(6)->power > 0 &&
                       hasCrewManning(6);
    const bool engOk = system(1) && system(1)->health > 0 && system(1)->power > 0;
    const bool fly = pltOk && engOk;
    const bool jumpReady = canOpenMap() && charged && fuel_ > 0 && fly;
    const bool ftlBlocked = !charged && !fly;
    if (jumpReady) {
        renderer_.ftlChrome(jumpRect, kFtlGold, kFtlGold, 7.f,
                            jumpHov ? SDL_Color{255, 240, 128, 250} : kGlassGoldTop,
                            kGlassGoldBot);
        renderer_.text(font, "JUMP", jumpRect.x + jumpRect.w * 0.5f, jumpRect.y + 8.f, 1.f,
                       kInkDark, true);
    } else {
        renderer_.ftlChrome(jumpRect, ftlBlocked ? kFtlRed : kBorderCream,
                            ftlBlocked ? kFtlRed : kGlowCyan, 7.f,
                            ftlBlocked ? kGlassAlertTop : kGlassTop,
                            ftlBlocked ? kGlassAlertBot : kGlassBot);
        // Real FTL loading bar art inside recessed glass well
        const float pct = std::clamp(ftlCharge_ / 85.f, 0.f, 1.f);
        auto& loadTex = renderer_.image(fly ? "img/buttons/FTL/FTL_loadingbars.png"
                                            : "img/buttons/FTL/FTL_loadingbars_off.png");
        renderer_.fill({jumpRect.x + 8.f, jumpRect.y + 18.f, 76.f, 10.f}, {20, 26, 32, 205});
        const float fw = std::floor(76.f * pct);
        if (fw > 0.f) {
            renderer_.sprite(loadTex, {jumpRect.x + 8.f, jumpRect.y + 18.f, fw, 10.f},
                             {0.f, 0.f, float(loadTex.w) * pct, float(loadTex.h)});
        }
        renderer_.text(sfont, charged && fuel_ == 0 ? "NO FUEL" : "FTL", jumpRect.x + 10.f,
                       jumpRect.y + 5.f, 1.f,
                       ftlBlocked || (charged && fuel_ == 0) ? kFtlRed : kTextMuted);
        // Real FTL Pilot & Engine status icons on the right side of the gauge
        auto& pTex = renderer_.image(pltOk ? "img/buttons/FTL/FTL_pilot_on.png"
                                           : "img/buttons/FTL/FTL_pilot_off1.png");
        auto& eTex = renderer_.image(engOk ? "img/buttons/FTL/FTL_engine_on.png"
                                           : "img/buttons/FTL/FTL_engine_off1.png");
        renderer_.sprite(pTex, {jumpRect.x + jumpRect.w - 19.f, jumpRect.y + 4.f, 12.f, 12.f},
                         {0, 0, float(pTex.w), float(pTex.h)});
        renderer_.sprite(eTex, {jumpRect.x + jumpRect.w - 19.f, jumpRect.y + 18.f, 12.f, 12.f},
                         {0, 0, float(eTex.w), float(eTex.h)});
    }

    // 4. STORE Pill — ONLY shown when docked at a Store beacon!
    if (hudStoreAvailable()) {
        const auto storeRect = hudStoreRect();
        const bool storeHov = storeRect.contains(mouseX_, mouseY_);
        renderer_.ftlChrome(storeRect, storeHov ? kFtlGold : kFtlGreen,
                            storeHov ? kFtlGold : kFtlGreen, 7.f, kGlassReadyTop, kGlassReadyBot);
        renderer_.text(font, "STORE", storeRect.x + storeRect.w * 0.5f, storeRect.y + 8.f, 1.f,
                       storeHov ? kFtlGold : kFtlGreen, true);
    }

    // 5. Shields Pod with REAL FTL glowing shield orbs (x=10..144, y=46..80)
    const auto* shieldSys = system(0);
    const bool shieldHacked = shieldSys && shieldSys->hackActive && shieldSys->hackLevel > 1;
    const bool shieldBright = hudWarnings_[1].running && hudWarnings_[1].flash <= .330000015f;
    const int maxBubbles = shieldSys ? std::min(4, shieldSys->power / 2) : 0;
    const int activeBubbles = std::clamp(shieldBubbles_, 0, 4);
    renderer_.ftlChrome({10, 46, 134, 34},
                        shieldHacked   ? kFtlHack
                        : shieldBright ? kFtlRed
                                       : kBorderCream,
                        shieldHacked   ? kFtlHack
                        : shieldBright ? kFtlRed
                                       : kGlowCyan,
                        7.f,
                        shieldBright ? kGlassAlertTop : kGlassTop,
                        shieldBright ? kGlassAlertBot : kGlassBot);
    for (int i = 0; i < 4; ++i) {
        const float ox = 20.f + float(i) * 28.f;
        const float oy = 48.f;
        if (i < maxBubbles) {
            const char* orbPath =
                shieldHacked ? (i < activeBubbles ? "img/statusUI/top_shieldsquare1_hacked_charged.png"
                                                  : "img/statusUI/top_shieldsquare1_hacked.png")
                : i < activeBubbles ? "img/statusUI/top_shieldsquare1_on.png"
                                    : "img/statusUI/top_shieldsquare1_off.png";
            auto& orb = renderer_.image(orbPath);
            renderer_.sprite(orb, {ox, oy, 24.f, 24.f}, {0, 0, float(orb.w), float(orb.h)});
        } else {
            neoCircle(renderer_, ox + 12.f, oy + 12.f, 6.f, {16, 28, 34, 175});
        }
    }
    if (superShields_ > 0) {
        auto& ebar = renderer_.image("img/statusUI/energy_shield_bar.png");
        const int cap = std::min(5, superShields_);
        for (int i = 0; i < cap; ++i) {
            renderer_.sprite(ebar, {22.f + float(i) * 22.f, 72.f, 20.f, 5.f},
                             {0, 0, float(ebar.w), float(ebar.h)});
        }
    } else if (shieldSys && shieldCharge_ > 0.f) {
        renderer_.fill({22.f, 73.f, 110.f, 4.f}, {14, 24, 30, 195});
        renderer_.fill({22.f, 73.f, 110.f * std::clamp(shieldCharge_ / 5.f, 0.f, 1.f), 4.f},
                       shieldHacked ? kFtlHack : kFtlShield);
    }

    // 6. Unified Resources Pod with REAL Fuel / Missile / Drone Icons (x=150..356, y=46..80)
    renderer_.ftlChrome({150, 46, 206, 34}, kBorderCream, kGlowCyan, 7.f, kGlassTop, kGlassBot);
    const std::array<std::tuple<const char*, int, bool>, 3> res{{
        {"img/ui_icons/icon_fuel.png", fuel_, fuel_ <= 2},
        {"img/ui_icons/icon_missiles.png", missiles_, missiles_ == 0},
        {"img/ui_icons/icon_drones.png", parts_, parts_ == 0 && system(4) != nullptr},
    }};
    for (int i = 0; i < 3; ++i) {
        const float cx = 156.f + float(i) * 66.f;
        const auto& [iconPath, val, low] = res[std::size_t(i)];
        if (i > 0) {
            renderer_.fill({cx - 3.f, 52.f, 1.f, 22.f}, {178, 192, 196, 115});
        }
        auto& ic = renderer_.image(iconPath);
        renderer_.sprite(ic, {cx, 49.f, 28.f, 28.f}, {0, 0, float(ic.w), float(ic.h)}, 0.f,
                         low ? kFtlRed : kTextIvory);
        const std::string valStr = std::to_string(val);
        renderer_.text(font, valStr, cx + 60.f - renderer_.measure(font, valStr), 55.f, 1.f,
                       low ? kFtlRed : kTextIvory);
    }

    // 7. Evade & O2 Telemetry Pod with REAL Thruster & O2 Icons (x=362..498, y=46..80)
    const int evade = evasion(0);
    const int o2 = int(std::round(oxygen_));
    const bool lowO2 = system(2) && o2 < 45;
    renderer_.ftlChrome({362, 46, 136, 34},
                        evadeShiftActive_ ? kFtlCyan : (lowO2 ? kFtlRed : kBorderCream),
                        evadeShiftActive_ ? kFtlCyan : (lowO2 ? kFtlRed : kGlowCyan), 7.f,
                        lowO2 ? kGlassAlertTop : kGlassTop, lowO2 ? kGlassAlertBot : kGlassBot);
    {
        auto& engIc = renderer_.image(evade == 0 ? "img/icons/s_engines_red1.png"
                                                 : "img/icons/s_engines_green1.png");
        renderer_.sprite(engIc, {368.f, 52.f, 22.f, 22.f}, {17.f, 17.f, 30.f, 30.f}, 0.f,
                         evadeShiftActive_ ? kFtlCyan : SDL_Color{255, 255, 255, 255});
        const std::string evdStr = std::to_string(evade) + "%";
        renderer_.text(sfont, evdStr, 426.f - renderer_.measure(sfont, evdStr), 57.f, 1.f,
                       evadeShiftActive_ ? kFtlCyan : (evade == 0 ? kFtlRed : kTextIvory));

        renderer_.fill({431.f, 52.f, 1.f, 22.f}, {178, 192, 196, 115});

        auto& o2Ic = renderer_.image(lowO2 ? "img/icons/s_oxygen_red1.png"
                                           : "img/icons/s_oxygen_green1.png");
        renderer_.sprite(o2Ic, {435.f, 52.f, 22.f, 22.f}, {17.f, 17.f, 30.f, 30.f});
        const std::string o2Str = std::to_string(o2) + "%";
        renderer_.text(sfont, o2Str, 492.f - renderer_.measure(sfont, o2Str), 57.f, 1.f,
                       lowO2 ? kFtlRed : kTextIvory);
    }
}

// ---------------------------------------------------------------------------
// Left Crew Rail — Painted FTL Glass Cards, ZERO Redundant PC Station Buttons!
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
        const SDL_Color border = (c.dead || c.dying)   ? kFtlCyan
                                 : c.controlled        ? kFtlHack
                                 : c.selected          ? kFtlGreen
                                 : (critical && blink) ? kFtlRed
                                 : (hov || potential)  ? kFtlGold
                                                       : kBorderSoft;
        const SDL_Color glow = c.selected            ? kFtlGreen
                               : (critical && blink) ? kFtlRed
                               : (hov || potential)  ? kFtlGold
                                                     : SDL_Color{174, 204, 206, 145};
        renderer_.ftlChrome(card, border, glow, 5.f,
                            c.selected            ? kGlassReadyTop
                            : (critical && blink) ? kGlassAlertTop
                                                  : kGlassTop,
                            c.selected            ? kGlassReadyBot
                            : (critical && blink) ? kGlassAlertBot
                                                  : kGlassBot);

        const float offset = c.appearance.species == "crystal" ? 2.f : 0.f;
        painter_.crewSprite(c.appearance, card.x + offset, card.y - 2.f, 1, false);

        renderer_.text(sfont, c.appearance.name, card.x + 34.f, card.y + 4.f, 1.f,
                       c.selected ? kFtlGreen : kTextIvory);
        renderer_.fill({card.x + 34.f, card.y + 18.f, 54.f, 5.f}, {12, 22, 28, 200});
        const float fillW = std::round(54.f * hpRatio);
        if (fillW > 0.f) {
            renderer_.ftlPip({card.x + 34.f, card.y + 18.f, fillW, 5.f}, hpCol, true);
        }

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
}

// ---------------------------------------------------------------------------
// Painted FTL 2 Bottom Command Deck (y = 620..704 — Soft Glass, Real Icons!)
// ---------------------------------------------------------------------------

void Run::renderNeoBottomDeck() {
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const auto L = computeNeoDockLayout();

    // Batched rects for crisp, beveled glowing power cells!
    std::vector<Rect> greenCells;
    std::vector<Rect> whiteCells;
    std::vector<Rect> cyanCells;
    std::vector<Rect> hackCells;
    std::vector<Rect> redCells;
    std::vector<Rect> repairCells;
    std::vector<Rect> cellSheens;
    std::vector<Rect> amberFrames;
    std::vector<Rect> emptySockets;
    std::vector<Rect> emptyFrames;
    std::vector<Rect> ionFrames;
    std::vector<Rect> dmgFrames;
    greenCells.reserve(64);
    cellSheens.reserve(64);
    emptySockets.reserve(48);
    emptyFrames.reserve(192);

    const auto pushFrame = [](std::vector<Rect>& dst, Rect b) {
        dst.push_back({b.x, b.y, b.w, 1.f});
        dst.push_back({b.x, b.y + b.h - 1.f, b.w, 1.f});
        dst.push_back({b.x, b.y + 1.f, 1.f, std::max(0.f, b.h - 2.f)});
        dst.push_back({b.x + b.w - 1.f, b.y + 1.f, 1.f, std::max(0.f, b.h - 2.f)});
    };

    const auto pushLit = [&](std::vector<Rect>& dst, Rect b) {
        dst.push_back(b);
        if (b.h >= 4.f) {
            cellSheens.push_back({b.x, b.y, b.w, 1.5f});
        }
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
        const Rect src = (tex.w == 64 && tex.h == 64)
                             ? Rect{17.f, 17.f, 30.f, 30.f}
                             : Rect{0.f, 0.f, float(tex.w), float(tex.h)};
        renderer_.sprite(tex,
                         {std::round(cx - size * 0.5f), std::round(cy - size * 0.5f), size, size},
                         src, 0.f, tint);
    };

    const auto drawManning = [&](const RunSystem& source, float cx, float cy) {
        const int id = source.definition.id;
        if (id != 0 && id != 1 && id != 3 && id != 6 && id != 7 && id != 8) {
            return;
        }
        const char* img = nullptr;
        if (id == 7 || id == 8) {
            if (source.manningLevel > 0) {
                img = "img/systemUI/manning_bar_on.png";
            }
        } else {
            img = source.manningLevel <= 0   ? "img/systemUI/manning_outline.png"
                  : source.manningLevel >= 3 ? "img/systemUI/manning_yellow.png"
                  : source.manningLevel == 2 ? "img/systemUI/manning_green.png"
                                             : "img/systemUI/manning_white.png";
        }
        if (img && archive_.contains(img)) {
            auto& tex = renderer_.image(img);
            const float w = std::min(14.f, float(tex.w));
            const float h = std::min(12.f, float(tex.h));
            renderer_.sprite(tex, {std::round(cx - w * 0.5f), std::round(cy - h * 0.5f), w, h},
                             {0, 0, float(tex.w), float(tex.h)});
        }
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
            emptySockets.push_back(box);
            pushFrame(dmgFrames, box);
            if (bar == source.health && source.repair > 0.f) {
                const float pw = std::floor(box.w * std::clamp(source.repair / 100.f, 0.f, 1.f));
                if (pw > 0.f) {
                    repairCells.push_back({box.x + box.w - pw, box.y, pw, box.h});
                }
            }
        } else if (capped) {
            emptySockets.push_back(box);
            pushFrame(ionFrames, box);
        } else if (bar < power) {
            if (source.hackActive && source.hackLevel > 1) {
                pushLit(hackCells, box);
            } else if (source.ion > 0) {
                pushLit(cyanCells, box);
            } else if (bonus) {
                pushLit(whiteCells, box);
            } else {
                pushLit(greenCells, box);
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
            emptySockets.push_back(box);
            pushFrame(emptyFrames, box);
        }
    };

    // -----------------------------------------------------------------------
    // 1. Reactor Core (Painted FTL Glass, x = 10..66, y = 620..704)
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
        renderer_.ftlChrome(L.reactor,
                            battery_.active ? kFtlGold : (storm ? kFtlCyan : kBorderCream),
                            battery_.active ? kFtlGold : (storm ? kFtlCyan : kGlowCyan), 7.f,
                            kGlassTop, kGlassBot);
        const std::string pwrHdr =
            battery_.active ? (std::to_string(avail) + "+" + std::to_string(batAvail))
                            : (std::to_string(avail) + "/" + std::to_string(cap));
        renderer_.text(sfont, pwrHdr, L.reactor.x + L.reactor.w * 0.5f, L.reactor.y + 6.f, 1.f,
                       battery_.active ? kFtlGold : (avail > 0 ? kFtlGreen : kTextMuted), true);

        const int totalBars = std::min(26, cap + batCap);
        const int cols = 2;
        const int rows = std::max(1, (totalBars + cols - 1) / cols);
        const float areaX = L.reactor.x + 7.f;
        const float areaY = L.reactor.y + 22.f;
        const float areaH = L.reactor.h - 28.f;
        const float pitch = std::min(8.f, std::floor(areaH / float(rows)));
        const float barH = std::max(2.f, pitch - (pitch >= 6.f ? 2.f : 1.f));
        const float barW = 19.f;
        for (int i = 0; i < totalBars; ++i) {
            const int col = i % cols;
            const int row = i / cols;
            const float bx = areaX + float(col) * (barW + 4.f);
            const float by = areaY + areaH - float(row + 1) * pitch;
            const Rect box{bx, by, barW, barH};
            if (i < cap) {
                if (i >= effCap) {
                    emptySockets.push_back(box);
                    pushFrame(ionFrames, box);
                } else if (i < avail) {
                    pushLit(greenCells, box);
                } else {
                    emptySockets.push_back(box);
                    pushFrame(emptyFrames, box);
                }
            } else {
                const int bi = i - cap;
                if (bi < batAvail) {
                    pushLit(greenCells, box);
                    pushFrame(amberFrames, box);
                } else {
                    emptySockets.push_back(box);
                    pushFrame(amberFrames, box);
                }
            }
        }
    }

    // -----------------------------------------------------------------------
    // 2. Main Systems Tray (ONE clean painted glass tray — NO inner boxes!)
    // -----------------------------------------------------------------------
    if (L.systemsDock.w > 0.f) {
        renderer_.ftlChrome(L.systemsDock, kBorderCream, kGlowCyan, 7.f, kGlassTop, kGlassBot);
        bool firstSys = true;
        for (int id : {0, 1, 5, 13, 2, 9, 10, 11, 14, 15}) {
            const auto* source = system(id);
            if (!source) {
                continue;
            }
            const Rect r = L.systemRect[std::size_t(id)];
            const bool hov = r.contains(mouseX_, mouseY_);
            if (!firstSys) {
                renderer_.fill({r.x - 2.f, r.y + 6.f, 1.f, r.h - 12.f}, {178, 192, 196, 95});
            }
            firstSys = false;
            if (hov) {
                renderer_.fill(r, {168, 192, 198, 45});
            }

            // Real FTL hazard or manning icon at top
            if (source->onFire) {
                auto& f = renderer_.image("img/icons/s_fire2.png");
                renderer_.sprite(f, {r.x + r.w * 0.5f - 8.f, r.y + 1.f, 16.f, 16.f},
                                 {0, 0, float(f.w), float(f.h)});
            } else if (source->hackActive && source->hackLevel > 0) {
                auto& h = renderer_.image("img/icons/s_hacked.png");
                renderer_.sprite(h, {r.x + r.w * 0.5f - 8.f, r.y + 1.f, 16.f, 16.f},
                                 {0, 0, float(h.w), float(h.h)});
            } else {
                drawManning(*source, r.x + r.w * 0.5f, r.y + 6.f);
            }

            // Chunky glowing beveled power pips (y + 13 .. y + 49, h = 36px)
            const int maxP = std::max(1, source->definition.power);
            const float wellTop = r.y + 13.f;
            const float wellH = 36.f;
            if (maxP <= 4) {
                const float bw = r.w - 10.f;
                for (int b = 0; b < maxP; ++b) {
                    drawPowerCell(*source, b,
                                  {r.x + 5.f, wellTop + wellH - float(b + 1) * 9.f + 1.f, bw, 6.f});
                }
            } else {
                const float colW = std::floor((r.w - 10.f) * 0.5f);
                for (int b = 0; b < maxP; ++b) {
                    drawPowerCell(*source, b,
                                  {r.x + 4.f + float(b % 2) * (colW + 2.f),
                                   wellTop + wellH - float(b / 2 + 1) * 9.f + 1.f, colW, 6.f});
                }
            }

            // Crisp 30x30 cropped real FTL system icon
            drawSystemIcon(*source, r.x + r.w * 0.5f, r.y + r.h - 13.f, 24.f);

            // Integrated active-ability side pads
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
                                   sendReady ? (sSel ? kFtlGold : SDL_Color{28, 72, 58, 225})
                                             : SDL_Color{18, 30, 36, 200},
                                   sendReady ? (sSel ? kFtlGold : kFtlGreen) : kBorderSoft, 4.f,
                                   1.f);
                renderer_.text(sfont, "S", L.teleportSend.x + L.teleportSend.w * 0.5f,
                               L.teleportSend.y + 11.f, 1.f,
                               sendReady ? (sSel ? kInkDark : kFtlGreen) : kTextMuted, true);
                renderer_.neoPanel(L.teleportReturn,
                                   retReady ? (rSel ? kFtlGold : SDL_Color{24, 62, 74, 225})
                                            : SDL_Color{18, 30, 36, 200},
                                   retReady ? (rSel ? kFtlGold : kFtlCyan) : kBorderSoft, 4.f,
                                   1.f);
                renderer_.text(sfont, "R", L.teleportReturn.x + L.teleportReturn.w * 0.5f,
                               L.teleportReturn.y + 11.f, 1.f,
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
                                                  : kBorderSoft;
                renderer_.neoPanel(ab,
                                   ready && abHov ? SDL_Color{72, 62, 22, 225}
                                                  : SDL_Color{18, 32, 38, 205},
                                   border, 4.f, 1.f);
                if (frac > 0.f) {
                    const float fh = std::round((ab.h - 22.f) * std::clamp(frac, 0.f, 1.f));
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
        }
    }

    // -----------------------------------------------------------------------
    // 3. Weapons Deck — Painted Glass Rack + Real Soft Glows, NO PC Buttons!
    // -----------------------------------------------------------------------
    if (L.weaponsDock.w > 0.f) {
        const auto* wpnSys = system(3);
        const bool anySalvoReady = std::ranges::any_of(
            combatWeapons_, [](const auto& w) { return w.salvoHold && w.chargeLevel > 0; });
        renderer_.ftlChrome(L.weaponsDock,
                            salvoHoldMode_ ? (anySalvoReady ? kFtlGold : kFtlCyan)
                                           : (autofire_ ? kFtlGold : kBorderCream),
                            salvoHoldMode_ ? kFtlCyan : (autofire_ ? kFtlGold : kGlowCyan), 7.f,
                            kGlassTop, kGlassBot);

        if (wpnSys) {
            const Rect r = L.systemRect[3];
            if (r.contains(mouseX_, mouseY_)) {
                renderer_.fill(r, {92, 156, 152, 48});
            }
            drawManning(*wpnSys, r.x + r.w * 0.5f, r.y + 6.f);
            const int maxP = std::max(1, wpnSys->definition.power);
            const float wellTop = r.y + 13.f;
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
            drawSystemIcon(*wpnSys, r.x + r.w * 0.5f, r.y + r.h - 13.f, 22.f);
            renderer_.fill({r.x + r.w + 2.f, r.y + 6.f, 1.f, r.h - 12.f}, {118, 152, 152, 95});
        }

        for (int i = 0; i < L.weaponCount; ++i) {
            const Rect card = L.weaponSlot[std::size_t(i)];
            const int dense = logicalArmamentIndex("weapon", i);
            const bool equipped = dense >= 0 && dense < int(ship_.weapons.size());
            const bool hov = card.contains(mouseX_, mouseY_);
            if (!equipped) {
                renderer_.neoPanel(card, {26, 34, 40, 148}, {152, 166, 170, 110}, 4.f, 1.f);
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

            // Subtle FTL aura glow on ready/aimed/staged weapons!
            if (aimed || ready || staged || hov) {
                auto& glow = renderer_.image("img/bar_weapon_minibox_glow.png");
                const SDL_Color gc = aimed    ? kFtlGold
                                     : staged ? kFtlCyan
                                     : ready  ? kFtlGreen
                                              : kBorderCream;
                renderer_.sprite(glow, {card.x - 6.f, card.y - 6.f, card.w + 12.f, card.h + 12.f},
                                 {0, 0, float(glow.w), float(glow.h)}, 0.f,
                                 {gc.r, gc.g, gc.b, Uint8(aimed ? 165 : 105)});
            }

            const SDL_Color border = aimed    ? kFtlGold
                                     : staged ? kFtlCyan
                                     : ready  ? kFtlGreen
                                     : hov    ? kBorderCream
                                     : powered ? SDL_Color{194, 208, 206, 210}
                                               : SDL_Color{136, 150, 154, 135};
            const SDL_Color bg = aimed    ? SDL_Color{68, 60, 26, 215}
                                 : staged ? SDL_Color{28, 60, 72, 215}
                                 : ready  ? SDL_Color{32, 64, 46, 210}
                                 : hov    ? SDL_Color{54, 66, 74, 205}
                                          : SDL_Color{30, 38, 44, 196};
            renderer_.neoPanel(card, bg, border, 4.f, (aimed || staged || ready) ? 1.5f : 1.f);

            // Power pips along left edge
            const int reqPwr = std::clamp(bp.power, 1, 4);
            for (int p = 0; p < reqPwr; ++p) {
                const Rect pip{card.x + 5.f, card.y + 46.f - float(p) * 9.f, 5.f, 7.f};
                if (powered) {
                    pushLit(greenCells, pip);
                } else {
                    emptySockets.push_back(pip);
                    pushFrame(emptyFrames, pip);
                }
            }

            const std::string title = compactArmamentTitle(
                bp.title.reference ? texts_.get(bp.title.value, locale_) : bp.title.value);
            const auto lines = renderer_.wrappedLines(sfont, title, card.w - 22.f, 1.f, false);
            for (std::size_t li = 0; li < std::min<std::size_t>(2, lines.size()); ++li) {
                renderer_.text(sfont, lines[li], card.x + 14.f, card.y + 6.f + float(li) * 13.f,
                               1.f, powered ? kTextIvory : kTextMuted);
            }

            // Subtle D-pad pip
            const float dx = card.x + card.w - 9.f;
            const float dy = card.y + 44.f;
            const SDL_Color dCol = aimed ? kFtlGold : (powered ? kBorderCream : kTextMuted);
            if (i == 0) {
                renderer_.polygon({{dx, dy - 4.f}, {dx + 4.f, dy + 3.f}, {dx - 4.f, dy + 3.f}}, dCol);
            } else if (i == 1) {
                renderer_.polygon({{dx + 4.f, dy}, {dx - 3.f, dy - 4.f}, {dx - 3.f, dy + 4.f}}, dCol);
            } else if (i == 2) {
                renderer_.polygon({{dx, dy + 4.f}, {dx + 4.f, dy - 3.f}, {dx - 4.f, dy - 3.f}}, dCol);
            } else {
                renderer_.polygon({{dx - 4.f, dy}, {dx + 3.f, dy - 4.f}, {dx + 3.f, dy + 4.f}}, dCol);
            }

            // Luminous beveled charge bar
            const SDL_Color barCol = staged     ? kFtlCyan
                                     : targeted ? (cw.autofire ? kFtlGold : kFtlRed)
                                     : ready    ? kFtlGreen
                                                : kTextIvory;
            const Rect track{card.x + 5.f, card.y + card.h - 11.f, card.w - 10.f, 6.f};
            renderer_.fill(track, {12, 22, 28, 210});
            const float cwFill = std::round(track.w * (powered ? chargeRatio : 0.f));
            if (cwFill > 0.f) {
                renderer_.ftlPip({track.x, track.y, cwFill, track.h}, barCol, true);
            }
        }

        // Tiny glowing state badges ONLY when Autofire or Salvo Sync is ON!
        float badgeX = L.weaponsDock.x + L.weaponsDock.w - 8.f;
        if (autofire_) {
            const Rect b{badgeX - 42.f, L.weaponsDock.y - 10.f, 42.f, 15.f};
            renderer_.neoPanel(b, {236, 198, 62, 240}, kFtlGold, 4.f, 1.f);
            renderer_.text(sfont, "AUTO", b.x + b.w * 0.5f, b.y + 2.f, 1.f, kInkDark, true);
            badgeX -= 46.f;
        }
        if (salvoHoldMode_) {
            const Rect b{badgeX - 48.f, L.weaponsDock.y - 10.f, 48.f, 15.f};
            renderer_.neoPanel(b, anySalvoReady ? kFtlGold : kFtlCyan,
                               anySalvoReady ? kFtlGold : kFtlCyan, 4.f, 1.f);
            renderer_.text(sfont, "SALVO", b.x + b.w * 0.5f, b.y + 2.f, 1.f, kInkDark, true);
        }
    }

    // -----------------------------------------------------------------------
    // 4. Drones Deck (Painted Glass Rack)
    // -----------------------------------------------------------------------
    if (L.dronesDock.w > 0.f) {
        const auto* drnSys = system(4);
        renderer_.ftlChrome(L.dronesDock, kBorderCream, kGlowCyan, 7.f, kGlassTop, kGlassBot);
        if (drnSys) {
            const Rect r = L.systemRect[4];
            if (r.contains(mouseX_, mouseY_)) {
                renderer_.fill(r, {92, 156, 152, 48});
            }
            const int maxP = std::max(1, drnSys->definition.power);
            const float wellTop = r.y + 13.f;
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
            drawSystemIcon(*drnSys, r.x + r.w * 0.5f, r.y + r.h - 13.f, 22.f);
            renderer_.fill({r.x + r.w + 2.f, r.y + 6.f, 1.f, r.h - 12.f}, {118, 152, 152, 95});
        }

        for (int i = 0; i < L.droneCount; ++i) {
            const Rect card = L.droneSlot[std::size_t(i)];
            const int dense = logicalArmamentIndex("drone", i);
            const bool equipped = dense >= 0 && dense < int(ship_.drones.size());
            const bool hov = card.contains(mouseX_, mouseY_);
            if (!equipped) {
                renderer_.neoPanel(card, {26, 34, 40, 148}, {152, 166, 170, 110}, 4.f, 1.f);
                continue;
            }
            const auto& bp = catalog_.equipment(ship_.drones[std::size_t(dense)]);
            const auto& cd = combatDrones_[std::size_t(dense)];
            const bool rebuilding = !cd.powered && cd.rebuildTimer > 0.f;
            const SDL_Color border = rebuilding   ? kFtlRed
                                     : cd.powered ? kFtlGreen
                                     : hov        ? kFtlGold
                                                  : kBorderSoft;
            renderer_.neoPanel(card,
                               cd.powered ? SDL_Color{22, 58, 40, 210}
                                          : SDL_Color{18, 32, 38, 190},
                               border, 4.f, (cd.powered || hov) ? 1.5f : 1.f);
            const int reqPwr = std::clamp(bp.power, 1, 4);
            for (int p = 0; p < reqPwr; ++p) {
                const Rect pip{card.x + 5.f, card.y + 46.f - float(p) * 9.f, 5.f, 7.f};
                if (cd.powered) {
                    pushLit(greenCells, pip);
                } else {
                    emptySockets.push_back(pip);
                    pushFrame(emptyFrames, pip);
                }
            }
            const std::string title = compactArmamentTitle(
                bp.title.reference ? texts_.get(bp.title.value, locale_) : bp.title.value);
            const auto lines = renderer_.wrappedLines(sfont, title, card.w - 16.f, 1.f, false);
            for (std::size_t li = 0; li < std::min<std::size_t>(2, lines.size()); ++li) {
                renderer_.text(sfont, lines[li], card.x + 14.f, card.y + 6.f + float(li) * 13.f,
                               1.f, cd.powered ? kTextIvory : kTextMuted);
            }
            const char* tag = rebuilding ? "REBLD" : (cd.powered ? "ACTIVE" : "OFF");
            renderer_.text(sfont, tag, card.x + card.w * 0.5f + 4.f, card.y + card.h - 16.f, 1.f,
                           rebuilding ? kFtlRed : (cd.powered ? kFtlGreen : kTextMuted), true);
        }
    }

    // -----------------------------------------------------------------------
    // 5. Compact Painted Subsystems Pod (Pure Icons + Levels, NO Door Buttons!)
    // -----------------------------------------------------------------------
    if (L.subsysDock.w > 0.f) {
        renderer_.ftlChrome(L.subsysDock, kBorderCream, kGlowCyan, 7.f, kGlassTop, kGlassBot);
        bool firstSub = true;
        for (int id : {6, 7, 8}) {
            const auto* source = system(id);
            if (!source) {
                continue;
            }
            const Rect r = L.systemRect[std::size_t(id)];
            if (!firstSub) {
                renderer_.fill({r.x - 2.f, r.y + 6.f, 1.f, r.h - 12.f}, {178, 192, 196, 95});
            }
            firstSub = false;
            const bool unmannedPilot = id == 6 && source->manningLevel <= 0;
            if (unmannedPilot) {
                renderer_.text(sfont, "!", r.x + r.w * 0.5f, r.y + 2.f, 1.f, kFtlAmber, true);
            } else {
                drawManning(*source, r.x + r.w * 0.5f, r.y + 7.f);
            }

            // Crisp real FTL icon centered cleanly
            drawSystemIcon(*source, r.x + r.w * 0.5f, r.y + 36.f, 24.f);

            // Chunky glowing horizontal level pips
            const int maxL = std::clamp(source->definition.power, 1, 3);
            const bool boosted = (id == 7 || id == 8) && source->manningLevel > 0 &&
                                 source->health > 0 && source->ion <= 0;
            const int slots = maxL + (boosted ? 1 : 0);
            const float pipW = std::floor((r.w - 8.f - float(slots - 1) * 2.f) / float(slots));
            for (int b = 0; b < maxL; ++b) {
                drawPowerCell(*source, b,
                              {r.x + 4.f + float(b) * (pipW + 2.f), r.y + r.h - 12.f, pipW, 7.f});
            }
            if (boosted) {
                pushLit(cyanCells,
                        {r.x + 4.f + float(maxL) * (pipW + 2.f), r.y + r.h - 12.f, pipW, 7.f});
            }
        }

        if (const auto* bat = system(12)) {
            const bool unlocked = bat->health > 0 && bat->ion <= 0 &&
                                  (!bat->hackActive || bat->hackLevel <= 1);
            const bool ready = unlocked && !battery_.active && battery_.cooldown <= 0;
            const bool abHov = L.abilityRect[12].contains(mouseX_, mouseY_);
            const float frac = battery_.active && battery_.duration > 0
                                   ? 1.f - battery_.elapsed / battery_.duration
                                   : 0.f;
            renderer_.neoPanel(L.abilityRect[12],
                               battery_.active  ? SDL_Color{76, 60, 18, 225}
                               : ready && abHov ? SDL_Color{56, 52, 20, 225}
                                                : SDL_Color{18, 32, 38, 205},
                               battery_.active ? kFtlGold : (ready ? kFtlGreen : kBorderSoft), 4.f,
                               1.f);
            renderer_.text(sfont, "BAT", L.abilityRect[12].x + L.abilityRect[12].w * 0.5f,
                           L.abilityRect[12].y + 5.f, 1.f,
                           battery_.active ? kFtlGold : (ready ? kFtlGreen : kTextMuted), true);
            renderer_.fill({L.abilityRect[12].x + 5.f, L.abilityRect[12].y + 23.f,
                            L.abilityRect[12].w - 10.f, 7.f},
                           {12, 22, 28, 210});
            const float bf = std::round((L.abilityRect[12].w - 10.f) *
                                        (battery_.active ? frac : (ready ? 1.f : 0.f)));
            if (bf > 0.f) {
                renderer_.ftlPip(
                    {L.abilityRect[12].x + 5.f, L.abilityRect[12].y + 23.f, bf, 7.f},
                    battery_.active ? kFtlGold : kFtlGreen, true);
            }

            const Rect br = L.systemRect[12];
            drawSystemIcon(*bat, br.x + 14.f, br.y + br.h * 0.5f, 20.f);
            const int maxL = std::clamp(bat->definition.power, 1, 2);
            for (int b = 0; b < maxL; ++b) {
                drawPowerCell(*bat, b, {br.x + 26.f, br.y + 19.f - float(b) * 10.f, 16.f, 7.f});
            }
        }
    }

    // Flush batched glowing beveled power cells!
    if (!emptySockets.empty()) {
        renderer_.fillRects(emptySockets, {22, 28, 34, 170});
    }
    if (!emptyFrames.empty()) {
        renderer_.fillRects(emptyFrames, {178, 192, 194, 165});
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
    if (!cellSheens.empty()) {
        renderer_.fillRects(cellSheens, {255, 255, 255, 76});
    }
    if (!amberFrames.empty()) {
        renderer_.fillRects(amberFrames, kFtlAmber);
    }
}

void Run::renderNeoWeaponDeck(int /*x*/) {}

// ---------------------------------------------------------------------------
// Event Dialog — Painted FTL Slate-Teal Glass + Soft Glow + [BLUE] Badges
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
    renderer_.fill({0, 0, 1280, 720}, {0, 6, 10, 110});
    renderer_.ftlChrome(panel, kBorderCream, kGlowCyan, 9.f, {58, 68, 76, 232}, {26, 34, 40, 244});

    // Subtle translucent resource telemetry bar inside event header
    const std::string stats = "HULL " + std::to_string(hull_) + "/" + std::to_string(ship_.hull) +
                              "   |   SCRAP " + std::to_string(scrap_) + "   |   FUEL " +
                              std::to_string(fuel_) + "   |   MSL " + std::to_string(missiles_) +
                              "   |   DRN " + std::to_string(parts_);
    renderer_.fill({panel.x + 12.f, panel.y + 8.f, panel.w - 24.f, 20.f}, {16, 30, 36, 175});
    renderer_.text(sfont, stats, panel.x + panel.w * 0.5f, panel.y + 12.f, 1.f, kFtlCyan, true);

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
        renderer_.ftlChrome({left, top, width, height}, kBorderSoft, kGlowCyan, 6.f,
                            {32, 52, 58, 220}, {16, 28, 34, 232});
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
                                        ? (choice.blueChoice ? SDL_Color{22, 74, 96, 210}
                                                             : SDL_Color{76, 66, 24, 200})
                                        : SDL_Color{18, 48, 62, 150};
            const SDL_Color barBorder = focused
                                            ? (choice.blueChoice ? kFtlCyan : kFtlGold)
                                            : SDL_Color{72, 182, 226, 155};
            renderer_.neoPanel({hit.x - 8.f, hit.y + 1.f, hit.w + 16.f, rowH - 2.f}, barBg,
                               barBorder, 5.f, focused ? 1.5f : 1.f);
        }
        const SDL_Color color = !choice.enabled     ? SDL_Color{138, 156, 154, 200}
                                : focused           ? (choice.blueChoice ? SDL_Color{160, 248, 255, 255}
                                                                         : kFtlGold)
                                : choice.blueChoice ? SDL_Color{88, 220, 255, 255}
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
            renderer_.neoPanel({textX - 2.f, textTop, 42.f, 18.f}, {20, 92, 126, 235}, kFtlCyan,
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
            renderer_.neoPanel({boxX, boxY, boxW, boxH}, {18, 34, 40, 215}, color, 5.f, 1.5f);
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
                                      {118, 238, 242, 195});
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
                            (jumpsToExit == 1 ? " JUMP  -  SAFE (+" : " JUMPS  -  SAFE (+") +
                            std::to_string(extraMargin) + ")";
                badgeCol = extraMargin <= 1 ? kFtlGold : kFtlGreen;
            } else {
                badgeText = "EXIT " + std::to_string(jumpsToExit) +
                            (jumpsToExit == 1 ? " JUMP  -  FLEET DIVE!" : " JUMPS  -  FLEET DIVE!");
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
        renderer_.ftlChrome({bx, by, bw, 26.f}, badgeCol, badgeCol, 6.f, kGlassTop, kGlassBot);
        renderer_.text(font, badgeText, bx + bw * 0.5f, by + 4.f, 1.f, badgeCol, true);
    }
}

// ---------------------------------------------------------------------------
// Store Loadout Comparison Dock (Painted FTL Glass)
// ---------------------------------------------------------------------------

void Run::renderNeoStoreLoadout() {
    auto& font = renderer_.font("fonts/JustinFont12Bold.font");
    auto& sfont = renderer_.font("fonts/JustinFont8.font");
    const float offset = std::max(283.f, managementPanelX()) - 340.f;
    const float x = 940.f + offset;
    const float y = 296.f;
    const float w = 328.f;
    const float h = 296.f;
    renderer_.ftlChrome({x, y, w, h}, kBorderCream, kGlowCyan, 8.f, kGlassTop, kGlassBot);
    renderer_.text(font, "YOUR LOADOUT", x + 14.f, y + 10.f, 1.f, kFtlCyan);
    const std::string pwrTag = "FREE PWR: " + std::to_string(availablePower());
    renderer_.text(sfont, pwrTag, x + w - 14.f - renderer_.measure(sfont, pwrTag), y + 13.f, 1.f,
                   kFtlGold);
    renderer_.fill({x + 12.f, y + 32.f, w - 24.f, 1.f}, {132, 178, 174, 110});

    float cy = y + 40.f;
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
            renderer_.text(sfont, "- Empty Slot -", x + 16.f, cy, 1.f, {118, 146, 146, 170});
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
            renderer_.text(sfont, "- Empty Slot -", x + 16.f, cy, 1.f, {118, 146, 146, 170});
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
            renderer_.text(sfont, title, x + 16.f, cy, 1.f, {175, 238, 212, 255});
        } else {
            renderer_.text(sfont, "- Empty -", x + 16.f, cy, 1.f, {118, 146, 146, 170});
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
            status += "  -  ";
        }
        status += cachedClock;
    }
    if (status.empty()) {
        return;
    }
    const SDL_Color col =
        (cachedPct >= 0 && cachedPct <= 15 && !cachedCharging) ? kFtlRed
        : cachedCharging                                       ? kFtlGreen
                                                               : kBorderCream;
    const float pw = renderer_.measure(font, status) + 24.f;
    const float px = std::round(1270.f - pw);
    const float py = 44.f;
    renderer_.ftlChrome({px, py, pw, 26.f}, col, col, 6.f, kGlassTop, kGlassBot);
    renderer_.text(font, status, px + pw * 0.5f, py + 4.f, 1.f, col, true);
#endif
}

} // namespace ftl
