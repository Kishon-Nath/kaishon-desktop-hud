#pragma once

#include <string>
#include <vector>

namespace kaishon {

enum class DockZOrderMode {
    EdgeAutoReveal,
    DesktopOnly
};

enum class TaskbarMode {
    CustomDock,
    NativeTaskbar
};

struct DockAppEntry {
    std::string name;
    std::string path;

    bool operator==(const DockAppEntry& other) const = default;
};

struct HudConfig {
    bool sysmon_enabled = true;
    DockZOrderMode dock_mode = DockZOrderMode::EdgeAutoReveal;
    bool hide_native_taskbar = true;

    std::string music_folder;
    float music_volume = 0.75f;
    bool music_muted = false;
    std::string music_playback_mode = "loop_all";
    std::string music_last_track;

    std::vector<DockAppEntry> right_dock_apps;
    std::vector<DockAppEntry> bottom_dock_pinned;
    bool has_initialized_defaults = false;

    static HudConfig MakeDefault();
    static HudConfig FromJsonString(const std::string& json_text, bool* out_recovered_from_error = nullptr);
    std::string ToJsonString() const;
};

std::string DockModeToString(DockZOrderMode mode);
DockZOrderMode DockModeFromString(const std::string& value);

// Cross-platform file load/save (used by both app and unit tests).
bool LoadConfigFromFile(const std::string& file_path, HudConfig& out_config, bool* out_created_or_recovered = nullptr);
bool SaveConfigToFile(const std::string& file_path, const HudConfig& config);

#ifdef _WIN32
// Resolves writable config.json path (next to executable if writable, else %APPDATA%\KaishonHUD\config.json).
std::wstring ResolveConfigFilePathW();
std::wstring Utf8ToWide(const std::string& utf8);
std::string WideToUtf8(const std::wstring& wide);
bool LoadConfig(HudConfig& out_config, std::wstring& out_path);
bool SaveConfig(const HudConfig& config, const std::wstring& path);
void PopulateDefaultDockAppsIfNeeded(HudConfig& config);
#endif

} // namespace kaishon
