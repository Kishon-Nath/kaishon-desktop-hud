#include "music_window.h"

#include <shobjidl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <filesystem>

namespace kaishon {

namespace {
constexpr const wchar_t* kMusicClass = L"KaishonHUD_Music";
constexpr UINT_PTR kTimerViz = 2;
constexpr UINT kVizIntervalMs = 33; // 30 FPS
constexpr float kWidthDip = 330.0f;
constexpr float kHeightDip = 132.0f;
constexpr float kMarginDip = 16.0f;

bool IsSupportedAudioExt(const std::wstring& ext_raw) {
    std::wstring ext = ext_raw;
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return ext == L".mp3" || ext == L".wav" || ext == L".flac";
}

bool PointInRect(float x, float y, const D2D1_RECT_F& r) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

std::wstring FormatTimeMMSS(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) {
        seconds = 0.0;
    }
    const int total = static_cast<int>(seconds);
    const int mins = total / 60;
    const int secs = total % 60;
    wchar_t buf[16] = {};
    swprintf_s(buf, L"%02d:%02d", mins, secs);
    return buf;
}

const wchar_t* ModeGlyph(PlaybackMode mode) {
    switch (mode) {
        case PlaybackMode::Sequence: return glyphs::kSequence;
        case PlaybackMode::LoopAll:  return glyphs::kRepeatAll;
        case PlaybackMode::LoopOne:  return glyphs::kRepeatOne;
        case PlaybackMode::Shuffle:  return glyphs::kShuffle;
        case PlaybackMode::Random:   return glyphs::kRandom;
    }
    return glyphs::kRepeatAll;
}
} // namespace

bool MusicWindow::Create(HINSTANCE hinst,
                         GraphicsDevice& gfx,
                         HudConfig& config,
                         std::function<void()> on_save_config) {
    gfx_ = &gfx;
    config_ = &config;
    on_save_config_ = std::move(on_save_config);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kMusicClass;
    RegisterClassExW(&wc);

    dpi_scale_ = GetWindowDpiScale(nullptr);
    const int w = static_cast<int>(std::lround(kWidthDip * dpi_scale_));
    const int h = static_cast<int>(std::lround(kHeightDip * dpi_scale_));

    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE,
        kMusicClass,
        L"Kaishon Music Player",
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
    ComputeLayoutRects();

    engine_.Initialize();
    engine_.SetVolume(config_->music_volume);
    engine_.SetMuted(config_->music_muted);
    playlist_.SetMode(PlaybackModeFromString(config_->music_playback_mode));

    if (!config_->music_folder.empty()) {
        RescanFolder();
    } else {
        current_title_ = L"Choose Music Folder";
    }

    Reposition();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    Render();
    return true;
}

void MusicWindow::Destroy() {
    if (hwnd_ && timer_running_) {
        KillTimer(hwnd_, kTimerViz);
        timer_running_ = false;
    }
    engine_.Shutdown();
    fmt_title_.Reset();
    fmt_index_.Reset();
    fmt_time_left_.Reset();
    fmt_time_right_.Reset();
    fmt_tooltip_.Reset();
    fmt_icon_16_.Reset();
    fmt_icon_20_.Reset();
    surface_.Shutdown();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    gfx_ = nullptr;
}

void MusicWindow::CreateTextFormats() {
    if (!gfx_) return;
    gfx_->CreateTextFormat(gfx_->UiFontFamily(), 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_title_, true);
    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 10.0f, DWRITE_FONT_WEIGHT_NORMAL,
                           DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_index_);
    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 9.5f, DWRITE_FONT_WEIGHT_NORMAL,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_time_left_);
    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 9.5f, DWRITE_FONT_WEIGHT_NORMAL,
                           DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_time_right_);
    gfx_->CreateTextFormat(gfx_->UiFontFamily(), 10.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                           DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_tooltip_);
    gfx_->CreateTextFormat(gfx_->IconFontFamily(), 16.0f, DWRITE_FONT_WEIGHT_NORMAL,
                           DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_icon_16_);
    gfx_->CreateTextFormat(gfx_->IconFontFamily(), 20.0f, DWRITE_FONT_WEIGHT_NORMAL,
                           DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_icon_20_);
}

void MusicWindow::ComputeLayoutRects() {
    const float w = kWidthDip;
    const float pad = 6.0f;

    // Row 1: Header
    rc_rescan_ = D2D1::RectF(w - pad - 26.0f, 2.0f, w - pad, 28.0f);
    rc_folder_ = D2D1::RectF(rc_rescan_.left - 28.0f, 2.0f, rc_rescan_.left - 2.0f, 28.0f);
    rc_index_  = D2D1::RectF(rc_folder_.left - 46.0f, 2.0f, rc_folder_.left - 4.0f, 28.0f);
    rc_title_  = D2D1::RectF(pad, 2.0f, rc_folder_.left - 6.0f, 28.0f);

    // Row 2: Live Visualizer (~318x42)
    rc_viz_ = D2D1::RectF(pad, 31.0f, w - pad, 73.0f);

    // Row 3: Seek Bar + MM:SS below
    rc_seek_ = D2D1::RectF(pad, 75.0f, w - pad, 87.0f);

    // Row 4: Controls + Volume
    const float cy = 112.0f;
    rc_mode_   = D2D1::RectF(pad, cy - 14.0f, pad + 28.0f, cy + 14.0f);
    rc_prev_   = D2D1::RectF(rc_mode_.right + 6.0f, cy - 14.0f, rc_mode_.right + 34.0f, cy + 14.0f);
    rc_play_   = D2D1::RectF(rc_prev_.right + 6.0f, cy - 16.0f, rc_prev_.right + 38.0f, cy + 16.0f);
    rc_next_   = D2D1::RectF(rc_play_.right + 6.0f, cy - 14.0f, rc_play_.right + 34.0f, cy + 14.0f);
    rc_mute_   = D2D1::RectF(w - pad - 112.0f, cy - 14.0f, w - pad - 84.0f, cy + 14.0f);
    rc_volume_ = D2D1::RectF(rc_mute_.right + 4.0f, cy - 12.0f, w - pad, cy + 12.0f);
}

void MusicWindow::Reposition() {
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

    const int x = mi.rcMonitor.left + margin;
    const int y = work.bottom - h - margin;

    surface_.Resize(w, h, dpi_scale_);
    SetWindowPos(hwnd_, HWND_BOTTOM, x, y, w, h, SWP_NOACTIVATE);
}

void MusicWindow::SetSleeping(bool sleeping) {
    if (sleeping_ == sleeping) return;
    sleeping_ = sleeping;
    UpdateTimerState();
    if (!sleeping_) {
        Render();
    }
}

void MusicWindow::UpdateTimerState() {
    if (!hwnd_) return;
    bool any_bar_active = false;
    for (size_t i = 0; i < kVisualizerBars; ++i) {
        if (bar_levels_[i] > 0.005f || peak_levels_[i] > 0.005f) {
            any_bar_active = true;
            break;
        }
    }

    const bool should_run = !sleeping_ && (engine_.IsPlaying() || any_bar_active);
    if (should_run && !timer_running_) {
        SetTimer(hwnd_, kTimerViz, kVizIntervalMs, nullptr);
        timer_running_ = true;
    } else if (!should_run && timer_running_) {
        KillTimer(hwnd_, kTimerViz);
        timer_running_ = false;
    }
}

void MusicWindow::RescanFolder() {
    tracks_.clear();
    if (!config_ || config_->music_folder.empty()) {
        playlist_.SetTrackCount(0);
        current_title_ = L"Choose Music Folder";
        Render();
        return;
    }

    std::wstring folder = Utf8ToWide(config_->music_folder);
    try {
        std::filesystem::path root(folder);
        if (std::filesystem::exists(root) && std::filesystem::is_directory(root)) {
            std::error_code ec;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(
                     root, std::filesystem::directory_options::skip_permission_denied, ec)) {
                if (ec) break;
                if (entry.is_regular_file(ec) && IsSupportedAudioExt(entry.path().extension().wstring())) {
                    tracks_.push_back(entry.path().wstring());
                }
            }
        }
    } catch (...) {
    }

    std::sort(tracks_.begin(), tracks_.end(), [](const std::wstring& a, const std::wstring& b) {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    });

    if (tracks_.empty()) {
        engine_.UnloadTrack();
        playlist_.SetTrackCount(0);
        current_title_ = L"No MP3 / WAV / FLAC found";
        UpdateTimerState();
        Render();
        return;
    }

    int restore_idx = 0;
    if (!config_->music_last_track.empty()) {
        std::wstring last_w = Utf8ToWide(config_->music_last_track);
        for (size_t i = 0; i < tracks_.size(); ++i) {
            if (_wcsicmp(tracks_[i].c_str(), last_w.c_str()) == 0) {
                restore_idx = static_cast<int>(i);
                break;
            }
        }
    }

    playlist_.SetTrackCount(tracks_.size(), restore_idx);
    LoadTrackAtIndex(playlist_.CurrentIndex(), false);
}

void MusicWindow::LoadTrackAtIndex(int index, bool auto_play) {
    if (tracks_.empty() || index < 0 || index >= static_cast<int>(tracks_.size())) {
        engine_.UnloadTrack();
        UpdateTimerState();
        Render();
        return;
    }

    const int attempts = static_cast<int>(tracks_.size());
    int cur = index;
    for (int i = 0; i < attempts; ++i) {
        const std::wstring& path = tracks_[static_cast<size_t>(cur)];
        if (engine_.LoadTrack(path, auto_play)) {
            playlist_.SelectIndex(cur);
            try {
                current_title_ = std::filesystem::path(path).stem().wstring();
            } catch (...) {
                current_title_ = path;
            }
            if (config_) {
                config_->music_last_track = WideToUtf8(path);
                if (on_save_config_) on_save_config_();
            }
            UpdateTimerState();
            Render();
            return;
        }
        cur = (cur + 1) % attempts;
    }

    engine_.UnloadTrack();
    current_title_ = L"Unable to decode audio files";
    UpdateTimerState();
    Render();
}

void MusicWindow::HandleTrackEnded() {
    if (tracks_.empty()) return;
    int next_idx = playlist_.Next(true);
    if (next_idx < 0) {
        engine_.SeekToRatio(0.0f);
        UpdateTimerState();
        Render();
        return;
    }
    LoadTrackAtIndex(next_idx, true);
}

void MusicWindow::CheckBackgroundTrackEnd() {
    if (engine_.ConsumeTrackEnded()) {
        HandleTrackEnded();
    }
}

void MusicWindow::OpenFolderPicker() {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog)))) {
        return;
    }

    DWORD opts = 0;
    dialog->GetOptions(&opts);
    dialog->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"Select Music Folder (MP3 / WAV / FLAC)");

    if (config_ && !config_->music_folder.empty()) {
        std::wstring initial = Utf8ToWide(config_->music_folder);
        ComPtr<IShellItem> folder_item;
        if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&folder_item)))) {
            dialog->SetFolder(folder_item.Get());
        }
    }

    if (SUCCEEDED(dialog->Show(nullptr))) {
        ComPtr<IShellItem> result;
        if (SUCCEEDED(dialog->GetResult(&result))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                if (config_) {
                    config_->music_folder = WideToUtf8(path);
                    config_->music_last_track.clear();
                    if (on_save_config_) on_save_config_();
                }
                CoTaskMemFree(path);
                RescanFolder();
            }
        }
    }
}

void MusicWindow::OnAnimationTick() {
    if (engine_.ConsumeTrackEnded()) {
        HandleTrackEnded();
        return;
    }

    std::array<float, kVisualizerBars> targets{};
    if (engine_.IsPlaying()) {
        engine_.ComputeVisualizerBands(targets);
    }

    constexpr float kAttack = 0.55f;
    constexpr float kDecay = 0.14f;

    for (size_t i = 0; i < kVisualizerBars; ++i) {
        const float t = targets[i];
        if (t > bar_levels_[i]) {
            bar_levels_[i] += (t - bar_levels_[i]) * kAttack;
        } else {
            bar_levels_[i] += (t - bar_levels_[i]) * kDecay;
            if (bar_levels_[i] < 0.004f) bar_levels_[i] = 0.0f;
        }

        if (bar_levels_[i] >= peak_levels_[i]) {
            peak_levels_[i] = bar_levels_[i];
            peak_hold_vel_[i] = 0.0f;
        } else {
            peak_hold_vel_[i] += 0.0035f;
            peak_levels_[i] -= peak_hold_vel_[i];
            if (peak_levels_[i] < 0.004f) peak_levels_[i] = 0.0f;
        }
    }

    Render();
    UpdateTimerState();
}

MusicWindow::HitZone MusicWindow::HitTest(float x, float y) const {
    if (PointInRect(x, y, rc_folder_)) return HitZone::FolderBtn;
    if (PointInRect(x, y, rc_rescan_)) return HitZone::RescanBtn;
    if (PointInRect(x, y, rc_seek_))   return HitZone::SeekBar;
    if (PointInRect(x, y, rc_mode_))   return HitZone::ModeBtn;
    if (PointInRect(x, y, rc_prev_))   return HitZone::PrevBtn;
    if (PointInRect(x, y, rc_play_))   return HitZone::PlayPauseBtn;
    if (PointInRect(x, y, rc_next_))   return HitZone::NextBtn;
    if (PointInRect(x, y, rc_mute_))   return HitZone::MuteBtn;
    if (PointInRect(x, y, rc_volume_)) return HitZone::VolumeSlider;
    return HitZone::None;
}

void MusicWindow::DrawGlyphButton(ID2D1DeviceContext* ctx,
                                  const wchar_t* glyph,
                                  const D2D1_RECT_F& rc,
                                  IDWriteTextFormat* fmt,
                                  D2D1_COLOR_F color,
                                  bool hovered,
                                  float radius) {
    if (hovered) {
        DrawHoverHighlight(ctx, rc, radius);
    }
    IDWriteFactory* dwrite = gfx_ ? gfx_->DWriteFactory() : nullptr;
    DrawShadowedText(ctx, dwrite, glyph, 1, fmt, rc, color, false);
}

void MusicWindow::Render() {
    ID2D1DeviceContext* ctx = surface_.BeginDraw();
    if (!ctx) return;

    IDWriteFactory* dwrite = gfx_ ? gfx_->DWriteFactory() : nullptr;

    // 100% TRUE TRANSPARENCY: zero panel fill, zero panel border!

    // Row 1: Header (ellipsis-trimmed title + optional track index + Fluent Folder & Rescan buttons)
    const D2D1_RECT_F title_rc = tracks_.empty()
                                     ? rc_title_
                                     : D2D1::RectF(rc_title_.left, rc_title_.top, rc_index_.left - 4.0f, rc_title_.bottom);
    DrawShadowedText(ctx, dwrite, current_title_.c_str(), static_cast<uint32_t>(current_title_.size()),
                     fmt_title_.Get(), title_rc,
                     tracks_.empty() ? theme::kTextSecondary : theme::kTextPrimary, true);

    if (!tracks_.empty()) {
        wchar_t idx_buf[24] = {};
        swprintf_s(idx_buf, L"%02d/%02d", playlist_.CurrentIndex() + 1, static_cast<int>(tracks_.size()));
        DrawShadowedText(ctx, dwrite, idx_buf, static_cast<uint32_t>(wcslen(idx_buf)),
                         fmt_index_.Get(), rc_index_, theme::kTextSecondary, false);
    }

    DrawGlyphButton(ctx, glyphs::kFolder, rc_folder_, fmt_icon_16_.Get(),
                    hover_zone_ == HitZone::FolderBtn ? theme::kTextPrimary : theme::kTextSecondary,
                    hover_zone_ == HitZone::FolderBtn, 8.0f);
    DrawGlyphButton(ctx, glyphs::kRescan, rc_rescan_, fmt_icon_16_.Get(),
                    hover_zone_ == HitZone::RescanBtn ? theme::kTextPrimary : theme::kTextSecondary,
                    hover_zone_ == HitZone::RescanBtn, 8.0f);

    // Row 2: Live Visualizer (28 rounded bars when active; clean single 1.5px hairline when paused/empty!)
    bool any_bar_active = false;
    for (size_t i = 0; i < kVisualizerBars; ++i) {
        if (bar_levels_[i] > 0.005f || peak_levels_[i] > 0.005f) {
            any_bar_active = true;
            break;
        }
    }

    const float base_y = rc_viz_.bottom - 2.0f;
    if (!engine_.IsPlaying() && !any_bar_active) {
        DrawShadowedLine(ctx,
                         D2D1::Point2F(rc_viz_.left, base_y),
                         D2D1::Point2F(rc_viz_.right, base_y),
                         theme::kPausedLine,
                         1.5f);
    } else {
        const float vw = rc_viz_.right - rc_viz_.left;
        const float vh = (rc_viz_.bottom - rc_viz_.top) - 4.0f;
        const float bar_gap = 3.0f;
        const float bar_w = (vw - bar_gap * static_cast<float>(kVisualizerBars - 1)) / static_cast<float>(kVisualizerBars);

        D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, theme::kCpuCyan},
            {1.0f, theme::kVizTop}
        };
        ComPtr<ID2D1GradientStopCollection> stop_col;
        ComPtr<ID2D1LinearGradientBrush> bar_brush;
        if (SUCCEEDED(ctx->CreateGradientStopCollection(stops, 2, &stop_col))) {
            ctx->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, base_y), D2D1::Point2F(0, rc_viz_.top)),
                stop_col.Get(),
                &bar_brush);
        }
        ComPtr<ID2D1SolidColorBrush> shadow_brush;
        ComPtr<ID2D1SolidColorBrush> peak_brush;
        ComPtr<ID2D1SolidColorBrush> cyan_brush;
        ctx->CreateSolidColorBrush(theme::kShadowPath, &shadow_brush);
        ctx->CreateSolidColorBrush(theme::kVizPeak, &peak_brush);
        ctx->CreateSolidColorBrush(theme::kCpuCyan, &cyan_brush);

        for (size_t i = 0; i < kVisualizerBars; ++i) {
            const float bx = rc_viz_.left + i * (bar_w + bar_gap);
            const float level = std::clamp(bar_levels_[i], 0.0f, 1.0f);
            const float bh = std::max(2.0f, level * vh);
            D2D1_RECT_F bar_rc = D2D1::RectF(bx, base_y - bh, bx + bar_w, base_y);
            D2D1_RECT_F sh_rc = D2D1::RectF(bx + 0.5f, base_y - bh + 1.5f, bx + bar_w + 0.5f, base_y + 1.5f);

            if (shadow_brush) {
                ctx->FillRoundedRectangle(D2D1::RoundedRect(sh_rc, 3.0f, 3.0f), shadow_brush.Get());
            }
            if (bar_brush) {
                ctx->FillRoundedRectangle(D2D1::RoundedRect(bar_rc, 3.0f, 3.0f), bar_brush.Get());
            } else if (cyan_brush) {
                ctx->FillRoundedRectangle(D2D1::RoundedRect(bar_rc, 3.0f, 3.0f), cyan_brush.Get());
            }

            const float peak = std::clamp(peak_levels_[i], 0.0f, 1.0f);
            if (peak > 0.02f && peak_brush) {
                const float py = base_y - peak * vh;
                ctx->FillRectangle(D2D1::RectF(bx, py - 2.0f, bx + bar_w, py), peak_brush.Get());
            }
        }
    }

    // Row 3: Thin glowing seek bar (3px resting, 5px + glowing thumb on hover) + MM:SS below
    const bool seek_hot = (hover_zone_ == HitZone::SeekBar || dragging_seek_);
    const float track_h = seek_hot ? 5.0f : 3.0f;
    const float seek_cy = (rc_seek_.top + rc_seek_.bottom) * 0.5f;
    const float ratio = engine_.ProgressRatio();
    D2D1_RECT_F bg_seek = D2D1::RectF(rc_seek_.left, seek_cy - track_h * 0.5f, rc_seek_.right, seek_cy + track_h * 0.5f);
    D2D1_RECT_F sh_seek = D2D1::RectF(bg_seek.left, bg_seek.top + 1.2f, bg_seek.right, bg_seek.bottom + 1.2f);
    DrawRoundedRectFill(ctx, sh_seek, track_h * 0.5f, theme::kShadowPath);
    DrawRoundedRectFill(ctx, bg_seek, track_h * 0.5f, theme::kHairline);

    const float fill_x = bg_seek.left + (bg_seek.right - bg_seek.left) * ratio;
    if (fill_x > bg_seek.left) {
        D2D1_RECT_F fg_seek = D2D1::RectF(bg_seek.left, bg_seek.top, fill_x, bg_seek.bottom);
        DrawRoundedRectFill(ctx, fg_seek, track_h * 0.5f, theme::kCpuCyan);
    }
    if (seek_hot) {
        ComPtr<ID2D1SolidColorBrush> glow_thumb;
        ComPtr<ID2D1SolidColorBrush> thumb;
        D2D1_COLOR_F gc = theme::kCpuCyan;
        gc.a = 0.40f;
        ctx->CreateSolidColorBrush(gc, &glow_thumb);
        ctx->CreateSolidColorBrush(theme::kTextPrimary, &thumb);
        if (glow_thumb) ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fill_x, seek_cy), 8.0f, 8.0f), glow_thumb.Get());
        if (thumb) ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fill_x, seek_cy), 4.5f, 4.5f), thumb.Get());
    }

    const std::wstring cur_str = FormatTimeMMSS(engine_.CurrentSeconds());
    const std::wstring tot_str = FormatTimeMMSS(engine_.TotalSeconds());
    DrawShadowedText(ctx, dwrite, cur_str.c_str(), static_cast<uint32_t>(cur_str.size()), fmt_time_left_.Get(),
                     D2D1::RectF(rc_seek_.left, seek_cy + 4.0f, rc_seek_.left + 48.0f, seek_cy + 17.0f),
                     theme::kTextSecondary, false);
    DrawShadowedText(ctx, dwrite, tot_str.c_str(), static_cast<uint32_t>(tot_str.size()), fmt_time_right_.Get(),
                     D2D1::RectF(rc_seek_.right - 48.0f, seek_cy + 4.0f, rc_seek_.right, seek_cy + 17.0f),
                     theme::kTextSecondary, false);

    // Row 4: Native Segoe Fluent Icons controls + sleek volume slider
    DrawGlyphButton(ctx, ModeGlyph(playlist_.Mode()), rc_mode_, fmt_icon_16_.Get(),
                    playlist_.Mode() == PlaybackMode::Sequence ? theme::kTextSecondary : theme::kCpuCyan,
                    hover_zone_ == HitZone::ModeBtn, 8.0f);
    DrawGlyphButton(ctx, glyphs::kPrev, rc_prev_, fmt_icon_16_.Get(),
                    theme::kTextPrimary, hover_zone_ == HitZone::PrevBtn, 14.0f);

    // Play/Pause with subtle glowing ring on hover
    if (hover_zone_ == HitZone::PlayPauseBtn) {
        const float pcx = (rc_play_.left + rc_play_.right) * 0.5f;
        const float pcy = (rc_play_.top + rc_play_.bottom) * 0.5f;
        ComPtr<ID2D1SolidColorBrush> ring;
        D2D1_COLOR_F rc_col = theme::kCpuCyan;
        rc_col.a = 0.65f;
        ctx->CreateSolidColorBrush(rc_col, &ring);
        DrawHoverHighlight(ctx, rc_play_, 16.0f);
        if (ring) ctx->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(pcx, pcy), 15.5f, 15.5f), ring.Get(), 1.4f);
    }
    DrawShadowedText(ctx, dwrite, engine_.IsPlaying() ? glyphs::kPause : glyphs::kPlay, 1,
                     fmt_icon_20_.Get(), rc_play_, theme::kTextPrimary, false);

    DrawGlyphButton(ctx, glyphs::kNext, rc_next_, fmt_icon_16_.Get(),
                    theme::kTextPrimary, hover_zone_ == HitZone::NextBtn, 14.0f);

    const bool is_muted = engine_.IsMuted() || engine_.Volume() <= 0.001f;
    DrawGlyphButton(ctx, is_muted ? glyphs::kMute : glyphs::kVolume, rc_mute_, fmt_icon_16_.Get(),
                    is_muted ? theme::kDiskCoral : theme::kTextSecondary,
                    hover_zone_ == HitZone::MuteBtn, 8.0f);

    // Sleek volume slider
    const float v_cy = (rc_volume_.top + rc_volume_.bottom) * 0.5f;
    const float v_val = engine_.IsMuted() ? 0.0f : engine_.Volume();
    D2D1_RECT_F vol_bg = D2D1::RectF(rc_volume_.left, v_cy - 1.5f, rc_volume_.right, v_cy + 1.5f);
    DrawRoundedRectFill(ctx, D2D1::RectF(vol_bg.left, vol_bg.top + 1.2f, vol_bg.right, vol_bg.bottom + 1.2f),
                        1.5f, theme::kShadowPath);
    DrawRoundedRectFill(ctx, vol_bg, 1.5f, theme::kHairline);
    const float vol_x = vol_bg.left + (vol_bg.right - vol_bg.left) * v_val;
    if (vol_x > vol_bg.left) {
        DrawRoundedRectFill(ctx, D2D1::RectF(vol_bg.left, vol_bg.top, vol_x, vol_bg.bottom), 1.5f, theme::kCpuCyan);
    }
    ComPtr<ID2D1SolidColorBrush> v_sh;
    ComPtr<ID2D1SolidColorBrush> v_dot;
    ctx->CreateSolidColorBrush(theme::kShadowText, &v_sh);
    ctx->CreateSolidColorBrush(theme::kTextPrimary, &v_dot);
    const float vr = (hover_zone_ == HitZone::VolumeSlider || dragging_volume_) ? 5.0f : 3.6f;
    if (v_sh) ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(vol_x, v_cy + 1.0f), vr + 0.5f, vr + 0.5f), v_sh.Get());
    if (v_dot) ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(vol_x, v_cy), vr, vr), v_dot.Get());

    // Hover tooltip pill for playback mode
    if (hover_zone_ == HitZone::ModeBtn && fmt_tooltip_) {
        std::wstring tip = Utf8ToWide(PlaybackModeLabel(playlist_.Mode()));
        D2D1_RECT_F tip_rc = D2D1::RectF(rc_mode_.left, rc_mode_.top - 22.0f, rc_mode_.left + 72.0f, rc_mode_.top - 2.0f);
        DrawTooltipPill(ctx, tip_rc, theme::kRadiusTooltip);
        DrawShadowedText(ctx, dwrite, tip.c_str(), static_cast<uint32_t>(tip.size()),
                         fmt_tooltip_.Get(), tip_rc, theme::kTextPrimary, false);
    }

    surface_.EndDraw();
}

LRESULT CALLBACK MusicWindow::WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    MusicWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<MusicWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MusicWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wparam, lparam);
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT MusicWindow::HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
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
            if (wparam == kTimerViz) {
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

            if (dragging_seek_) {
                const float r = (x - rc_seek_.left) / std::max(1.0f, rc_seek_.right - rc_seek_.left);
                engine_.SeekToRatio(r);
                Render();
                return 0;
            }
            if (dragging_volume_) {
                const float v = std::clamp((x - rc_volume_.left) / std::max(1.0f, rc_volume_.right - rc_volume_.left), 0.0f, 1.0f);
                engine_.SetVolume(v);
                if (v > 0.001f && engine_.IsMuted()) {
                    engine_.SetMuted(false);
                }
                if (config_) {
                    config_->music_volume = v;
                    config_->music_muted = engine_.IsMuted();
                }
                Render();
                return 0;
            }

            const HitZone hz = HitTest(x, y);
            if (hz != hover_zone_) {
                hover_zone_ = hz;
                Render();
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            tracking_leave_ = false;
            if (hover_zone_ != HitZone::None) {
                hover_zone_ = HitZone::None;
                Render();
            }
            return 0;
        case WM_LBUTTONDOWN: {
            const float x = static_cast<short>(LOWORD(lparam)) / dpi_scale_;
            const float y = static_cast<short>(HIWORD(lparam)) / dpi_scale_;
            const HitZone hz = HitTest(x, y);
            if (hz == HitZone::SeekBar) {
                dragging_seek_ = true;
                SetCapture(hwnd_);
                const float r = (x - rc_seek_.left) / std::max(1.0f, rc_seek_.right - rc_seek_.left);
                engine_.SeekToRatio(r);
                Render();
            } else if (hz == HitZone::VolumeSlider) {
                dragging_volume_ = true;
                SetCapture(hwnd_);
                const float v = std::clamp((x - rc_volume_.left) / std::max(1.0f, rc_volume_.right - rc_volume_.left), 0.0f, 1.0f);
                engine_.SetVolume(v);
                if (v > 0.001f) engine_.SetMuted(false);
                if (config_) {
                    config_->music_volume = v;
                    config_->music_muted = engine_.IsMuted();
                }
                Render();
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (dragging_seek_) {
                dragging_seek_ = false;
                ReleaseCapture();
                Render();
                return 0;
            }
            if (dragging_volume_) {
                dragging_volume_ = false;
                ReleaseCapture();
                if (on_save_config_) on_save_config_();
                Render();
                return 0;
            }

            const float x = static_cast<short>(LOWORD(lparam)) / dpi_scale_;
            const float y = static_cast<short>(HIWORD(lparam)) / dpi_scale_;
            switch (HitTest(x, y)) {
                case HitZone::FolderBtn:
                    OpenFolderPicker();
                    break;
                case HitZone::RescanBtn:
                    RescanFolder();
                    break;
                case HitZone::ModeBtn:
                    playlist_.CycleMode();
                    if (config_) {
                        config_->music_playback_mode = PlaybackModeToString(playlist_.Mode());
                        if (on_save_config_) on_save_config_();
                    }
                    Render();
                    break;
                case HitZone::PrevBtn:
                    if (!tracks_.empty()) {
                        LoadTrackAtIndex(playlist_.Prev(), true);
                    }
                    break;
                case HitZone::PlayPauseBtn:
                    if (tracks_.empty()) {
                        OpenFolderPicker();
                    } else if (!engine_.HasTrack()) {
                        LoadTrackAtIndex(std::max(0, playlist_.CurrentIndex()), true);
                    } else {
                        engine_.TogglePlayPause();
                        UpdateTimerState();
                        Render();
                    }
                    break;
                case HitZone::NextBtn:
                    if (!tracks_.empty()) {
                        LoadTrackAtIndex(playlist_.Next(false), true);
                    }
                    break;
                case HitZone::MuteBtn:
                    engine_.SetMuted(!engine_.IsMuted());
                    if (config_) {
                        config_->music_muted = engine_.IsMuted();
                        if (on_save_config_) on_save_config_();
                    }
                    Render();
                    break;
                default:
                    break;
            }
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
