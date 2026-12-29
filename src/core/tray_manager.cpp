#include "tray_manager.h"

#include <psapi.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace kaishon {

namespace {
constexpr UINT kTrayIconId = 1001;
constexpr const wchar_t* kStartupRegKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kStartupValueName = L"KaishonHUD";

enum TrayMenuId : UINT {
    ID_TRAY_TOGGLE_SYSMON = 4001,
    ID_TRAY_TOGGLE_TASKBAR,
    ID_TRAY_DOCK_AUTO_REVEAL,
    ID_TRAY_DOCK_DESKTOP_ONLY,
    ID_TRAY_SELECT_MUSIC_FOLDER,
    ID_TRAY_RUN_ON_STARTUP,
    ID_TRAY_OPEN_CONFIG_FOLDER,
    ID_TRAY_ABOUT,
    ID_TRAY_EXIT
};
} // namespace

TrayManager::~TrayManager() {
    Shutdown();
}

HICON TrayManager::CreateAppTrayIcon() {
    constexpr int kSize = 32;
    BITMAPV5HEADER bi = {};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = kSize;
    bi.bV5Height = -kSize; // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC hdc = GetDC(nullptr);
    HBITMAP color_bmp = CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi),
                                         DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, hdc);
    if (!color_bmp || !bits) {
        if (color_bmp) DeleteObject(color_bmp);
        return LoadIconW(nullptr, IDI_APPLICATION);
    }

    auto* px = static_cast<uint32_t*>(bits);
    const float half = (kSize - 1) * 0.5f;
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const float dx = std::fabs(x - half) - 10.0f;
            const float dy = std::fabs(y - half) - 10.0f;
            const float ox = std::max(dx, 0.0f);
            const float oy = std::max(dy, 0.0f);
            const float rr_dist = std::sqrt(ox * ox + oy * oy) + std::min(std::max(dx, dy), 0.0f) - 5.0f;

            uint8_t a = 0, r = 0, g = 0, b = 0;
            if (rr_dist <= 0.5f) {
                a = 255;
                r = 12;
                g = 16;
                b = 26;

                if (rr_dist > -1.3f) {
                    r = 64;
                    g = 90;
                    b = 128;
                }

                const float cdist = std::sqrt((x - half) * (x - half) + (y - half) * (y - half));
                if (cdist >= 6.0f && cdist <= 9.0f) {
                    r = 56;
                    g = 189;
                    b = 248;
                } else if (cdist <= 3.0f) {
                    r = 16;
                    g = 185;
                    b = 129;
                }
            }
            px[y * kSize + x] = (static_cast<uint32_t>(a) << 24) |
                                (static_cast<uint32_t>(r) << 16) |
                                (static_cast<uint32_t>(g) << 8) |
                                static_cast<uint32_t>(b);
        }
    }

    HBITMAP mask_bmp = CreateBitmap(kSize, kSize, 1, 1, nullptr);
    ICONINFO ii = {};
    ii.fIcon = TRUE;
    ii.hbmMask = mask_bmp;
    ii.hbmColor = color_bmp;
    HICON icon = CreateIconIndirect(&ii);

    DeleteObject(mask_bmp);
    DeleteObject(color_bmp);
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

bool TrayManager::Initialize(HWND owner_hwnd, TrayCallbacks callbacks) {
    owner_hwnd_ = owner_hwnd;
    callbacks_ = std::move(callbacks);
    taskbar_created_msg_ = RegisterWindowMessageW(L"TaskbarCreated");

    tray_icon_ = CreateAppTrayIcon();

    nid_ = {};
    nid_.cbSize = sizeof(NOTIFYICONDATAW);
    nid_.hWnd = owner_hwnd_;
    nid_.uID = kTrayIconId;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = WM_APP_TRAY_ICON;
    nid_.hIcon = tray_icon_;
    wcscpy_s(nid_.szTip, L"Kaishon Desktop HUD v2.0");

    added_ = Shell_NotifyIconW(NIM_ADD, &nid_) == TRUE;
    if (added_) {
        nid_.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid_);
    }
    return added_;
}

void TrayManager::ReAddIcon() {
    if (!owner_hwnd_) {
        return;
    }
    added_ = Shell_NotifyIconW(NIM_ADD, &nid_) == TRUE;
    if (added_) {
        nid_.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid_);
    }
}

void TrayManager::Shutdown() {
    if (added_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        added_ = false;
    }
    if (tray_icon_) {
        DestroyIcon(tray_icon_);
        tray_icon_ = nullptr;
    }
    owner_hwnd_ = nullptr;
}

bool TrayManager::HandleMessage(UINT msg, WPARAM /*wparam*/, LPARAM lparam) {
    if (taskbar_created_msg_ != 0 && msg == taskbar_created_msg_) {
        ReAddIcon();
        return false; // allow ControllerWndProc to also trigger TaskbarManager watchdog
    }

    if (msg != WM_APP_TRAY_ICON) {
        return false;
    }

    const UINT ev = LOWORD(lparam);
    if (ev == WM_CONTEXTMENU || ev == WM_RBUTTONUP) {
        ShowContextMenu();
        return true;
    }
    return false;
}

void TrayManager::ShowContextMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return;
    }

    const bool sysmon_on = callbacks_.is_sysmon_enabled ? callbacks_.is_sysmon_enabled() : false;
    const bool hiding_tb = callbacks_.is_hiding_taskbar ? callbacks_.is_hiding_taskbar() : true;
    const DockZOrderMode dock_mode = callbacks_.get_dock_mode
                                         ? callbacks_.get_dock_mode()
                                         : DockZOrderMode::EdgeAutoReveal;

    AppendMenuW(menu,
                MF_STRING | (sysmon_on ? MF_CHECKED : MF_UNCHECKED),
                ID_TRAY_TOGGLE_SYSMON,
                sysmon_on ? L"System Monitor: ON" : L"System Monitor: OFF");
    AppendMenuW(menu,
                MF_STRING | (hiding_tb ? MF_CHECKED : MF_UNCHECKED),
                ID_TRAY_TOGGLE_TASKBAR,
                hiding_tb ? L"Custom Dock Mode (Ctrl+Alt+T)" : L"Native Taskbar Mode (Ctrl+Alt+T)");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING | MF_UNCHECKED, ID_TRAY_DOCK_AUTO_REVEAL, L"Right Dock: Edge Auto-Reveal");
    AppendMenuW(menu, MF_STRING | MF_UNCHECKED, ID_TRAY_DOCK_DESKTOP_ONLY, L"Right Dock: Desktop Only");
    CheckMenuRadioItem(menu,
                       ID_TRAY_DOCK_AUTO_REVEAL,
                       ID_TRAY_DOCK_DESKTOP_ONLY,
                       dock_mode == DockZOrderMode::DesktopOnly ? ID_TRAY_DOCK_DESKTOP_ONLY
                                                                : ID_TRAY_DOCK_AUTO_REVEAL,
                       MF_BYCOMMAND);

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_SELECT_MUSIC_FOLDER, L"Select Music Folder...");
    AppendMenuW(menu,
                MF_STRING | (IsRunOnStartupEnabled() ? MF_CHECKED : MF_UNCHECKED),
                ID_TRAY_RUN_ON_STARTUP,
                L"Run on Windows Startup");
    AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN_CONFIG_FOLDER, L"Open Config Folder");
    AppendMenuW(menu, MF_STRING, ID_TRAY_ABOUT, L"About Kaishon Desktop HUD");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"Exit (Ctrl+Alt+Q)");

    POINT pt = {};
    GetCursorPos(&pt);
    SetForegroundWindow(owner_hwnd_);
    UINT cmd = TrackPopupMenu(menu,
                              TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                              pt.x, pt.y, 0, owner_hwnd_, nullptr);
    PostMessageW(owner_hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);

    switch (cmd) {
        case ID_TRAY_TOGGLE_SYSMON:
            if (callbacks_.on_toggle_sysmon) callbacks_.on_toggle_sysmon();
            break;
        case ID_TRAY_TOGGLE_TASKBAR:
            if (callbacks_.on_toggle_taskbar) callbacks_.on_toggle_taskbar();
            break;
        case ID_TRAY_DOCK_AUTO_REVEAL:
            if (callbacks_.on_set_dock_mode) callbacks_.on_set_dock_mode(DockZOrderMode::EdgeAutoReveal);
            break;
        case ID_TRAY_DOCK_DESKTOP_ONLY:
            if (callbacks_.on_set_dock_mode) callbacks_.on_set_dock_mode(DockZOrderMode::DesktopOnly);
            break;
        case ID_TRAY_SELECT_MUSIC_FOLDER:
            if (callbacks_.on_select_music_folder) callbacks_.on_select_music_folder();
            break;
        case ID_TRAY_RUN_ON_STARTUP:
            SetRunOnStartup(!IsRunOnStartupEnabled());
            break;
        case ID_TRAY_OPEN_CONFIG_FOLDER:
            if (callbacks_.on_open_config_folder) callbacks_.on_open_config_folder();
            break;
        case ID_TRAY_ABOUT:
            if (callbacks_.on_show_about) callbacks_.on_show_about();
            break;
        case ID_TRAY_EXIT:
            if (callbacks_.on_exit) callbacks_.on_exit();
            break;
        default:
            break;
    }
}

bool TrayManager::IsRunOnStartupEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kStartupRegKey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    LONG res = RegQueryValueExW(key, kStartupValueName, nullptr, &type, nullptr, &size);
    RegCloseKey(key);
    return res == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && size > 0;
}

bool TrayManager::SetRunOnStartup(bool enable) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kStartupRegKey, 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }

    LONG res = ERROR_SUCCESS;
    if (enable) {
        wchar_t exe_path[MAX_PATH] = {};
        DWORD len = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            RegCloseKey(key);
            return false;
        }
        std::wstring quoted = L"\"" + std::wstring(exe_path) + L"\"";
        res = RegSetValueExW(key,
                             kStartupValueName,
                             0,
                             REG_SZ,
                             reinterpret_cast<const BYTE*>(quoted.c_str()),
                             static_cast<DWORD>((quoted.size() + 1) * sizeof(wchar_t)));
    } else {
        res = RegDeleteValueW(key, kStartupValueName);
        if (res == ERROR_FILE_NOT_FOUND) {
            res = ERROR_SUCCESS;
        }
    }

    RegCloseKey(key);
    return res == ERROR_SUCCESS;
}

std::wstring TrayManager::GetSelfMemorySummary() {
    PROCESS_MEMORY_COUNTERS_EX pmc = {};
    pmc.cb = sizeof(pmc);
    if (!GetProcessMemoryInfo(GetCurrentProcess(),
                              reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                              sizeof(pmc))) {
        return L"Unknown";
    }
    const double mb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
    wchar_t buf[64] = {};
    swprintf_s(buf, L"%.1f MB", mb);
    return buf;
}

} // namespace kaishon
