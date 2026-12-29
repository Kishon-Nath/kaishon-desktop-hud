#pragma once

#include "../core/graphics.h"

#include <functional>

namespace kaishon {

class ToggleWindow {
public:
    bool Create(HINSTANCE hinst, GraphicsDevice& gfx, std::function<void()> on_toggle);
    void Destroy();

    HWND Hwnd() const { return hwnd_; }

    void SetState(bool sysmon_enabled);
    void Reposition();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam);

    void Render();

    HWND hwnd_ = nullptr;
    GraphicsDevice* gfx_ = nullptr;
    WindowSurface surface_;
    ComPtr<IDWriteTextFormat> fmt_text_;
    ComPtr<IDWriteTextFormat> fmt_icon_;

    std::function<void()> on_toggle_;
    bool sysmon_enabled_ = true;
    bool hovered_ = false;
    bool tracking_leave_ = false;
    float dpi_scale_ = 1.0f;
};

} // namespace kaishon
