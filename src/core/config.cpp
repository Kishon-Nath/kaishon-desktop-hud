#include "config.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#endif

namespace kaishon {

namespace {
using json = nlohmann::json;

bool IsValidPlaybackModeString(const std::string& s) {
    return s == "sequence" || s == "loop_all" || s == "loop_one" ||
           s == "shuffle" || s == "random";
}

void ParseAppList(const json& j, const char* key, std::vector<DockAppEntry>& out) {
    out.clear();
    if (!j.contains(key) || !j[key].is_array()) {
        return;
    }
    for (const auto& item : j[key]) {
        if (!item.is_object()) {
            continue;
        }
        DockAppEntry entry;
        if (item.contains("name") && item["name"].is_string()) {
            entry.name = item["name"].get<std::string>();
        }
        if (item.contains("path") && item["path"].is_string()) {
            entry.path = item["path"].get<std::string>();
        }
        if (!entry.path.empty()) {
            if (entry.name.empty()) {
                entry.name = std::filesystem::path(entry.path).stem().string();
            }
            out.push_back(std::move(entry));
        }
    }
}

json SerializeAppList(const std::vector<DockAppEntry>& list) {
    json arr = json::array();
    for (const auto& entry : list) {
        arr.push_back({{"name", entry.name}, {"path", entry.path}});
    }
    return arr;
}
} // namespace

std::string DockModeToString(DockZOrderMode mode) {
    return mode == DockZOrderMode::DesktopOnly ? "desktop_only" : "edge_auto_reveal";
}

DockZOrderMode DockModeFromString(const std::string& value) {
    if (value == "desktop_only") {
        return DockZOrderMode::DesktopOnly;
    }
    return DockZOrderMode::EdgeAutoReveal;
}

HudConfig HudConfig::MakeDefault() {
    HudConfig cfg;
    cfg.sysmon_enabled = true;
    cfg.dock_mode = DockZOrderMode::EdgeAutoReveal;
    cfg.hide_native_taskbar = true;
    cfg.music_folder.clear();
    cfg.music_volume = 0.75f;
    cfg.music_muted = false;
    cfg.music_playback_mode = "loop_all";
    cfg.music_last_track.clear();
    cfg.has_initialized_defaults = false;
    return cfg;
}

HudConfig HudConfig::FromJsonString(const std::string& json_text, bool* out_recovered_from_error) {
    if (out_recovered_from_error) {
        *out_recovered_from_error = false;
    }

    HudConfig cfg = MakeDefault();
    json j;
    try {
        j = json::parse(json_text);
        if (!j.is_object()) {
            if (out_recovered_from_error) {
                *out_recovered_from_error = true;
            }
            return cfg;
        }
    } catch (...) {
        if (out_recovered_from_error) {
            *out_recovered_from_error = true;
        }
        return cfg;
    }

    if (j.contains("sysmon_enabled") && j["sysmon_enabled"].is_boolean()) {
        cfg.sysmon_enabled = j["sysmon_enabled"].get<bool>();
    }
    if (j.contains("dock_mode") && j["dock_mode"].is_string()) {
        cfg.dock_mode = DockModeFromString(j["dock_mode"].get<std::string>());
    }
    if (j.contains("hide_native_taskbar") && j["hide_native_taskbar"].is_boolean()) {
        cfg.hide_native_taskbar = j["hide_native_taskbar"].get<bool>();
    }
    if (j.contains("music_folder") && j["music_folder"].is_string()) {
        cfg.music_folder = j["music_folder"].get<std::string>();
    }
    if (j.contains("music_volume") && j["music_volume"].is_number()) {
        cfg.music_volume = std::clamp(j["music_volume"].get<float>(), 0.0f, 1.0f);
    }
    if (j.contains("music_muted") && j["music_muted"].is_boolean()) {
        cfg.music_muted = j["music_muted"].get<bool>();
    }
    if (j.contains("music_playback_mode") && j["music_playback_mode"].is_string()) {
        std::string mode = j["music_playback_mode"].get<std::string>();
        if (IsValidPlaybackModeString(mode)) {
            cfg.music_playback_mode = std::move(mode);
        }
    }
    if (j.contains("music_last_track") && j["music_last_track"].is_string()) {
        cfg.music_last_track = j["music_last_track"].get<std::string>();
    }
    if (j.contains("has_initialized_defaults") && j["has_initialized_defaults"].is_boolean()) {
        cfg.has_initialized_defaults = j["has_initialized_defaults"].get<bool>();
    }

    ParseAppList(j, "right_dock_apps", cfg.right_dock_apps);
    ParseAppList(j, "bottom_dock_pinned", cfg.bottom_dock_pinned);
    return cfg;
}

std::string HudConfig::ToJsonString() const {
    json j;
    j["sysmon_enabled"] = sysmon_enabled;
    j["dock_mode"] = DockModeToString(dock_mode);
    j["hide_native_taskbar"] = hide_native_taskbar;
    j["music_folder"] = music_folder;
    j["music_volume"] = std::clamp(music_volume, 0.0f, 1.0f);
    j["music_muted"] = music_muted;
    j["music_playback_mode"] = IsValidPlaybackModeString(music_playback_mode)
                                   ? music_playback_mode
                                   : "loop_all";
    j["music_last_track"] = music_last_track;
    j["has_initialized_defaults"] = has_initialized_defaults;
    j["right_dock_apps"] = SerializeAppList(right_dock_apps);
    j["bottom_dock_pinned"] = SerializeAppList(bottom_dock_pinned);
    return j.dump(2) + "\n";
}

static std::filesystem::path PathFromUtf8(const std::string& file_path) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(file_path.data()),
                                               file_path.size()));
}

bool LoadConfigFromFile(const std::string& file_path, HudConfig& out_config, bool* out_created_or_recovered) {
    if (out_created_or_recovered) {
        *out_created_or_recovered = false;
    }
    std::ifstream ifs(PathFromUtf8(file_path), std::ios::in | std::ios::binary);
    if (!ifs.is_open()) {
        out_config = HudConfig::MakeDefault();
        if (out_created_or_recovered) {
            *out_created_or_recovered = true;
        }
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    bool recovered = false;
    out_config = HudConfig::FromJsonString(oss.str(), &recovered);
    if (out_created_or_recovered) {
        *out_created_or_recovered = recovered;
    }
    return !recovered;
}

bool SaveConfigToFile(const std::string& file_path, const HudConfig& config) {
    try {
        std::filesystem::path target = PathFromUtf8(file_path);
        if (target.has_parent_path()) {
            std::filesystem::create_directories(target.parent_path());
        }
        std::ofstream ofs(target, std::ios::out | std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            return false;
        }
        const std::string payload = config.ToJsonString();
        ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        ofs.flush();
        return ofs.good();
    } catch (...) {
        return false;
    }
}

#ifdef _WIN32

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), len);
    return wide;
}

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) {
        return {};
    }
    int len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) {
        return {};
    }
    std::string utf8(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), len, nullptr, nullptr);
    return utf8;
}

namespace {
bool IsDirectoryWritableW(const std::wstring& dir) {
    std::wstring probe = dir + L"\\.kaishon_write_test.tmp";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    CloseHandle(h);
    return true;
}

std::wstring ExpandEnvPath(const wchar_t* raw) {
    DWORD needed = ExpandEnvironmentStringsW(raw, nullptr, 0);
    if (needed == 0) {
        return {};
    }
    std::wstring out(needed, L'\0');
    DWORD written = ExpandEnvironmentStringsW(raw, out.data(), needed);
    if (written == 0) {
        return {};
    }
    if (!out.empty() && out.back() == L'\0') {
        out.pop_back();
    }
    return out;
}

bool FileExistsW(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

void TryAddDefaultApp(std::vector<DockAppEntry>& target, const char* display_name,
                      const std::vector<const wchar_t*>& candidate_paths) {
    for (const wchar_t* raw : candidate_paths) {
        std::wstring expanded = ExpandEnvPath(raw);
        if (!expanded.empty() && FileExistsW(expanded)) {
            target.push_back({display_name, WideToUtf8(expanded)});
            return;
        }
    }
}
} // namespace

std::wstring ResolveConfigFilePathW() {
    wchar_t exe_buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::filesystem::path exe_dir = std::filesystem::path(exe_buf).parent_path();
        if (IsDirectoryWritableW(exe_dir.wstring())) {
            return (exe_dir / L"config.json").wstring();
        }
    }

    PWSTR appdata = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appdata)) && appdata) {
        std::filesystem::path cfg_dir = std::filesystem::path(appdata) / L"KaishonHUD";
        CoTaskMemFree(appdata);
        std::error_code ec;
        std::filesystem::create_directories(cfg_dir, ec);
        return (cfg_dir / L"config.json").wstring();
    }

    return L"config.json";
}

bool LoadConfig(HudConfig& out_config, std::wstring& out_path) {
    out_path = ResolveConfigFilePathW();
    std::ifstream ifs(std::filesystem::path(out_path), std::ios::in | std::ios::binary);
    bool need_regenerate = false;
    if (!ifs.is_open()) {
        out_config = HudConfig::MakeDefault();
        need_regenerate = true;
    } else {
        std::ostringstream oss;
        oss << ifs.rdbuf();
        bool recovered = false;
        out_config = HudConfig::FromJsonString(oss.str(), &recovered);
        need_regenerate = recovered;
    }

    if (!out_config.has_initialized_defaults) {
        PopulateDefaultDockAppsIfNeeded(out_config);
        out_config.has_initialized_defaults = true;
        need_regenerate = true;
    }

    if (need_regenerate) {
        SaveConfig(out_config, out_path);
    }
    return true;
}

bool SaveConfig(const HudConfig& config, const std::wstring& path) {
    try {
        std::filesystem::path target(path);
        if (target.has_parent_path()) {
            std::filesystem::create_directories(target.parent_path());
        }
        std::ofstream ofs(target, std::ios::out | std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            return false;
        }
        const std::string payload = config.ToJsonString();
        ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        ofs.flush();
        return ofs.good();
    } catch (...) {
        return false;
    }
}

void PopulateDefaultDockAppsIfNeeded(HudConfig& config) {
    if (config.right_dock_apps.empty()) {
        TryAddDefaultApp(config.right_dock_apps, "Explorer", {L"%WINDIR%\\explorer.exe"});
        TryAddDefaultApp(config.right_dock_apps, "Brave", {
            L"%ProgramFiles%\\BraveSoftware\\Brave-Browser\\Application\\brave.exe",
            L"%LocalAppData%\\BraveSoftware\\Brave-Browser\\Application\\brave.exe"
        });
        TryAddDefaultApp(config.right_dock_apps, "Chrome", {
            L"%ProgramFiles%\\Google\\Chrome\\Application\\chrome.exe",
            L"%LocalAppData%\\Google\\Chrome\\Application\\chrome.exe"
        });
        TryAddDefaultApp(config.right_dock_apps, "Edge", {
            L"%ProgramFiles(x86)%\\Microsoft\\Edge\\Application\\msedge.exe",
            L"%ProgramFiles%\\Microsoft\\Edge\\Application\\msedge.exe"
        });
        TryAddDefaultApp(config.right_dock_apps, "VS Code", {
            L"%LocalAppData%\\Programs\\Microsoft VS Code\\Code.exe",
            L"%ProgramFiles%\\Microsoft VS Code\\Code.exe"
        });
        TryAddDefaultApp(config.right_dock_apps, "Notepad", {L"%WINDIR%\\System32\\notepad.exe"});
        TryAddDefaultApp(config.right_dock_apps, "Calculator", {L"%WINDIR%\\System32\\calc.exe"});
    }

    if (config.bottom_dock_pinned.empty()) {
        TryAddDefaultApp(config.bottom_dock_pinned, "Explorer", {L"%WINDIR%\\explorer.exe"});
        TryAddDefaultApp(config.bottom_dock_pinned, "Brave", {
            L"%ProgramFiles%\\BraveSoftware\\Brave-Browser\\Application\\brave.exe",
            L"%LocalAppData%\\BraveSoftware\\Brave-Browser\\Application\\brave.exe"
        });
        TryAddDefaultApp(config.bottom_dock_pinned, "Edge", {
            L"%ProgramFiles(x86)%\\Microsoft\\Edge\\Application\\msedge.exe",
            L"%ProgramFiles%\\Microsoft\\Edge\\Application\\msedge.exe"
        });
        TryAddDefaultApp(config.bottom_dock_pinned, "VS Code", {
            L"%LocalAppData%\\Programs\\Microsoft VS Code\\Code.exe",
            L"%ProgramFiles%\\Microsoft VS Code\\Code.exe"
        });
        TryAddDefaultApp(config.bottom_dock_pinned, "Terminal", {
            L"%LocalAppData%\\Microsoft\\WindowsApps\\wt.exe",
            L"%WINDIR%\\System32\\cmd.exe"
        });
    }
}

#endif // _WIN32

} // namespace kaishon
