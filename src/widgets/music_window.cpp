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
constexpr float kWidthDip = 340.0f;
constexpr float kHeightDip = 154.0f;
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
        current_title_ = L"Click folder icon to choose Music folder";
        UpdateTitleMetrics();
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
    surface_.Shutdown();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    gfx_ = nullptr;
}

void MusicWindow::CreateTextFormats() {
    if (!gfx_) return;
    gfx_->CreateTextFormat(gfx_->UiFontFamily(), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_title_);
    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 10.0f, DWRITE_FONT_WEIGHT_NORMAL,
                           DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_index_);
    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 9.5f, DWRITE_FONT_WEIGHT_NORMAL,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_time_left_);
    gfx_->CreateTextFormat(gfx_->MonoFontFamily(), 9.5f, DWRITE_FONT_WEIGHT_NORMAL,
                           DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_time_right_);
    gfx_->CreateTextFormat(gfx_->UiFontFamily(), 9.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                           DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, &fmt_tooltip_);
}

void MusicWindow::ComputeLayoutRects() {
    const float w = kWidthDip;
    const float pad = 12.0f;

    // Header row
    rc_rescan_ = D2D1::RectF(w - pad - 22.0f, 10.0f, w - pad, 32.0f);
    rc_folder_ = D2D1::RectF(rc_rescan_.left - 24.0f, 10.0f, rc_rescan_.left - 2.0f, 32.0f);
    rc_index_  = D2D1::RectF(rc_folder_.left - 50.0f, 10.0f, rc_folder_.left - 4.0f, 32.0f);
    rc_title_  = D2D1::RectF(pad, 10.0f, rc_index_.left - 4.0f, 32.0f);

    // Visualizer canvas
    rc_viz_ = D2D1::RectF(pad, 36.0f, w - pad, 80.0f);

    // Interactive seek bar
    rc_seek_ = D2D1::RectF(pad, 85.0f, w - pad, 100.0f);

    // Controls row
    const float cy = 126.0f;
    rc_mode_   = D2D1::RectF(pad, cy - 13.0f, pad + 26.0f, cy + 13.0f);
    rc_prev_   = D2D1::RectF(rc_mode_.right + 8.0f, cy - 13.0f, rc_mode_.right + 34.0f, cy + 13.0f);
    rc_play_   = D2D1::RectF(rc_prev_.right + 6.0f, cy - 16.0f, rc_prev_.right + 38.0f, cy + 16.0f);
    rc_next_   = D2D1::RectF(rc_play_.right + 6.0f, cy - 13.0f, rc_play_.right + 32.0f, cy + 13.0f);
    rc_mute_   = D2D1::RectF(w - pad - 102.0f, cy - 13.0f, w - pad - 76.0f, cy + 13.0f);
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

void MusicWindow::UpdateTitleMetrics() {
    title_text_width_ = 0.0f;
    marquee_offset_ = 0.0f;
    marquee_pause_sec_ = 1.2f;
    if (!gfx_ || !gfx_->DWriteFactory() || !fmt_title_ || current_title_.empty()) {
        return;
    }
    ComPtr<IDWriteTextLayout> layout;
    if (SUCCEEDED(gfx_->DWriteFactory()->CreateTextLayout(
            current_title_.c_str(),
            static_cast<UINT32>(current_title_.size()),
            fmt_title_.Get(),
            2048.0f,
            32.0f,
            &layout))) {
        DWRITE_TEXT_METRICS tm = {};
        if (SUCCEEDED(layout->GetMetrics(&tm))) {
            title_text_width_ = tm.widthIncludingTrailingWhitespace;
        }
    }
}

void MusicWindow::RescanFolder() {
    tracks_.clear();
    if (!config_ || config_->music_folder.empty()) {
        playlist_.SetTrackCount(0);
        current_title_ = L"Click folder icon to choose Music folder";
        UpdateTitleMetrics();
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
        UpdateTitleMetrics();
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
            UpdateTitleMetrics();
            if (config_) {
                config_->music_last_track = WideToUtf8(path);
                if (on_save_config_) on_save_config_();
            }
            UpdateTimerState();
            Render();
            return;
        }
        // Gracefully skip corrupted/unreadable files.
        cur = (cur + 1) % attempts;
    }

    engine_.UnloadTrack();
    current_title_ = L"Unable to decode audio files";
    UpdateTitleMetrics();
    UpdateTimerState();
    Render();
}

void MusicWindow::HandleTrackEnded() {
    if (tracks_.empty()) return;
    int next_idx = playlist_.Next(true);
    if (next_idx < 0) {
        // Sequence finished cleanly.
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
    constexpr float kDt = 0.033f;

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

    const float title_avail = rc_title_.right - rc_title_.left;
    if (engine_.IsPlaying() && title_text_width_ > title_avail + 4.0f) {
        if (marquee_pause_sec_ > 0.0f) {
            marquee_pause_sec_ -= kDt;
        } else {
            marquee_offset_ += 28.0f * kDt;
            const float loop_w = title_text_width_ + 36.0f;
            if (marquee_offset_ >= loop_w) {
                marquee_offset_ = 0.0f;
                marquee_pause_sec_ = 1.0f;
            }
        }
    } else if (!engine_.IsPlaying()) {
        marquee_offset_ = 0.0f;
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

void MusicWindow::DrawControlIcon(ID2D1DeviceContext* ctx,
                                  HitZone zone,
                                  const D2D1_RECT_F& rc,
                                  D2D1_COLOR_F color) {
    ComPtr<ID2D1SolidColorBrush> brush;
    ctx->CreateSolidColorBrush(color, &brush);
    const float cx = (rc.left + rc.right) * 0.5f;
    const float cy = (rc.top + rc.bottom) * 0.5f;

    auto draw_triangle = [&](D2D1_POINT_2F p1, D2D1_POINT_2F p2, D2D1_POINT_2F p3) {
        if (!gfx_ || !gfx_->D2DFactory()) return;
        ComPtr<ID2D1PathGeometry> geo;
        if (FAILED(gfx_->D2DFactory()->CreatePathGeometry(&geo))) return;
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(geo->Open(&sink))) return;
        sink->BeginFigure(p1, D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(p2);
        sink->AddLine(p3);
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->Close();
        ctx->FillGeometry(geo.Get(), brush.Get());
    };

    switch (zone) {
        case HitZone::FolderBtn: {
            D2D1_RECT_F body = D2D1::RectF(cx - 6.0f, cy - 3.0f, cx + 6.0f, cy + 5.0f);
            D2D1_RECT_F tab = D2D1::RectF(cx - 6.0f, cy - 5.5f, cx - 0.5f, cy - 2.5f);
            ctx->DrawRoundedRectangle(D2D1::RoundedRect(body, 1.5f, 1.5f), brush.Get(), 1.3f);
            ctx->FillRectangle(tab, brush.Get());
            break;
        }
        case HitZone::RescanBtn: {
            ctx->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 4.8f, 4.8f), brush.Get(), 1.3f);
            draw_triangle(D2D1::Point2F(cx + 2.0f, cy - 6.8f),
                          D2D1::Point2F(cx + 6.0f, cy - 4.0f),
                          D2D1::Point2F(cx + 1.5f, cy - 2.8f));
            break;
        }
        case HitZone::PrevBtn:
            ctx->FillRectangle(D2D1::RectF(cx - 5.5f, cy - 5.0f, cx - 3.7f, cy + 5.0f), brush.Get());
            draw_triangle(D2D1::Point2F(cx + 4.5f, cy - 5.0f),
                          D2D1::Point2F(cx - 2.5f, cy),
                          D2D1::Point2F(cx + 4.5f, cy + 5.0f));
            break;
        case HitZone::NextBtn:
            ctx->FillRectangle(D2D1::RectF(cx + 3.7f, cy - 5.0f, cx + 5.5f, cy + 5.0f), brush.Get());
            draw_triangle(D2D1::Point2F(cx - 4.5f, cy - 5.0f),
                          D2D1::Point2F(cx + 2.5f, cy),
                          D2D1::Point2F(cx - 4.5f, cy + 5.0f));
            break;
        case HitZone::PlayPauseBtn:
            if (engine_.IsPlaying()) {
                ctx->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 4.5f, cy - 5.5f, cx - 1.5f, cy + 5.5f), 1.0f, 1.0f), brush.Get());
                ctx->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx + 1.5f, cy - 5.5f, cx + 4.5f, cy + 5.5f), 1.0f, 1.0f), brush.Get());
            } else {
                draw_triangle(D2D1::Point2F(cx - 3.8f, cy - 6.0f),
                              D2D1::Point2F(cx + 5.6f, cy),
                              D2D1::Point2F(cx - 3.8f, cy + 6.0f));
            }
            break;
        case HitZone::MuteBtn: {
            // Speaker cone
            ctx->FillRectangle(D2D1::RectF(cx - 6.0f, cy - 2.5f, cx - 2.8f, cy + 2.5f), brush.Get());
            draw_triangle(D2D1::Point2F(cx - 3.0f, cy - 2.5f),
                          D2D1::Point2F(cx + 1.5f, cy - 5.5f),
                          D2D1::Point2F(cx + 1.5f, cy + 5.5f));
            draw_triangle(D2D1::Point2F(cx - 3.0f, cy - 2.5f),
                          D2D1::Point2F(cx + 1.5f, cy + 5.5f),
                          D2D1::Point2F(cx - 3.0f, cy + 2.5f));
            if (engine_.IsMuted() || engine_.Volume() <= 0.001f) {
                ComPtr<ID2D1SolidColorBrush> red;
                ctx->CreateSolidColorBrush(theme::kDiskCoral, &red);
                ctx->DrawLine(D2D1::Point2F(cx + 3.2f, cy - 2.8f), D2D1::Point2F(cx + 7.2f, cy + 2.8f), red.Get(), 1.5f);
                ctx->DrawLine(D2D1::Point2F(cx + 7.2f, cy - 2.8f), D2D1::Point2F(cx + 3.2f, cy + 2.8f), red.Get(), 1.5f);
            } else {
                ctx->DrawLine(D2D1::Point2F(cx + 3.8f, cy - 2.5f), D2D1::Point2F(cx + 3.8f, cy + 2.5f), brush.Get(), 1.3f);
                if (engine_.Volume() > 0.45f) {
                    ctx->DrawLine(D2D1::Point2F(cx + 6.4f, cy - 4.2f), D2D1::Point2F(cx + 6.4f, cy + 4.2f), brush.Get(), 1.3f);
                }
            }
            break;
        }
        case HitZone::ModeBtn: {
            const PlaybackMode mode = playlist_.Mode();
            if (mode == PlaybackMode::Sequence) {
                ctx->DrawLine(D2D1::Point2F(cx - 6.0f, cy), D2D1::Point2F(cx + 4.5f, cy), brush.Get(), 1.5f);
                draw_triangle(D2D1::Point2F(cx + 2.5f, cy - 3.5f),
                              D2D1::Point2F(cx + 6.5f, cy),
                              D2D1::Point2F(cx + 2.5f, cy + 3.5f));
            } else if (mode == PlaybackMode::LoopAll || mode == PlaybackMode::LoopOne) {
                ctx->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 6.0f, cy - 4.0f, cx + 6.0f, cy + 4.0f), 3.0f, 3.0f),
                                          brush.Get(), 1.3f);
                if (mode == PlaybackMode::LoopOne && fmt_tooltip_) {
                    ctx->DrawText(L"1", 1, fmt_tooltip_.Get(), rc, brush.Get());
                }
            } else if (mode == PlaybackMode::Shuffle) {
                ctx->DrawLine(D2D1::Point2F(cx - 6.0f, cy + 3.5f), D2D1::Point2F(cx + 6.0f, cy - 3.5f), brush.Get(), 1.4f);
                ctx->DrawLine(D2D1::Point2F(cx - 6.0f, cy - 3.5f), D2D1::Point2F(cx + 6.0f, cy + 3.5f), brush.Get(), 1.4f);
            } else {
                // Random (die dots)
                ctx->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 5.5f, cy - 5.5f, cx + 5.5f, cy + 5.5f), 2.0f, 2.0f),
                                          brush.Get(), 1.2f);
                ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 2.3f, cy - 2.3f), 1.0f, 1.0f), brush.Get());
                ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 2.3f, cy + 2.3f), 1.0f, 1.0f), brush.Get());
                ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 1.0f, 1.0f), brush.Get());
            }
            break;
        }
        default:
            break;
    }
}

void MusicWindow::Render() {
    ID2D1DeviceContext* ctx = surface_.BeginDraw();
    if (!ctx) return;

    const float w = surface_.WidthDip();
    const float h = surface_.HeightDip();
    DrawGlassPanel(ctx, D2D1::RectF(0, 0, w, h), theme::kRadiusPanel);

    ComPtr<ID2D1SolidColorBrush> primary;
    ComPtr<ID2D1SolidColorBrush> muted;
    ComPtr<ID2D1SolidColorBrush> cyan;
    ComPtr<ID2D1SolidColorBrush> peak_brush;
    ComPtr<ID2D1SolidColorBrush> track_bg;
    ctx->CreateSolidColorBrush(theme::kTextPrimary, &primary);
    ctx->CreateSolidColorBrush(theme::kTextMuted, &muted);
    ctx->CreateSolidColorBrush(theme::kCpuCyan, &cyan);
    ctx->CreateSolidColorBrush(theme::kVizPeak, &peak_brush);
    ctx->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f), &track_bg);

    // 1. Header row (clipped marquee title + index + buttons)
    ctx->PushAxisAlignedClip(rc_title_, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    const float avail = rc_title_.right - rc_title_.left;
    if (engine_.IsPlaying() && title_text_width_ > avail + 4.0f) {
        const float loop_w = title_text_width_ + 36.0f;
        D2D1_RECT_F r1 = D2D1::RectF(rc_title_.left - marquee_offset_, rc_title_.top,
                                     rc_title_.left - marquee_offset_ + title_text_width_ + 8.0f, rc_title_.bottom);
        D2D1_RECT_F r2 = D2D1::RectF(r1.left + loop_w, rc_title_.top,
                                     r1.left + loop_w + title_text_width_ + 8.0f, rc_title_.bottom);
        ctx->DrawText(current_title_.c_str(), static_cast<UINT32>(current_title_.size()), fmt_title_.Get(), r1, primary.Get());
        ctx->DrawText(current_title_.c_str(), static_cast<UINT32>(current_title_.size()), fmt_title_.Get(), r2, primary.Get());
    } else {
        ctx->DrawText(current_title_.c_str(), static_cast<UINT32>(current_title_.size()), fmt_title_.Get(), rc_title_,
                      tracks_.empty() ? muted.Get() : primary.Get());
    }
    ctx->PopAxisAlignedClip();

    if (!tracks_.empty()) {
        wchar_t idx_buf[24] = {};
        swprintf_s(idx_buf, L"%02d / %02d", playlist_.CurrentIndex() + 1, static_cast<int>(tracks_.size()));
        ctx->DrawText(idx_buf, static_cast<UINT32>(wcslen(idx_buf)), fmt_index_.Get(), rc_index_, muted.Get());
    }

    if (hover_zone_ == HitZone::FolderBtn) DrawRoundedRectFill(ctx, rc_folder_, 6.0f, theme::kHoverFill);
    if (hover_zone_ == HitZone::RescanBtn) DrawRoundedRectFill(ctx, rc_rescan_, 6.0f, theme::kHoverFill);
    DrawControlIcon(ctx, HitZone::FolderBtn, rc_folder_, hover_zone_ == HitZone::FolderBtn ? theme::kTextPrimary : theme::kTextMuted);
    DrawControlIcon(ctx, HitZone::RescanBtn, rc_rescan_, hover_zone_ == HitZone::RescanBtn ? theme::kTextPrimary : theme::kTextMuted);

    // 2. Visualizer canvas (28 logarithmic bars with #38BDF8 -> #818CF8 gradient + 2px #E0F2FE peak caps)
    DrawRoundedRectFill(ctx, rc_viz_, 7.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.04f));
    const float viz_pad = 6.0f;
    const float vw = (rc_viz_.right - rc_viz_.left) - viz_pad * 2.0f;
    const float vh = (rc_viz_.bottom - rc_viz_.top) - viz_pad * 2.0f;
    const float bar_gap = 2.5f;
    const float bar_w = (vw - bar_gap * static_cast<float>(kVisualizerBars - 1)) / static_cast<float>(kVisualizerBars);
    const float base_y = rc_viz_.bottom - viz_pad;

    D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, theme::kCpuCyan},
        {1.0f, theme::kVizTop}
    };
    ComPtr<ID2D1GradientStopCollection> stop_col;
    ComPtr<ID2D1LinearGradientBrush> bar_brush;
    if (SUCCEEDED(ctx->CreateGradientStopCollection(stops, 2, &stop_col))) {
        ctx->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, base_y), D2D1::Point2F(0, rc_viz_.top + viz_pad)),
            stop_col.Get(),
            &bar_brush);
    }

    for (size_t i = 0; i < kVisualizerBars; ++i) {
        const float bx = rc_viz_.left + viz_pad + i * (bar_w + bar_gap);
        const float level = std::clamp(bar_levels_[i], 0.0f, 1.0f);
        const float bh = std::max(2.0f, level * vh);
        D2D1_RECT_F bar_rc = D2D1::RectF(bx, base_y - bh, bx + bar_w, base_y);
        if (bar_brush) {
            ctx->FillRoundedRectangle(D2D1::RoundedRect(bar_rc, 2.0f, 2.0f), bar_brush.Get());
        } else {
            ctx->FillRectangle(bar_rc, cyan.Get());
        }

        const float peak = std::clamp(peak_levels_[i], 0.0f, 1.0f);
        if (peak > 0.02f) {
            const float py = base_y - peak * vh;
            ctx->FillRectangle(D2D1::RectF(bx, py - 2.0f, bx + bar_w, py), peak_brush.Get());
        }
    }

    // 3. Interactive Seek / Progress bar + timestamps
    const bool seek_hot = (hover_zone_ == HitZone::SeekBar || dragging_seek_);
    const float track_h = seek_hot ? 6.0f : 4.0f;
    const float seek_cy = (rc_seek_.top + rc_seek_.bottom) * 0.5f - 2.0f;
    const float ratio = engine_.ProgressRatio();
    D2D1_RECT_F bg_seek = D2D1::RectF(rc_seek_.left, seek_cy - track_h * 0.5f, rc_seek_.right, seek_cy + track_h * 0.5f);
    ctx->FillRoundedRectangle(D2D1::RoundedRect(bg_seek, track_h * 0.5f, track_h * 0.5f), track_bg.Get());

    const float fill_x = bg_seek.left + (bg_seek.right - bg_seek.left) * ratio;
    if (fill_x > bg_seek.left) {
        D2D1_RECT_F fg_seek = D2D1::RectF(bg_seek.left, bg_seek.top, fill_x, bg_seek.bottom);
        ctx->FillRoundedRectangle(D2D1::RoundedRect(fg_seek, track_h * 0.5f, track_h * 0.5f), cyan.Get());
    }
    if (seek_hot) {
        ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fill_x, seek_cy), 5.5f, 5.5f), peak_brush.Get());
    }

    const std::wstring cur_str = FormatTimeMMSS(engine_.CurrentSeconds());
    const std::wstring tot_str = FormatTimeMMSS(engine_.TotalSeconds());
    ctx->DrawText(cur_str.c_str(), static_cast<UINT32>(cur_str.size()), fmt_time_left_.Get(),
                  D2D1::RectF(rc_seek_.left, seek_cy + 5.0f, rc_seek_.left + 48.0f, seek_cy + 18.0f), muted.Get());
    ctx->DrawText(tot_str.c_str(), static_cast<UINT32>(tot_str.size()), fmt_time_right_.Get(),
                  D2D1::RectF(rc_seek_.right - 48.0f, seek_cy + 5.0f, rc_seek_.right, seek_cy + 18.0f), muted.Get());

    // 4. Controls & Volume row
    if (hover_zone_ == HitZone::ModeBtn) DrawRoundedRectFill(ctx, rc_mode_, 6.0f, theme::kHoverFill);
    if (hover_zone_ == HitZone::PrevBtn) DrawRoundedRectFill(ctx, rc_prev_, 6.0f, theme::kHoverFill);
    if (hover_zone_ == HitZone::NextBtn) DrawRoundedRectFill(ctx, rc_next_, 6.0f, theme::kHoverFill);
    if (hover_zone_ == HitZone::MuteBtn) DrawRoundedRectFill(ctx, rc_mute_, 6.0f, theme::kHoverFill);

    // Prominent circular Play/Pause accent button
    const float pcx = (rc_play_.left + rc_play_.right) * 0.5f;
    const float pcy = (rc_play_.top + rc_play_.bottom) * 0.5f;
    ComPtr<ID2D1SolidColorBrush> play_bg;
    ctx->CreateSolidColorBrush(hover_zone_ == HitZone::PlayPauseBtn
                                   ? D2D1::ColorF(0x60 / 255.0f, 0xCC / 255.0f, 0xFA / 255.0f, 1.0f)
                                   : theme::kCpuCyan,
                               &play_bg);
    ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(pcx, pcy), 15.5f, 15.5f), play_bg.Get());

    DrawControlIcon(ctx, HitZone::ModeBtn, rc_mode_,
                    playlist_.Mode() == PlaybackMode::Sequence ? theme::kTextMuted : theme::kCpuCyan);
    DrawControlIcon(ctx, HitZone::PrevBtn, rc_prev_, theme::kTextPrimary);
    DrawControlIcon(ctx, HitZone::PlayPauseBtn, rc_play_, D2D1::ColorF(0.05f, 0.08f, 0.14f, 1.0f));
    DrawControlIcon(ctx, HitZone::NextBtn, rc_next_, theme::kTextPrimary);
    DrawControlIcon(ctx, HitZone::MuteBtn, rc_mute_, theme::kTextMuted);

    // Volume slider
    const float v_cy = (rc_volume_.top + rc_volume_.bottom) * 0.5f;
    const float v_val = engine_.IsMuted() ? 0.0f : engine_.Volume();
    D2D1_RECT_F vol_bg = D2D1::RectF(rc_volume_.left, v_cy - 2.0f, rc_volume_.right, v_cy + 2.0f);
    ctx->FillRoundedRectangle(D2D1::RoundedRect(vol_bg, 2.0f, 2.0f), track_bg.Get());
    const float vol_x = vol_bg.left + (vol_bg.right - vol_bg.left) * v_val;
    if (vol_x > vol_bg.left) {
        ctx->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(vol_bg.left, vol_bg.top, vol_x, vol_bg.bottom), 2.0f, 2.0f), cyan.Get());
    }
    ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(vol_x, v_cy),
                                   (hover_zone_ == HitZone::VolumeSlider || dragging_volume_) ? 5.0f : 3.8f,
                                   (hover_zone_ == HitZone::VolumeSlider || dragging_volume_) ? 5.0f : 3.8f),
                     primary.Get());

    // Hover tooltip for playback mode
    if (hover_zone_ == HitZone::ModeBtn && fmt_tooltip_) {
        std::wstring tip = Utf8ToWide(PlaybackModeLabel(playlist_.Mode()));
        D2D1_RECT_F tip_rc = D2D1::RectF(rc_mode_.left, rc_mode_.top - 18.0f, rc_mode_.left + 68.0f, rc_mode_.top - 1.0f);
        DrawGlassPanel(ctx, tip_rc, 5.0f, theme::kPanelFillHi);
        ctx->DrawText(tip.c_str(), static_cast<UINT32>(tip.size()), fmt_tooltip_.Get(), tip_rc, primary.Get());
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
