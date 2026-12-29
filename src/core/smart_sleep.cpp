#include "smart_sleep.h"

#include <shellapi.h>
#include <dwmapi.h>

#include <algorithm>
#include <cwchar>

namespace kaishon {

namespace {
bool IsOwnWindow(HWND hwnd, const std::array<HWND, 5>& own_windows) {
    for (HWND own : own_windows) {
        if (own && own == hwnd) {
            return true;
        }
    }
    return false;
}

bool IsDesktopShellWindow(HWND hwnd) {
    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, 64) == 0) {
        return false;
    }
    return _wcsicmp(cls, L"Progman") == 0 ||
           _wcsicmp(cls, L"WorkerW") == 0 ||
           _wcsicmp(cls, L"Shell_TrayWnd") == 0 ||
           _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0;
}

bool CoversMonitorFraction(HWND hwnd, double threshold_ratio, bool use_work_area) {
    if (!hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return false;
    }

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }

    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        return false;
    }

    // Only apply smart sleep based on the primary monitor where our HUD lives.
    if ((mi.dwFlags & MONITORINFOF_PRIMARY) == 0) {
        return false;
    }

    const RECT& target_rc = use_work_area ? mi.rcWork : mi.rcMonitor;
    RECT win_rc = {};
    if (!GetWindowRect(hwnd, &win_rc)) {
        return false;
    }

    RECT inter = {};
    if (!IntersectRect(&inter, &target_rc, &win_rc)) {
        return false;
    }

    const double target_area = static_cast<double>(std::max<LONG>(0, target_rc.right - target_rc.left)) *
                               static_cast<double>(std::max<LONG>(0, target_rc.bottom - target_rc.top));
    if (target_area <= 0.0) {
        return false;
    }

    const double inter_area = static_cast<double>(std::max<LONG>(0, inter.right - inter.left)) *
                              static_cast<double>(std::max<LONG>(0, inter.bottom - inter.top));
    return (inter_area / target_area) >= threshold_ratio;
}
} // namespace

bool IsFullscreenAppActive(const std::array<HWND, 5>& own_windows) {
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&state))) {
        if (state == QUNS_BUSY ||
            state == QUNS_RUNNING_D3D_FULL_SCREEN ||
            state == QUNS_PRESENTATION_MODE) {
            return true;
        }
    }

    HWND fg = GetForegroundWindow();
    if (!fg || IsOwnWindow(fg, own_windows) || IsDesktopShellWindow(fg)) {
        return false;
    }

    return CoversMonitorFraction(fg, 0.99, false);
}

bool IsDesktopOccludedOrFullscreen(const std::array<HWND, 5>& own_windows) {
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&state))) {
        if (state == QUNS_BUSY ||
            state == QUNS_RUNNING_D3D_FULL_SCREEN ||
            state == QUNS_PRESENTATION_MODE) {
            return true;
        }
    }

    HWND fg = GetForegroundWindow();
    if (!fg || IsOwnWindow(fg, own_windows) || IsDesktopShellWindow(fg)) {
        return false;
    }

    return CoversMonitorFraction(fg, 0.95, true);
}

} // namespace kaishon
