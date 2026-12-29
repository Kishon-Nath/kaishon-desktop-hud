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
constexpr float kWidthDip = 410.0f;
constexpr float kHeightDip = 136.0f;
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
    gfx_->CreateTextFormat(gfx_->UiFontFamily(), 10.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, &fmt_proc_title_);
    gfx_->CreateTextFormat(gfx_->UiFontFamily(), 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, &fmt_proc_name_, true);
    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 12.0f, DWRITE_FONT_WEIGHT_BOLD,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, &fmt_proc_val_);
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
    IDWriteFactory* dwrite = gfx_ ? gfx_->DWriteFactory() : nullptr;

    const float header_h = 15.0f;
    D2D1_RECT_F label_rc = D2D1::RectF(row_rect.left, row_rect.top, row_rect.left + 44.0f, row_rect.top + header_h);
    DrawShadowedText(ctx, dwrite, label, static_cast<uint32_t>(wcslen(label)),
                     fmt_label_.Get(), label_rc, theme::kTextSecondary, false);

    if (extra_text && extra_text[0] != L'\0') {
        D2D1_RECT_F extra_rc = D2D1::RectF(row_rect.left + 42.0f, row_rect.top, row_rect.right - 42.0f, row_rect.top + header_h);
        DrawShadowedText(ctx, dwrite, extra_text, static_cast<uint32_t>(wcslen(extra_text)),
                         fmt_extra_.Get(), extra_rc, theme::kTextSecondary, false);
    }

    wchar_t pct_buf[16] = {};
    swprintf_s(pct_buf, L"%.0f%%", std::clamp(pct, 0.0, 100.0));
    D2D1_RECT_F pct_rc = D2D1::RectF(row_rect.right - 42.0f, row_rect.top, row_rect.right, row_rect.top + header_h);
    DrawShadowedText(ctx, dwrite, pct_buf, static_cast<uint32_t>(wcslen(pct_buf)),
                     fmt_pct_.Get(), pct_rc, accent, false);

    // Open floating sparkline — ZERO background box! Only a subtle 1px bottom baseline.
    const float graph_top = row_rect.top + header_h + 2.0f;
    const float graph_bottom = row_rect.bottom;
    const float gw = row_rect.right - row_rect.left;
    const float gh = graph_bottom - graph_top - 2.0f;
    if (gw <= 4.0f || gh <= 4.0f) {
        return;
    }

    // Subtle 1px shadowed baseline
    DrawShadowedLine(ctx,
                     D2D1::Point2F(row_rect.left, graph_bottom),
                     D2D1::Point2F(row_rect.right, graph_bottom),
                     theme::kHairline,
                     1.0f);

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
                return (graph_bottom - 1.0f) - (std::clamp(val, 0.0f, 100.0f) / 100.0f) * gh;
            };

            const D2D1_POINT_2F p0 = D2D1::Point2F(row_rect.left, pt_y(history[0]));
            line_sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
            area_sink->BeginFigure(D2D1::Point2F(row_rect.left, graph_bottom), D2D1_FIGURE_BEGIN_FILLED);
            area_sink->AddLine(p0);

            for (size_t i = 1; i < kHistoryPoints; ++i) {
                const D2D1_POINT_2F pt = D2D1::Point2F(row_rect.left + i * step_x, pt_y(history[i]));
                line_sink->AddLine(pt);
                area_sink->AddLine(pt);
            }

            area_sink->AddLine(D2D1::Point2F(row_rect.right, graph_bottom));
            area_sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            line_sink->EndFigure(D2D1_FIGURE_END_OPEN);

            line_sink->Close();
            area_sink->Close();

            // Vertical gradient fill fading from 25% accent alpha at top to 0% at baseline.
            D2D1_COLOR_F top_col = accent;
            top_col.a = 0.25f;
            D2D1_COLOR_F bot_col = accent;
            bot_col.a = 0.0f;
            D2D1_GRADIENT_STOP stops[2] = {
                {0.0f, top_col},
                {1.0f, bot_col}
            };
            ComPtr<ID2D1GradientStopCollection> stop_col;
            ComPtr<ID2D1LinearGradientBrush> area_brush;
            if (SUCCEEDED(ctx->CreateGradientStopCollection(stops, 2, &stop_col)) &&
                SUCCEEDED(ctx->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, graph_top), D2D1::Point2F(0, graph_bottom)),
                    stop_col.Get(), &area_brush))) {
                ctx->FillGeometry(area_geo.Get(), area_brush.Get());
            }

            DrawShadowedPath(ctx, line_geo.Get(), accent, 1.6f);
        }
    }
}

void SysMonWindow::Render() {
    ID2D1DeviceContext* ctx = surface_.BeginDraw();
    if (!ctx) return;

    const float w = surface_.WidthDip();
    const float h = surface_.HeightDip();
    IDWriteFactory* dwrite = gfx_ ? gfx_->DWriteFactory() : nullptr;

    // 100% TRUE TRANSPARENCY: zero panel fill, zero panel border!
    const SystemSnapshot& snap = monitor_.Snapshot();

    const float pad = 4.0f;
    const float left_w = 236.0f;
    const float row_gap = 9.0f;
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

    // Subtle 1px vertical translucent hairline
    const float div_x = pad + left_w + 13.0f;
    DrawShadowedLine(ctx,
                     D2D1::Point2F(div_x, pad + 6.0f),
                     D2D1::Point2F(div_x, h - pad - 6.0f),
                     theme::kDivider,
                     1.0f);

    // Right column: Grouped TOP CPU & TOP MEM consumers
    const float rx = div_x + 12.0f;
    const float rr = w - pad;

    const wchar_t* cpu_hdr = L"TOP CPU";
    DrawShadowedText(ctx, dwrite, cpu_hdr, 7, fmt_proc_title_.Get(),
                     D2D1::RectF(rx, pad + 4.0f, rr, pad + 18.0f), theme::kTextHeader, false);
    std::wstring cpu_name = Utf8ToWide(snap.top_procs.top_cpu_name);
    DrawShadowedText(ctx, dwrite, cpu_name.c_str(), static_cast<uint32_t>(cpu_name.size()), fmt_proc_name_.Get(),
                     D2D1::RectF(rx, pad + 19.0f, rr, pad + 38.0f), theme::kTextPrimary, true);
    wchar_t cpu_val[32] = {};
    swprintf_s(cpu_val, L"%.1f%%", snap.top_procs.top_cpu_pct);
    DrawShadowedText(ctx, dwrite, cpu_val, static_cast<uint32_t>(wcslen(cpu_val)), fmt_proc_val_.Get(),
                     D2D1::RectF(rx, pad + 39.0f, rr, pad + 56.0f), theme::kCpuCyan, false);

    // Subtle horizontal hairline divider
    const float mid_y = h * 0.5f;
    DrawShadowedLine(ctx, D2D1::Point2F(rx, mid_y), D2D1::Point2F(rr, mid_y), theme::kDivider, 1.0f);

    const wchar_t* mem_hdr = L"TOP MEM";
    DrawShadowedText(ctx, dwrite, mem_hdr, 7, fmt_proc_title_.Get(),
                     D2D1::RectF(rx, mid_y + 7.0f, rr, mid_y + 21.0f), theme::kTextHeader, false);
    std::wstring mem_name = Utf8ToWide(snap.top_procs.top_mem_name);
    DrawShadowedText(ctx, dwrite, mem_name.c_str(), static_cast<uint32_t>(mem_name.size()), fmt_proc_name_.Get(),
                     D2D1::RectF(rx, mid_y + 22.0f, rr, mid_y + 41.0f), theme::kTextPrimary, true);
    std::wstring mem_val = Utf8ToWide(TopProcessCalculator::FormatBytes(snap.top_procs.top_mem_bytes));
    DrawShadowedText(ctx, dwrite, mem_val.c_str(), static_cast<uint32_t>(mem_val.size()), fmt_proc_val_.Get(),
                     D2D1::RectF(rx, mid_y + 42.0f, rr, mid_y + 59.0f), theme::kMemViolet, false);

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
