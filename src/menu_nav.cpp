// Gamepad focus for the application menus: startup, language, title,
// confirmations and the options family. The rectangles mirror the click
// handlers in menu.cpp and menu_support.cpp; stats lives in menu_stats.cpp.
#include "menu.hpp"
#include <sstream>

namespace ftl {
namespace {
void item(NavScreen& screen, std::string id, Rect rect, std::uint16_t flags = 0) {
    NavItem value;
    value.id = std::move(id);
    value.rect = rect;
    value.flags = flags;
    screen.items.push_back(std::move(value));
}

NavScreen confirm(std::string key, Rect yes, Rect no, std::string yesId, std::string noId) {
    NavScreen screen;
    screen.key = std::move(key);
    item(screen, yesId, yes);
    item(screen, noId, no);
    // Destructive or irreversible choices never start focused.
    screen.initial = noId;
    screen.noRestore = true;
    screen.back = {NavBack::Kind::Key, "Escape"};
    screen.backLabel = "Cancel";
    screen.prompts = NavScreen::Prompts::BottomCenter;
    return screen;
}

constexpr bool textEntry() {
#if defined(__vita__) || defined(__SWITCH__)
    return false;
#else
    return true;
#endif
}
} // namespace

NavScreen Menu::supportNavigation() {
    NavScreen screen;
    screen.key = "menu:" + modal_;
    screen.back = {NavBack::Kind::Key, "Escape"};
    if (modal_ == "options_delete") {
        const auto layout = controlConfirmation();
        return confirm("menu:options_delete",
                       layout.yes,
                       layout.no,
                       "option:delete_confirm",
                       "option:delete_cancel");
    }
    if (modal_ == "options_restart") {
        item(screen, "option:restart_continue", {352, 240, 565, 30});
        screen.backLabel = "Continue";
        return screen;
    }
    if (modal_ == "stats") {
        statsNavigation(screen);
        return screen;
    }
    if (modal_ == "controls") {
        if (controlReset_) {
            const auto layout = controlConfirmation();
            return confirm(
                "menu:controls:reset", layout.yes, layout.no, "control:confirm", "control:cancel");
        }
        screen.key = "menu:controls:" + std::to_string(controlPage_);
        for (int tab = 0; tab < 4; ++tab) {
            item(screen, "control:tab:" + std::to_string(tab), {944.f + 66.f * tab, 83, 64, 29});
        }
        // Rebinding waits for a keyboard key, which a console does not have.
        for (const auto& [action, box] : controlRows()) {
            item(screen, "control:bind:" + action, box, textEntry() ? 0 : NavItem::NoConfirm);
            if (textEntry()) {
                screen.items.back().label = "Rebind key";
            }
        }
        item(screen,
             "control:reset",
             supportButtonRect(texts_.get("button_defaults", locale_), 325, 619, 165));
        item(screen,
             "support:close",
             supportButtonRect(texts_.get("button_close", locale_), 1190, 619, 103));
        screen.tabPrevious = "control:previous";
        screen.tabNext = "control:next";
        screen.tabLabel = "Page";
        screen.backLabel = controlEditing_.empty() ? "Back" : "Stop editing";
        screen.initial = "control:tab:" + std::to_string(controlPage_);
        return screen;
    }
    if (modal_ == "options") {
        const auto row = [&](const char* id, float x, float y) {
            item(screen, id, {x, y, 370, 34});
        };
#ifdef __vita__
        const auto vrow = [&](const char* id, float x, float y) {
            item(screen, id, {x, y, 370, 30});
        };
        vrow("option:ui_style", 262, 212);
        vrow("option:control_preset", 262, 242);
        vrow("option:swap_confirm", 262, 272);
        vrow("option:touch_mode", 262, 302);
        vrow("option:rear_touch", 262, 332);
        vrow("option:prompt_style", 262, 362);
        vrow("option:language", 262, 392);
        vrow("option:auto_pause", 662, 212);
        vrow("option:pursuit_planner", 662, 242);
        vrow("option:dynamic_background", 662, 272);
        vrow("option:colorblind", 662, 302);
        vrow("option:show_paths", 662, 332);
        vrow("option:achievement_popup", 662, 362);
        vrow("option:perf_overlay", 662, 392);
#else
        row("option:fullscreen", 262, 217);
        row("option:vsync", 262, 251);
        row("option:frame_limit", 262, 285);
        row("option:dynamic_background", 262, 319);
        row("option:colorblind", 262, 353);
        row("option:language", 262, 387);
        row("option:event_choice", 662, 217);
        row("option:show_paths", 662, 251);
        row("option:achievement_popup", 662, 285);
        if (controls_.fullscreen == 0) {
            row("option:focus_pause", 662, 319);
        }
        row("option:controls", 662, controls_.fullscreen == 0 ? 353.f : 319.f);
#endif
        // Clicking a slider jumps the volume to the pointer; adjust instead.
        for (const auto& [id, y, down, up] :
             {std::tuple{"option:sound", 476.f, "option:sound_down", "option:sound_up"},
              std::tuple{"option:music", 526.f, "option:music_down", "option:music_up"}}) {
            item(screen, id, {557, y, 200, 30}, NavItem::NoConfirm);
            screen.items.back().left = down;
            screen.items.back().right = up;
        }
        if (!run_.isOpen()) {
            float width = 131;
            std::istringstream lines(texts_.get("button_delete_profile", locale_));
            std::string line;
            while (std::getline(lines, line)) {
                const auto [left, right] = renderer_.bounds(
                    localizedFont(63, line), line, locale_ == "zh-Hans" ? 1.f : 3.f);
                width = std::max(width, std::round(right - left) + 8);
            }
            item(screen,
                 "option:delete_profile",
                 {251.f - float(int(width - 131) / 2), 474, width, 60});
        }
        item(screen,
             "support:close",
             supportButtonRect(texts_.get("button_close", locale_), 1019, 441, 103));
#ifdef __vita__
        screen.initial = "option:ui_style";
#else
        screen.initial = "option:fullscreen";
#endif
        return screen;
    }
    // support_error and anything else drawn by supportRender's fallback.
    item(screen, "support:close", {930, 125, 80, 35});
    screen.backLabel = "Close";
    return screen;
}

NavScreen Menu::navigation() {
    NavScreen screen;
    if (modal_ == "startup_notice") {
        screen.key = "menu:startup_notice:" + std::to_string(startupNoticeChoices_.size());
        const auto rectangles = startupNoticeRects();
        for (std::size_t i = 0; i < rectangles.size(); ++i) {
            item(screen,
                 startupScreenChanged_ ? (i == 0 ? "startup:keep_screen" : "startup:revert_screen")
                                       : "startup:continue",
                 rectangles[i]);
        }
        screen.noRestore = true;
        screen.confirmDelay = .3;
        screen.prompts = NavScreen::Prompts::BottomCenter;
        return screen;
    }
    if (run_.isOpen() && run_.writeErrorOpen()) {
        screen.key = "run:write_error";
        item(screen, "write_error:continue", run_.writeErrorChoiceRect());
        screen.items.back().confirmTarget = "save_error:continue";
        screen.items.back().label = "Continue";
        screen.confirmDelay = .3;
        return screen;
    }
    if (modal_ == "credits") {
        screen.key = "menu:credits";
        screen.passive = true;
        screen.back = {NavBack::Kind::Key, "Escape"};
        screen.backLabel = "Close";
        return screen;
    }
    if (modal_ == "language_selection") {
        screen.key = "menu:language";
        for (int i = 0; i < int(languages.size()); ++i) {
            item(screen,
                 "language:" + std::string(languages[i]),
                 {513, float(211 + 37 * i), 256, 26});
            if (languages[i] == locale_) {
                screen.initial = screen.items.back().id;
            }
        }
        if (optionsLanguage_) {
            screen.back = {NavBack::Kind::Key, "Escape"};
        }
        screen.noRestore = true;
        screen.prompts = NavScreen::Prompts::BottomCenter;
        return screen;
    }
    if (run_.isOpen() && !modal_.empty()) {
        return supportNavigation();
    }
    if (run_.isOpen()) {
        return run_.navigation();
    }
    if (hangar_.isOpen()) {
        return hangar_.navigation();
    }
    if (modal_ == "new_game_confirmation") {
        return confirm("menu:new_game_confirmation", yes_, no_, "confirm", "cancel");
    }
    if (modal_ == "phase_boundary") {
        screen.key = "menu:phase_boundary";
        screen.passive = true;
        screen.back = {NavBack::Kind::Key, "Escape"};
        return screen;
    }
    if (!modal_.empty()) {
        return supportNavigation();
    }
    screen.key = "menu:main";
    for (const auto& b : buttons_) {
        if (b.active) {
            item(screen, b.id, {b.rect.x, b.rect.y + 2, b.rect.w, b.rect.h});
        }
    }
    screen.initial = buttons_[0].active ? "continue" : "new_game";
    screen.prompts = NavScreen::Prompts::TopLeft;
    return screen;
}

void Menu::padHotkey(const std::string& action) {
    // Gamepad hotkeys bypass the keyboard bindings, so a remapped keyboard
    // never changes what a button does. Only the flight HUD sends them.
    const auto& native = supportedHotkeys();
    const auto found = native.find(action);
    if (found == native.end() || !run_.isOpen() || !modal_.empty() || run_.writeErrorOpen()) {
        return;
    }
    if (action == "options") {
        if (run_.optionsHotkeyReachable()) {
            openRunOptions();
        }
        return;
    }
    run_.key(found->second);
    routeGameOver();
    syncRunProgression();
}
} // namespace ftl
