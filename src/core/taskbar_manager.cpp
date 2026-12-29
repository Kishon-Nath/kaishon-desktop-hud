#include "taskbar_manager.h"

#include <cstdlib>

#ifdef _WIN32
#include <cwchar>
#include <vector>
#endif

namespace kaishon {

void TaskbarStateMachine::Initialize(const RectInt& original_work_area,
                                     const RectInt& full_monitor_area,
                                     TaskbarMode initial_mode) {
    original_work_area_ = original_work_area;
    full_monitor_area_ = full_monitor_area;
    mode_ = initial_mode;
}

void TaskbarStateMachine::SetMode(TaskbarMode mode) {
    mode_ = mode;
}

TaskbarMode TaskbarStateMachine::ToggleMode() {
    mode_ = (mode_ == TaskbarMode::CustomDock) ? TaskbarMode::NativeTaskbar
                                               : TaskbarMode::CustomDock;
    return mode_;
}

#ifdef _WIN32

namespace {
TaskbarManager* g_active_taskbar_manager = nullptr;
RECT g_saved_original_work_area = {};
bool g_has_saved_work_area = false;
LPTOP_LEVEL_EXCEPTION_FILTER g_prev_exception_filter = nullptr;

RectInt ToRectInt(const RECT& r) {
    return {r.left, r.top, r.right, r.bottom};
}

void ApplyWorkArea(RECT rc) {
    SystemParametersInfoW(SPI_SETWORKAREA, 0, &rc, SPIF_SENDCHANGE);
}

BOOL CALLBACK CollectSecondaryTaskbars(HWND hwnd, LPARAM lparam) {
    auto* list = reinterpret_cast<std::vector<HWND>*>(lparam);
    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, 64) > 0 && _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        list->push_back(hwnd);
    }
    return TRUE;
}

bool ProcessBaseNameEquals(DWORD pid, const wchar_t* target_name) {
    if (pid == 0) return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return false;
    wchar_t path[MAX_PATH] = {};
    DWORD len = MAX_PATH;
    bool match = false;
    if (QueryFullProcessImageNameW(proc, 0, path, &len) && len > 0) {
        const wchar_t* base = wcsrchr(path, L'\\');
        base = base ? (base + 1) : path;
        match = (_wcsicmp(base, target_name) == 0);
    }
    CloseHandle(proc);
    return match;
}
} // namespace

TaskbarManager::~TaskbarManager() {
    RestoreNow();
    if (g_active_taskbar_manager == this) {
        g_active_taskbar_manager = nullptr;
    }
}

void TaskbarManager::SetAllTaskbarsVisible(bool visible) {
    const int cmd = visible ? SW_SHOW : SW_HIDE;
    HWND primary = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (primary) {
        ShowWindow(primary, cmd);
    }

    std::vector<HWND> secondary;
    EnumWindows(CollectSecondaryTaskbars, reinterpret_cast<LPARAM>(&secondary));
    for (HWND h : secondary) {
        if (h && IsWindow(h)) {
            ShowWindow(h, cmd);
        }
    }
}

bool TaskbarManager::IsStartMenuOrSearchForeground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;

    wchar_t cls[128] = {};
    if (GetClassNameW(fg, cls, 128) > 0) {
        if (_wcsicmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
            _wcsicmp(cls, L"XamlExplorerHostIslandWindow") == 0 ||
            _wcsicmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0) {
            return true;
        }
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (ProcessBaseNameEquals(pid, L"SearchHost.exe") ||
        ProcessBaseNameEquals(pid, L"StartMenuExperienceHost.exe") ||
        ProcessBaseNameEquals(pid, L"ShellExperienceHost.exe")) {
        return true;
    }
    return false;
}

void TaskbarManager::GlobalSafetyRestore() {
    if (g_active_taskbar_manager) {
        g_active_taskbar_manager->RestoreNow();
    } else {
        SetAllTaskbarsVisible(true);
        if (g_has_saved_work_area) {
            ApplyWorkArea(g_saved_original_work_area);
        }
    }
}

LONG WINAPI TaskbarManager::UnhandledCrashFilter(EXCEPTION_POINTERS* info) {
    GlobalSafetyRestore();
    if (g_prev_exception_filter) {
        return g_prev_exception_filter(info);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

bool TaskbarManager::Initialize(bool hide_native_taskbar) {
    if (initialized_) {
        SetHideTaskbarMode(hide_native_taskbar);
        return true;
    }

    HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    full_monitor_rect_ = mi.rcMonitor;

    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &original_work_area_, 0)) {
        original_work_area_ = mi.rcWork;
    }

    // If a prior crash left work area equal to full monitor height, keep a sane fallback for --restore-taskbar.
    g_saved_original_work_area = original_work_area_;
    g_has_saved_work_area = true;

    state_.Initialize(ToRectInt(original_work_area_),
                      ToRectInt(full_monitor_rect_),
                      hide_native_taskbar ? TaskbarMode::CustomDock : TaskbarMode::NativeTaskbar);

    g_active_taskbar_manager = this;
    std::atexit(GlobalSafetyRestore);
    g_prev_exception_filter = SetUnhandledExceptionFilter(UnhandledCrashFilter);

    initialized_ = true;
    if (hide_native_taskbar) {
        SetAllTaskbarsVisible(false);
        ApplyWorkArea(full_monitor_rect_);
        needs_restore_ = true;
    } else {
        needs_restore_ = false;
    }
    return true;
}

void TaskbarManager::SetHideTaskbarMode(bool hide_native_taskbar) {
    const TaskbarMode new_mode = hide_native_taskbar ? TaskbarMode::CustomDock : TaskbarMode::NativeTaskbar;
    state_.SetMode(new_mode);
    if (!initialized_) return;

    if (hide_native_taskbar) {
        SetAllTaskbarsVisible(false);
        ApplyWorkArea(full_monitor_rect_);
        needs_restore_ = true;
    } else {
        SetAllTaskbarsVisible(true);
        ApplyWorkArea(original_work_area_);
        needs_restore_ = false;
    }
}

bool TaskbarManager::ToggleMode() {
    const TaskbarMode next = state_.ToggleMode();
    SetHideTaskbarMode(next == TaskbarMode::CustomDock);
    return next == TaskbarMode::CustomDock;
}

void TaskbarManager::EnforceWatchdog() {
    if (!initialized_ || !state_.ShouldHideNativeTaskbar()) {
        return;
    }

    HWND primary = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (primary && IsWindowVisible(primary) && !IsStartMenuOrSearchForeground()) {
        SetAllTaskbarsVisible(false);
        ApplyWorkArea(full_monitor_rect_);
    } else {
        // Also keep secondary taskbars hidden if Explorer restarted.
        std::vector<HWND> secondary;
        EnumWindows(CollectSecondaryTaskbars, reinterpret_cast<LPARAM>(&secondary));
        for (HWND h : secondary) {
            if (h && IsWindowVisible(h) && !IsStartMenuOrSearchForeground()) {
                ShowWindow(h, SW_HIDE);
            }
        }
    }
}

void TaskbarManager::RestoreNow() {
    if (!initialized_) {
        SetAllTaskbarsVisible(true);
        return;
    }

    SetAllTaskbarsVisible(true);
    if (needs_restore_) {
        ApplyWorkArea(original_work_area_);
        needs_restore_ = false;
    }
}

void TaskbarManager::EmergencyRestoreAllTaskbars() {
    SetAllTaskbarsVisible(true);

    HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        return;
    }

    RECT rc = mi.rcMonitor;
    HWND primary = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (primary) {
        RECT tb = {};
        if (GetWindowRect(primary, &tb)) {
            const int tb_h = tb.bottom - tb.top;
            if (tb_h > 0 && tb_h < (mi.rcMonitor.bottom - mi.rcMonitor.top) / 4) {
                rc.bottom = mi.rcMonitor.bottom - tb_h;
            }
        }
    }
    ApplyWorkArea(rc);
}

#endif // _WIN32

} // namespace kaishon
