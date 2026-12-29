#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include "config.h"

#include <functional>
#include <string>

namespace kaishon {

constexpr UINT WM_APP_TRAY_ICON = WM_APP + 101;

struct TrayCallbacks {
    std::function<bool()> is_sysmon_enabled;
    std::function<bool()> is_hiding_taskbar;
    std::function<DockZOrderMode()> get_dock_mode;
    std::function<void()> on_toggle_sysmon;
    std::function<void()> on_toggle_taskbar;
    std::function<void(DockZOrderMode)> on_set_dock_mode;
    std::function<void()> on_select_music_folder;
    std::function<void()> on_open_config_folder;
    std::function<void()> on_show_about;
    std::function<void()> on_exit;
};

class TrayManager {
public:
    ~TrayManager();

    bool Initialize(HWND owner_hwnd, TrayCallbacks callbacks);
    void Shutdown();
    void ReAddIcon();

    bool HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam);

    static bool IsRunOnStartupEnabled();
    static bool SetRunOnStartup(bool enable);
    static std::wstring GetSelfMemorySummary();

private:
    void ShowContextMenu();
    HICON CreateAppTrayIcon();

    HWND owner_hwnd_ = nullptr;
    HICON tray_icon_ = nullptr;
    NOTIFYICONDATAW nid_ = {};
    bool added_ = false;
    UINT taskbar_created_msg_ = 0;
    TrayCallbacks callbacks_;
};

} // namespace kaishon
