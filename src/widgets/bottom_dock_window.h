#pragma once

#include "../core/config.h"
#include "../core/graphics.h"
#include "../core/icon_cache.h"
#include "dock_math.h"

#include <shellapi.h>

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace kaishon {

class BottomDockWindow {
public:
    bool Create(HINSTANCE hinst,
                GraphicsDevice& gfx,
                IconCache& icon_cache,
                HudConfig& config,
                std::function<void()> on_save_config);
    void Destroy();

    HWND Hwnd() const { return hwnd_; }
    void SetOwnWindows(const std::array<HWND, 5>& own_windows);

    void SetDockMode(DockZOrderMode mode);
    void SetCustomTaskbarActive(bool active, bool fullscreen_active);
    void SetSleeping(bool sleeping);
    void CheckEdgeReveal(const POINT& cursor, bool allow_reveal);
    void Reposition();
    void ScheduleWindowRefresh();

private:
    struct DockItem {
        bool pinned = false;
        std::wstring name;
        std::wstring exe_path;
        std::wstring norm_key;
        std::vector<HWND> windows;
        bool is_foreground = false;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    static void CALLBACK WinEventProc(HWINEVENTHOOK hook,
                                      DWORD event,
                                      HWND hwnd,
                                      LONG id_object,
                                      LONG id_child,
                                      DWORD event_thread,
                                      DWORD event_time);
    LRESULT HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam);

    void InstallHooks();
    void RemoveHooks();
    void RefreshRunningWindows();
    void UpdateAnimationTimer();
    void StopAnimationTimer();
    void UpdateRegion(bool full_window);
    void SetTopmost(bool topmost);
    void OnAnimationTick();
    void Render();
    int HitTestIcon(float x_dip, float y_dip) const;
    void ActivateOrLaunchItem(size_t index);
    void PinAppFromPath(const std::wstring& raw_path);
    void PromptAddApp();
    void ShowContextMenu(int hit_index, POINT screen_pt);
    void HandleDropFiles(HDROP hdrop);

    bool IsRealAppWindow(HWND hwnd) const;
    static std::wstring GetWindowExePath(HWND hwnd);
    static std::wstring GetWindowTitleText(HWND hwnd);
    static HICON GetWindowAppIcon(HWND hwnd);

    HWND hwnd_ = nullptr;
    GraphicsDevice* gfx_ = nullptr;
    IconCache* icon_cache_ = nullptr;
    HudConfig* config_ = nullptr;
    std::function<void()> on_save_config_;
    WindowSurface surface_;
    ComPtr<IDWriteTextFormat> fmt_tooltip_;

    std::array<HWND, 5> own_windows_{};
    HWND last_external_fg_hwnd_ = nullptr;
    DWORD self_pid_ = 0;

    HWINEVENTHOOK hook_obj_ = nullptr;
    HWINEVENTHOOK hook_fg_ = nullptr;
    HWINEVENTHOOK hook_name_ = nullptr;

    DockZOrderMode dock_mode_ = DockZOrderMode::EdgeAutoReveal;
    bool custom_taskbar_active_ = true;
    bool fullscreen_active_ = false;
    bool sleeping_ = false;
    bool raised_topmost_ = false;
    ULONGLONG leave_tick_ms_ = 0;

    bool hovered_ = false;
    bool tracking_leave_ = false;
    bool anim_timer_running_ = false;
    bool timer_period_active_ = false;
    bool reconcile_timer_running_ = false;
    bool refresh_debounce_active_ = false;
    bool full_region_ = false;
    float cursor_x_dip_ = -1000.0f;
    int hovered_index_ = -1;
    LARGE_INTEGER qpc_freq_{};
    LARGE_INTEGER last_qpc_{};
    float dpi_scale_ = 1.0f;

    std::vector<DockItem> items_;
    int pinned_count_ = 0;
    std::vector<float> current_scales_;
    std::vector<float> target_scales_;
    std::vector<ULONGLONG> bounce_start_ms_;
    dock_math::DockLayout last_layout_;
    std::vector<D2D1_RECT_F> last_icon_rects_;

    RECT last_pill_px_ = {};
    RECT monitor_rc_ = {};
};

} // namespace kaishon
