#include "toggle_window.h"

#include <cmath>

namespace kaishon {

namespace {
constexpr const wchar_t* kToggleClass = L"KaishonHUD_Toggle";
constexpr float kWidthDip = 118.0f;
constexpr float kHeightDip = 36.0f;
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

    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 11.5f, DWRITE_FONT_WEIGHT_BOLD,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_text_);

    Reposition();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    Render();
    return true;
}

void ToggleWindow::Destroy() {
    fmt_text_.Reset();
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
    // Automatically clears the Windows taskbar when visible via SPI_GETWORKAREA.
    const int bottom_anchor = work.bottom;
    const int y = bottom_anchor - h - margin;

    surface_.Resize(w, h, dpi_scale_);
    SetWindowPos(hwnd_, HWND_BOTTOM, x, y, w, h, SWP_NOACTIVATE);
}

void ToggleWindow::Render() {
    ID2D1DeviceContext* ctx = surface_.BeginDraw();
    if (!ctx) return;

    const float w = surface_.WidthDip();
    const float h = surface_.HeightDip();
    const D2D1_COLOR_F fill = hovered_ ? D2D1::ColorF(24 / 255.0f, 32 / 255.0f, 48 / 255.0f, 0.84f)
                                       : theme::kPanelFill;
    const D2D1_COLOR_F accent = sysmon_enabled_ ? theme::kToggleOn : theme::kToggleOff;
    DrawGlassPanel(ctx, D2D1::RectF(0, 0, w, h), theme::kRadiusButton, fill);

    // Subtle status glow + solid indicator dot
    ComPtr<ID2D1SolidColorBrush> glow_brush;
    ComPtr<ID2D1SolidColorBrush> dot_brush;
    ComPtr<ID2D1SolidColorBrush> text_brush;
    ComPtr<ID2D1SolidColorBrush> icon_brush;

    D2D1_COLOR_F glow = accent;
    glow.a = sysmon_enabled_ ? 0.30f : 0.14f;
    ctx->CreateSolidColorBrush(glow, &glow_brush);
    ctx->CreateSolidColorBrush(accent, &dot_brush);
    ctx->CreateSolidColorBrush(theme::kTextPrimary, &text_brush);
    ctx->CreateSolidColorBrush(sysmon_enabled_ ? theme::kTextPrimary : theme::kTextMuted, &icon_brush);

    const float cy = h * 0.5f;
    ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(17.0f, cy), 7.5f, 7.5f), glow_brush.Get());
    ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(17.0f, cy), 4.0f, 4.0f), dot_brush.Get());

    const wchar_t* label = sysmon_enabled_ ? L"SYS: ON" : L"SYS: OFF";
    D2D1_RECT_F text_rc = D2D1::RectF(29.0f, 0.0f, w - 28.0f, h);
    ctx->DrawText(label, static_cast<UINT32>(wcslen(label)), fmt_text_.Get(), text_rc, text_brush.Get());

    // Minimal crisp power icon on the right
    const float ix = w - 16.0f;
    const float r = 5.5f;
    ctx->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(ix, cy), r, r), icon_brush.Get(), 1.4f);
    ComPtr<ID2D1SolidColorBrush> notch_brush;
    ctx->CreateSolidColorBrush(fill, &notch_brush);
    ctx->FillRectangle(D2D1::RectF(ix - 2.5f, cy - r - 2.0f, ix + 2.5f, cy - 1.0f), notch_brush.Get());
    ctx->DrawLine(D2D1::Point2F(ix, cy - r - 1.0f), D2D1::Point2F(ix, cy + 0.5f), icon_brush.Get(), 1.6f);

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
