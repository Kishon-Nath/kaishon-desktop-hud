#include "right_dock_window.h"

#include <commdlg.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>

namespace kaishon {

namespace {
constexpr const wchar_t* kRightDockClass = L"KaishonHUD_RightDock";
constexpr UINT_PTR kTimerAnim = 10;
constexpr UINT kAnimIntervalMs = 16; // ~60 FPS only while hovering/settling
constexpr float kWindowWidthDip = 220.0f;
constexpr float kRightMarginDip = 8.0f;
constexpr float kPillPadX = 9.0f;
constexpr float kPillPadY = 12.0f;
constexpr float kIconRightInset = 9.0f;
constexpr float kBounceDurationMs = 300.0f;
constexpr ULONGLONG kEdgeDropDelayMs = 350;

enum RightDockMenuId : UINT {
    ID_RD_LAUNCH = 5001,
    ID_RD_ADD,
    ID_RD_MOVE_UP,
    ID_RD_MOVE_DOWN,
    ID_RD_REMOVE
};
} // namespace

bool RightDockWindow::Create(HINSTANCE hinst,
                             GraphicsDevice& gfx,
                             IconCache& icon_cache,
                             HudConfig& config,
                             std::function<void()> on_save_config) {
    gfx_ = &gfx;
    icon_cache_ = &icon_cache;
    config_ = &config;
    on_save_config_ = std::move(on_save_config);
    dock_mode_ = config_->dock_mode;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kRightDockClass;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE,
        kRightDockClass,
        L"Kaishon Favorites Dock",
        WS_POPUP,
        0, 0, 110, 320,
        nullptr, nullptr, hinst, this);

    if (!hwnd_) {
        return false;
    }

    DragAcceptFiles(hwnd_, TRUE);
    dpi_scale_ = GetWindowDpiScale(hwnd_);
    if (!surface_.Initialize(*gfx_, hwnd_, 110, 320, dpi_scale_)) {
        Destroy();
        return false;
    }

    gfx_->CreateTextFormat(gfx_->UiFontFamily(), 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                           DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_tooltip_);

    SyncScalesFromConfig();
    Reposition();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    Render();
    UpdateRegion(false);
    return true;
}

void RightDockWindow::Destroy() {
    if (hwnd_ && anim_timer_running_) {
        KillTimer(hwnd_, kTimerAnim);
        anim_timer_running_ = false;
    }
    fmt_tooltip_.Reset();
    surface_.Shutdown();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    gfx_ = nullptr;
    icon_cache_ = nullptr;
}

void RightDockWindow::SyncScalesFromConfig() {
    const size_t n = config_ ? config_->right_dock_apps.size() : 0;
    current_scales_.assign(n, 1.0f);
    target_scales_.assign(n, 1.0f);
    bounce_start_ms_.assign(n, 0);
    last_layout_ = dock_math::ComputeCenteredLayout(current_scales_, surface_.HeightDip() * 0.5f);
}

void RightDockWindow::SetDockMode(DockZOrderMode mode) {
    dock_mode_ = mode;
    if (dock_mode_ == DockZOrderMode::DesktopOnly && raised_topmost_) {
        SetTopmost(false);
    }
}

void RightDockWindow::SetSleeping(bool sleeping) {
    if (sleeping_ == sleeping) return;
    sleeping_ = sleeping;
    if (sleeping_) {
        hovered_ = false;
        hovered_index_ = -1;
        if (raised_topmost_) SetTopmost(false);
        UpdateAnimationTimer();
    } else {
        Render();
    }
}

void RightDockWindow::SetTopmost(bool topmost) {
    if (!hwnd_ || raised_topmost_ == topmost) return;
    raised_topmost_ = topmost;
    SetWindowPos(hwnd_,
                 topmost ? HWND_TOPMOST : HWND_BOTTOM,
                 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void RightDockWindow::CheckEdgeReveal(const POINT& cursor, bool allow_reveal) {
    if (!hwnd_ || dock_mode_ == DockZOrderMode::DesktopOnly || !allow_reveal || sleeping_) {
        if (raised_topmost_) {
            leave_tick_ms_ = 0;
            SetTopmost(false);
        }
        return;
    }

    RECT wr = {};
    if (!GetWindowRect(hwnd_, &wr)) return;

    const int pill_top = wr.top + last_pill_px_.top;
    const int pill_bottom = wr.top + last_pill_px_.bottom;
    const int pill_left = wr.left + last_pill_px_.left;
    const int pill_right = wr.left + last_pill_px_.right;

    const bool near_right_edge = cursor.x >= (monitor_rc_.right - 3) &&
                                 cursor.y >= (pill_top - 12) &&
                                 cursor.y <= (pill_bottom + 12);
    const bool inside_pill = cursor.x >= (pill_left - (hovered_ ? 24 : 4)) &&
                             cursor.x <= (pill_right + 10) &&
                             cursor.y >= (pill_top - 16) &&
                             cursor.y <= (pill_bottom + 16);

    if (near_right_edge || (raised_topmost_ && inside_pill)) {
        leave_tick_ms_ = 0;
        if (!raised_topmost_) {
            SetTopmost(true);
        }
        return;
    }

    if (raised_topmost_) {
        const ULONGLONG now = GetTickCount64();
        if (leave_tick_ms_ == 0) {
            leave_tick_ms_ = now;
        } else if (now - leave_tick_ms_ >= kEdgeDropDelayMs) {
            leave_tick_ms_ = 0;
            SetTopmost(false);
        }
    }
}

void RightDockWindow::Reposition() {
    if (!hwnd_) return;
    dpi_scale_ = GetWindowDpiScale(hwnd_);
    HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    monitor_rc_ = mi.rcMonitor;

    const size_t n = std::max<size_t>(1, config_ ? config_->right_dock_apps.size() : 1);
    const float base_span = static_cast<float>(n) * dock_math::kBaseIconSize +
                            static_cast<float>(n - 1) * dock_math::kIconGap;
    const float height_dip = std::clamp(base_span + 120.0f, 160.0f,
                                        (mi.rcMonitor.bottom - mi.rcMonitor.top) / dpi_scale_ - 64.0f);

    const int w = static_cast<int>(std::lround(kWindowWidthDip * dpi_scale_));
    const int h = static_cast<int>(std::lround(height_dip * dpi_scale_));
    const int margin = static_cast<int>(std::lround(kRightMarginDip * dpi_scale_));

    const int x = mi.rcMonitor.right - w - margin;
    const int y = mi.rcMonitor.top + ((mi.rcMonitor.bottom - mi.rcMonitor.top) - h) / 2;

    surface_.Resize(w, h, dpi_scale_);
    SetWindowPos(hwnd_, raised_topmost_ ? HWND_TOPMOST : HWND_BOTTOM, x, y, w, h, SWP_NOACTIVATE);
    last_layout_ = dock_math::ComputeCenteredLayout(current_scales_, surface_.HeightDip() * 0.5f);
    UpdateRegion(full_region_);
}

void RightDockWindow::UpdateRegion(bool full_window) {
    if (!hwnd_) return;
    full_region_ = full_window;
    if (full_window) {
        SetWindowRgn(hwnd_, nullptr, TRUE);
        return;
    }

    const int l = std::max(0, static_cast<int>(last_pill_px_.left) - 2);
    const int t = std::max(0, static_cast<int>(last_pill_px_.top) - 2);
    const int r = static_cast<int>(last_pill_px_.right) + 2;
    const int b = static_cast<int>(last_pill_px_.bottom) + 2;
    const int rad = static_cast<int>(std::lround(theme::kRadiusDock * dpi_scale_));
    HRGN rgn = CreateRoundRectRgn(l, t, r, b, rad * 2, rad * 2);
    if (rgn && !SetWindowRgn(hwnd_, rgn, TRUE)) {
        DeleteObject(rgn);
    }
}

void RightDockWindow::UpdateAnimationTimer() {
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

    const bool should_run = !sleeping_ && (hovered_ || any_moving);
    if (should_run && !anim_timer_running_) {
        last_tick_ms_ = GetTickCount64();
        SetTimer(hwnd_, kTimerAnim, kAnimIntervalMs, nullptr);
        anim_timer_running_ = true;
    } else if (!should_run && anim_timer_running_) {
        KillTimer(hwnd_, kTimerAnim);
        anim_timer_running_ = false;
        if (!hovered_) {
            UpdateRegion(false);
        }
    }
}

void RightDockWindow::OnAnimationTick() {
    const ULONGLONG now = GetTickCount64();
    const float dt = std::clamp(static_cast<float>(now - last_tick_ms_) / 1000.0f, 0.001f, 0.05f);
    last_tick_ms_ = now;

    const float cy = surface_.HeightDip() * 0.5f;
    // Compute resting centers so target magnification stays anchored smoothly without feedback oscillation.
    std::vector<float> rest_scales(current_scales_.size(), 1.0f);
    const auto rest_layout = dock_math::ComputeCenteredLayout(rest_scales, cy);

    for (size_t i = 0; i < target_scales_.size(); ++i) {
        if (hovered_) {
            target_scales_[i] = dock_math::ComputeTargetScale(cursor_y_dip_, rest_layout.items[i].center);
        } else {
            target_scales_[i] = 1.0f;
        }
    }

    const bool moving = dock_math::StepScales(current_scales_, target_scales_, dt);
    bool bouncing = false;
    for (size_t i = 0; i < bounce_start_ms_.size(); ++i) {
        if (bounce_start_ms_[i] != 0) {
            if (now - bounce_start_ms_[i] < static_cast<ULONGLONG>(kBounceDurationMs)) {
                bouncing = true;
            } else {
                bounce_start_ms_[i] = 0;
            }
        }
    }

    last_layout_ = dock_math::ComputeCenteredLayout(current_scales_, cy);
    Render();

    if (!hovered_ && !moving && !bouncing) {
        UpdateAnimationTimer();
    }
}

int RightDockWindow::HitTestIcon(float x_dip, float y_dip) const {
    const float w = surface_.WidthDip();
    const float pill_left = w - (dock_math::kMaxIconSize + kPillPadX * 2.0f);
    if (x_dip < pill_left - 8.0f || x_dip > w) {
        return -1;
    }
    for (size_t i = 0; i < last_layout_.items.size(); ++i) {
        const auto& item = last_layout_.items[i];
        if (y_dip >= item.start - 4.0f && y_dip <= item.start + item.size + 4.0f) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void RightDockWindow::Render() {
    ID2D1DeviceContext* ctx = surface_.BeginDraw();
    if (!ctx) return;

    const float w = surface_.WidthDip();
    const float h = surface_.HeightDip();
    const size_t n = config_ ? config_->right_dock_apps.size() : 0;

    if (n == 0) {
        D2D1_RECT_F empty_rc = D2D1::RectF(w - 54.0f, h * 0.5f - 28.0f, w, h * 0.5f + 28.0f);
        DrawGlassPanel(ctx, empty_rc, theme::kRadiusDock);
        last_pill_px_ = {
            static_cast<LONG>(std::floor(empty_rc.left * dpi_scale_)),
            static_cast<LONG>(std::floor(empty_rc.top * dpi_scale_)),
            static_cast<LONG>(std::ceil(empty_rc.right * dpi_scale_)),
            static_cast<LONG>(std::ceil(empty_rc.bottom * dpi_scale_))
        };
        if (fmt_tooltip_) {
            ComPtr<ID2D1SolidColorBrush> muted;
            ctx->CreateSolidColorBrush(theme::kTextMuted, &muted);
            ctx->DrawText(L"+", 1, fmt_tooltip_.Get(), empty_rc, muted.Get());
        }
        surface_.EndDraw();
        return;
    }

    last_layout_ = dock_math::ComputeCenteredLayout(current_scales_, h * 0.5f);

    float max_cur_size = dock_math::kBaseIconSize;
    for (const auto& it : last_layout_.items) {
        max_cur_size = std::max(max_cur_size, it.size);
    }

    const float pill_w = max_cur_size + kPillPadX * 2.0f;
    const float pill_top = std::max(4.0f, last_layout_.container_start - kPillPadY);
    const float pill_bottom = std::min(h - 4.0f, last_layout_.container_end + kPillPadY);
    const D2D1_RECT_F pill_rc = D2D1::RectF(w - pill_w, pill_top, w, pill_bottom);

    last_pill_px_ = {
        static_cast<LONG>(std::floor(pill_rc.left * dpi_scale_)),
        static_cast<LONG>(std::floor(pill_rc.top * dpi_scale_)),
        static_cast<LONG>(std::ceil(pill_rc.right * dpi_scale_)),
        static_cast<LONG>(std::ceil(pill_rc.bottom * dpi_scale_))
    };

    DrawGlassPanel(ctx, pill_rc, theme::kRadiusDock);

    const ULONGLONG now = GetTickCount64();
    const float right_anchor = w - kIconRightInset;

    for (size_t i = 0; i < n && i < last_layout_.items.size(); ++i) {
        const auto& item = last_layout_.items[i];
        float bounce_x = 0.0f;
        if (bounce_start_ms_[i] != 0) {
            const float t = static_cast<float>(now - bounce_start_ms_[i]) / kBounceDurationMs;
            if (t >= 0.0f && t < 1.0f) {
                bounce_x = -std::sin(t * 3.14159265f) * 10.0f;
            }
        }

        const D2D1_RECT_F dst = D2D1::RectF(
            right_anchor - item.size + bounce_x,
            item.start,
            right_anchor + bounce_x,
            item.start + item.size);

        std::wstring path_w = Utf8ToWide(config_->right_dock_apps[i].path);
        ID2D1Bitmap* bmp = icon_cache_ ? icon_cache_->GetIconForPath(ctx, path_w) : nullptr;
        if (bmp) {
            ctx->DrawBitmap(bmp, dst, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else {
            DrawRoundedRectFill(ctx, dst, 8.0f, theme::kHoverFill);
        }
    }

    // Floating tooltip pill to the left of the currently hovered icon.
    if (hovered_ && hovered_index_ >= 0 && static_cast<size_t>(hovered_index_) < n && fmt_tooltip_) {
        const auto& item = last_layout_.items[static_cast<size_t>(hovered_index_)];
        std::wstring label = Utf8ToWide(config_->right_dock_apps[static_cast<size_t>(hovered_index_)].name);

        float tip_w = 88.0f;
        ComPtr<IDWriteTextLayout> layout;
        if (gfx_ && gfx_->DWriteFactory() &&
            SUCCEEDED(gfx_->DWriteFactory()->CreateTextLayout(
                label.c_str(), static_cast<UINT32>(label.size()),
                fmt_tooltip_.Get(), 160.0f, 26.0f, &layout))) {
            DWRITE_TEXT_METRICS tm = {};
            if (SUCCEEDED(layout->GetMetrics(&tm))) {
                tip_w = std::clamp(tm.widthIncludingTrailingWhitespace + 20.0f, 48.0f, 130.0f);
            }
        }

        const float tip_right = pill_rc.left - 8.0f;
        const float tip_left = std::max(2.0f, tip_right - tip_w);
        const D2D1_RECT_F tip_rc = D2D1::RectF(tip_left, item.center - 13.0f, tip_right, item.center + 13.0f);
        DrawGlassPanel(ctx, tip_rc, 8.0f, theme::kPanelFillHi);

        ComPtr<ID2D1SolidColorBrush> text_brush;
        ctx->CreateSolidColorBrush(theme::kTextPrimary, &text_brush);
        ctx->DrawText(label.c_str(), static_cast<UINT32>(label.size()), fmt_tooltip_.Get(), tip_rc, text_brush.Get());
    }

    surface_.EndDraw();
}

void RightDockWindow::LaunchApp(size_t index) {
    if (!config_ || index >= config_->right_dock_apps.size()) return;
    std::wstring path = Utf8ToWide(config_->right_dock_apps[index].path);
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (index < bounce_start_ms_.size()) {
        bounce_start_ms_[index] = GetTickCount64();
        UpdateAnimationTimer();
    }
}

void RightDockWindow::AddAppFromPath(const std::wstring& raw_path) {
    if (!config_ || raw_path.empty()) return;
    std::wstring target_path;
    std::wstring display_name;
    ResolveShortcutPath(raw_path, target_path, display_name);
    if (target_path.empty()) return;

    const std::wstring norm_new = NormalizeExePath(target_path);
    for (const auto& existing : config_->right_dock_apps) {
        if (NormalizeExePath(Utf8ToWide(existing.path)) == norm_new) {
            return;
        }
    }

    config_->right_dock_apps.push_back({WideToUtf8(display_name), WideToUtf8(target_path)});
    if (on_save_config_) on_save_config_();
    SyncScalesFromConfig();
    Reposition();
    Render();
    UpdateRegion(hovered_);
}

void RightDockWindow::PromptAddApp() {
    wchar_t file_buf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Applications & Shortcuts (*.exe;*.lnk)\0*.exe;*.lnk\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NODEREFERENCELINKS;
    if (GetOpenFileNameW(&ofn)) {
        AddAppFromPath(file_buf);
    }
}

void RightDockWindow::HandleDropFiles(HDROP hdrop) {
    const UINT count = DragQueryFileW(hdrop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        UINT len = DragQueryFileW(hdrop, i, nullptr, 0);
        if (len > 0) {
            std::wstring path(len + 1, L'\0');
            DragQueryFileW(hdrop, i, path.data(), len + 1);
            path.resize(len);
            AddAppFromPath(path);
        }
    }
    DragFinish(hdrop);
}

void RightDockWindow::ShowContextMenu(int hit_index, POINT screen_pt) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    const bool valid = config_ && hit_index >= 0 &&
                       static_cast<size_t>(hit_index) < config_->right_dock_apps.size();
    if (valid) {
        AppendMenuW(menu, MF_STRING, ID_RD_LAUNCH, L"Launch");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING, ID_RD_ADD, L"Add App (.exe/.lnk)...");
    if (valid) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (hit_index == 0 ? MF_GRAYED : 0), ID_RD_MOVE_UP, L"Move Up");
        AppendMenuW(menu,
                    MF_STRING | (static_cast<size_t>(hit_index + 1) >= config_->right_dock_apps.size() ? MF_GRAYED : 0),
                    ID_RD_MOVE_DOWN, L"Move Down");
        AppendMenuW(menu, MF_STRING, ID_RD_REMOVE, L"Remove from Dock");
    }

    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                              screen_pt.x, screen_pt.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (!config_) return;
    switch (cmd) {
        case ID_RD_LAUNCH:
            if (valid) LaunchApp(static_cast<size_t>(hit_index));
            break;
        case ID_RD_ADD:
            PromptAddApp();
            break;
        case ID_RD_MOVE_UP:
            if (valid && hit_index > 0) {
                std::swap(config_->right_dock_apps[static_cast<size_t>(hit_index)],
                          config_->right_dock_apps[static_cast<size_t>(hit_index - 1)]);
                if (on_save_config_) on_save_config_();
                SyncScalesFromConfig();
                Render();
            }
            break;
        case ID_RD_MOVE_DOWN:
            if (valid && static_cast<size_t>(hit_index + 1) < config_->right_dock_apps.size()) {
                std::swap(config_->right_dock_apps[static_cast<size_t>(hit_index)],
                          config_->right_dock_apps[static_cast<size_t>(hit_index + 1)]);
                if (on_save_config_) on_save_config_();
                SyncScalesFromConfig();
                Render();
            }
            break;
        case ID_RD_REMOVE:
            if (valid) {
                config_->right_dock_apps.erase(config_->right_dock_apps.begin() + hit_index);
                if (on_save_config_) on_save_config_();
                hovered_index_ = -1;
                SyncScalesFromConfig();
                Reposition();
                Render();
                UpdateRegion(false);
            }
            break;
        default:
            break;
    }
}

LRESULT CALLBACK RightDockWindow::WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    RightDockWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<RightDockWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<RightDockWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wparam, lparam);
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT RightDockWindow::HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_WINDOWPOSCHANGING: {
            auto* wp = reinterpret_cast<WINDOWPOS*>(lparam);
            if (wp) {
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
            break;
        case WM_MOUSEMOVE: {
            if (!tracking_leave_) {
                TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd_, 0};
                TrackMouseEvent(&tme);
                tracking_leave_ = true;
            }
            const float x = static_cast<short>(LOWORD(lparam)) / dpi_scale_;
            const float y = static_cast<short>(HIWORD(lparam)) / dpi_scale_;
            cursor_y_dip_ = y;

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
                LaunchApp(static_cast<size_t>(idx));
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
