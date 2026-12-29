#include "bottom_dock_window.h"

#include <commdlg.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <unordered_map>

namespace kaishon {

namespace {
constexpr const wchar_t* kBottomDockClass = L"KaishonHUD_BottomDock";
constexpr UINT_PTR kTimerAnim = 20;
constexpr UINT_PTR kTimerDebounce = 21;
constexpr UINT_PTR kTimerReconcile = 22;
constexpr UINT kAnimIntervalMs = 16;
constexpr UINT kDebounceMs = 50;
constexpr UINT kReconcileMs = 2000;
constexpr float kWindowHeightDip = 136.0f;
constexpr float kBottomMarginDip = 6.0f;
constexpr float kPillPadX = 12.0f;
constexpr float kPillPadY = 9.0f;
constexpr float kIconBottomInset = 14.0f;
constexpr float kSeparatorWidth = 14.0f;
constexpr float kBounceDurationMs = 300.0f;
constexpr ULONGLONG kEdgeDropDelayMs = 350;

BottomDockWindow* g_bottom_dock_instance = nullptr;

enum BottomDockMenuId : UINT {
    ID_BD_PIN_TOGGLE = 6001,
    ID_BD_NEW_INSTANCE,
    ID_BD_CLOSE_WINDOW,
    ID_BD_ADD_APP
};
} // namespace

bool BottomDockWindow::Create(HINSTANCE hinst,
                              GraphicsDevice& gfx,
                              IconCache& icon_cache,
                              HudConfig& config,
                              std::function<void()> on_save_config) {
    gfx_ = &gfx;
    icon_cache_ = &icon_cache;
    config_ = &config;
    on_save_config_ = std::move(on_save_config);
    dock_mode_ = config_->dock_mode;
    custom_taskbar_active_ = config_->hide_native_taskbar;
    self_pid_ = GetCurrentProcessId();
    QueryPerformanceFrequency(&qpc_freq_);
    g_bottom_dock_instance = this;

    HWND fg = GetForegroundWindow();
    if (fg) {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (pid != self_pid_) {
            last_external_fg_hwnd_ = fg;
        }
    }

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.lpszClassName = kBottomDockClass;
    RegisterClassExW(&wc);

    // NO WS_EX_NOACTIVATE so clicks reliably acquire user-input foreground privilege on Windows 11.
    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP,
        kBottomDockClass,
        L"Kaishon Taskbar Dock",
        WS_POPUP,
        0, 0, 320, 136,
        nullptr, nullptr, hinst, this);

    if (!hwnd_) {
        g_bottom_dock_instance = nullptr;
        return false;
    }

    DragAcceptFiles(hwnd_, TRUE);
    dpi_scale_ = GetWindowDpiScale(hwnd_);
    if (!surface_.Initialize(*gfx_, hwnd_, 320, 136, dpi_scale_)) {
        Destroy();
        return false;
    }

    gfx_->CreateTextFormat(gfx_->UiFontFamily(), 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                           DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_tooltip_, true);

    InstallHooks();
    RefreshRunningWindows();

    if (custom_taskbar_active_) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        SetTopmost(true);
    } else {
        ShowWindow(hwnd_, SW_HIDE);
    }
    Render();
    UpdateRegion(false);

    SetTimer(hwnd_, kTimerReconcile, kReconcileMs, nullptr);
    reconcile_timer_running_ = true;
    return true;
}

void BottomDockWindow::StopAnimationTimer() {
    if (hwnd_ && anim_timer_running_) {
        KillTimer(hwnd_, kTimerAnim);
        anim_timer_running_ = false;
    }
    if (timer_period_active_) {
        timeEndPeriod(1);
        timer_period_active_ = false;
    }
}

void BottomDockWindow::Destroy() {
    RemoveHooks();
    StopAnimationTimer();
    if (hwnd_) {
        if (reconcile_timer_running_) {
            KillTimer(hwnd_, kTimerReconcile);
            reconcile_timer_running_ = false;
        }
        if (refresh_debounce_active_) {
            KillTimer(hwnd_, kTimerDebounce);
            refresh_debounce_active_ = false;
        }
    }
    fmt_tooltip_.Reset();
    surface_.Shutdown();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (g_bottom_dock_instance == this) {
        g_bottom_dock_instance = nullptr;
    }
    gfx_ = nullptr;
    icon_cache_ = nullptr;
}

void BottomDockWindow::SetOwnWindows(const std::array<HWND, 5>& own_windows) {
    own_windows_ = own_windows;
    RefreshRunningWindows();
}

void BottomDockWindow::InstallHooks() {
    hook_obj_ = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_DESTROY, nullptr,
                                WinEventProc, 0, 0,
                                WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    hook_fg_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                               WinEventProc, 0, 0,
                               WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    hook_name_ = SetWinEventHook(EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE, nullptr,
                                 WinEventProc, 0, 0,
                                 WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

void BottomDockWindow::RemoveHooks() {
    if (hook_obj_) { UnhookWinEvent(hook_obj_); hook_obj_ = nullptr; }
    if (hook_fg_)  { UnhookWinEvent(hook_fg_);  hook_fg_ = nullptr; }
    if (hook_name_){ UnhookWinEvent(hook_name_); hook_name_ = nullptr; }
}

void CALLBACK BottomDockWindow::WinEventProc(HWINEVENTHOOK /*hook*/,
                                             DWORD event,
                                             HWND hwnd,
                                             LONG id_object,
                                             LONG id_child,
                                             DWORD /*event_thread*/,
                                             DWORD /*event_time*/) {
    if (!g_bottom_dock_instance || !hwnd) return;
    if (event == EVENT_SYSTEM_FOREGROUND) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != 0 && pid != g_bottom_dock_instance->self_pid_) {
            g_bottom_dock_instance->last_external_fg_hwnd_ = hwnd;
        }
        g_bottom_dock_instance->ScheduleWindowRefresh();
        return;
    }
    if (id_object != OBJID_WINDOW || id_child != CHILDID_SELF) {
        return;
    }
    g_bottom_dock_instance->ScheduleWindowRefresh();
}

void BottomDockWindow::ScheduleWindowRefresh() {
    if (!hwnd_ || sleeping_ || !custom_taskbar_active_) return;
    if (!refresh_debounce_active_) {
        SetTimer(hwnd_, kTimerDebounce, kDebounceMs, nullptr);
        refresh_debounce_active_ = true;
    }
}

void BottomDockWindow::SetDockMode(DockZOrderMode mode) {
    dock_mode_ = mode;
    if (!custom_taskbar_active_) return;
    SetTopmost(!fullscreen_active_);
}

void BottomDockWindow::SetCustomTaskbarActive(bool active, bool fullscreen_active) {
    custom_taskbar_active_ = active;
    fullscreen_active_ = fullscreen_active;
    if (!hwnd_) return;

    if (!custom_taskbar_active_) {
        hovered_ = false;
        hovered_index_ = -1;
        StopAnimationTimer();
        SetTopmost(false);
        ShowWindow(hwnd_, SW_HIDE);
        return;
    }

    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    // Keep bottom dock accessible over maximized windows when replacing native taskbar,
    // and automatically drop behind fullscreen games/D3D apps.
    SetTopmost(!fullscreen_active_);
    RefreshRunningWindows();
}

void BottomDockWindow::SetSleeping(bool sleeping) {
    if (sleeping_ == sleeping) return;
    sleeping_ = sleeping;
    if (sleeping_) {
        hovered_ = false;
        hovered_index_ = -1;
        if (reconcile_timer_running_ && hwnd_) {
            KillTimer(hwnd_, kTimerReconcile);
            reconcile_timer_running_ = false;
        }
        StopAnimationTimer();
    } else if (custom_taskbar_active_) {
        if (hwnd_ && !reconcile_timer_running_) {
            SetTimer(hwnd_, kTimerReconcile, kReconcileMs, nullptr);
            reconcile_timer_running_ = true;
        }
        RefreshRunningWindows();
    }
}

void BottomDockWindow::SetTopmost(bool topmost) {
    if (!hwnd_) return;
    raised_topmost_ = topmost;
    SetWindowPos(hwnd_,
                 topmost ? HWND_TOPMOST : HWND_BOTTOM,
                 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void BottomDockWindow::CheckEdgeReveal(const POINT& cursor, bool allow_reveal) {
    if (!hwnd_ || !custom_taskbar_active_) {
        return;
    }

    // In Custom Dock Mode replacing the native taskbar, stay topmost whenever not in fullscreen.
    if (!allow_reveal) {
        if (raised_topmost_) {
            leave_tick_ms_ = 0;
            SetTopmost(false);
        }
        return;
    }

    if (dock_mode_ == DockZOrderMode::EdgeAutoReveal || custom_taskbar_active_) {
        if (!raised_topmost_) {
            SetTopmost(true);
        }
        return;
    }

    (void)cursor;
}

bool BottomDockWindow::IsRealAppWindow(HWND hwnd) const {
    if (!hwnd || !IsWindowVisible(hwnd)) {
        return false;
    }
    for (HWND own : own_windows_) {
        if (own && own == hwnd) {
            return false;
        }
    }
    if (hwnd == hwnd_) {
        return false;
    }

    const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((ex & WS_EX_TOOLWINDOW) && !(ex & WS_EX_APPWINDOW)) {
        return false;
    }
    if (GetWindow(hwnd, GW_OWNER) != nullptr) {
        return false;
    }

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }

    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, 64) > 0) {
        if (_wcsicmp(cls, L"Progman") == 0 ||
            _wcsicmp(cls, L"WorkerW") == 0 ||
            _wcsicmp(cls, L"Shell_TrayWnd") == 0 ||
            _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
            return false;
        }
    }

    if (GetWindowTextLengthW(hwnd) == 0) {
        return false;
    }

    return true;
}

std::wstring BottomDockWindow::GetWindowExePath(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return {};

    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return {};

    wchar_t buf[MAX_PATH * 2] = {};
    DWORD len = ARRAYSIZE(buf);
    std::wstring path;
    if (QueryFullProcessImageNameW(proc, 0, buf, &len)) {
        path.assign(buf, len);
    }
    CloseHandle(proc);
    return path;
}

std::wstring BottomDockWindow::GetWindowTitleText(HWND hwnd) {
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring title(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(hwnd, title.data(), len + 1);
    title.resize(static_cast<size_t>(len));
    return title;
}

HICON BottomDockWindow::GetWindowAppIcon(HWND hwnd) {
    HICON icon = reinterpret_cast<HICON>(SendMessageW(hwnd, WM_GETICON, ICON_BIG, 0));
    if (!icon) icon = reinterpret_cast<HICON>(SendMessageW(hwnd, WM_GETICON, ICON_SMALL2, 0));
    if (!icon) icon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON));
    return icon;
}

void BottomDockWindow::RefreshRunningWindows() {
    if (!config_) return;

    std::unordered_map<std::wstring, float> old_scales;
    for (size_t i = 0; i < items_.size() && i < current_scales_.size(); ++i) {
        old_scales[items_[i].norm_key] = current_scales_[i];
    }

    std::vector<DockItem> new_items;
    std::unordered_map<std::wstring, size_t> key_to_idx;

    for (const auto& pin : config_->bottom_dock_pinned) {
        DockItem item;
        item.pinned = true;
        item.name = Utf8ToWide(pin.name);
        item.exe_path = Utf8ToWide(pin.path);
        item.norm_key = NormalizeExePath(item.exe_path);
        if (item.norm_key.empty()) continue;
        if (key_to_idx.find(item.norm_key) != key_to_idx.end()) continue;
        key_to_idx[item.norm_key] = new_items.size();
        new_items.push_back(std::move(item));
    }
    pinned_count_ = static_cast<int>(new_items.size());

    struct EnumCtx {
        BottomDockWindow* self;
        std::vector<HWND> hwnds;
    } enum_ctx{this, {}};

    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        auto* ctx = reinterpret_cast<EnumCtx*>(lp);
        if (ctx->self->IsRealAppWindow(hwnd)) {
            ctx->hwnds.push_back(hwnd);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&enum_ctx));

    HWND active_ref = last_external_fg_hwnd_;
    HWND cur_fg = GetForegroundWindow();
    if (cur_fg) {
        DWORD pid = 0;
        GetWindowThreadProcessId(cur_fg, &pid);
        if (pid != self_pid_) {
            active_ref = cur_fg;
            last_external_fg_hwnd_ = cur_fg;
        }
    }

    for (HWND h : enum_ctx.hwnds) {
        std::wstring exe = GetWindowExePath(h);
        if (exe.empty()) continue;
        std::wstring key = NormalizeExePath(exe);
        auto it = key_to_idx.find(key);
        if (it != key_to_idx.end()) {
            auto& existing = new_items[it->second];
            existing.windows.push_back(h);
            if (h == active_ref) existing.is_foreground = true;
        } else {
            DockItem item;
            item.pinned = false;
            item.exe_path = exe;
            item.norm_key = key;
            item.name = ExtractDisplayName(exe);
            if (item.name.empty()) {
                item.name = GetWindowTitleText(h);
            }
            item.windows.push_back(h);
            item.is_foreground = (h == active_ref);
            key_to_idx[key] = new_items.size();
            new_items.push_back(std::move(item));
        }
    }

    items_ = std::move(new_items);
    current_scales_.resize(items_.size());
    target_scales_.resize(items_.size());
    bounce_start_ms_.resize(items_.size(), 0);
    last_icon_rects_.resize(items_.size());
    for (size_t i = 0; i < items_.size(); ++i) {
        auto it = old_scales.find(items_[i].norm_key);
        current_scales_[i] = (hovered_ && it != old_scales.end()) ? it->second : 1.0f;
        target_scales_[i] = 1.0f;
    }

    Reposition();
    Render();
    if (!hovered_) {
        UpdateRegion(false);
    }
}

void BottomDockWindow::Reposition() {
    if (!hwnd_) return;
    dpi_scale_ = GetWindowDpiScale(hwnd_);
    HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    monitor_rc_ = mi.rcMonitor;

    const size_t n = std::max<size_t>(1, items_.size());
    const bool has_sep = (pinned_count_ > 0 && static_cast<size_t>(pinned_count_) < items_.size());
    const float base_span = static_cast<float>(n) * dock_math::kBaseIconSize +
                            static_cast<float>(n - 1) * dock_math::kIconGap +
                            (has_sep ? kSeparatorWidth : 0.0f);
    const float max_w_dip = (mi.rcMonitor.right - mi.rcMonitor.left) / dpi_scale_ - 32.0f;
    const float width_dip = std::clamp(base_span + 180.0f, 180.0f, max_w_dip);

    const int w = static_cast<int>(std::lround(width_dip * dpi_scale_));
    const int h = static_cast<int>(std::lround(kWindowHeightDip * dpi_scale_));
    const int margin = static_cast<int>(std::lround(kBottomMarginDip * dpi_scale_));

    const int x = mi.rcMonitor.left + ((mi.rcMonitor.right - mi.rcMonitor.left) - w) / 2;
    const int y = mi.rcMonitor.bottom - h - margin;

    surface_.Resize(w, h, dpi_scale_);
    SetWindowPos(hwnd_, raised_topmost_ ? HWND_TOPMOST : HWND_BOTTOM, x, y, w, h, SWP_NOACTIVATE);

    const int sep_idx = has_sep ? (pinned_count_ - 1) : -1;
    last_layout_ = dock_math::ComputeCenteredLayout(current_scales_, surface_.WidthDip() * 0.5f,
                                                    dock_math::kBaseIconSize, dock_math::kIconGap,
                                                    sep_idx, kSeparatorWidth);
}

void BottomDockWindow::UpdateRegion(bool full_window) {
    if (!hwnd_) return;
    full_region_ = full_window;
    if (full_window) {
        SetWindowRgn(hwnd_, nullptr, TRUE);
        return;
    }

    const int l = std::max(0, static_cast<int>(last_pill_px_.left) - 4);
    const int t = std::max(0, static_cast<int>(last_pill_px_.top) - 4);
    const int r = static_cast<int>(last_pill_px_.right) + 4;
    const int b = static_cast<int>(last_pill_px_.bottom) + 4;
    HRGN rgn = CreateRectRgn(l, t, r, b);
    if (rgn && !SetWindowRgn(hwnd_, rgn, TRUE)) {
        DeleteObject(rgn);
    }
}

void BottomDockWindow::UpdateAnimationTimer() {
    if (!hwnd_) return;
    bool any_moving = false;
    const ULONGLONG now = GetTickCount64();
    for (size_t i = 0; i < current_scales_.size(); ++i) {
        if (std::fabs(current_scales_[i] - target_scales_[i]) > dock_math::kSettleEpsilon) {
            any_moving = true;
            break;
        }
        if (bounce_start_ms_[i] != 0 && (now - bounce_start_ms_[i]) < static_cast<ULONGLONG>(kBounceDurationMs)) {
            any_moving = true;
            break;
        }
    }

    const bool should_run = custom_taskbar_active_ && !sleeping_ && (hovered_ || any_moving);
    if (should_run && !anim_timer_running_) {
        if (!timer_period_active_) {
            timeBeginPeriod(1);
            timer_period_active_ = true;
        }
        QueryPerformanceCounter(&last_qpc_);
        SetTimer(hwnd_, kTimerAnim, kAnimIntervalMs, nullptr);
        anim_timer_running_ = true;
    } else if (!should_run && anim_timer_running_) {
        StopAnimationTimer();
        if (!hovered_) {
            UpdateRegion(false);
        }
    }
}

void BottomDockWindow::OnAnimationTick() {
    LARGE_INTEGER now_qpc = {};
    QueryPerformanceCounter(&now_qpc);
    float dt = 0.016f;
    if (qpc_freq_.QuadPart > 0 && now_qpc.QuadPart >= last_qpc_.QuadPart) {
        dt = static_cast<float>(now_qpc.QuadPart - last_qpc_.QuadPart) /
             static_cast<float>(qpc_freq_.QuadPart);
    }
    last_qpc_ = now_qpc;
    dt = std::clamp(dt, 0.001f, 0.05f);

    const float cx = surface_.WidthDip() * 0.5f;
    const bool has_sep = (pinned_count_ > 0 && static_cast<size_t>(pinned_count_) < items_.size());
    const int sep_idx = has_sep ? (pinned_count_ - 1) : -1;

    std::vector<float> rest_scales(current_scales_.size(), 1.0f);
    const auto rest_layout = dock_math::ComputeCenteredLayout(rest_scales, cx,
                                                              dock_math::kBaseIconSize, dock_math::kIconGap,
                                                              sep_idx, kSeparatorWidth);

    for (size_t i = 0; i < target_scales_.size(); ++i) {
        target_scales_[i] = hovered_
                                ? dock_math::ComputeTargetScale(cursor_x_dip_, rest_layout.items[i].center)
                                : 1.0f;
    }

    const bool moving = dock_math::StepScales(current_scales_, target_scales_, dt);
    const ULONGLONG now_ms = GetTickCount64();
    bool bouncing = false;
    for (size_t i = 0; i < bounce_start_ms_.size(); ++i) {
        if (bounce_start_ms_[i] != 0) {
            if (now_ms - bounce_start_ms_[i] < static_cast<ULONGLONG>(kBounceDurationMs)) {
                bouncing = true;
            } else {
                bounce_start_ms_[i] = 0;
            }
        }
    }

    last_layout_ = dock_math::ComputeCenteredLayout(current_scales_, cx,
                                                    dock_math::kBaseIconSize, dock_math::kIconGap,
                                                    sep_idx, kSeparatorWidth);
    Render();

    if (!hovered_ && !moving && !bouncing) {
        UpdateAnimationTimer();
    }
}

int BottomDockWindow::HitTestIcon(float x_dip, float y_dip) const {
    // Hit-test strictly against live magnified/reflowed icon rectangles from the last Render().
    for (size_t i = 0; i < last_icon_rects_.size(); ++i) {
        const auto& r = last_icon_rects_[i];
        if (x_dip >= (r.left - 5.0f) && x_dip <= (r.right + 5.0f) &&
            y_dip >= (r.top - 8.0f) && y_dip <= (r.bottom + 14.0f)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void BottomDockWindow::Render() {
    ID2D1DeviceContext* ctx = surface_.BeginDraw();
    if (!ctx) return;

    const float w = surface_.WidthDip();
    const float h = surface_.HeightDip();
    IDWriteFactory* dwrite = gfx_ ? gfx_->DWriteFactory() : nullptr;
    const size_t n = items_.size();

    if (n == 0) {
        last_icon_rects_.clear();
        D2D1_RECT_F empty_rc = D2D1::RectF(w * 0.5f - 60.0f, h - 48.0f, w * 0.5f + 60.0f, h);
        last_pill_px_ = {
            static_cast<LONG>(std::floor(empty_rc.left * dpi_scale_)),
            static_cast<LONG>(std::floor(empty_rc.top * dpi_scale_)),
            static_cast<LONG>(std::ceil(empty_rc.right * dpi_scale_)),
            static_cast<LONG>(std::ceil(empty_rc.bottom * dpi_scale_))
        };
        surface_.EndDraw();
        return;
    }

    const bool has_sep = (pinned_count_ > 0 && static_cast<size_t>(pinned_count_) < n);
    const int sep_idx = has_sep ? (pinned_count_ - 1) : -1;
    last_layout_ = dock_math::ComputeCenteredLayout(current_scales_, w * 0.5f,
                                                    dock_math::kBaseIconSize, dock_math::kIconGap,
                                                    sep_idx, kSeparatorWidth);
    last_icon_rects_.resize(n);

    float max_cur_size = dock_math::kBaseIconSize;
    for (const auto& it : last_layout_.items) {
        max_cur_size = std::max(max_cur_size, it.size);
    }

    const float pill_h = max_cur_size + kPillPadY * 2.0f + 4.0f;
    const float pill_left = std::max(4.0f, last_layout_.container_start - kPillPadX);
    const float pill_right = std::min(w - 4.0f, last_layout_.container_end + kPillPadX);

    last_pill_px_ = {
        static_cast<LONG>(std::floor(pill_left * dpi_scale_)),
        static_cast<LONG>(std::floor((h - pill_h) * dpi_scale_)),
        static_cast<LONG>(std::ceil(pill_right * dpi_scale_)),
        static_cast<LONG>(std::ceil(h * dpi_scale_))
    };

    // 100% TRUE TRANSPARENCY: zero gray container box! Floating icons + soft per-icon drop shadows.

    // Subtle 1px shadowed vertical separator between pinned apps and unpinned running windows.
    if (has_sep && static_cast<size_t>(sep_idx) < last_layout_.items.size()) {
        const auto& left_item = last_layout_.items[static_cast<size_t>(sep_idx)];
        const float sep_x = left_item.start + left_item.size + (dock_math::kIconGap + kSeparatorWidth) * 0.5f;
        DrawShadowedLine(ctx,
                         D2D1::Point2F(sep_x, h - kIconBottomInset - 36.0f),
                         D2D1::Point2F(sep_x, h - kIconBottomInset - 4.0f),
                         theme::kDivider,
                         1.0f);
    }

    ComPtr<ID2D1SolidColorBrush> dot_halo;
    ComPtr<ID2D1SolidColorBrush> dot_bg;
    ComPtr<ID2D1SolidColorBrush> dot_fg;
    ComPtr<ID2D1SolidColorBrush> glow_fg;
    ctx->CreateSolidColorBrush(theme::kShadowPath, &dot_halo);
    ctx->CreateSolidColorBrush(theme::kTextPrimary, &dot_bg);
    ctx->CreateSolidColorBrush(theme::kCpuCyan, &dot_fg);
    D2D1_COLOR_F glow_c = theme::kCpuCyan;
    glow_c.a = 0.42f;
    ctx->CreateSolidColorBrush(glow_c, &glow_fg);

    const ULONGLONG now = GetTickCount64();
    const float bottom_anchor = h - kIconBottomInset;

    for (size_t i = 0; i < n && i < last_layout_.items.size(); ++i) {
        const auto& item_data = items_[i];
        const auto& place = last_layout_.items[i];

        float bounce_y = 0.0f;
        if (i < bounce_start_ms_.size() && bounce_start_ms_[i] != 0) {
            const float t = static_cast<float>(now - bounce_start_ms_[i]) / kBounceDurationMs;
            if (t >= 0.0f && t < 1.0f) {
                bounce_y = -std::sin(t * 3.14159265f) * 10.0f;
            }
        }

        const D2D1_RECT_F dst = D2D1::RectF(
            place.start,
            bottom_anchor - place.size + bounce_y,
            place.start + place.size,
            bottom_anchor + bounce_y);

        last_icon_rects_[i] = dst;

        DrawIconDropShadow(ctx, dst);

        ID2D1Bitmap* bmp = icon_cache_ ? icon_cache_->GetIconForPath(ctx, item_data.exe_path) : nullptr;
        if (!bmp && !item_data.windows.empty() && icon_cache_) {
            HICON hicon = GetWindowAppIcon(item_data.windows.front());
            if (hicon) {
                bmp = icon_cache_->GetOrCreateFromHicon(ctx, item_data.norm_key, hicon);
            }
        }

        if (bmp) {
            ctx->DrawBitmap(bmp, dst, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else {
            DrawHoverHighlight(ctx, dst, 10.0f);
        }

        // Crisp indicator under icon: 14x3 #38BDF8 glowing pill (active) or 4px #FFFFFF dot w/ halo (running).
        const float dot_y = h - 6.0f;
        if (item_data.is_foreground) {
            D2D1_RECT_F glow_rc = D2D1::RectF(place.center - 9.5f, dot_y - 3.5f, place.center + 9.5f, dot_y + 3.5f);
            if (glow_fg) ctx->FillRoundedRectangle(D2D1::RoundedRect(glow_rc, 3.5f, 3.5f), glow_fg.Get());
            D2D1_RECT_F pill_dot = D2D1::RectF(place.center - 7.0f, dot_y - 1.5f, place.center + 7.0f, dot_y + 1.5f);
            if (dot_fg) ctx->FillRoundedRectangle(D2D1::RoundedRect(pill_dot, 1.5f, 1.5f), dot_fg.Get());
        } else if (!item_data.windows.empty()) {
            if (dot_halo) ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(place.center, dot_y + 1.0f), 3.0f, 3.0f), dot_halo.Get());
            if (dot_bg) ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(place.center, dot_y), 2.0f, 2.0f), dot_bg.Get());
        }
    }

    // Tight tooltip pill ONLY on hover above currently hovered icon.
    if (hovered_ && hovered_index_ >= 0 && static_cast<size_t>(hovered_index_) < n && fmt_tooltip_) {
        const auto& icon_rc = last_icon_rects_[static_cast<size_t>(hovered_index_)];
        const float center_x = (icon_rc.left + icon_rc.right) * 0.5f;
        const std::wstring& label = items_[static_cast<size_t>(hovered_index_)].name;

        float tip_w = 84.0f;
        if (dwrite) {
            ComPtr<IDWriteTextLayout> layout;
            if (SUCCEEDED(dwrite->CreateTextLayout(label.c_str(), static_cast<UINT32>(label.size()),
                                                   fmt_tooltip_.Get(), 220.0f, 24.0f, &layout))) {
                DWRITE_TEXT_METRICS tm = {};
                if (SUCCEEDED(layout->GetMetrics(&tm))) {
                    tip_w = std::clamp(tm.widthIncludingTrailingWhitespace + 20.0f, 48.0f, 180.0f);
                }
            }
        }

        const float tip_bottom = std::max(28.0f, icon_rc.top - 10.0f);
        const float tip_left = std::clamp(center_x - tip_w * 0.5f, 4.0f, w - tip_w - 4.0f);
        const D2D1_RECT_F tip_rc = D2D1::RectF(tip_left, tip_bottom - 24.0f, tip_left + tip_w, tip_bottom);
        DrawTooltipPill(ctx, tip_rc, theme::kRadiusTooltip);
        DrawShadowedText(ctx, dwrite, label.c_str(), static_cast<uint32_t>(label.size()),
                         fmt_tooltip_.Get(), tip_rc, theme::kTextPrimary, true);
    }

    surface_.EndDraw();
}

void BottomDockWindow::ActivateOrLaunchItem(size_t index) {
    if (index >= items_.size()) return;
    auto& item = items_[index];

    item.windows.erase(
        std::remove_if(item.windows.begin(), item.windows.end(),
                       [](HWND h) { return !IsWindow(h); }),
        item.windows.end());

    if (item.windows.empty()) {
        LaunchAppReliably(item.exe_path);
        if (index < bounce_start_ms_.size()) {
            bounce_start_ms_[index] = GetTickCount64();
            UpdateAnimationTimer();
        }
        return;
    }

    HWND target = item.windows.front();
    // Minimize if the user clicked the app that was actively focused right before clicking the dock.
    if (target == last_external_fg_hwnd_ && !IsIconic(target)) {
        ShowWindowAsync(target, SW_MINIMIZE);
    } else {
        if (IsIconic(target)) {
            ShowWindowAsync(target, SW_RESTORE);
        }
        DWORD target_pid = 0;
        GetWindowThreadProcessId(target, &target_pid);
        if (target_pid != 0) {
            AllowSetForegroundWindow(target_pid);
        }
        SetForegroundWindow(target);
        BringWindowToTop(target);
        last_external_fg_hwnd_ = target;
    }
    ScheduleWindowRefresh();
}

void BottomDockWindow::PinAppFromPath(const std::wstring& raw_path) {
    if (!config_ || raw_path.empty()) return;
    std::wstring target_path;
    std::wstring display_name;
    ResolveShortcutPath(raw_path, target_path, display_name);
    if (target_path.empty()) return;

    const std::wstring norm_new = NormalizeExePath(target_path);
    for (const auto& pin : config_->bottom_dock_pinned) {
        if (NormalizeExePath(Utf8ToWide(pin.path)) == norm_new) {
            return;
        }
    }

    config_->bottom_dock_pinned.push_back({WideToUtf8(display_name), WideToUtf8(target_path)});
    if (on_save_config_) on_save_config_();
    RefreshRunningWindows();
}

void BottomDockWindow::PromptAddApp() {
    wchar_t file_buf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Applications & Shortcuts (*.exe;*.lnk)\0*.exe;*.lnk\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NODEREFERENCELINKS;
    if (GetOpenFileNameW(&ofn)) {
        PinAppFromPath(file_buf);
    }
}

void BottomDockWindow::HandleDropFiles(HDROP hdrop) {
    const UINT count = DragQueryFileW(hdrop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        UINT len = DragQueryFileW(hdrop, i, nullptr, 0);
        if (len > 0) {
            std::wstring path(len + 1, L'\0');
            DragQueryFileW(hdrop, i, path.data(), len + 1);
            path.resize(len);
            PinAppFromPath(path);
        }
    }
    DragFinish(hdrop);
}

void BottomDockWindow::ShowContextMenu(int hit_index, POINT screen_pt) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    const bool valid = hit_index >= 0 && static_cast<size_t>(hit_index) < items_.size();
    if (valid) {
        const auto& item = items_[static_cast<size_t>(hit_index)];
        AppendMenuW(menu, MF_STRING, ID_BD_PIN_TOGGLE,
                    item.pinned ? L"Unpin from Bottom Dock" : L"Pin to Bottom Dock");
        AppendMenuW(menu, MF_STRING, ID_BD_NEW_INSTANCE, L"New Instance");
        if (!item.windows.empty()) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, ID_BD_CLOSE_WINDOW, L"Close Window");
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING, ID_BD_ADD_APP, L"Add App...");

    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                              screen_pt.x, screen_pt.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (!config_) return;
    switch (cmd) {
        case ID_BD_PIN_TOGGLE:
            if (valid) {
                const auto& item = items_[static_cast<size_t>(hit_index)];
                if (item.pinned) {
                    config_->bottom_dock_pinned.erase(
                        std::remove_if(config_->bottom_dock_pinned.begin(),
                                       config_->bottom_dock_pinned.end(),
                                       [&](const DockAppEntry& e) {
                                           return NormalizeExePath(Utf8ToWide(e.path)) == item.norm_key;
                                       }),
                        config_->bottom_dock_pinned.end());
                    if (on_save_config_) on_save_config_();
                    RefreshRunningWindows();
                } else {
                    PinAppFromPath(item.exe_path);
                }
            }
            break;
        case ID_BD_NEW_INSTANCE:
            if (valid) {
                LaunchAppReliably(items_[static_cast<size_t>(hit_index)].exe_path);
            }
            break;
        case ID_BD_CLOSE_WINDOW:
            if (valid) {
                const auto& item = items_[static_cast<size_t>(hit_index)];
                for (HWND h : item.windows) {
                    if (IsWindow(h)) {
                        PostMessageW(h, WM_CLOSE, 0, 0);
                    }
                }
                ScheduleWindowRefresh();
            }
            break;
        case ID_BD_ADD_APP:
            PromptAddApp();
            break;
        default:
            break;
    }
}

LRESULT CALLBACK BottomDockWindow::WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    BottomDockWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<BottomDockWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<BottomDockWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wparam, lparam);
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT BottomDockWindow::HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_WINDOWPOSCHANGING: {
            auto* wp = reinterpret_cast<WINDOWPOS*>(lparam);
            if (wp && custom_taskbar_active_) {
                wp->hwndInsertAfter = raised_topmost_ ? HWND_TOPMOST : HWND_BOTTOM;
            }
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((wparam & 0xFFF0) == SC_MINIMIZE) {
                return 0;
            }
            break;
        case WM_DROPFILES:
            HandleDropFiles(reinterpret_cast<HDROP>(wparam));
            return 0;
        case WM_TIMER:
            if (wparam == kTimerAnim) {
                OnAnimationTick();
                return 0;
            }
            if (wparam == kTimerDebounce) {
                KillTimer(hwnd_, kTimerDebounce);
                refresh_debounce_active_ = false;
                if (!sleeping_ && custom_taskbar_active_) RefreshRunningWindows();
                return 0;
            }
            if (wparam == kTimerReconcile) {
                if (!sleeping_ && custom_taskbar_active_) RefreshRunningWindows();
                return 0;
            }
            break;
        case WM_MOUSEMOVE: {
            if (!tracking_leave_) {
                TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd_, 0};
                TrackMouseEvent(&tme);
                tracking_leave_ = true;
            }
            const float x = static_cast<short>(LOWORD(lparam)) / dpi_scale_;
            const float y = static_cast<short>(HIWORD(lparam)) / dpi_scale_;
            cursor_x_dip_ = x;

            if (!hovered_) {
                hovered_ = true;
                UpdateRegion(true);
                UpdateAnimationTimer();
            }
            hovered_index_ = HitTestIcon(x, y);
            return 0;
        }
        case WM_MOUSELEAVE:
            tracking_leave_ = false;
            hovered_ = false;
            hovered_index_ = -1;
            UpdateAnimationTimer();
            return 0;
        case WM_LBUTTONUP: {
            const float x = static_cast<short>(LOWORD(lparam)) / dpi_scale_;
            const float y = static_cast<short>(HIWORD(lparam)) / dpi_scale_;
            const int idx = HitTestIcon(x, y);
            if (idx >= 0) {
                ActivateOrLaunchItem(static_cast<size_t>(idx));
            }
            return 0;
        }
        case WM_RBUTTONUP: {
            const float x = static_cast<short>(LOWORD(lparam)) / dpi_scale_;
            const float y = static_cast<short>(HIWORD(lparam)) / dpi_scale_;
            POINT pt = {static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
            ClientToScreen(hwnd_, &pt);
            ShowContextMenu(HitTestIcon(x, y), pt);
            return 0;
        }
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            Reposition();
            Render();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            BeginPaint(hwnd_, &ps);
            EndPaint(hwnd_, &ps);
            Render();
            return 0;
        }
        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

} // namespace kaishon
