#pragma once

#include "../core/graphics.h"
#include "../telemetry/sys_monitor.h"

namespace kaishon {

class SysMonWindow {
public:
    bool Create(HINSTANCE hinst, GraphicsDevice& gfx);
    void Destroy();

    HWND Hwnd() const { return hwnd_; }

    void SetEnabled(bool enabled);
    bool IsEnabled() const { return enabled_; }

    void SetSleeping(bool sleeping);
    void Reposition();
    void RefreshNow();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam);

    void UpdateTimerState();
    void CreateTextFormats();
    void Render();
    void DrawGraphRow(ID2D1DeviceContext* ctx,
                      const D2D1_RECT_F& row_rect,
                      const wchar_t* label,
                      double pct,
                      const wchar_t* extra_text,
                      const std::array<float, kHistoryPoints>& history,
                      D2D1_COLOR_F accent);

    HWND hwnd_ = nullptr;
    GraphicsDevice* gfx_ = nullptr;
    WindowSurface surface_;
    SystemMonitor monitor_;

    bool enabled_ = true;
    bool sleeping_ = false;
    bool timer_running_ = false;
    float dpi_scale_ = 1.0f;

    ComPtr<IDWriteTextFormat> fmt_label_;
    ComPtr<IDWriteTextFormat> fmt_pct_;
    ComPtr<IDWriteTextFormat> fmt_extra_;
    ComPtr<IDWriteTextFormat> fmt_proc_title_;
    ComPtr<IDWriteTextFormat> fmt_proc_name_;
    ComPtr<IDWriteTextFormat> fmt_proc_val_;
};

} // namespace kaishon
