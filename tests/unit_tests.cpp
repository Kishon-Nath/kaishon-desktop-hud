#include "audio/fft.h"
#include "audio/playlist.h"
#include "core/config.h"
#include "telemetry/top_process_calc.h"
#include "widgets/dock_math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include <vector>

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
    const float exact_peak = ComputeTargetScale(200.0f, 200.0f);
    EXPECT_NEAR(exact_peak, 1.62f, 1e-6f);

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

    // Halfway inside radius: cos^2(pi/4) = 0.5 -> scale = 1.0 + 0.5 * (1.62 - 1.0) = 1.31.
    EXPECT_NEAR(ComputeTargetScale(200.0f + kInfluenceRadius * 0.5f, 200.0f), 1.31f, 1e-5f);

    // Edge inputs produce finite 1.0f (zero NaN/Inf).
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

    // Smoothing converges to target and stops reporting movement.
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

    // 1. Silence produces all zeros (no NaN / -Inf).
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

    // 2. Pure 1 kHz sine wave at 44100 Hz peaks sharply in the exact ~1 kHz bin.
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
    // Far-away bin (e.g., ~5 kHz) must be near zero.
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

    // Empty playlist never crashes or divides by zero.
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

    // Sequence mode stops at end on auto-advance.
    {
        PlaylistController pl(1);
        pl.SetMode(PlaybackMode::Sequence);
        pl.SetTrackCount(3, 0);
        EXPECT_TRUE(pl.Next(true) == 1);
        EXPECT_TRUE(pl.Next(true) == 2);
        EXPECT_TRUE(pl.Next(true) == -1);
    }

    // LoopAll wraps around cleanly.
    {
        PlaylistController pl(2);
        pl.SetMode(PlaybackMode::LoopAll);
        pl.SetTrackCount(3, 0);
        EXPECT_TRUE(pl.Next(true) == 1);
        EXPECT_TRUE(pl.Next(true) == 2);
        EXPECT_TRUE(pl.Next(true) == 0);
        EXPECT_TRUE(pl.Prev() == 2);
    }

    // LoopOne always stays on same track on auto-advance.
    {
        PlaylistController pl(3);
        pl.SetMode(PlaybackMode::LoopOne);
        pl.SetTrackCount(5, 2);
        for (int i = 0; i < 6; ++i) {
            EXPECT_TRUE(pl.Next(true) == 2);
        }
        // Manual next still moves forward.
        EXPECT_TRUE(pl.Next(false) == 3);
    }

    // Shuffle visits every track exactly once per cycle without duplicates.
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
            EXPECT_TRUE(seen.insert(idx).second); // no duplicates
        }
        EXPECT_TRUE(seen.size() == kCount);

        // Second cycle also visits every track exactly once without immediate repeat at boundary.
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

    // Random never repeats exact same index back-to-back when count > 1.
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

void TestTopProcessCalculator() {
    using namespace kaishon;
    constexpr uint64_t kWall = 20000000ULL; // 2.0 seconds in 100ns units
    TopProcessCalculator calc(4); // 4 logical cores (like i3-1005G1: 2C/4T)

    std::vector<ProcessSample> tick1 = {
        {0, "System Idle Process", 1000000ULL, 8192ULL},
        {100, "brave.exe", 5000000ULL, 600ULL * 1024 * 1024},
        {200, "msedge.exe", 2000000ULL, 1500ULL * 1024 * 1024},
        {300, "shortlived.exe", 1000000ULL, 100ULL * 1024 * 1024}
    };
    TopProcessResult r1 = calc.Update(tick1, kWall);
    // PID 0 excluded from tracking and Top CPU.
    EXPECT_TRUE(r1.top_cpu_pid != 0 || r1.top_cpu_pct == 0.0);
    EXPECT_TRUE(r1.top_mem_name == "msedge.exe");
    EXPECT_TRUE(r1.top_mem_pid == 200);
    EXPECT_TRUE(calc.TrackedPidCount() == 3);

    // Tick 2: PID 0 gains huge time (must be ignored!), brave.exe uses 20M / (20M * 4) = 25%.
    // shortlived.exe exits, newapp.exe spawns with extreme value to test clamping.
    std::vector<ProcessSample> tick2 = {
        {0, "System Idle Process", 900000000ULL, 999999999999ULL},
        {100, "brave.exe", 25000000ULL, 700ULL * 1024 * 1024},
        {200, "msedge.exe", 6000000ULL, 1600ULL * 1024 * 1024},
        {400, "newapp.exe", 99999999ULL, 50ULL * 1024 * 1024}
    };
    TopProcessResult r2 = calc.Update(tick2, kWall);
    EXPECT_TRUE(r2.top_cpu_pid == 100);
    EXPECT_TRUE(r2.top_cpu_name == "brave.exe");
    EXPECT_NEAR(r2.top_cpu_pct, 25.0, 0.01);
    EXPECT_TRUE(r2.top_mem_pid == 200);
    EXPECT_TRUE(r2.top_mem_name == "msedge.exe");
    // Dead PID 300 must be pruned.
    EXPECT_TRUE(calc.TrackedPidCount() == 3);

    // Tick 3: extreme delta clamps cleanly to 100.0%.
    std::vector<ProcessSample> tick3 = {
        {100, "brave.exe", 25000000ULL, 700ULL * 1024 * 1024},
        {200, "msedge.exe", 6000000ULL, 1600ULL * 1024 * 1024},
        {400, "newapp.exe", 500000000ULL, 50ULL * 1024 * 1024}
    };
    TopProcessResult r3 = calc.Update(tick3, kWall);
    EXPECT_TRUE(r3.top_cpu_pid == 400);
    EXPECT_NEAR(r3.top_cpu_pct, 100.0, 1e-6);

    // FormatBytes sanity check.
    EXPECT_TRUE(TopProcessCalculator::FormatBytes(1024ULL * 1024ULL * 480ULL) == "480 MB");
    EXPECT_TRUE(TopProcessCalculator::FormatBytes(1524713390ULL) == "1.42 GB");

    std::cout << "[PASS] TestTopProcessCalculator\n";
}

void TestConfigPersistence() {
    using namespace kaishon;

    HudConfig cfg = HudConfig::MakeDefault();
    cfg.sysmon_enabled = false;
    cfg.dock_mode = DockZOrderMode::DesktopOnly;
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
    EXPECT_TRUE(loaded.music_folder == cfg.music_folder);
    EXPECT_NEAR(loaded.music_volume, cfg.music_volume, 1e-4f);
    EXPECT_TRUE(loaded.music_muted == cfg.music_muted);
    EXPECT_TRUE(loaded.music_playback_mode == cfg.music_playback_mode);
    EXPECT_TRUE(loaded.music_last_track == cfg.music_last_track);
    EXPECT_TRUE(loaded.has_initialized_defaults == true);
    EXPECT_TRUE(loaded.right_dock_apps == cfg.right_dock_apps);
    EXPECT_TRUE(loaded.bottom_dock_pinned == cfg.bottom_dock_pinned);

    // Malformed JSON gracefully recovers to defaults.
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
    TestTopProcessCalculator();
    TestConfigPersistence();

    std::cout << "\nSummary: " << g_passed << " checks passed, " << g_failed << " failed.\n";
    return g_failed == 0 ? 0 : 1;
}
