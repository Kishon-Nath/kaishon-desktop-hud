#include "sysmon_window.h"

#include "../core/config.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace kaishon {

namespace {
constexpr const wchar_t* kSysMonClass = L"KaishonHUD_SysMon";
constexpr UINT_PTR kTimerPoll = 1;
constexpr UINT kPollIntervalMs = 2000;
constexpr float kWidthDip = 440.0f;
constexpr float kHeightDip = 156.0f;
constexpr float kMarginDip = 16.0f;
} // namespace

bool SysMonWindow::Create(HINSTANCE hinst, GraphicsDevice& gfx) {
    gfx_ = &gfx;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kSysMonClass;
    RegisterClassExW(&wc);

    dpi_scale_ = GetWindowDpiScale(nullptr);
    const int w = static_cast<int>(std::lround(kWidthDip * dpi_scale_));
    const int h = static_cast<int>(std::lround(kHeightDip * dpi_scale_));

    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE,
        kSysMonClass,
        L"Kaishon System Monitor",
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

    CreateTextFormats();
    monitor_.Initialize();
    Reposition();
    return true;
}

void SysMonWindow::Destroy() {
    if (hwnd_ && timer_running_) {
        KillTimer(hwnd_, kTimerPoll);
        timer_running_ = false;
    }
    fmt_label_.Reset();
    fmt_pct_.Reset();
    fmt_extra_.Reset();
    fmt_proc_title_.Reset();
    fmt_proc_name_.Reset();
    fmt_proc_val_.Reset();
    monitor_.Shutdown();
    surface_.Shutdown();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    gfx_ = nullptr;
}

void SysMonWindow::CreateTextFormats() {
    if (!gfx_) return;
    gfx_->CreateTextFormat(gfx_->UiFontFamily(), 11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_label_);
    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 11.5f, DWRITE_FONT_WEIGHT_BOLD,
                           DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_pct_);
    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 9.5f, DWRITE_FONT_WEIGHT_NORMAL,
                           DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_extra_);
    gfx_->CreateTextFormat(gfx_->UiFontFamily(), 9.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, &fmt_proc_title_);
    gfx_->CreateTextFormat(gfx_->UiFontFamily(), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, &fmt_proc_name_);
    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 13.0f, DWRITE_FONT_WEIGHT_BOLD,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, &fmt_proc_val_);

    if (fmt_proc_name_ && gfx_->DWriteFactory()) {
        ComPtr<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(gfx_->DWriteFactory()->CreateEllipsisTrimmingSign(fmt_proc_name_.Get(), &ellipsis))) {
            DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            fmt_proc_name_->SetTrimming(&trim, ellipsis.Get());
        }
    }
}

void SysMonWindow::Reposition() {
    if (!hwnd_) return;
    dpi_scale_ = GetWindowDpiScale(hwnd_);
    HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);

    const int x = mi.rcMonitor.left + static_cast<int>(std::lround(kMarginDip * dpi_scale_));
    const int y = mi.rcMonitor.top + static_cast<int>(std::lround(kMarginDip * dpi_scale_));
    const int w = static_cast<int>(std::lround(kWidthDip * dpi_scale_));
    const int h = static_cast<int>(std::lround(kHeightDip * dpi_scale_));

    surface_.Resize(w, h, dpi_scale_);
    SetWindowPos(hwnd_, HWND_BOTTOM, x, y, w, h, SWP_NOACTIVATE);
}

void SysMonWindow::SetEnabled(bool enabled) {
    if (enabled_ == enabled && hwnd_) {
        UpdateTimerState();
        return;
    }
    enabled_ = enabled;
    if (!hwnd_) return;

    if (enabled_) {
        monitor_.ResetBaseline();
        monitor_.Sample();
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        SetWindowPos(hwnd_, HWND_BOTTOM, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        Render();
    } else {
        if (timer_running_) {
            KillTimer(hwnd_, kTimerPoll);
            timer_running_ = false;
        }
        ShowWindow(hwnd_, SW_HIDE);
    }
    UpdateTimerState();
}

void SysMonWindow::SetSleeping(bool sleeping) {
    if (sleeping_ == sleeping) return;
    sleeping_ = sleeping;
    if (!sleeping_ && enabled_) {
        monitor_.ResetBaseline();
        RefreshNow();
    }
    UpdateTimerState();
}

void SysMonWindow::UpdateTimerState() {
    if (!hwnd_) return;
    const bool should_run = enabled_ && !sleeping_;
    if (should_run && !timer_running_) {
        SetTimer(hwnd_, kTimerPoll, kPollIntervalMs, nullptr);
        timer_running_ = true;
    } else if (!should_run && timer_running_) {
        KillTimer(hwnd_, kTimerPoll);
        timer_running_ = false;
    }
}

void SysMonWindow::RefreshNow() {
    if (!enabled_ || !hwnd_) return;
    monitor_.Sample();
    Render();
}

void SysMonWindow::DrawGraphRow(ID2D1DeviceContext* ctx,
                                const D2D1_RECT_F& row_rect,
                                const wchar_t* label,
                                double pct,
                                const wchar_t* extra_text,
                                const std::array<float, kHistoryPoints>& history,
                                D2D1_COLOR_F accent) {
    ComPtr<ID2D1SolidColorBrush> text_primary;
    ComPtr<ID2D1SolidColorBrush> text_muted;
    ComPtr<ID2D1SolidColorBrush> accent_brush;
    ComPtr<ID2D1SolidColorBrush> fill_brush;
    ComPtr<ID2D1SolidColorBrush> bg_brush;
    ctx->CreateSolidColorBrush(theme::kTextPrimary, &text_primary);
    ctx->CreateSolidColorBrush(theme::kTextMuted, &text_muted);
    ctx->CreateSolidColorBrush(accent, &accent_brush);
    D2D1_COLOR_F area_color = accent;
    area_color.a = 0.18f;
    ctx->CreateSolidColorBrush(area_color, &fill_brush);
    ctx->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.04f), &bg_brush);

    const float header_h = 15.0f;
    D2D1_RECT_F label_rc = D2D1::RectF(row_rect.left, row_rect.top, row_rect.left + 44.0f, row_rect.top + header_h);
    ctx->DrawText(label, static_cast<UINT32>(wcslen(label)), fmt_label_.Get(), label_rc, text_muted.Get());

    if (extra_text && extra_text[0] != L'\0') {
        D2D1_RECT_F extra_rc = D2D1::RectF(row_rect.left + 44.0f, row_rect.top, row_rect.right - 44.0f, row_rect.top + header_h);
        ctx->DrawText(extra_text, static_cast<UINT32>(wcslen(extra_text)), fmt_extra_.Get(), extra_rc, text_muted.Get());
    }

    wchar_t pct_buf[16] = {};
    swprintf_s(pct_buf, L"%.0f%%", std::clamp(pct, 0.0, 100.0));
    D2D1_RECT_F pct_rc = D2D1::RectF(row_rect.right - 42.0f, row_rect.top, row_rect.right, row_rect.top + header_h);
    ctx->DrawText(pct_buf, static_cast<UINT32>(wcslen(pct_buf)), fmt_pct_.Get(), pct_rc, accent_brush.Get());

    const D2D1_RECT_F graph_rc = D2D1::RectF(row_rect.left, row_rect.top + header_h + 2.0f, row_rect.right, row_rect.bottom);
    D2D1_ROUNDED_RECT bg_rr = D2D1::RoundedRect(graph_rc, 5.0f, 5.0f);
    ctx->FillRoundedRectangle(&bg_rr, bg_brush.Get());

    const float gw = graph_rc.right - graph_rc.left;
    const float gh = graph_rc.bottom - graph_rc.top - 2.0f;
    if (gw <= 4.0f || gh <= 4.0f) {
        return;
    }

    ComPtr<ID2D1Layer> clip_layer;
    ComPtr<ID2D1RoundedRectangleGeometry> clip_geo;
    if (gfx_ && gfx_->D2DFactory() &&
        SUCCEEDED(gfx_->D2DFactory()->CreateRoundedRectangleGeometry(&bg_rr, &clip_geo))) {
        ctx->PushLayer(D2D1::LayerParameters(graph_rc, clip_geo.Get()), nullptr);
    }

    ComPtr<ID2D1PathGeometry> line_geo;
    ComPtr<ID2D1PathGeometry> area_geo;
    if (gfx_ && gfx_->D2DFactory() &&
        SUCCEEDED(gfx_->D2DFactory()->CreatePathGeometry(&line_geo)) &&
        SUCCEEDED(gfx_->D2DFactory()->CreatePathGeometry(&area_geo))) {
        ComPtr<ID2D1GeometrySink> line_sink;
        ComPtr<ID2D1GeometrySink> area_sink;
        if (SUCCEEDED(line_geo->Open(&line_sink)) && SUCCEEDED(area_geo->Open(&area_sink))) {
            const float step_x = gw / static_cast<float>(kHistoryPoints - 1);
            auto pt_y = [&](float val) {
                return (graph_rc.bottom - 1.0f) - (std::clamp(val, 0.0f, 100.0f) / 100.0f) * gh;
            };

            const D2D1_POINT_2F p0 = D2D1::Point2F(graph_rc.left, pt_y(history[0]));
            line_sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
            area_sink->BeginFigure(D2D1::Point2F(graph_rc.left, graph_rc.bottom), D2D1_FIGURE_BEGIN_FILLED);
            area_sink->AddLine(p0);

            for (size_t i = 1; i < kHistoryPoints; ++i) {
                const D2D1_POINT_2F pt = D2D1::Point2F(graph_rc.left + i * step_x, pt_y(history[i]));
                line_sink->AddLine(pt);
                area_sink->AddLine(pt);
            }

            area_sink->AddLine(D2D1::Point2F(graph_rc.right, graph_rc.bottom));
            area_sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            line_sink->EndFigure(D2D1_FIGURE_END_OPEN);

            line_sink->Close();
            area_sink->Close();

            ctx->FillGeometry(area_geo.Get(), fill_brush.Get());
            ctx->DrawGeometry(line_geo.Get(), accent_brush.Get(), 1.5f);
        }
    }

    if (clip_geo) {
        ctx->PopLayer();
    }
}

void SysMonWindow::Render() {
    ID2D1DeviceContext* ctx = surface_.BeginDraw();
    if (!ctx) return;

    const float w = surface_.WidthDip();
    const float h = surface_.HeightDip();
    DrawGlassPanel(ctx, D2D1::RectF(0, 0, w, h), theme::kRadiusPanel);

    const SystemSnapshot& snap = monitor_.Snapshot();

    // Left section: 3 stacked mini sparkline/area graphs (~244px inner width)
    const float pad = 12.0f;
    const float left_w = 240.0f;
    const float row_gap = 7.0f;
    const float row_h = (h - pad * 2.0f - row_gap * 2.0f) / 3.0f;

    wchar_t mem_extra[32] = {};
    swprintf_s(mem_extra, L"%.1f/%.1f GB", snap.mem_used_gb, snap.mem_total_gb);

    const D2D1_COLOR_F disk_color = snap.disk_pct >= 85.0 ? theme::kDiskCoral : theme::kDiskAmber;

    DrawGraphRow(ctx, D2D1::RectF(pad, pad, pad + left_w, pad + row_h),
                 L"CPU", snap.cpu_pct, nullptr, snap.cpu_history, theme::kCpuCyan);
    DrawGraphRow(ctx, D2D1::RectF(pad, pad + row_h + row_gap, pad + left_w, pad + row_h * 2.0f + row_gap),
                 L"MEM", snap.mem_pct, mem_extra, snap.mem_history, theme::kMemViolet);
    DrawGraphRow(ctx, D2D1::RectF(pad, pad + (row_h + row_gap) * 2.0f, pad + left_w, h - pad),
                 L"DISK", snap.disk_pct, nullptr, snap.disk_history, disk_color);

    // Subtle 1px vertical divider
    const float div_x = pad + left_w + 12.0f;
    ComPtr<ID2D1SolidColorBrush> div_brush;
    ctx->CreateSolidColorBrush(theme::kDivider, &div_brush);
    ctx->DrawLine(D2D1::Point2F(div_x, pad + 4.0f), D2D1::Point2F(div_x, h - pad - 4.0f), div_brush.Get(), 1.0f);

    // Right section: Top CPU & Top MEM consumers
    const float rx = div_x + 12.0f;
    const float rr = w - pad;

    ComPtr<ID2D1SolidColorBrush> muted_brush;
    ComPtr<ID2D1SolidColorBrush> primary_brush;
    ComPtr<ID2D1SolidColorBrush> cyan_brush;
    ComPtr<ID2D1SolidColorBrush> violet_brush;
    ctx->CreateSolidColorBrush(theme::kTextMuted, &muted_brush);
    ctx->CreateSolidColorBrush(theme::kTextPrimary, &primary_brush);
    ctx->CreateSolidColorBrush(theme::kCpuCyan, &cyan_brush);
    ctx->CreateSolidColorBrush(theme::kMemViolet, &violet_brush);

    // TOP CPU block
    const wchar_t* cpu_hdr = L"TOP CPU";
    ctx->DrawText(cpu_hdr, 7, fmt_proc_title_.Get(), D2D1::RectF(rx, pad + 4.0f, rr, pad + 18.0f), muted_brush.Get());
    std::wstring cpu_name = Utf8ToWide(snap.top_procs.top_cpu_name);
    ctx->DrawText(cpu_name.c_str(), static_cast<UINT32>(cpu_name.size()), fmt_proc_name_.Get(),
                  D2D1::RectF(rx, pad + 20.0f, rr, pad + 39.0f), primary_brush.Get());
    wchar_t cpu_val[32] = {};
    swprintf_s(cpu_val, L"%.1f%%", snap.top_procs.top_cpu_pct);
    ctx->DrawText(cpu_val, static_cast<UINT32>(wcslen(cpu_val)), fmt_proc_val_.Get(),
                  D2D1::RectF(rx, pad + 40.0f, rr, pad + 59.0f), cyan_brush.Get());

    // Subtle horizontal separator between Top CPU & Top MEM
    const float mid_y = h * 0.5f;
    ctx->DrawLine(D2D1::Point2F(rx, mid_y), D2D1::Point2F(rr, mid_y), div_brush.Get(), 1.0f);

    // TOP MEM block
    const wchar_t* mem_hdr = L"TOP MEM";
    ctx->DrawText(mem_hdr, 7, fmt_proc_title_.Get(), D2D1::RectF(rx, mid_y + 10.0f, rr, mid_y + 24.0f), muted_brush.Get());
    std::wstring mem_name = Utf8ToWide(snap.top_procs.top_mem_name);
    ctx->DrawText(mem_name.c_str(), static_cast<UINT32>(mem_name.size()), fmt_proc_name_.Get(),
                  D2D1::RectF(rx, mid_y + 26.0f, rr, mid_y + 45.0f), primary_brush.Get());
    std::wstring mem_val = Utf8ToWide(TopProcessCalculator::FormatBytes(snap.top_procs.top_mem_bytes));
    ctx->DrawText(mem_val.c_str(), static_cast<UINT32>(mem_val.size()), fmt_proc_val_.Get(),
                  D2D1::RectF(rx, mid_y + 46.0f, rr, mid_y + 65.0f), violet_brush.Get());

    surface_.EndDraw();
}

LRESULT CALLBACK SysMonWindow::WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    SysMonWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<SysMonWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<SysMonWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wparam, lparam);
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT SysMonWindow::HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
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
        case WM_TIMER:
            if (wparam == kTimerPoll && enabled_ && !sleeping_) {
                monitor_.Sample();
                Render();
                return 0;
            }
            break;
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            Reposition();
            if (enabled_) Render();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            BeginPaint(hwnd_, &ps);
            EndPaint(hwnd_, &ps);
            if (enabled_) Render();
            return 0;
        }
        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

} // namespace kaishon
