#include "audio/fft.h"
#include "audio/playlist.h"
#include "core/config.h"
#include "core/taskbar_manager.h"
#include "telemetry/top_process_calc.h"
#include "widgets/dock_math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include <vector>

#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
static_assert(offsetof(kaishon::KaishonSystemProcessInfo, WorkingSetPrivateSize) == 8,
              "SYSTEM_PROCESS_INFORMATION::WorkingSetPrivateSize must be at offset 0x08");
#endif

namespace {

int g_passed = 0;
int g_failed = 0;

void Check(bool cond, const char* expr, const char* test_name, int line) {
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::cerr << "[FAIL] " << test_name << " (line " << line << "): " << expr << "\n";
    }
}

#define EXPECT_TRUE(cond) Check((cond), #cond, __func__, __LINE__)
#define EXPECT_NEAR(a, b, eps) Check(std::fabs((a) - (b)) <= (eps), #a " ~= " #b, __func__, __LINE__)

void TestDockMagnificationMath() {
    using namespace kaishon::dock_math;

    // Cursor directly on icon returns exact S_max (1.62f).
    EXPECT_NEAR(ComputeTargetScale(200.0f, 200.0f), 1.62f, 1e-6f);

    // Cursor beyond or exactly at radius R returns exact 1.0f.
    EXPECT_NEAR(ComputeTargetScale(200.0f + kInfluenceRadius, 200.0f), 1.0f, 1e-6f);
    EXPECT_NEAR(ComputeTargetScale(200.0f + kInfluenceRadius + 50.0f, 200.0f), 1.0f, 1e-6f);
    EXPECT_NEAR(ComputeTargetScale(200.0f - kInfluenceRadius - 10.0f, 200.0f), 1.0f, 1e-6f);

    // Symmetric distances produce identical scales.
    for (float d : {10.0f, 32.5f, 62.5f, 95.0f, 124.0f}) {
        const float left = ComputeTargetScale(500.0f - d, 500.0f);
        const float right = ComputeTargetScale(500.0f + d, 500.0f);
        EXPECT_NEAR(left, right, 1e-6f);
        EXPECT_TRUE(left >= 1.0f && left <= kMaxScale);
    }

    // Halfway inside radius: cos^2(pi/4) = 0.5 -> 1.31.
    EXPECT_NEAR(ComputeTargetScale(200.0f + kInfluenceRadius * 0.5f, 200.0f), 1.31f, 1e-5f);

    // Edge inputs produce finite 1.0f.
    const float nan_val = std::numeric_limits<float>::quiet_NaN();
    const float inf_val = std::numeric_limits<float>::infinity();
    EXPECT_NEAR(ComputeTargetScale(nan_val, 100.0f), 1.0f, 1e-6f);
    EXPECT_NEAR(ComputeTargetScale(100.0f, inf_val), 1.0f, 1e-6f);
    EXPECT_NEAR(ComputeTargetScale(100.0f, 100.0f, 0.0f), 1.0f, 1e-6f);
    EXPECT_NEAR(ComputeTargetScale(100.0f, 100.0f, -50.0f), 1.0f, 1e-6f);

    // Reflow preserves centered layout and pushes neighbors cleanly without overlap.
    std::vector<float> scales = {1.0f, 1.31f, 1.62f, 1.31f, 1.0f};
    const DockLayout layout = ComputeCenteredLayout(scales, 400.0f, kBaseIconSize, kIconGap);
    EXPECT_TRUE(layout.items.size() == scales.size());
    EXPECT_NEAR((layout.container_start + layout.container_end) * 0.5f, 400.0f, 1e-4f);
    for (size_t i = 0; i + 1 < layout.items.size(); ++i) {
        const float gap = layout.items[i + 1].start - (layout.items[i].start + layout.items[i].size);
        EXPECT_NEAR(gap, kIconGap, 1e-4f);
    }

    // V2: Magnified hit-test accuracy — clicking shifted/reflowed icon resolves to exact rendered icon.
    const DockLayout rest_layout = ComputeCenteredLayout(std::vector<float>(5, 1.0f), 400.0f, kBaseIconSize, kIconGap);
    // Icon 0 shifts left when icon 2 zooms; clicking icon 0's live center hits index 0.
    EXPECT_TRUE(layout.items[0].center < rest_layout.items[0].center);
    EXPECT_TRUE(HitTestLayoutAxis(layout.items[0].center, layout, 2.0f) == 0);
    EXPECT_TRUE(HitTestLayoutAxis(layout.items[2].center, layout, 2.0f) == 2);
    EXPECT_TRUE(HitTestLayoutAxis(layout.items[4].center, layout, 2.0f) == 4);
    // Clicking the outer left edge of magnified icon 0 (outside resting layout!) still hits icon 0.
    const float shifted_left_click = layout.items[0].start + 2.0f;
    EXPECT_TRUE(shifted_left_click < rest_layout.items[0].start);
    EXPECT_TRUE(HitTestLayoutAxis(shifted_left_click, layout, 0.0f) == 0);
    // Far outside returns -1.
    EXPECT_TRUE(HitTestLayoutAxis(layout.container_start - 50.0f, layout, 2.0f) == -1);
    EXPECT_TRUE(HitTestLayoutAxis(layout.container_end + 50.0f, layout, 2.0f) == -1);

    // Smoothing converges and stops reporting movement.
    std::vector<float> curr(3, 1.0f);
    std::vector<float> targ = {1.62f, 1.0f, 1.31f};
    bool moving = false;
    for (int step = 0; step < 60; ++step) {
        moving = StepScales(curr, targ, 0.016f);
    }
    EXPECT_TRUE(!moving);
    EXPECT_NEAR(curr[0], 1.62f, 0.003f);
    EXPECT_NEAR(curr[2], 1.31f, 0.003f);

    std::cout << "[PASS] TestDockMagnificationMath\n";
}

void TestFftEngine() {
    using namespace kaishon;
    AudioFft fft;
    constexpr float kSampleRate = 44100.0f;
    constexpr float kTargetFreq = 1000.0f;
    constexpr float kTwoPi = 6.28318530717958647692f;

    std::array<float, kFftSize> silence{};
    std::array<float, kFftSize / 2> silence_mags{};
    std::array<float, kVisualizerBars> silence_bands{};
    fft.ComputeMagnitudes(silence.data(), silence_mags);
    fft.ComputeLogBands(silence.data(), kSampleRate, silence_bands);
    for (float m : silence_mags) {
        EXPECT_TRUE(m == 0.0f && std::isfinite(m));
    }
    for (float b : silence_bands) {
        EXPECT_TRUE(b == 0.0f && std::isfinite(b));
    }

    std::array<float, kFftSize> sine{};
    for (size_t i = 0; i < kFftSize; ++i) {
        sine[i] = std::sin(kTwoPi * kTargetFreq * static_cast<float>(i) / kSampleRate);
    }
    std::array<float, kFftSize / 2> mags{};
    fft.ComputeMagnitudes(sine.data(), mags);

    size_t peak_bin = 0;
    float peak_val = 0.0f;
    for (size_t i = 1; i < mags.size(); ++i) {
        if (mags[i] > peak_val) {
            peak_val = mags[i];
            peak_bin = i;
        }
    }

    const size_t expected_bin = AudioFft::FrequencyToBin(kTargetFreq, kSampleRate);
    EXPECT_TRUE(std::abs(static_cast<int>(peak_bin) - static_cast<int>(expected_bin)) <= 1);
    EXPECT_TRUE(peak_val > 0.7f);
    const size_t far_bin = AudioFft::FrequencyToBin(5000.0f, kSampleRate);
    EXPECT_TRUE(mags[far_bin] < 0.02f);

    std::array<float, kVisualizerBars> bands{};
    fft.ComputeLogBands(sine.data(), kSampleRate, bands);
    float max_band = 0.0f;
    for (float b : bands) {
        EXPECT_TRUE(std::isfinite(b) && b >= 0.0f && b <= 1.0f);
        max_band = std::max(max_band, b);
    }
    EXPECT_TRUE(max_band > 0.8f);

    std::cout << "[PASS] TestFftEngine (peak_bin=" << peak_bin
              << ", expected_bin=" << expected_bin << ")\n";
}

void TestPlaylistStateMachine() {
    using namespace kaishon;

    {
        PlaylistController pl(123);
        pl.SetTrackCount(0);
        for (PlaybackMode m : {PlaybackMode::Sequence, PlaybackMode::LoopAll,
                               PlaybackMode::LoopOne, PlaybackMode::Shuffle,
                               PlaybackMode::Random}) {
            pl.SetMode(m);
            EXPECT_TRUE(pl.Next(true) == -1);
            EXPECT_TRUE(pl.Next(false) == -1);
            EXPECT_TRUE(pl.Prev() == -1);
        }
    }

    {
        PlaylistController pl(1);
        pl.SetMode(PlaybackMode::Sequence);
        pl.SetTrackCount(3, 0);
        EXPECT_TRUE(pl.Next(true) == 1);
        EXPECT_TRUE(pl.Next(true) == 2);
        EXPECT_TRUE(pl.Next(true) == -1);
    }

    {
        PlaylistController pl(2);
        pl.SetMode(PlaybackMode::LoopAll);
        pl.SetTrackCount(3, 0);
        EXPECT_TRUE(pl.Next(true) == 1);
        EXPECT_TRUE(pl.Next(true) == 2);
        EXPECT_TRUE(pl.Next(true) == 0);
        EXPECT_TRUE(pl.Prev() == 2);
    }

    {
        PlaylistController pl(3);
        pl.SetMode(PlaybackMode::LoopOne);
        pl.SetTrackCount(5, 2);
        for (int i = 0; i < 6; ++i) {
            EXPECT_TRUE(pl.Next(true) == 2);
        }
        EXPECT_TRUE(pl.Next(false) == 3);
    }

    {
        constexpr size_t kCount = 12;
        PlaylistController pl(42);
        pl.SetTrackCount(kCount, 0);
        pl.SetMode(PlaybackMode::Shuffle);

        std::set<int> seen;
        seen.insert(pl.CurrentIndex());
        for (size_t i = 1; i < kCount; ++i) {
            int idx = pl.Next(true);
            EXPECT_TRUE(idx >= 0 && idx < static_cast<int>(kCount));
            EXPECT_TRUE(seen.insert(idx).second);
        }
        EXPECT_TRUE(seen.size() == kCount);

        const int last_of_cycle_1 = pl.CurrentIndex();
        seen.clear();
        int first_of_cycle_2 = pl.Next(true);
        EXPECT_TRUE(first_of_cycle_2 != last_of_cycle_1);
        seen.insert(first_of_cycle_2);
        for (size_t i = 1; i < kCount; ++i) {
            int idx = pl.Next(true);
            EXPECT_TRUE(seen.insert(idx).second);
        }
        EXPECT_TRUE(seen.size() == kCount);
    }

    {
        PlaylistController pl(99);
        pl.SetTrackCount(4, 0);
        pl.SetMode(PlaybackMode::Random);
        int prev = pl.CurrentIndex();
        for (int i = 0; i < 100; ++i) {
            int cur = pl.Next(true);
            EXPECT_TRUE(cur >= 0 && cur < 4);
            EXPECT_TRUE(cur != prev);
            prev = cur;
        }
    }

    std::cout << "[PASS] TestPlaylistStateMachine\n";
}

void TestTopProcessCalculatorAndDiskFormula() {
    using namespace kaishon;
    constexpr uint64_t kWall = 20000000ULL; // 2.0s in 100ns units
    constexpr uint64_t kMB = 1024ULL * 1024ULL;
    TopProcessCalculator calc(4); // 4 logical cores

    // V2: Disk Active Time = clamp(100.0 - idlePct, 0.0, 100.0)
    EXPECT_NEAR(ComputeDiskActivePercentFromIdle(100.0), 0.0, 1e-6);
    EXPECT_NEAR(ComputeDiskActivePercentFromIdle(92.5), 7.5, 1e-6);
    EXPECT_NEAR(ComputeDiskActivePercentFromIdle(0.0), 100.0, 1e-6);
    EXPECT_NEAR(ComputeDiskActivePercentFromIdle(-15.0), 100.0, 1e-6);
    EXPECT_NEAR(ComputeDiskActivePercentFromIdle(125.0), 0.0, 1e-6);
    EXPECT_NEAR(ComputeDiskActivePercentFromIdle(std::numeric_limits<double>::quiet_NaN()), 0.0, 1e-6);

    // V2: Grouped aggregation — 3 brave.exe PIDs x 150 MB = 450 MB beats 1 Code.exe PID x 300 MB!
    std::vector<ProcessSample> tick1 = {
        {0, "System Idle Process", 1000000ULL, 8192ULL},
        {99, "Idle", 1000000ULL, 9999ULL * kMB},
        {101, "brave.exe", 2000000ULL, 150ULL * kMB},
        {102, "Brave.exe", 3000000ULL, 150ULL * kMB}, // case-insensitive grouping
        {103, "BRAVE.EXE", 1000000ULL, 150ULL * kMB},
        {200, "Code.exe", 4000000ULL, 300ULL * kMB},
        {300, "shortlived.exe", 1000000ULL, 50ULL * kMB}
    };
    TopProcessResult r1 = calc.Update(tick1, kWall);
    EXPECT_TRUE(r1.top_mem_name == "brave.exe");
    EXPECT_TRUE(r1.top_mem_bytes == 450ULL * kMB);
    EXPECT_TRUE(calc.TrackedPidCount() == 5); // PID 0 and "Idle" excluded; 101,102,103,200,300 tracked

    // Tick 2: brave.exe grouped CPU delta = (6+6+4)M = 16M / (20M * 4) = 20.0%
    // Code.exe delta = 12M / (20M * 4) = 15.0% -> brave.exe wins grouped CPU!
    std::vector<ProcessSample> tick2 = {
        {0, "System Idle Process", 999999999ULL, 999999999999ULL},
        {101, "brave.exe", 8000000ULL, 150ULL * kMB},
        {102, "Brave.exe", 9000000ULL, 150ULL * kMB},
        {103, "BRAVE.EXE", 5000000ULL, 150ULL * kMB},
        {200, "Code.exe", 16000000ULL, 300ULL * kMB},
        {400, "newapp.exe", 99999999ULL, 50ULL * kMB}
    };
    TopProcessResult r2 = calc.Update(tick2, kWall);
    EXPECT_TRUE(r2.top_cpu_name == "brave.exe");
    EXPECT_NEAR(r2.top_cpu_pct, 20.0, 0.01);
    EXPECT_TRUE(r2.top_mem_name == "brave.exe");
    EXPECT_TRUE(r2.top_mem_bytes == 450ULL * kMB);
    EXPECT_TRUE(calc.TrackedPidCount() == 5); // shortlived.exe pruned, newapp.exe added

    // Tick 3: extreme delta clamps cleanly to 100.0%.
    std::vector<ProcessSample> tick3 = {
        {400, "newapp.exe", 900000000ULL, 50ULL * kMB}
    };
    TopProcessResult r3 = calc.Update(tick3, kWall);
    EXPECT_TRUE(r3.top_cpu_name == "newapp.exe");
    EXPECT_NEAR(r3.top_cpu_pct, 100.0, 1e-6);

    EXPECT_TRUE(TopProcessCalculator::FormatBytes(480ULL * kMB) == "480 MB");
    EXPECT_TRUE(TopProcessCalculator::FormatBytes(1524713390ULL) == "1.42 GB");

    std::cout << "[PASS] TestTopProcessCalculatorAndDiskFormula\n";
}

void TestTaskbarStateMachine() {
    using namespace kaishon;
    const RectInt orig_work{0, 0, 1920, 1032}; // 48px native taskbar
    const RectInt full_mon{0, 0, 1920, 1080};

    TaskbarStateMachine sm;
    sm.Initialize(orig_work, full_mon, TaskbarMode::CustomDock);
    EXPECT_TRUE(sm.ShouldHideNativeTaskbar());
    EXPECT_TRUE(sm.ActiveWorkArea() == full_mon);

    // Toggle to NativeTaskbar restores exact original work area.
    EXPECT_TRUE(sm.ToggleMode() == TaskbarMode::NativeTaskbar);
    EXPECT_TRUE(!sm.ShouldHideNativeTaskbar());
    EXPECT_TRUE(sm.ActiveWorkArea() == orig_work);

    // Toggle back to CustomDock expands work area to full monitor.
    EXPECT_TRUE(sm.ToggleMode() == TaskbarMode::CustomDock);
    EXPECT_TRUE(sm.ShouldHideNativeTaskbar());
    EXPECT_TRUE(sm.ActiveWorkArea() == full_mon);

    // Restored work area invariant is ALWAYS the original work area.
    EXPECT_TRUE(sm.ComputeRestoredWorkArea() == orig_work);

    std::cout << "[PASS] TestTaskbarStateMachine\n";
}

void TestConfigPersistence() {
    using namespace kaishon;

    HudConfig cfg = HudConfig::MakeDefault();
    cfg.sysmon_enabled = false;
    cfg.dock_mode = DockZOrderMode::DesktopOnly;
    cfg.hide_native_taskbar = false;
    cfg.music_folder = "C:\\Users\\Kaishon\\Music";
    cfg.music_volume = 0.42f;
    cfg.music_muted = true;
    cfg.music_playback_mode = "shuffle";
    cfg.music_last_track = "C:\\Users\\Kaishon\\Music\\song.flac";
    cfg.has_initialized_defaults = true;
    cfg.right_dock_apps = {
        {"Brave", "C:\\Program Files\\BraveSoftware\\Brave-Browser\\Application\\brave.exe"},
        {"Notepad", "C:\\Windows\\System32\\notepad.exe"}
    };
    cfg.bottom_dock_pinned = {
        {"Explorer", "C:\\Windows\\explorer.exe"}
    };

    const std::string tmp_path = (std::filesystem::temp_directory_path() / "kaishon_hud_unit_test.json").string();
    EXPECT_TRUE(SaveConfigToFile(tmp_path, cfg));

    HudConfig loaded;
    bool recovered = true;
    EXPECT_TRUE(LoadConfigFromFile(tmp_path, loaded, &recovered));
    EXPECT_TRUE(!recovered);
    EXPECT_TRUE(loaded.sysmon_enabled == cfg.sysmon_enabled);
    EXPECT_TRUE(loaded.dock_mode == cfg.dock_mode);
    EXPECT_TRUE(loaded.hide_native_taskbar == cfg.hide_native_taskbar);
    EXPECT_TRUE(loaded.music_folder == cfg.music_folder);
    EXPECT_NEAR(loaded.music_volume, cfg.music_volume, 1e-4f);
    EXPECT_TRUE(loaded.music_muted == cfg.music_muted);
    EXPECT_TRUE(loaded.music_playback_mode == cfg.music_playback_mode);
    EXPECT_TRUE(loaded.music_last_track == cfg.music_last_track);
    EXPECT_TRUE(loaded.has_initialized_defaults == true);
    EXPECT_TRUE(loaded.right_dock_apps == cfg.right_dock_apps);
    EXPECT_TRUE(loaded.bottom_dock_pinned == cfg.bottom_dock_pinned);

    {
        std::ofstream ofs(tmp_path, std::ios::out | std::ios::trunc);
        ofs << "{ not valid json !!! [";
    }
    HudConfig bad_loaded;
    bool bad_recovered = false;
    EXPECT_TRUE(!LoadConfigFromFile(tmp_path, bad_loaded, &bad_recovered));
    EXPECT_TRUE(bad_recovered);
    EXPECT_TRUE(bad_loaded.sysmon_enabled == true);
    EXPECT_TRUE(bad_loaded.dock_mode == DockZOrderMode::EdgeAutoReveal);
    EXPECT_TRUE(bad_loaded.hide_native_taskbar == true);
    EXPECT_TRUE(bad_loaded.music_playback_mode == "loop_all");

    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);

    std::cout << "[PASS] TestConfigPersistence\n";
}

} // namespace

int main() {
    TestDockMagnificationMath();
    TestFftEngine();
    TestPlaylistStateMachine();
    TestTopProcessCalculatorAndDiskFormula();
    TestTaskbarStateMachine();
    TestConfigPersistence();

    std::cout << "\nSummary: " << g_passed << " checks passed, " << g_failed << " failed.\n";
    return g_failed == 0 ? 0 : 1;
}
