#pragma once

#include "fft.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <string>

namespace kaishon {

// Lock-free Single-Producer Single-Consumer ring buffer for FFT visualization samples.
// Power-of-two capacity guarantees zero modulo division and zero locking inside audio callback.
template <size_t CapacityPow2>
class LockFreeRingBuffer {
    static_assert((CapacityPow2 & (CapacityPow2 - 1)) == 0, "Capacity must be power of two");

public:
    void Push(float sample) {
        const size_t w = write_idx_.load(std::memory_order_relaxed);
        buffer_[w & (CapacityPow2 - 1)] = sample;
        write_idx_.store(w + 1, std::memory_order_release);
    }

    // Copies the most recent Count samples (oldest -> newest) into out.
    template <size_t Count>
    void ReadLatest(std::array<float, Count>& out) const {
        const size_t w = write_idx_.load(std::memory_order_acquire);
        const size_t start = w - Count;
        for (size_t i = 0; i < Count; ++i) {
            out[i] = buffer_[(start + i) & (CapacityPow2 - 1)];
        }
    }

    void Clear() {
        buffer_.fill(0.0f);
        write_idx_.store(0, std::memory_order_release);
    }

private:
    std::array<float, CapacityPow2> buffer_{};
    std::atomic<size_t> write_idx_{0};
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    bool Initialize();
    void Shutdown();

    bool LoadTrack(const std::wstring& file_path, bool auto_play = true);
    void UnloadTrack();

    void Play();
    void Pause();
    void TogglePlayPause();
    void SeekToRatio(float ratio_0_to_1);

    void SetVolume(float vol_0_to_1);
    float Volume() const { return volume_.load(std::memory_order_relaxed); }

    void SetMuted(bool muted);
    bool IsMuted() const { return muted_.load(std::memory_order_relaxed); }

    bool IsPlaying() const { return is_playing_.load(std::memory_order_relaxed); }
    bool HasTrack() const { return has_track_.load(std::memory_order_relaxed); }

    double CurrentSeconds() const;
    double TotalSeconds() const;
    float ProgressRatio() const;

    // Returns true once when playback reaches end of file.
    bool ConsumeTrackEnded();

    // Computes latest 28 logarithmic visualizer bands from the lock-free ring buffer.
    void ComputeVisualizerBands(std::array<float, kVisualizerBars>& out_bands) const;

    // Internal callback invoked by miniaudio thread (zero mutex locks, zero heap allocations).
    void RenderAudioFrames(void* output_buffer, uint32_t frame_count);

private:
    struct Impl;
    Impl* impl_ = nullptr;

    std::atomic<bool> is_playing_{false};
    std::atomic<bool> has_track_{false};
    std::atomic<bool> muted_{false};
    std::atomic<float> volume_{0.75f};
    std::atomic<bool> track_ended_{false};

    std::atomic<int64_t> pending_seek_frame_{-1};
    std::atomic<uint64_t> cursor_frame_{0};
    std::atomic<uint64_t> total_frames_{0};
    std::atomic<uint32_t> sample_rate_{44100};

    LockFreeRingBuffer<4096> fft_ring_;
    AudioFft fft_;
};

} // namespace kaishon
