#include "core/config.h"
#include "core/graphics.h"
#include "core/icon_cache.h"
#include "core/smart_sleep.h"
#include "core/tray_manager.h"
#include "widgets/bottom_dock_window.h"
#include "widgets/music_window.h"
#include "widgets/right_dock_window.h"
#include "widgets/sysmon_window.h"
#include "widgets/toggle_window.h"

#include <shellapi.h>

#include <array>
#include <filesystem>
#include <string>

namespace kaishon {

namespace {
constexpr const wchar_t* kControllerClass = L"KaishonHUD_Controller";
constexpr const wchar_t* kSingleInstanceMutex = L"Local\\KaishonDesktopHUD_SingleInstance";
constexpr UINT_PTR kTimerSmartSleep = 100;
constexpr UINT_PTR kTimerEdgeReveal = 101;
constexpr UINT kSmartSleepIntervalMs = 1000;
constexpr UINT kEdgeRevealIntervalMs = 100;

struct AppContext {
    HINSTANCE hinst = nullptr;
    HWND controller_hwnd = nullptr;

    HudConfig config;
    std::wstring config_path;

    GraphicsDevice gfx;
    IconCache icon_cache;
    TrayManager tray;

    SysMonWindow sysmon;
    ToggleWindow toggle;
    MusicWindow music;
    RightDockWindow right_dock;
    BottomDockWindow bottom_dock;

    bool sleeping = false;
    bool fullscreen_active = false;
    bool edge_timer_running = false;

    std::array<HWND, 5> OwnWindows() const {
        return {sysmon.Hwnd(), toggle.Hwnd(), music.Hwnd(), right_dock.Hwnd(), bottom_dock.Hwnd()};
    }

    void SaveCfg() {
        SaveConfig(config, config_path);
    }

    void UpdateEdgeTimer() {
        if (!controller_hwnd) return;
        const bool should_run = (config.dock_mode == DockZOrderMode::EdgeAutoReveal) && !sleeping_;
        if (should_run && !edge_timer_running) {
            SetTimer(controller_hwnd, kTimerEdgeReveal, kEdgeRevealIntervalMs, nullptr);
            edge_timer_running = true;
        } else if (!should_run && edge_timer_running) {
            KillTimer(controller_hwnd, kTimerEdgeReveal);
            edge_timer_running = false;
        }
    }

    void ToggleSysMon() {
        config.sysmon_enabled = !config.sysmon_enabled;
        sysmon.SetEnabled(config.sysmon_enabled);
        toggle.SetState(config.sysmon_enabled);
        SaveCfg();
    }

    void SetDockMode(DockZOrderMode mode) {
        config.dock_mode = mode;
        right_dock.SetDockMode(mode);
        bottom_dock.SetDockMode(mode);
        UpdateEdgeTimer();
        SaveCfg();
    }

    void OnSmartSleepTick() {
        // Keep music auto-advancing cleanly even while visuals sleep during fullscreen apps.
        music.CheckBackgroundTrackEnd();

        const auto own = OwnWindows();
        fullscreen_active = IsFullscreenAppActive(own);
        const bool now_sleeping = IsDesktopOccludedOrFullscreen(own);

        if (now_sleeping != sleeping) {
            sleeping = now_sleeping;
            sysmon.SetSleeping(sleeping);
            music.SetSleeping(sleeping);
            right_dock.SetSleeping(sleeping);
            bottom_dock.SetSleeping(sleeping);
            UpdateEdgeTimer();
        }
    }

    void OnEdgeRevealTick() {
        if (sleeping || config.dock_mode != DockZOrderMode::EdgeAutoReveal) {
            return;
        }
        POINT pt = {};
        if (!GetCursorPos(&pt)) return;
        const bool allow_reveal = !fullscreen_active;
        right_dock.CheckEdgeReveal(pt, allow_reveal);
        bottom_dock.CheckEdgeReveal(pt, allow_reveal);
    }

    void Shutdown() {
        if (controller_hwnd) {
            KillTimer(controller_hwnd, kTimerSmartSleep);
            if (edge_timer_running) {
                KillTimer(controller_hwnd, kTimerEdgeReveal);
                edge_timer_running = false;
            }
        }

        tray.Shutdown();
        bottom_dock.Destroy();
        right_dock.Destroy();
        music.Destroy();
        toggle.Destroy();
        sysmon.Destroy();

        icon_cache.Clear();
        gfx.Shutdown();

        if (controller_hwnd) {
            DestroyWindow(controller_hwnd);
            controller_hwnd = nullptr;
        }
    }
};

LRESULT CALLBACK ControllerWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    AppContext* app = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        app = static_cast<AppContext*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        app->controller_hwnd = hwnd;
    } else {
        app = reinterpret_cast<AppContext*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (app) {
        if (app->tray.HandleMessage(msg, wparam, lparam)) {
            return 0;
        }
        switch (msg) {
            case WM_TIMER:
                if (wparam == kTimerSmartSleep) {
                    app->OnSmartSleepTick();
                    return 0;
                }
                if (wparam == kTimerEdgeReveal) {
                    app->OnEdgeRevealTick();
                    return 0;
                }
                break;
            case WM_SETTINGCHANGE:
            case WM_DISPLAYCHANGE:
                app->sysmon.Reposition();
                app->toggle.Reposition();
                app->music.Reposition();
                app->right_dock.Reposition();
                app->bottom_dock.Reposition();
                return 0;
            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
            default:
                break;
        }
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

} // namespace

} // namespace kaishon

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE /*prev*/, LPWSTR /*cmdline*/, int /*show*/) {
    // 1. Per-monitor V2 DPI awareness on the very first line.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // 2. Single-instance guard.
    HANDLE mutex = CreateMutexW(nullptr, TRUE, kaishon::kSingleInstanceMutex);
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    // 3. Initialize COM (STA for shell icons, IFileOpenDialog, IShellLinkW, WIC).
    HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(com_hr)) {
        CloseHandle(mutex);
        return 1;
    }

    kaishon::AppContext app;
    app.hinst = hinst;
    kaishon::LoadConfig(app.config, app.config_path);

    if (!app.gfx.Initialize()) {
        MessageBoxW(nullptr,
                    L"Failed to initialize Direct3D 11 / Direct2D / DirectComposition.",
                    L"Kaishon Desktop HUD",
                    MB_ICONERROR | MB_OK);
        CoUninitialize();
        CloseHandle(mutex);
        return 1;
    }

    app.icon_cache.Initialize(app.gfx);

    // Hidden top-level controller window (NOT HWND_MESSAGE, so TaskbarCreated broadcasts arrive).
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = kaishon::ControllerWndProc;
    wc.hInstance = hinst;
    wc.lpszClassName = kaishon::kControllerClass;
    RegisterClassExW(&wc);

    app.controller_hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kaishon::kControllerClass,
        L"KaishonHUD_Controller",
        WS_POPUP,
        0, 0, 0, 0,
        nullptr, nullptr, hinst, &app);

    if (!app.controller_hwnd) {
        app.Shutdown();
        CoUninitialize();
        CloseHandle(mutex);
        return 1;
    }

    auto save_cb = [&app]() { app.SaveCfg(); };

    // Create the 5 independent micro-windows.
    app.sysmon.Create(hinst, app.gfx);
    app.sysmon.SetEnabled(app.config.sysmon_enabled);

    app.toggle.Create(hinst, app.gfx, [&app]() { app.ToggleSysMon(); });
    app.toggle.SetState(app.config.sysmon_enabled);

    app.music.Create(hinst, app.gfx, app.config, save_cb);
    app.right_dock.Create(hinst, app.gfx, app.icon_cache, app.config, save_cb);
    app.bottom_dock.Create(hinst, app.gfx, app.icon_cache, app.config, save_cb);
    app.bottom_dock.SetOwnWindows(app.OwnWindows());

    // System tray controller.
    kaishon::TrayCallbacks tray_cb;
    tray_cb.is_sysmon_enabled = [&app]() { return app.config.sysmon_enabled; };
    tray_cb.get_dock_mode = [&app]() { return app.config.dock_mode; };
    tray_cb.on_toggle_sysmon = [&app]() { app.ToggleSysMon(); };
    tray_cb.on_set_dock_mode = [&app](kaishon::DockZOrderMode m) { app.SetDockMode(m); };
    tray_cb.on_select_music_folder = [&app]() { app.music.OpenFolderPicker(); };
    tray_cb.on_open_config_folder = [&app]() {
        try {
            std::wstring dir = std::filesystem::path(app.config_path).parent_path().wstring();
            ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } catch (...) {
        }
    };
    tray_cb.on_show_about = [&app]() {
        const std::wstring mem = kaishon::TrayManager::GetSelfMemorySummary();
        std::wstring msg =
            L"Kaishon Desktop HUD v1.0.0\n"
            L"100% Native C++20 Win32 / Direct2D / DirectComposition\n\n"
            L"Current Working Set RAM: " + mem + L"\n"
            L"Config File: " + app.config_path;
        MessageBoxW(nullptr, msg.c_str(), L"About Kaishon Desktop HUD", MB_ICONINFORMATION | MB_OK);
    };
    tray_cb.on_exit = []() { PostQuitMessage(0); };

    app.tray.Initialize(app.controller_hwnd, std::move(tray_cb));

    // Start 1000ms smart-sleep monitor and optional edge auto-reveal check.
    SetTimer(app.controller_hwnd, kaishon::kTimerSmartSleep, kaishon::kSmartSleepIntervalMs, nullptr);
    app.UpdateEdgeTimer();

    // Main message loop.
    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    app.Shutdown();
    CoUninitialize();
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return 0;
}
