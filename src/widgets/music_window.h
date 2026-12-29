#pragma once

#include "../audio/audio_engine.h"
#include "../audio/playlist.h"
#include "../core/config.h"
#include "../core/graphics.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace kaishon {

class MusicWindow {
public:
    bool Create(HINSTANCE hinst,
                GraphicsDevice& gfx,
                HudConfig& config,
                std::function<void()> on_save_config);
    void Destroy();

    HWND Hwnd() const { return hwnd_; }

    void SetSleeping(bool sleeping);
    void Reposition();

    void OpenFolderPicker();
    void RescanFolder();
    void CheckBackgroundTrackEnd();

private:
    enum class HitZone {
        None,
        FolderBtn,
        RescanBtn,
        SeekBar,
        ModeBtn,
        PrevBtn,
        PlayPauseBtn,
        NextBtn,
        MuteBtn,
        VolumeSlider
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam);

    void CreateTextFormats();
    void ComputeLayoutRects();
    HitZone HitTest(float x_dip, float y_dip) const;
    void UpdateTimerState();
    void OnAnimationTick();
    void LoadTrackAtIndex(int index, bool auto_play);
    void HandleTrackEnded();
    void Render();
    void DrawGlyphButton(ID2D1DeviceContext* ctx,
                         const wchar_t* glyph,
                         const D2D1_RECT_F& rc,
                         IDWriteTextFormat* fmt,
                         D2D1_COLOR_F color,
                         bool hovered,
                         float radius = 13.0f);

    HWND hwnd_ = nullptr;
    GraphicsDevice* gfx_ = nullptr;
    HudConfig* config_ = nullptr;
    std::function<void()> on_save_config_;
    WindowSurface surface_;

    AudioEngine engine_;
    PlaylistController playlist_;
    std::vector<std::wstring> tracks_;
    std::wstring current_title_;

    bool sleeping_ = false;
    bool timer_running_ = false;
    bool dragging_seek_ = false;
    bool dragging_volume_ = false;
    bool tracking_leave_ = false;
    HitZone hover_zone_ = HitZone::None;
    float dpi_scale_ = 1.0f;

    // Smooth visualizer state (28 bars + floating peak caps)
    std::array<float, kVisualizerBars> bar_levels_{};
    std::array<float, kVisualizerBars> peak_levels_{};
    std::array<float, kVisualizerBars> peak_hold_vel_{};

    // Layout rects in DIPs
    D2D1_RECT_F rc_title_{};
    D2D1_RECT_F rc_index_{};
    D2D1_RECT_F rc_folder_{};
    D2D1_RECT_F rc_rescan_{};
    D2D1_RECT_F rc_viz_{};
    D2D1_RECT_F rc_seek_{};
    D2D1_RECT_F rc_mode_{};
    D2D1_RECT_F rc_prev_{};
    D2D1_RECT_F rc_play_{};
    D2D1_RECT_F rc_next_{};
    D2D1_RECT_F rc_mute_{};
    D2D1_RECT_F rc_volume_{};

    ComPtr<IDWriteTextFormat> fmt_title_;
    ComPtr<IDWriteTextFormat> fmt_index_;
    ComPtr<IDWriteTextFormat> fmt_time_left_;
    ComPtr<IDWriteTextFormat> fmt_time_right_;
    ComPtr<IDWriteTextFormat> fmt_tooltip_;
    ComPtr<IDWriteTextFormat> fmt_icon_16_;
    ComPtr<IDWriteTextFormat> fmt_icon_20_;
};

} // namespace kaishon
