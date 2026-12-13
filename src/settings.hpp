#pragma once
#include <array>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace ftl {
class TextLibrary;

struct RunOptions {
    bool lowend = false;
    bool colorblind = false;
    bool showPaths = true;
    bool achievementPopups = true;
    int dialogKeys = 1;
#ifdef __vita__
    // 0 = Off, 1 = Combat Start, 2 = Tactical (Combat + Boarders + Low Crew/Hull + Weapons Ready)
    int autoPauseMode = 1;
    // 0 = Neo-Tactical OLED (Vita-native ground-up HUD/UI), 1 = Classic Desktop
    int uiStyle = 0;
#else
    int autoPauseMode = 0;
    int uiStyle = 1;
#endif
    bool pursuitPlanner = true;
};

// Native reconstruction settings. This is not the original settings.ini format.
struct Settings {
    std::string language = "en";
    int width = 1280;
    int height = 720;
    float musicVolume = 1;
    float soundVolume = 1;
    bool languageSelected = false;
    bool vsync = true;
    bool frameLimit = true;
    bool focusPause = true;
    int difficulty = 1;
    int fullscreen = 0;
    int lastFullscreen = 0;
    // Handheld / Vita controller & display preferences.
    int controlPreset = 0;    // 0 = Console Native, 1 = Classic
    int touchMode = 0;        // 0 = Hybrid (2-finger right-click), 1 = Pad Only
    int rearTouchMode = 0;    // 0 = Off, 1 = L2/R2 Autofire+Cloak, 2 = Cursor Boost, 3 = Evade Shift
    bool swapConfirmCancel = false;
    int promptStyle = 0;      // 0 = Full, 1 = Compact, 2 = Off
    bool perfOverlay = false;
    RunOptions gameplay{};
    // Original SDL 1 key numbers; never cast these to SDL 3 keycodes.
    static std::map<std::string, int> defaultHotkeys();
    static const std::array<std::vector<std::string>, 4>& hotkeyTabs();
    static std::string keyName(int key, const TextLibrary& texts, const std::string& locale);
    std::map<std::string, int> hotkeys = defaultHotkeys();
    void setHotkey(const std::string& action, int key);
    void resetHotkeys();
    void validate() const;
    static Settings read(const std::filesystem::path& path);
    void write(const std::filesystem::path& path) const;
};
} // namespace ftl
