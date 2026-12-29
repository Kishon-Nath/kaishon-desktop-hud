#pragma once

#include "../core/config.h"
#include "../core/graphics.h"
#include "../core/icon_cache.h"
#include "dock_math.h"

#include <shellapi.h>

#include <functional>
#include <string>
#include <vector>

namespace kaishon {

class RightDockWindow {
public:
    bool Create(HINSTANCE hinst,
                GraphicsDevice& gfx,
                IconCache& icon_cache,
                HudConfig& config,
                std::function<void()> on_save_config);
    void Destroy();

    HWND Hwnd() const { return hwnd_; }

    void SetDockMode(DockZOrderMode mode);
    void SetSleeping(bool sleeping);
    void CheckEdgeReveal(const POINT& cursor, bool allow_reveal);
    void Reposition();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam);

    void SyncScalesFromConfig();
    void UpdateAnimationTimer();
    void StopAnimationTimer();
    void UpdateRegion(bool full_window);
    void SetTopmost(bool topmost);
    void OnAnimationTick();
    void Render();
    int HitTestIcon(float x_dip, float y_dip) const;
    void LaunchApp(size_t index);
    void AddAppFromPath(const std::wstring& raw_path);
    void PromptAddApp();
    void ShowContextMenu(int hit_index, POINT screen_pt);
    void HandleDropFiles(HDROP hdrop);

    HWND hwnd_ = nullptr;
    GraphicsDevice* gfx_ = nullptr;
    IconCache* icon_cache_ = nullptr;
    HudConfig* config_ = nullptr;
    std::function<void()> on_save_config_;
    WindowSurface surface_;
    ComPtr<IDWriteTextFormat> fmt_tooltip_;

    DockZOrderMode dock_mode_ = DockZOrderMode::EdgeAutoReveal;
    bool sleeping_ = false;
    bool raised_topmost_ = false;
    ULONGLONG leave_tick_ms_ = 0;

    bool hovered_ = false;
    bool tracking_leave_ = false;
    bool anim_timer_running_ = false;
    bool timer_period_active_ = false;
    bool full_region_ = false;
    float cursor_y_dip_ = -1000.0f;
    int hovered_index_ = -1;
    LARGE_INTEGER qpc_freq_{};
    LARGE_INTEGER last_qpc_{};
    float dpi_scale_ = 1.0f;

    std::vector<float> current_scales_;
    std::vector<float> target_scales_;
    std::vector<ULONGLONG> bounce_start_ms_;
    dock_math::DockLayout last_layout_;
    std::vector<D2D1_RECT_F> last_icon_rects_;

    RECT last_pill_px_ = {};
    RECT monitor_rc_ = {};
};

} // namespace kaishon
