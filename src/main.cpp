#include "blueprints.hpp"
#include "controller.hpp"
#include "gamepad.hpp"
#include "perf_overlay.hpp"
#include "log.hpp"
#include "menu.hpp"
#include "settings.hpp"
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <climits>
#include <cmath>
#include <ctime>
#include <deque>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

#ifdef __vita__
#include <atomic>
#include <fstream>
#include <malloc.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
extern "C" {
// Leave space outside newlib for GXM's pools and texture spillover.
unsigned int _newlib_heap_size_user = 160 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024;
}
namespace {
std::atomic<bool> gVitaSuspending{false};
std::atomic<bool> gVitaResumed{false};
int vitaPowerCallback(int /*notifyId*/, int /*notifyCount*/, int powerInfo, void* /*common*/) {
    if (powerInfo &
        (SCE_POWER_CB_SYSTEM_SUSPEND | SCE_POWER_CB_APP_SUSPEND | SCE_POWER_CB_LOW_BATTERY_SUSPEND)) {
        gVitaSuspending.store(true, std::memory_order_relaxed);
    }
    if (powerInfo &
        (SCE_POWER_CB_SYSTEM_RESUME | SCE_POWER_CB_APP_RESUME | SCE_POWER_CB_APP_RESUMING)) {
        gVitaResumed.store(true, std::memory_order_relaxed);
    }
    return 0;
}
} // namespace
#endif

namespace {
using ftl::Json;

std::string platformKeyName(SDL_Keycode key) {
    // TranslateSILKey5780f0 folds keypad digits and Enter onto the ordinary
    // keys. The operators retain their separate original SDL key numbers.
    if (key == SDLK_KP_ENTER) {
        return "Enter";
    }
    for (const auto& [code, name] :
         std::array<std::pair<SDL_Keycode, const char*>, 10>{{{SDLK_KP_0, "0"},
                                                              {SDLK_KP_1, "1"},
                                                              {SDLK_KP_2, "2"},
                                                              {SDLK_KP_3, "3"},
                                                              {SDLK_KP_4, "4"},
                                                              {SDLK_KP_5, "5"},
                                                              {SDLK_KP_6, "6"},
                                                              {SDLK_KP_7, "7"},
                                                              {SDLK_KP_8, "8"},
                                                              {SDLK_KP_9, "9"}}}) {
        if (key == code) {
            return name;
        }
    }
    return SDL_GetKeyName(key);
}

const char* mouseButtonName(Uint8 button) {
    switch (button) {
    case SDL_BUTTON_LEFT:
        return "left";
    case SDL_BUTTON_RIGHT:
        return "right";
    case SDL_BUTTON_MIDDLE:
        return "middle";
    case SDL_BUTTON_X1:
        return "x1";
    case SDL_BUTTON_X2:
        return "x2";
    default:
        return "other";
    }
}

void reply(const Json& j) {
    std::cout << j.dump() << '\n' << std::flush;
}

int bootstrap(const ftl::Archive& archive) {
    std::uint64_t ticks = 0;
    bool paused = false;
    reply({{"ok", true},
           {"event", "ready"},
           {"protocol", 1},
           {"stage", "bootstrap"},
           {"pointer_bits", sizeof(void*) * CHAR_BIT},
           {"cpp", __cplusplus},
           {"asset_entries", archive.count()},
           {"gameplay_available", false}});
    std::string command;
    while (std::getline(std::cin, command)) {
        if (command == "quit") {
            reply({{"ok", true}, {"event", "bye"}});
            return 0;
        }
        if (command == "ping") {
            reply({{"ok", true}, {"event", "pong"}});
        } else if (command == "state") {
            reply({{"ok", true},
                   {"scene", "bootstrap"},
                   {"ticks", ticks},
                   {"paused", paused},
                   {"asset_entries", archive.count()},
                   {"gameplay_available", false}});
        } else if (command == "pause" || command == "resume") {
            paused = command == "pause";
            reply({{"ok", true}, {"paused", paused}});
        } else if (command.starts_with("step ")) {
            std::uint32_t n = 0;
            auto s = std::string_view(command).substr(5);
            auto p = std::from_chars(s.data(), s.data() + s.size(), n);
            if (p.ec != std::errc{} || p.ptr != s.data() + s.size() || n > 1000000) {
                reply({{"ok", false}, {"error", "invalid_step_count"}});
            } else {
                if (!paused) {
                    ticks += n;
                }
                reply({{"ok", true}, {"ticks", ticks}});
            }
        } else {
            reply({{"ok", false}, {"error", "unsupported_command"}});
        }
    }
    return 0;
}

std::uint32_t count(const Json& q, const char* key, std::uint32_t max) {
    if (!q.contains(key) || !q[key].is_number_integer()) {
        throw std::runtime_error("invalid_integer");
    }
    auto n = q[key].get<std::int64_t>();
    if (n < 0 || std::uint64_t(n) > max) {
        throw std::runtime_error("integer_out_of_range");
    }
    return std::uint32_t(n);
}

// The current screen's gamepad focus model; an empty screen if building it
// fails, so a layout bug never takes the game down.
ftl::NavScreen navigation(ftl::Menu& menu) {
    try {
        return menu.navigation();
    } catch (const std::exception& e) {
        ftl::logging::warning("gamepad", "navigation failed: {}", e.what());
        ftl::NavScreen screen;
        screen.key = "error";
        screen.pointerOnly = true;
        return screen;
    }
}

// Applies the controller's actions through the same entry points as mouse
// and keyboard input.
void applyPad(ftl::Menu& menu, const std::vector<ftl::PadAction>& actions) {
    using Type = ftl::PadAction::Type;
    for (const auto& action : actions) {
        switch (action.type) {
        case Type::Move:
            menu.move(action.x, action.y);
            break;
        case Type::LeftDown:
            menu.move(action.x, action.y);
            menu.modifier(action.shift);
            menu.pointerDown(action.x, action.y);
            break;
        case Type::LeftUp:
            menu.pointerUp(action.x, action.y);
            break;
        case Type::RightClick:
            menu.rightClick(action.x, action.y);
            break;
        case Type::Key:
            menu.key(action.value);
            break;
        case Type::Hotkey:
            menu.padHotkey(action.value);
            break;
        case Type::Semantic:
            try {
                menu.semantic(action.value, action.action);
            } catch (const std::exception& e) {
                ftl::logging::verbose("gamepad", "'{}' unavailable: {}", action.value, e.what());
            }
            break;
        case Type::CancelPointer:
            menu.cancelPointer();
            break;
        }
    }
}

// Which way the left stick pushes (0 when centred), for change detection.
int stickDirection(const ftl::PadInput& input) {
    if (std::hypot(input.leftX, input.leftY) <= .5f) {
        return 0;
    }
    return std::abs(input.leftX) > std::abs(input.leftY) ? (input.leftX > 0 ? 1 : 2)
                                                         : (input.leftY > 0 ? 3 : 4);
}

Json rectJson(const ftl::Rect& r) {
    return {r.x, r.y, r.w, r.h};
}

Json navigationJson(const ftl::NavScreen& screen) {
    Json items = Json::array();
    for (const auto& item : screen.items) {
        Json flags = Json::array();
        for (const auto& [flag, name] :
             std::array<std::pair<ftl::NavItem::Flag, const char*>, 5>{
                 {{ftl::NavItem::NoConfirm, "no_confirm"},
                  {ftl::NavItem::Draggable, "draggable"},
                  {ftl::NavItem::DropTarget, "drop_target"},
                  {ftl::NavItem::Secondary, "secondary"},
                  {ftl::NavItem::RightClick, "right_click"}}}) {
            if (item.has(flag)) {
                flags.push_back(name);
            }
        }
        items.push_back({{"id", item.id},
                         {"rect", rectJson(item.rect)},
                         {"flags", flags},
                         {"left", item.left},
                         {"right", item.right},
                         {"label", item.label}});
    }
    const char* backKinds[] = {"none", "key", "semantic", "right_click"};
    return {{"key", screen.key},
            {"items", items},
            {"initial", screen.initial},
            {"back", {{"kind", backKinds[int(screen.back.kind)]}, {"value", screen.back.value}}},
            {"tab_previous", screen.tabPrevious},
            {"tab_next", screen.tabNext},
            {"flight", screen.flight},
            {"passive", screen.passive},
            {"pointer_only", screen.pointerOnly}};
}

Json controllerJson(const ftl::Controller& controller, const ftl::NavScreen& screen) {
    Json prompts = Json::array();
    for (const auto& prompt : controller.prompts()) {
        prompts.push_back(prompt.text);
    }
    Json rect = nullptr;
    for (const auto& item : screen.items) {
        if (item.id == controller.focus()) {
            rect = rectJson(item.rect);
        }
    }
    const auto cursor = controller.cursor();
    const char* zoneName = "any";
    switch (controller.activeZone()) {
    case ftl::NavZone::PlayerShip:
        zoneName = "player";
        break;
    case ftl::NavZone::EnemyShip:
        zoneName = "enemy";
        break;
    case ftl::NavZone::PowerRail:
        zoneName = "rail";
        break;
    case ftl::NavZone::Hud:
        zoneName = "hud";
        break;
    default:
        break;
    }
    Json radial = Json::array();
    for (const auto& r : screen.radial) {
        radial.push_back(r.id);
    }
    return {{"screen", controller.screenKey()},
            {"focus", controller.focus()},
            {"focus_rect", rect},
            {"focus_visible", controller.focusVisible()},
            {"carrying", controller.carrying()},
            {"help", controller.helpVisible()},
            {"zone", zoneName},
            {"l_strip", controller.lStripVisible()},
            {"radial_open", controller.radialOpen()},
            {"radial_index", controller.radialIndex()},
            {"radial", radial},
            {"beam_mode", controller.beamMode()},
            {"beam_rooms_hit", controller.beamRoomsHit()},
            {"door_mode", controller.doorMode()},
            {"door_focus_id", controller.doorFocusId()},
            {"cursor", {cursor.x, cursor.y}},
            {"prompts", prompts}};
}

// Automation names for pad buttons (PlayStation and generic names).
ftl::PadButton padButton(const std::string& name) {
    using B = ftl::PadButton;
    static const std::map<std::string, B> names{
        {"cross", B::Confirm},     {"a", B::Confirm},        {"circle", B::Cancel},
        {"b", B::Cancel},          {"triangle", B::North},   {"square", B::West},
        {"l", B::L},               {"r", B::R},              {"start", B::Start},
        {"select", B::Select},     {"up", B::Up},            {"down", B::Down},
        {"left", B::Left},         {"right", B::Right},      {"l3", B::LeftStick},
        {"r3", B::RightStick},     {"zl", B::Shift}};
    const auto found = names.find(name);
    if (found == names.end()) {
        throw std::runtime_error("unknown_pad_button");
    }
    return found->second;
}

Json capabilities() {
    return {{"commands",
             {"capabilities",
              "state",
              "audio_state",
              "native_save",
              "native_continue",
              "load_fixture",
              "dev",
              "input",
              "step",
              "advance_time",
              "time_control",
              "time_state",
              "render_benchmark",
              "prefetch_images",
              "capture",
              "hit_probe",
              "pad",
              "navigation",
              "nav_audit",
              "controller",
              "resize",
              "quit"}},
            {"fixtures",
             {"fresh",
              "continue",
              "first_launch",
              "hangar",
              "hangar_all",
              "hangar_fresh",
              "live_damage",
              "live_ion"}},
            {"input", {"semantic", "pixel", "key", "text", "focus"}},
            {"developer_ops",
             {"resources",
              "grant",
              "crew",
              "system",
              "reactor",
              "limit",
              "enemy",
              "event",
              "hazard",
              "ion"}},
            {"languages", ftl::languages},
            {"capture_format", "bmp"},
            {"logical_size", {1280, 720}},
            {"tick_hz", 60},
            {"simulation_available", true},
            {"implemented",
             {"main_menu",
              "new_game_confirmation",
              "cancel",
              "exit",
              "hangar",
              "launch",
              "opening_event",
              "user_modal_pause",
              "crew_selection",
              "queued_crew_movement",
              "stations",
              "doors",
              "system_power",
              "reactor",
              "oxygen",
              "baseline_crew_health"}},
            {"draft_features",
             {"voyage_panels",
              "native_save_continue",
              "native_profile",
              "menu_support",
              "player_hacking_mind_clone"}},
            {"deferred",
             {"original_binary_save_compatibility",
              "original_visual_runtime_acceptance:computer_use_paused",
              "windows_release_and_linux:user_paused"}},
            {"audit_phase", 11},
            {"source_coverage_and_differences", "docs/research/P11-index.md"}};
}

int automation(ftl::Renderer& renderer,
               ftl::Menu& menu,
               ftl::Audio& audio,
               const ftl::Archive& archive,
               bool eagerRender) {
    menu.renderBoundary();
    menu.render();
    renderer.present();
    // Drawing never mutates gameplay or consumes RNG (docs/in-progress/TIMING.md),
    // so a frame is only drawn when something reads it: a capture, or an input
    // whose hit-testing uses the last rendered layout. Each command still ends
    // at the application boundary, exactly as if its frame had been drawn.
    // --eager-render draws after every command, as protocol v2 originally did.
    bool stale = false;
    // A virtual PlayStation pad, driven by "pad" requests.
    ftl::Controller controller(ftl::PadStyle::PlayStation, true);
    ftl::PadInput pad;
    pad.connected = true;
    const auto refresh = [&] {
        if (stale) {
            menu.render();
            renderer.present();
            stale = false;
        }
    };
    reply({{"ok", true},
           {"event", "ready"},
           {"schema_version", 2},
           {"stage", menu.state().at("scene")},
           {"pointer_bits", sizeof(void*) * CHAR_BIT},
           {"cpp", __cplusplus},
           {"asset_entries", archive.count()}});
    std::string line;
    while (std::getline(std::cin, line)) {
        Json id = nullptr;
        try {
            if (line.size() > 1024 * 1024) {
                throw std::runtime_error("request_too_large");
            }
            auto q = Json::parse(line);
            if (q.is_object() && q.contains("id")) {
                id = q["id"];
            }
            if (!q.is_object() || q.value("schema_version", 0) != 2 || id.is_null() ||
                (!id.is_string() && !id.is_number_integer())) {
                throw std::runtime_error("invalid_envelope");
            }
            auto cmd = q.at("command").get<std::string>();
            if (cmd != "step" && cmd != "state") {
                refresh();
            }
            Json result = Json::object();
            Json devResult;
            bool draw = false;
            bool done = false;
            if (cmd == "capabilities") {
                result = capabilities();
            } else if (cmd == "native_save" || cmd == "native_continue") {
                const auto path = q.at("path").get<std::string>();
                if (path.empty()) {
                    throw std::runtime_error("native_persistence_path_empty");
                }
                if (cmd == "native_save") {
                    menu.saveRun(path);
                } else {
                    menu.continueRun(path);
                }
                draw = true;
            } else if (cmd == "state") {
                result = menu.state();
            } else if (cmd == "render_benchmark") {
                const auto frames = count(q, "frames", 10000);
                if (frames == 0) {
                    throw std::runtime_error("frames_must_be_positive");
                }
                const auto seconds = q.value("seconds_per_frame", 1.0 / 240);
                const auto period = ftl::TimeController::framePeriod(q.value("paced_fps", 0.0));
                std::vector<double> samples;
                std::vector<double> intervals;
                samples.reserve(frames);
                intervals.reserve(frames);
                auto deadline = SDL_GetTicksNS();
                for (std::uint32_t frame = 0; frame < frames; ++frame) {
                    const auto begin = SDL_GetTicksNS();
                    menu.advance(seconds);
                    menu.renderBoundary();
                    menu.render();
                    renderer.present();
                    samples.push_back(double(SDL_GetTicksNS() - begin) / 1e6);
                    if (period > 0) {
                        deadline += Uint64(period * 1e9);
                        const auto now = SDL_GetTicksNS();
                        if (deadline > now) {
                            SDL_DelayPrecise(deadline - now);
                        } else {
                            deadline = now;
                        }
                    }
                    intervals.push_back(double(SDL_GetTicksNS() - begin) / 1e6);
                }
                result = {{"frame_ms", samples},
                          {"interval_ms", intervals},
                          {"backend", renderer.backend()},
                          {"clock", menu.timing()},
                          {"state", menu.state()}};
            } else if (cmd == "prefetch_images") {
                // Diagnostic: the interactive loop's background artwork decode,
                // run to completion before answering.
                const auto started = SDL_GetTicksNS();
                renderer.prefetchImages();
                while (!renderer.prefetchFinished()) {
                    renderer.pumpPrefetch(50);
                    SDL_Delay(1);
                }
                result = {{"seconds", double(SDL_GetTicksNS() - started) / 1e9},
                          {"texture_bytes", renderer.textureBytes()}};
            } else if (cmd == "time_control") {
                menu.simulationSpeed(q.at("simulation_speed").get<double>());
                result = menu.timing();
            } else if (cmd == "time_state") {
                result = menu.timing();
            } else if (cmd == "advance_time") {
                // A list applies its advances back to back, exactly as the same
                // render-less requests would one by one, without a round trip each.
                const auto& seconds = q.at("seconds");
                if (seconds.is_array()) {
                    for (const auto& value : seconds) {
                        menu.advance(value.get<double>());
                    }
                } else {
                    menu.advance(seconds.get<double>());
                }
                draw = q.value("render", true);
                if (!draw) {
                    result = menu.timing();
                }
            } else if (cmd == "audio_state") {
                result = audio.state();
            } else if (cmd == "load_fixture") {
                menu.fixture(q.at("fixture").get<std::string>(),
                             q.contains("seed") ? count(q, "seed", UINT32_MAX) : 0,
                             q.value("values", Json::object()));
                draw = true;
            } else if (cmd == "dev") {
                devResult = menu.devCommand(q);
                draw = true;
            } else if (cmd == "step") {
                menu.step(count(q, "ticks", 1000000));
                draw = true;
            } else if (cmd == "resize") {
                renderer.resize(int(count(q, "width", 7680)), int(count(q, "height", 4320)));
                draw = true;
            } else if (cmd == "input") {
                const auto kind = q.at("kind").get<std::string>();
                if (kind == "semantic") {
                    menu.semantic(q.at("target").get<std::string>(),
                                  q.value("action", std::string("click")));
                } else if (kind == "focus") {
                    menu.focus(q.at("focused").get<bool>());
                } else if (kind == "key") {
                    menu.key(q.at("key").get<std::string>());
                } else if (kind == "key_up") {
                    menu.keyUp(q.at("key").get<std::string>());
                } else if (kind == "text") {
                    menu.inputText(q.at("text").get<std::string>());
                } else if (kind == "pixel") {
                    float x = q.at("x").get<float>();
                    float y = q.at("y").get<float>();
                    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 100000 ||
                        std::abs(y) > 100000) {
                        throw std::runtime_error("invalid_coordinates");
                    }
                    auto space = q.value("space", std::string("logical"));
                    if (space == "window") {
                        auto p = renderer.logical(x, y);
                        x = p.x;
                        y = p.y;
                    } else if (space != "logical") {
                        throw std::runtime_error("unsupported_coordinate_space");
                    }
                    auto action = q.value("action", std::string("click"));
                    menu.modifier(q.value("shift", false));
                    if (action == "hover") {
                        menu.move(x, y);
                    } else if (action == "click") {
                        menu.click(x, y);
                    } else if (action == "middle_click") {
                        menu.middleClick();
                    } else if (action == "right_click") {
                        menu.rightClick(x, y);
                    } else if (action == "down") {
                        menu.pointerDown(x, y);
                    } else if (action == "up") {
                        menu.pointerUp(x, y);
                    } else {
                        throw std::runtime_error("unsupported_input_action");
                    }
                } else {
                    throw std::runtime_error("unsupported_input_kind");
                }
                draw = true;
            } else if (cmd == "navigation") {
                result = navigationJson(navigation(menu));
            } else if (cmd == "hit_probe") {
                // Former snap-mode probe, kept for older scripts: the
                // focusable rectangles of the current screen.
                Json list = Json::array();
                for (const auto& item : navigation(menu).items) {
                    list.push_back(rectJson(item.rect));
                }
                result = {{"rects", list}};
            } else if (cmd == "pad") {
                // Sets held buttons and sticks, then runs the controller for
                // `frames` frames of `seconds` each. "tap" presses a button
                // for one frame and releases it on the next.
                const double seconds = q.value("seconds", 1.0 / 60);
                if (!std::isfinite(seconds) || seconds < 0 || seconds > 10) {
                    throw std::runtime_error("invalid_seconds");
                }
                const auto frames = q.contains("frames") ? count(q, "frames", 100000) : 1;
                const bool advance = q.value("advance", false);
                const auto run = [&](std::uint32_t n) {
                    for (std::uint32_t i = 0; i < n; ++i) {
                        applyPad(menu, controller.update(pad, seconds, navigation(menu)));
                        if (advance) {
                            menu.advance(seconds);
                        }
                    }
                };
                for (const auto& [name, held] : q.value("buttons", Json::object()).items()) {
                    pad.buttons[std::size_t(padButton(name))] = held.get<bool>();
                }
                const auto stick = [&](const char* key, float& x, float& y) {
                    if (q.contains(key)) {
                        x = std::clamp(q.at(key).at(0).get<float>(), -1.f, 1.f);
                        y = std::clamp(q.at(key).at(1).get<float>(), -1.f, 1.f);
                    }
                };
                stick("left_stick", pad.leftX, pad.leftY);
                stick("right_stick", pad.rightX, pad.rightY);
                if (q.contains("tap")) {
                    const auto button = std::size_t(padButton(q.at("tap").get<std::string>()));
                    pad.buttons[button] = true;
                    run(1);
                    pad.buttons[button] = false;
                }
                run(frames);
                draw = true;
            } else if (cmd == "nav_audit") {
                // Checks the current screen's focus graph with the
                // controller's own neighbour search: every item must be
                // reachable from the initial focus with the four directions.
                const auto began = SDL_GetTicksNS();
                for (int i = 0; i < 99; ++i) {
                    (void)navigation(menu);
                }
                const auto screen = navigation(menu);
                const double buildMicroseconds = double(SDL_GetTicksNS() - began) / 1e3 / 100;
                const auto& items = screen.items;
                Json edges = Json::object();
                Json duplicates = Json::array();
                Json offscreen = Json::array();
                std::vector<std::array<int, 4>> next(items.size());
                constexpr std::array<std::pair<int, int>, 4> directions{
                    {{0, -1}, {1, 0}, {0, 1}, {-1, 0}}};
                const bool zonedFlight = screen.flight && !controller.classicMode();
                for (std::size_t i = 0; i < items.size(); ++i) {
                    const auto& r = items[i].rect;
                    if (r.w <= 0 || r.h <= 0 || r.x + r.w < 0 || r.y + r.h < 0 || r.x > 1280 ||
                        r.y > 720) {
                        offscreen.push_back(items[i].id);
                    }
                    for (std::size_t j = 0; j < i; ++j) {
                        if (items[j].id == items[i].id) {
                            duplicates.push_back(items[i].id);
                        }
                    }
                    Json edge = Json::object();
                    if (zonedFlight && items[i].zone == ftl::NavZone::PowerRail) {
                        next[i] = {-1, -1, -1, -1};
                        const auto it = std::ranges::find(screen.powerRailIds, items[i].id);
                        if (it != screen.powerRailIds.end()) {
                            const int pos = int(it - screen.powerRailIds.begin());
                            const auto findId = [&](const std::string& id) {
                                for (std::size_t k = 0; k < items.size(); ++k) {
                                    if (items[k].id == id) {
                                        return int(k);
                                    }
                                }
                                return -1;
                            };
                            if (pos > 0) {
                                next[i][3] = findId(screen.powerRailIds[std::size_t(pos - 1)]);
                            }
                            if (pos + 1 < int(screen.powerRailIds.size())) {
                                next[i][1] = findId(screen.powerRailIds[std::size_t(pos + 1)]);
                            }
                        }
                        for (std::size_t d = 0; d < directions.size(); ++d) {
                            edge[std::array{"up", "right", "down", "left"}[d]] =
                                next[i][d] >= 0 ? Json(items[std::size_t(next[i][d])].id) : Json();
                        }
                    } else {
                        std::vector<bool> allowed;
                        if (zonedFlight) {
                            allowed.resize(items.size());
                            for (std::size_t k = 0; k < items.size(); ++k) {
                                allowed[k] = items[k].zone == items[i].zone;
                            }
                        }
                        for (std::size_t d = 0; d < directions.size(); ++d) {
                            next[i][d] = ftl::Controller::neighbour(
                                items,
                                int(i),
                                directions[d].first,
                                directions[d].second,
                                zonedFlight ? &allowed : nullptr);
                            edge[std::array{"up", "right", "down", "left"}[d]] =
                                next[i][d] >= 0 ? Json(items[std::size_t(next[i][d])].id) : Json();
                        }
                    }
                    edges[items[i].id] = edge;
                }
                int start = 0;
                for (std::size_t i = 0; i < items.size(); ++i) {
                    if (items[i].id == screen.initial) {
                        start = int(i);
                    }
                }
                std::vector<bool> seen(items.size());
                std::vector<int> queue;
                const auto seed = [&](int idx) {
                    if (idx >= 0 && !seen[std::size_t(idx)]) {
                        seen[std::size_t(idx)] = true;
                        queue.push_back(idx);
                    }
                };
                if (!items.empty()) {
                    seed(start);
                    if (zonedFlight) {
                        // Each flight focus zone has a direct entry point (Square flips ships,
                        // R toggles Power Rail; Hud items use direct console shortcuts).
                        for (const auto z : {ftl::NavZone::PlayerShip,
                                             ftl::NavZone::EnemyShip,
                                             ftl::NavZone::PowerRail}) {
                            for (std::size_t i = 0; i < items.size(); ++i) {
                                if (items[i].zone == z) {
                                    seed(int(i));
                                    break;
                                }
                            }
                        }
                        for (std::size_t i = 0; i < items.size(); ++i) {
                            if (items[i].zone == ftl::NavZone::Hud) {
                                seen[i] = true;
                            }
                        }
                    }
                }
                for (std::size_t head = 0; head < queue.size(); ++head) {
                    for (const int j : next[std::size_t(queue[head])]) {
                        if (j >= 0 && !seen[std::size_t(j)]) {
                            seen[std::size_t(j)] = true;
                            queue.push_back(j);
                        }
                    }
                }
                Json unreachable = Json::array();
                for (std::size_t i = 0; i < items.size(); ++i) {
                    if (!seen[i]) {
                        unreachable.push_back(items[i].id);
                    }
                }
                result = {{"key", screen.key},
                          {"count", items.size()},
                          {"initial_found", items.empty() || items[std::size_t(start)].id ==
                                                                 screen.initial},
                          {"unreachable", unreachable},
                          {"duplicates", duplicates},
                          {"offscreen", offscreen},
                          {"build_us", buildMicroseconds},
                          {"edges", edges}};
            } else if (cmd == "controller") {
                result = controllerJson(controller, navigation(menu));
            } else if (cmd == "capture") {
                auto path = std::filesystem::path(q.at("path").get<std::string>());
                if (path.extension() != ".bmp") {
                    throw std::runtime_error("capture_requires_bmp_extension");
                }
                if (q.value("controller_overlay", false)) {
                    // The frame as a pad player sees it: no arrow pointer
                    // under the focus, focus brackets under tooltips, then overlays.
                    ftl::pointerHidden = controller.hidesPointer();
                    menu.setSuppressTooltips(controller.suppressesTooltips());
                    menu.render([&] { controller.drawFocus(renderer); });
                    menu.setSuppressTooltips(false);
                    ftl::pointerHidden = false;
                    controller.drawOverlay(renderer);
                    renderer.present();
                    stale = true;
                }
                renderer.capture(path);
                result = {{"path", std::filesystem::absolute(path).string()},
                          {"width", 1280},
                          {"height", 720}};
            } else if (cmd == "quit") {
                if (!menu.requestExit()) {
                    throw std::runtime_error("native_exit_save_failed");
                }
                done = true;
                result = {{"event", "bye"}};
            } else {
                throw std::runtime_error("unsupported_command");
            }
            if (draw) {
                menu.renderBoundary();
                stale = true;
                if (eagerRender) {
                    refresh();
                }
                result = menu.state();
                if (cmd == "pad") {
                    result["controller"] = controllerJson(controller, navigation(menu));
                }
                if (!devResult.is_null()) {
                    result["dev_result"] = devResult;
                }
            }
            reply({{"schema_version", 2}, {"id", id}, {"ok", true}, {"result", result}});
            if (done || menu.quitting()) {
                return 0;
            }
        } catch (const std::exception& e) {
            reply({{"schema_version", 2}, {"id", id}, {"ok", false}, {"error", e.what()}});
        }
    }
    return 0;
}
} // namespace

int main(int argc, char** argv) {
#ifdef __vita__
    static_assert(sizeof(void*) == 4);
    sceIoMkdir("ux0:data/ftl", 0777);
    const std::filesystem::path executable = "ux0:data/ftl/FTLRecomp";
#else
    static_assert(sizeof(void*) == 8);
#ifdef __SWITCH__
    // hbmenu passes an sdmc: path as argv[0], which std::filesystem cannot make
    // absolute. Everything lives beside the NRO in a fixed folder.
    const std::filesystem::path executable = "sdmc:/switch/ftl/ftl.nro";
#else
    const auto executable = std::filesystem::absolute(argv[0]);
#endif
#endif
    std::filesystem::path data = executable.parent_path() / "ftl.dat";
    std::string fixture = "fresh";
    std::string language = "en";
    bool legacy = false;
    bool json = false;
    bool hidden = false;
    bool audioRequested = false;
    bool mute = false;
    bool catalog = false;
    bool accelerated = false;
    bool eagerRender = false;
    bool software = false;
    bool startCombat = false;
    bool liveSeeds = false;
    std::filesystem::path settingsPath = data.parent_path() / "recomp-settings.json";
    bool explicitSettings = false;
    bool explicitLanguage = false;
    bool explicitWidth = false;
    bool explicitHeight = false;
    double simulationSpeed = 1;
    double renderFps = 240;
    int width = 1280;
    int height = 720;
    try {
#ifdef __vita__
        // The console has no command line. A marker selects an unpaused,
        // non-persistent battle, defaulting to desktop's --start-combat.
        std::ifstream marker("ux0:data/ftl/benchmark");
        const bool benchmark = marker.good();
        std::string scenario;
        if (benchmark) {
            marker >> std::setw(16) >> scenario;
            marker.close();
        }
        const int flagship = scenario == "flagship1" ? 1 : scenario == "flagship2" ? 2
                                                        : scenario == "flagship3" ? 3 : 0;
        startCombat = benchmark;
#endif
        for (int i = 1; i < argc; ++i) {
            std::string_view arg = argv[i];
            if (arg == "--automation-stdio") {
                legacy = true;
            } else if (arg == "--inspect-catalog") {
                catalog = true;
            } else if (arg == "--automation-json") {
                json = true;
            } else if (arg == "--live-seeds") {
                liveSeeds = true;
            } else if (arg == "--hidden") {
                hidden = true;
            } else if (arg == "--audio") {
                audioRequested = true;
            } else if (arg == "--accelerated") {
                accelerated = true;
            } else if (arg == "--software") {
                software = true;
            } else if (arg == "--eager-render") {
                eagerRender = true;
            } else if (arg == "--start-combat") {
                startCombat = true;
            } else if (arg == "--mute") {
                mute = true;
            } else if (arg == "--data" && i + 1 < argc) {
                data = argv[++i];
            } else if (arg == "--fixture" && i + 1 < argc) {
                fixture = argv[++i];
            } else if (arg == "--language" && i + 1 < argc) {
                language = argv[++i];
                explicitLanguage = true;
            } else if (arg == "--settings" && i + 1 < argc) {
                settingsPath = argv[++i];
                explicitSettings = true;
            } else if (arg == "--width" && i + 1 < argc) {
                width = std::stoi(argv[++i]);
                explicitWidth = true;
            } else if (arg == "--height" && i + 1 < argc) {
                height = std::stoi(argv[++i]);
                explicitHeight = true;
            } else if (arg == "--simulation-speed" && i + 1 < argc) {
                simulationSpeed = std::stod(argv[++i]);
            } else if (arg == "--render-fps" && i + 1 < argc) {
                renderFps = std::stod(argv[++i]);
            } else if (arg == "--help") {
                std::cout
                    << "FTLRecomp P11 system audit\n--data PATH --fixture "
                       "fresh|continue|first_launch "
                       "--language en|de|es|fr|it|pl|pt|ru|zh-Hans\n--automation-json --hidden "
                       "(deterministic rendered protocol v2)\n--automation-stdio (legacy P00 "
                       "harness)\n--width N --height N --mute\n--audio (enable real-time playback "
                       "in automation)\n--accelerated | --software\n--eager-render (draw after "
                       "every "
                       "automation command)\n"
                       "--live-seeds (randomize New Game in automation)\n--simulation-speed 0..100 "
                       "--render-fps 0..10000 (0 "
                       "uncapped; default 240)\n--start-combat (visible paused seeded battle)\n";
                return 0;
            } else {
                throw std::runtime_error("invalid_argument");
            }
        }
        if (width < 320 || height < 180 || width > 7680 || height > 4320 || (legacy && json) ||
            (startCombat && (json || legacy || hidden || catalog))) {
            throw std::runtime_error("invalid_argument");
        }
        ftl::logging::start(
            ftl::logging::readConfig(executable.parent_path() / "FTLRecomp-logging.ini"),
            executable.parent_path() / (executable.stem().string() + ".log"),
            !json && !legacy && !catalog && !hidden);
        ftl::logging::info(
            "app", "{} starting, data {}", executable.filename().string(), data.string());
        double framePeriod = ftl::TimeController::framePeriod(renderFps);
        ftl::TimeState validation;
        ftl::TimeController::speed(validation, simulationSpeed);
        const ftl::Archive archive(data);
        if (legacy) {
            return bootstrap(archive);
        }
        if (catalog) {
            reply(ftl::BlueprintCatalog(archive).snapshot());
            return 0;
        }
        const bool persist = (!json || explicitSettings) && !startCombat;
        auto settings = persist ? ftl::Settings::read(settingsPath) : ftl::Settings{};
        if (explicitLanguage) {
            settings.language = language;
            settings.languageSelected = true;
        }
        if (explicitWidth) {
            settings.width = width;
        }
        if (explicitHeight) {
            settings.height = height;
        }
#if defined(__SWITCH__) || defined(__vita__)
        // VSync alone paces frames: a separate 60 FPS limiter beats against the
        // display clock and drops a frame now and then.
        settings.vsync = true;
        settings.frameLimit = false;
#ifdef __vita__
        settings.width = 960;
        settings.height = 544;
#else
        settings.width = 1280;
        settings.height = 720;
#endif
        renderFps = 0;
        framePeriod = ftl::TimeController::framePeriod(renderFps);
#endif
        settings.validate();
        language = settings.language;
        width = settings.width;
        height = settings.height;
        ftl::Renderer renderer(archive, hidden, width, height, !software && (!json || accelerated));
        ftl::Audio audio(archive,
                         !mute && (!json || audioRequested),
                         settings.musicVolume,
                         settings.soundVolume);
        // CApp::OnInit403430 seeds random32 from the boundary's epoch seconds.
        // Explicit automation fixtures provide their own deterministic seed.
        const auto startupSeed = !json || liveSeeds ? std::uint32_t(std::time(nullptr)) : 0u;
        ftl::Menu menu(renderer, archive, audio, startupSeed);
        menu.volumes(settings.musicVolume, settings.soundVolume);
        menu.hotkeys(settings.hotkeys);
        menu.options(settings);
        menu.renderCap(renderFps);
        menu.simulationSpeed(simulationSpeed);
        menu.language(language);
        menu.fixture(persist && !settings.languageSelected ? "first_launch" : fixture, startupSeed);
        menu.liveSeeds(!json || liveSeeds);
        if (persist) {
            menu.persistence((settingsPath.parent_path() / "recomp-run-v1.json").string());
        }
        if (startCombat) {
#ifdef __vita__
            if (flagship) {
                menu.fixture("hangar", 0);
                menu.semantic("start", "click");
                menu.fixture("combat_flagship", 0, {{"stage", flagship}});
            } else {
                menu.startCombat();
            }
            if (benchmark) {
                menu.key("Space");
                menu.keyUp("Space");
            }
#else
            menu.startCombat();
#endif
        }
        auto saveSettings = [&] {
            if (persist) {
                settings.musicVolume = menu.musicVolume();
                settings.soundVolume = menu.soundVolume();
                settings.hotkeys = menu.hotkeys();
                settings.vsync = menu.vsyncDesired();
                settings.frameLimit = menu.frameLimit();
                settings.focusPause = menu.focusPause();
                settings.fullscreen = menu.fullscreenDesired();
                settings.lastFullscreen = menu.lastFullscreen();
                settings.difficulty = menu.difficultyDesired();
                settings.gameplay = menu.gameplayOptions();
                const auto& ctrl = menu.controlSettings();
                settings.controlPreset = ctrl.controlPreset;
                settings.touchMode = ctrl.touchMode;
                settings.rearTouchMode = ctrl.rearTouchMode;
                settings.swapConfirmCancel = ctrl.swapConfirmCancel;
                settings.promptStyle = ctrl.promptStyle;
                settings.perfOverlay = ctrl.perfOverlay;
                settings.language = menu.locale();
                settings.languageSelected = menu.languageSelected();
                SDL_GetWindowSize(renderer.window(), &settings.width, &settings.height);
                settings.write(settingsPath);
            }
        };
        if (json) {
            const auto result = automation(renderer, menu, audio, archive, eagerRender);
            saveSettings();
            return result;
        }
        double updateMillisecondsPerTick = 0;

        struct CpuSample {
            double activeSeconds;
            double updateMilliseconds;
            std::uint64_t ticks;
        };

        std::deque<CpuSample> cpuSamples;
        double sampleSeconds = 0;
        double sampleMilliseconds = 0;
        std::uint64_t sampleTicks = 0;
        double refreshSeconds = 0;
        double presentingFps = 0;
        std::uint64_t presentedFrames = 0;
        auto presentationSampleStarted = SDL_GetTicksNS();
        auto updateTitle = [&] {
            std::ostringstream speedText;
            speedText << std::fixed << std::setprecision(2) << simulationSpeed;
            std::ostringstream cpuText;
            cpuText << std::fixed << std::setprecision(2) << updateMillisecondsPerTick;
            std::ostringstream fpsText;
            fpsText << std::fixed << std::setprecision(1) << presentingFps;
            const auto title = "FTLRecomp | simulation " + speedText.str() + "x | presenting " +
                               fpsText.str() + " FPS | game CPU " + cpuText.str() +
                               " ms/tick | F8 1280x720, F9 speed, F10 cap, F11 perf, F12 dev";
            SDL_SetWindowTitle(renderer.window(), title.c_str());
        };
        updateTitle();
#if !defined(__SWITCH__) && !defined(__vita__)
        // Avoid opening the console's software keyboard over the game.
        SDL_StartTextInput(renderer.window());
#endif
        ftl::GamepadDevice gamepad;
        gamepad.init();
#if defined(__vita__) || defined(__SWITCH__)
        constexpr bool padFirst = true;
#else
        constexpr bool padFirst = false;
#endif
        ftl::Controller controller(gamepad.style(), padFirst);
        // The focus model is rebuilt when the pad changes, while a press is
        // held, after an action and every fourth frame; otherwise reused.
        ftl::NavScreen padScreen;
        ftl::PadInput lastPad;
        int padScreenAge = 4;
        bool wasPadConnected = false;
        ftl::PerfOverlay perfOverlay;
        perfOverlay.setVisible(menu.controlSettings().perfOverlay);
        bool lastPerfSetting = menu.controlSettings().perfOverlay;
#ifdef __vita__
        int activeTouchFingers = 0;
        SDL_FPoint firstTouchPos{640, 360};
        bool twoFingerConsumed = false;
#endif
#ifdef __vita__
        std::ostringstream samples;
        if (benchmark) {
            std::filesystem::remove("ux0:data/ftl/frames.csv");
            samples << "seconds,frames,fps,update_ms,draw_ms,present_ms,worst_ms,over_25ms,active\n";
        }
        int samplesLeft = flagship ? 60 : benchmark ? 30 : 0;
        double updateTotal = 0, drawTotal = 0, presentTotal = 0, worst = 0;
        unsigned slowFrames = 0;
#endif
        auto lastPresent = SDL_GetTicksNS();
        renderer.prefetchImages();
        auto previous = SDL_GetTicksNS();
        auto deadline = previous;
        bool activeAtPrevious = menu.gameplayClockActive();
        // Wall time at which a held left button was first seen physically
        // released without its mouse-up event; 0 while held or after an event.
        std::uint64_t physicalReleaseAt = 0;
        constexpr std::uint64_t lostReleaseGraceNs = 250'000'000;
#ifdef __vita__
        const int vitaPowerCb =
            sceKernelCreateCallback("ftl_power_cb", 0, vitaPowerCallback, nullptr);
        if (vitaPowerCb >= 0) {
            scePowerRegisterCallback(vitaPowerCb);
        }
#endif
        while (!menu.quitting()) {
#ifdef __vita__
            sceKernelCheckCallback();
            if (gVitaSuspending.exchange(false, std::memory_order_relaxed)) {
                menu.suspendCheckpoint();
                saveSettings();
                ftl::logging::info("app", "suspend checkpoint flushed");
            }
            if (gVitaResumed.exchange(false, std::memory_order_relaxed)) {
                applyPad(menu, controller.update(ftl::PadInput{}, 0, padScreen));
            }
#endif
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                gamepad.handleEvent(event);
#ifdef __vita__
                const int vitaTouchMode = menu.controlSettings().touchMode;
                if (event.type == SDL_EVENT_FINGER_DOWN) {
                    ++activeTouchFingers;
                    if (vitaTouchMode == 1) {
                        continue;
                    }
                    const float lx = std::clamp(event.tfinger.x * 1280.f, 0.f, 1279.f);
                    const float ly = std::clamp(event.tfinger.y * 720.f, 0.f, 719.f);
                    if (activeTouchFingers == 1) {
                        firstTouchPos = {lx, ly};
                        twoFingerConsumed = false;
                    } else if (activeTouchFingers == 2 && !twoFingerConsumed) {
                        twoFingerConsumed = true;
                        controller.pointerActivity(firstTouchPos.x, firstTouchPos.y);
                        menu.cancelPointer();
                        menu.move(firstTouchPos.x, firstTouchPos.y);
                        menu.rightClick(firstTouchPos.x, firstTouchPos.y);
                    }
                    continue;
                } else if (event.type == SDL_EVENT_FINGER_UP) {
                    activeTouchFingers = std::max(0, activeTouchFingers - 1);
                    if (activeTouchFingers == 0) {
                        twoFingerConsumed = false;
                    }
                    continue;
                } else if (event.type == SDL_EVENT_FINGER_MOTION) {
                    continue;
                }
                const bool isTouchMouse =
                    (event.type == SDL_EVENT_MOUSE_MOTION &&
                     event.motion.which == SDL_TOUCH_MOUSEID) ||
                    ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                      event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
                     event.button.which == SDL_TOUCH_MOUSEID);
                if (isTouchMouse && (vitaTouchMode == 1 || twoFingerConsumed)) {
                    continue;
                }
#endif
                if (event.type == SDL_EVENT_MOUSE_MOTION) {
                    const auto p = renderer.logical(event.motion.x, event.motion.y);
                    controller.pointerActivity(p.x, p.y);
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                    const auto p = renderer.logical(event.button.x, event.button.y);
                    controller.pointerActivity(p.x, p.y);
                }
                if (event.type == SDL_EVENT_QUIT) {
                    if (menu.requestExit()) {
                        saveSettings();
                        ftl::logging::info("app", "exiting");
                        ftl::logging::stop();
                        return 0;
                    }
                    continue;
                }
                if (event.type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
                    menu.suspendCheckpoint();
                    saveSettings();
                    applyPad(menu, controller.update(ftl::PadInput{}, 0, padScreen));
                    continue;
                }
                if (event.type == SDL_EVENT_DID_ENTER_FOREGROUND) {
                    menu.focus(true);
                    applyPad(menu, controller.update(ftl::PadInput{}, 0, padScreen));
                    continue;
                }
                if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
                    SDL_CaptureMouse(false);
                    menu.focus(false);
                    applyPad(menu, controller.update(ftl::PadInput{}, 0, padScreen));
                } else if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
                    menu.focus(true);
                }
                if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                    event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                    physicalReleaseAt = 0;
                    const auto p = renderer.logical(event.button.x, event.button.y);
                    ftl::logging::verbose(
                        "input",
                        "mouse {} {} window=({:.1f},{:.1f}) logical=({:.1f},{:.1f}) clicks={} "
                        "mouse_id={} t={:.3f}s",
                        mouseButtonName(event.button.button),
                        event.button.down ? "down" : "up",
                        event.button.x,
                        event.button.y,
                        p.x,
                        p.y,
                        event.button.clicks,
                        event.button.which,
                        double(event.button.timestamp) / 1e9);
                }
                if (event.type == SDL_EVENT_MOUSE_MOTION) {
                    auto p = renderer.logical(event.motion.x, event.motion.y);
                    menu.move(p.x, p.y);
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                           event.button.button == SDL_BUTTON_LEFT) {
                    auto p = renderer.logical(event.button.x, event.button.y);
                    menu.modifier((SDL_GetModState() & SDL_KMOD_SHIFT) != 0);
                    SDL_CaptureMouse(true);
                    menu.pointerDown(p.x, p.y);
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                           event.button.button == SDL_BUTTON_LEFT) {
                    auto p = renderer.logical(event.button.x, event.button.y);
                    menu.pointerUp(p.x, p.y);
                    SDL_CaptureMouse(false);
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                           event.button.button == SDL_BUTTON_RIGHT) {
                    auto p = renderer.logical(event.button.x, event.button.y);
                    menu.rightClick(p.x, p.y);
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                           event.button.button == SDL_BUTTON_MIDDLE) {
                    menu.middleClick();
                } else if (event.type == SDL_EVENT_TEXT_INPUT) {
                    menu.inputText(event.text.text);
                } else if (event.type == SDL_EVENT_KEY_UP) {
                    menu.keyUp(platformKeyName(event.key.key));
                } else if (event.type == SDL_EVENT_KEY_DOWN) {
                    // CEvent::OnEvent5786c0 dispatches key-down only when
                    // the platform repeat flag is clear; text input has its
                    // separate event stream.
                    if (event.key.repeat) {
                        menu.repeatTextKey(platformKeyName(event.key.key));
                        continue;
                    }
                    if (!event.key.repeat && event.key.key == SDLK_F9) {
                        const auto changed = SDL_GetTicksNS();
                        menu.advance(double(changed - previous) / 1e9);
                        previous = changed;
                        simulationSpeed = simulationSpeed < 1    ? 1
                                          : simulationSpeed < 5  ? 5
                                          : simulationSpeed < 10 ? 10
                                                                 : .1;
                        menu.simulationSpeed(simulationSpeed);
                        updateTitle();
                        continue;
                    }
                    if (!event.key.repeat && event.key.key == SDLK_F11) {
                        perfOverlay.toggle();
                        continue;
                    }
                    if (!event.key.repeat && event.key.key == SDLK_F10) {
                        renderFps = renderFps == 0    ? 60
                                    : renderFps < 144 ? 144
                                    : renderFps < 240 ? 240
                                                      : 0;
                        framePeriod = ftl::TimeController::framePeriod(renderFps);
                        menu.renderCap(renderFps);
                        deadline = SDL_GetTicksNS();
                        updateTitle();
                        continue;
                    }
                    // Development control: return a windowed session to the
                    // original game's 1280x720 client size. Shadows the
                    // default crew-8 hotkey.
                    if (event.key.key == SDLK_F8) {
                        if (renderer.fullscreen() != 0) {
                            ftl::logging::info("app", "F8 window reset ignored in fullscreen");
                            continue;
                        }
                        SDL_RestoreWindow(renderer.window());
                        renderer.resize(1280, 720);
                        SDL_SyncWindow(renderer.window());
                        ftl::logging::info("app", "F8 window reset to 1280x720");
                        continue;
                    }
                    const std::pair<SDL_Keycode, const char*> keys[] = {
                        {SDLK_U, "U"},           {SDLK_C, "C"},
                        {SDLK_B, "B"},           {SDLK_Q, "Q"},
                        {SDLK_J, "J"},           {SDLK_SLASH, "Slash"},
                        {SDLK_F1, "F1"},         {SDLK_F2, "F2"},
                        {SDLK_F3, "F3"},         {SDLK_F4, "F4"},
                        {SDLK_F5, "F5"},         {SDLK_F6, "F6"},
                        {SDLK_F7, "F7"},         {SDLK_F8, "F8"},
                        {SDLK_F12, "F12"},       {SDLK_A, "A"},
                        {SDLK_S, "S"},           {SDLK_D, "D"},
                        {SDLK_F, "F"},           {SDLK_G, "G"},
                        {SDLK_T, "T"},           {SDLK_V, "V"},
                        {SDLK_Z, "Z"},           {SDLK_X, "X"},
                        {SDLK_SPACE, "Space"},   {SDLK_1, "1"},
                        {SDLK_2, "2"},           {SDLK_3, "3"},
                        {SDLK_4, "4"},           {SDLK_ESCAPE, "Escape"},
                        {SDLK_RETURN, "Enter"},  {SDLK_BACKSPACE, "Backspace"},
                        {SDLK_DELETE, "Delete"}, {SDLK_HOME, "Home"},
                        {SDLK_END, "End"},       {SDLK_LEFT, "Left"},
                        {SDLK_RIGHT, "Right"},   {SDLK_UP, "Up"},
                        {SDLK_DOWN, "Down"}};
                    bool dispatched = false;
                    for (auto [key, name] : keys) {
                        if (event.key.key == key) {
                            dispatched = true;
                            menu.key((event.key.mod & SDL_KMOD_SHIFT) ? "Shift+" + std::string(name)
                                                                      : name);
                        }
                    }
                    if (!dispatched) {
                        const std::string name = platformKeyName(event.key.key);
                        menu.key((event.key.mod & SDL_KMOD_SHIFT) ? "Shift+" + name : name);
                    }
                }
            }
            for (const auto& touch : gamepad.pollTouch()) {
                controller.pointerActivity(touch.x, touch.y);
                if (touch.type == ftl::TouchAction::Type::Down) {
                    physicalReleaseAt = 0;
                    menu.move(touch.x, touch.y);
                    menu.modifier(false);
                    menu.pointerDown(touch.x, touch.y);
                } else if (touch.type == ftl::TouchAction::Type::Up) {
                    menu.pointerUp(touch.x, touch.y);
                } else {
                    menu.move(touch.x, touch.y);
                }
            }
            {
                const auto& ctrl = menu.controlSettings();
                controller.classicMode(ctrl.controlPreset == 1);
                controller.promptStyle(ctrl.promptStyle);
                controller.swapConfirmCancel(ctrl.swapConfirmCancel);
                gamepad.setSwapConfirmCancel(ctrl.swapConfirmCancel);
                gamepad.setRearTouchMode(ctrl.rearTouchMode);
                if (ctrl.perfOverlay != lastPerfSetting) {
                    lastPerfSetting = ctrl.perfOverlay;
                    perfOverlay.setVisible(ctrl.perfOverlay);
                }
            }
            const bool padConnected = gamepad.connected();
            if (padConnected || wasPadConnected || controller.leftHeld()) {
                controller.style(gamepad.style());
                const auto input = gamepad.read();
                if (++padScreenAge >= 4 || input.buttons != lastPad.buttons ||
                    stickDirection(input) != stickDirection(lastPad) || controller.leftHeld()) {
                    padScreen = navigation(menu);
                    padScreenAge = 0;
                }
                lastPad = input;
                const auto actions =
                    controller.update(input, double(SDL_GetTicksNS() - previous) / 1e9, padScreen);
                for (const auto& action : actions) {
                    if (action.type == ftl::PadAction::Type::LeftDown) {
                        physicalReleaseAt = 0;
                    }
                    if (action.type != ftl::PadAction::Type::Move) {
                        padScreenAge = 4;
                    }
                }
                applyPad(menu, actions);
            }
            wasPadConnected = padConnected;
            // Recover a missed platform mouse-up without dropping equipment at
            // an unrelated coordinate. Normal release still owns valid swaps.
            // The physical button state changes before its mouse-up message is
            // pumped, so a fast click can look released here while its up event
            // is still in flight. Only a release that persists with no queued
            // mouse-up is treated as lost.
            // A held gamepad confirm button counts as a held left button.
            if (controller.leftHeld() || gamepad.touchHeld() ||
                (SDL_GetGlobalMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) != 0) {
                physicalReleaseAt = 0;
            } else if (physicalReleaseAt == 0) {
                physicalReleaseAt = SDL_GetTicksNS();
            }
            const bool releaseLost = [&] {
                if (physicalReleaseAt == 0 ||
                    SDL_GetTicksNS() - physicalReleaseAt < lostReleaseGraceNs) {
                    return false;
                }
                SDL_PumpEvents();
                return SDL_PeepEvents(nullptr,
                                      0,
                                      SDL_PEEKEVENT,
                                      SDL_EVENT_MOUSE_BUTTON_UP,
                                      SDL_EVENT_MOUSE_BUTTON_UP) <= 0;
            }();
            if (menu.reconcilePointer(!releaseLost)) {
                ftl::logging::warning("input",
                                      "left button released {:.0f} ms ago with no mouse-up event; "
                                      "pending press cancelled without a click",
                                      double(SDL_GetTicksNS() - physicalReleaseAt) / 1e6);
                SDL_CaptureMouse(false);
            }
            const auto now = SDL_GetTicksNS();
            if (renderFps != menu.renderCap()) {
                renderFps = menu.renderCap();
                framePeriod = ftl::TimeController::framePeriod(renderFps);
                deadline = now;
                updateTitle();
            }
            const double wallSeconds = double(now - previous) / 1e9;
            const bool activeBefore = menu.gameplayClockActive();
            const auto ticksBefore = menu.gameplayTicks();
            const auto updateStarted = SDL_GetTicksNS();
            menu.advance(wallSeconds);
            const auto updateFinished = SDL_GetTicksNS();
            const bool activeAfter = menu.gameplayClockActive();
            if (activeAtPrevious && activeBefore && activeAfter && wallSeconds > 0) {
                const auto ticks = menu.gameplayTicks() - ticksBefore;
                const double updateMilliseconds =
                    ticks > 0 ? double(updateFinished - updateStarted) / 1e6 : 0;
                cpuSamples.push_back({wallSeconds, updateMilliseconds, ticks});
                sampleSeconds += wallSeconds;
                sampleMilliseconds += updateMilliseconds;
                sampleTicks += ticks;
                while (sampleSeconds > 5 && cpuSamples.size() > 1) {
                    const auto& oldest = cpuSamples.front();
                    sampleSeconds -= oldest.activeSeconds;
                    sampleMilliseconds -= oldest.updateMilliseconds;
                    sampleTicks -= oldest.ticks;
                    cpuSamples.pop_front();
                }
                refreshSeconds += wallSeconds;
                if (refreshSeconds >= 1) {
                    updateMillisecondsPerTick =
                        sampleTicks > 0 ? sampleMilliseconds / double(sampleTicks) : 0;
                    refreshSeconds = std::fmod(refreshSeconds, 1.0);
                    updateTitle();
                }
            }
            activeAtPrevious = activeAfter;
            previous = now;
            if (controller.takePerfToggle()) {
                perfOverlay.toggle();
                lastPerfSetting = perfOverlay.visible();
                menu.setPerfOverlaySetting(lastPerfSetting);
            }
            // Upload artwork the prefetch worker has decoded, a little per frame.
            renderer.pumpPrefetch(2);
            const auto drawStarted = SDL_GetTicksNS();
            menu.renderBoundary();
            ftl::pointerHidden = controller.hidesPointer();
            menu.setSuppressTooltips(controller.suppressesTooltips());
            menu.render([&] { controller.drawFocus(renderer); });
            menu.setSuppressTooltips(false);
            ftl::pointerHidden = false;
            controller.drawOverlay(renderer);
            perfOverlay.draw(renderer);
            const auto drawFinished = SDL_GetTicksNS();
            renderer.present();
            {
                const auto presented = SDL_GetTicksNS();
#ifdef __vita__
                if (samplesLeft) {
                    updateTotal += double(updateFinished - updateStarted) / 1e6;
                    drawTotal += double(drawFinished - drawStarted) / 1e6;
                    presentTotal += double(presented - drawFinished) / 1e6;
                    const double ms = double(presented - lastPresent) / 1e6;
                    worst = std::max(worst, ms);
                    slowFrames += ms > 25;
                }
#endif
                perfOverlay.frame(double(presented - lastPresent) / 1e6,
                                  double(updateFinished - updateStarted) / 1e6,
                                  double(drawFinished - drawStarted) / 1e6);
                lastPresent = presented;
            }
            // Count completed presentations against unscaled wall time, including
            // pauses, menus, simulation work, and frame pacing between frames.
            const auto presentedAt = SDL_GetTicksNS();
            ++presentedFrames;
            const double presentationSeconds =
                double(presentedAt - presentationSampleStarted) / 1e9;
            if (presentationSeconds >= 1) {
                presentingFps = double(presentedFrames) / presentationSeconds;
#ifdef __vita__
                if (samplesLeft) {
                    samples
                        << SDL_GetTicks() / 1000. << ',' << presentedFrames << ',' << presentingFps
                        << ',' << updateTotal / presentedFrames << ',' << drawTotal / presentedFrames
                        << ',' << presentTotal / presentedFrames << ',' << worst << ',' << slowFrames
                        << ',' << activeAfter << '\n';
                    updateTotal = drawTotal = presentTotal = worst = 0;
                    slowFrames = 0;
                    // Opening a file on the memory card costs a frame.
                    // Keep I/O out of the measured interval.
                    if (--samplesLeft == 0) {
                        std::ofstream("ux0:data/ftl/frames.csv") << samples.str();
                        const auto sound = audio.state();
                        ftl::logging::info("benchmark",
                                           "Textures {:.1f} MiB, heap {:.1f} MiB, audio frames {}, "
                                           "sound events {}, audio failed {}",
                                           renderer.textureBytes() / 1048576.,
                                           mallinfo().uordblks / 1048576.,
                                           sound.at("frames_submitted").get<std::uint64_t>(),
                                           sound.at("sound_events").get<std::uint64_t>(),
                                           sound.at("failed").get<bool>());
                        if (flagship) {
                            const auto state = menu.state();
                            const auto& campaign = state.at("campaign");
                            ftl::logging::info("benchmark",
                                               "Flagship phase {}, fighting {}, surge elapsed {} s, "
                                               "player hull {}, enemy hull {}, game ticks {}",
                                               campaign.at("stage").dump(),
                                               campaign.at("fighting").dump(),
                                               campaign.at("surgeElapsed").dump(),
                                               state.at("hull").at(0).dump(),
                                               state.at("combat").at("enemy").at("hull").dump(),
                                               menu.gameplayTicks());
                        }
                    }
                }
#endif
                presentedFrames = 0;
                presentationSampleStarted = presentedAt;
                updateTitle();
            }
            if (framePeriod > 0) {
                deadline += Uint64(framePeriod * 1e9);
                const auto finished = SDL_GetTicksNS();
                if (deadline > finished) {
                    SDL_DelayPrecise(deadline - finished);
                } else {
                    deadline = finished;
                }
            }
        }
        saveSettings();
        ftl::logging::info("app", "exiting");
        ftl::logging::stop();
        return 0;
    } catch (const std::exception& e) {
        ftl::logging::error("app", "fatal: {}", e.what());
        reply({{"ok", false}, {"error", e.what()}});
        return 1;
    }
}
