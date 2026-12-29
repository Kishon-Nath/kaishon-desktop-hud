#include "toggle_window.h"

#include <cmath>

namespace kaishon {

namespace {
constexpr const wchar_t* kToggleClass = L"KaishonHUD_Toggle";
constexpr float kWidthDip = 104.0f;
constexpr float kHeightDip = 32.0f;
constexpr float kMarginDip = 16.0f;
} // namespace

bool ToggleWindow::Create(HINSTANCE hinst, GraphicsDevice& gfx, std::function<void()> on_toggle) {
    gfx_ = &gfx;
    on_toggle_ = std::move(on_toggle);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.lpszClassName = kToggleClass;
    RegisterClassExW(&wc);

    dpi_scale_ = GetWindowDpiScale(nullptr);
    const int w = static_cast<int>(std::lround(kWidthDip * dpi_scale_));
    const int h = static_cast<int>(std::lround(kHeightDip * dpi_scale_));

    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE,
        kToggleClass,
        L"Kaishon SysMon Toggle",
        WS_POPUP,
        0, 0, w, h,
        nullptr, nullptr, hinst, this);

    if (!hwnd_) {
        return false;
    }

    dpi_scale_ = GetWindowDpiScale(hwnd_);
    if (!surface_.Initialize(*gfx_, hwnd_, w, h, dpi_scale_)) {
        Destroy();
        return false;
    }

    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 11.0f, DWRITE_FONT_WEIGHT_BOLD,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_text_);
    gfx_->CreateTextFormat(gfx_->IconFontFamily(), 15.0f, DWRITE_FONT_WEIGHT_NORMAL,
                           DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_icon_);

    Reposition();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    Render();
    return true;
}

void ToggleWindow::Destroy() {
    fmt_text_.Reset();
    fmt_icon_.Reset();
    surface_.Shutdown();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    gfx_ = nullptr;
}

void ToggleWindow::SetState(bool sysmon_enabled) {
    sysmon_enabled_ = sysmon_enabled;
    Render();
}

void ToggleWindow::Reposition() {
    if (!hwnd_) return;
    dpi_scale_ = GetWindowDpiScale(hwnd_);
    HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);

    RECT work = {};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        work = mi.rcWork;
    }

    const int w = static_cast<int>(std::lround(kWidthDip * dpi_scale_));
    const int h = static_cast<int>(std::lround(kHeightDip * dpi_scale_));
    const int margin = static_cast<int>(std::lround(kMarginDip * dpi_scale_));

    const int x = mi.rcMonitor.right - w - margin;
    const int y = work.bottom - h - margin;

    surface_.Resize(w, h, dpi_scale_);
    SetWindowPos(hwnd_, HWND_BOTTOM, x, y, w, h, SWP_NOACTIVATE);
}

void ToggleWindow::Render() {
    ID2D1DeviceContext* ctx = surface_.BeginDraw();
    if (!ctx) return;

    const float w = surface_.WidthDip();
    const float h = surface_.HeightDip();
    IDWriteFactory* dwrite = gfx_ ? gfx_->DWriteFactory() : nullptr;

    // Zero resting background! Subtle pill highlight ONLY on hover.
    if (hovered_) {
        DrawHoverHighlight(ctx, D2D1::RectF(1.0f, 1.0f, w - 1.0f, h - 1.0f), 14.0f);
    }

    const D2D1_COLOR_F accent = sysmon_enabled_ ? theme::kToggleOn : theme::kToggleOff;
    const float cy = h * 0.5f;

    // Floating Segoe Fluent Icons power glyph
    D2D1_RECT_F icon_rc = D2D1::RectF(4.0f, 0.0f, 24.0f, h);
    DrawShadowedText(ctx, dwrite, glyphs::kPower, 1, fmt_icon_.Get(), icon_rc,
                     sysmon_enabled_ ? theme::kTextPrimary : theme::kTextSecondary, false);

    // Glowing emerald / slate status dot with dark halo
    ComPtr<ID2D1SolidColorBrush> halo_brush;
    ComPtr<ID2D1SolidColorBrush> glow_brush;
    ComPtr<ID2D1SolidColorBrush> dot_brush;
    D2D1_COLOR_F glow = accent;
    glow.a = sysmon_enabled_ ? 0.35f : 0.16f;
    ctx->CreateSolidColorBrush(theme::kShadowPath, &halo_brush);
    ctx->CreateSolidColorBrush(glow, &glow_brush);
    ctx->CreateSolidColorBrush(accent, &dot_brush);

    const float dot_x = 30.0f;
    if (halo_brush) ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dot_x, cy + 1.0f), 4.6f, 4.6f), halo_brush.Get());
    if (glow_brush) ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dot_x, cy), 6.5f, 6.5f), glow_brush.Get());
    if (dot_brush)  ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dot_x, cy), 3.6f, 3.6f), dot_brush.Get());

    const wchar_t* label = sysmon_enabled_ ? L"SYS ON" : L"SYS OFF";
    D2D1_RECT_F text_rc = D2D1::RectF(39.0f, 0.0f, w - 4.0f, h);
    DrawShadowedText(ctx, dwrite, label, static_cast<uint32_t>(wcslen(label)),
                     fmt_text_.Get(), text_rc, theme::kTextPrimary, false);

    surface_.EndDraw();
}

LRESULT CALLBACK ToggleWindow::WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    ToggleWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<ToggleWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<ToggleWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wparam, lparam);
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT ToggleWindow::HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_WINDOWPOSCHANGING: {
            auto* wp = reinterpret_cast<WINDOWPOS*>(lparam);
            if (wp) {
                wp->hwndInsertAfter = HWND_BOTTOM;
            }
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((wparam & 0xFFF0) == SC_MINIMIZE) {
                return 0;
            }
            break;
        case WM_MOUSEMOVE:
            if (!tracking_leave_) {
                TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd_, 0};
                TrackMouseEvent(&tme);
                tracking_leave_ = true;
            }
            if (!hovered_) {
                hovered_ = true;
                Render();
            }
            return 0;
        case WM_MOUSELEAVE:
            tracking_leave_ = false;
            if (hovered_) {
                hovered_ = false;
                Render();
            }
            return 0;
        case WM_LBUTTONUP:
            if (on_toggle_) {
                on_toggle_();
            }
            return 0;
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
