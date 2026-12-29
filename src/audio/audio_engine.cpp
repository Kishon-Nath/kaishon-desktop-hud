#include "audio_engine.h"

#include <algorithm>
#include <cstring>

// Restrict miniaudio strictly to decoding + WASAPI playback for minimal binary size and RAM.
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#ifdef _WIN32
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_WASAPI
#endif

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace kaishon {

struct AudioEngine::Impl {
    ma_decoder decoder{};
    bool decoder_init = false;

    ma_device device{};
    bool device_init = false;
    uint32_t channels = 2;
    uint32_t sample_rate = 44100;
};

namespace {
void MiniaudioDataCallback(ma_device* device, void* output, const void* /*input*/, ma_uint32 frame_count) {
    auto* engine = static_cast<AudioEngine*>(device->pUserData);
    if (engine) {
        engine->RenderAudioFrames(output, frame_count);
    } else if (output) {
        std::memset(output, 0, frame_count * device->playback.channels * sizeof(float));
    }
}
} // namespace

AudioEngine::AudioEngine()
    : impl_(new Impl()) {}

AudioEngine::~AudioEngine() {
    Shutdown();
    delete impl_;
    impl_ = nullptr;
}

bool AudioEngine::Initialize() {
    return impl_ != nullptr;
}

void AudioEngine::Shutdown() {
    UnloadTrack();
}

void AudioEngine::UnloadTrack() {
    is_playing_.store(false, std::memory_order_release);
    has_track_.store(false, std::memory_order_release);
    track_ended_.store(false, std::memory_order_release);
    pending_seek_frame_.store(-1, std::memory_order_release);

    if (impl_->device_init) {
        ma_device_stop(&impl_->device);
        ma_device_uninit(&impl_->device);
        impl_->device_init = false;
    }

    if (impl_->decoder_init) {
        ma_decoder_uninit(&impl_->decoder);
        impl_->decoder_init = false;
    }

    cursor_frame_.store(0, std::memory_order_relaxed);
    total_frames_.store(0, std::memory_order_relaxed);
    fft_ring_.Clear();
}

bool AudioEngine::LoadTrack(const std::wstring& file_path, bool auto_play) {
    UnloadTrack();
    if (!impl_ || file_path.empty()) {
        return false;
    }

    ma_decoder_config dec_cfg = ma_decoder_config_init(ma_format_f32, 2, 0);
    if (ma_decoder_init_file_w(file_path.c_str(), &dec_cfg, &impl_->decoder) != MA_SUCCESS) {
        return false;
    }
    impl_->decoder_init = true;
    impl_->channels = impl_->decoder.outputChannels;
    impl_->sample_rate = impl_->decoder.outputSampleRate > 0 ? impl_->decoder.outputSampleRate : 44100;
    sample_rate_.store(impl_->sample_rate, std::memory_order_relaxed);

    ma_uint64 length = 0;
    if (ma_decoder_get_length_in_pcm_frames(&impl_->decoder, &length) == MA_SUCCESS) {
        total_frames_.store(static_cast<uint64_t>(length), std::memory_order_relaxed);
    } else {
        total_frames_.store(0, std::memory_order_relaxed);
    }
    cursor_frame_.store(0, std::memory_order_relaxed);

    ma_device_config dev_cfg = ma_device_config_init(ma_device_type_playback);
    dev_cfg.playback.format = ma_format_f32;
    dev_cfg.playback.channels = impl_->channels;
    dev_cfg.sampleRate = impl_->sample_rate;
    dev_cfg.dataCallback = MiniaudioDataCallback;
    dev_cfg.pUserData = this;

    if (ma_device_init(nullptr, &dev_cfg, &impl_->device) != MA_SUCCESS) {
        ma_decoder_uninit(&impl_->decoder);
        impl_->decoder_init = false;
        return false;
    }
    impl_->device_init = true;

    has_track_.store(true, std::memory_order_release);
    track_ended_.store(false, std::memory_order_release);
    is_playing_.store(auto_play, std::memory_order_release);

    if (ma_device_start(&impl_->device) != MA_SUCCESS) {
        UnloadTrack();
        return false;
    }

    return true;
}

void AudioEngine::Play() {
    if (!has_track_.load(std::memory_order_acquire) || !impl_->device_init) {
        return;
    }
    is_playing_.store(true, std::memory_order_release);
}

void AudioEngine::Pause() {
    is_playing_.store(false, std::memory_order_release);
}

void AudioEngine::TogglePlayPause() {
    if (!has_track_.load(std::memory_order_acquire)) {
        return;
    }
    const bool playing = is_playing_.load(std::memory_order_relaxed);
    is_playing_.store(!playing, std::memory_order_release);
}

void AudioEngine::SeekToRatio(float ratio_0_to_1) {
    const uint64_t total = total_frames_.load(std::memory_order_relaxed);
    if (!has_track_.load(std::memory_order_acquire) || total == 0) {
        return;
    }
    const float clamped = std::clamp(ratio_0_to_1, 0.0f, 1.0f);
    const int64_t target = static_cast<int64_t>(clamped * static_cast<double>(total));
    pending_seek_frame_.store(target, std::memory_order_release);
    cursor_frame_.store(static_cast<uint64_t>(std::max<int64_t>(0, target)), std::memory_order_relaxed);
    track_ended_.store(false, std::memory_order_release);
}

void AudioEngine::SetVolume(float vol_0_to_1) {
    volume_.store(std::clamp(vol_0_to_1, 0.0f, 1.0f), std::memory_order_relaxed);
}

void AudioEngine::SetMuted(bool muted) {
    muted_.store(muted, std::memory_order_relaxed);
}

double AudioEngine::CurrentSeconds() const {
    const uint32_t sr = sample_rate_.load(std::memory_order_relaxed);
    if (sr == 0) {
        return 0.0;
    }
    return static_cast<double>(cursor_frame_.load(std::memory_order_relaxed)) / static_cast<double>(sr);
}

double AudioEngine::TotalSeconds() const {
    const uint32_t sr = sample_rate_.load(std::memory_order_relaxed);
    if (sr == 0) {
        return 0.0;
    }
    return static_cast<double>(total_frames_.load(std::memory_order_relaxed)) / static_cast<double>(sr);
}

float AudioEngine::ProgressRatio() const {
    const uint64_t total = total_frames_.load(std::memory_order_relaxed);
    if (total == 0) {
        return 0.0f;
    }
    const uint64_t cur = cursor_frame_.load(std::memory_order_relaxed);
    return std::clamp(static_cast<float>(static_cast<double>(cur) / static_cast<double>(total)), 0.0f, 1.0f);
}

bool AudioEngine::ConsumeTrackEnded() {
    return track_ended_.exchange(false, std::memory_order_acq_rel);
}

void AudioEngine::ComputeVisualizerBands(std::array<float, kVisualizerBars>& out_bands) const {
    std::array<float, kFftSize> samples{};
    fft_ring_.ReadLatest(samples);
    const float sr = static_cast<float>(sample_rate_.load(std::memory_order_relaxed));
    fft_.ComputeLogBands(samples.data(), sr > 0.0f ? sr : 44100.0f, out_bands);
}

void AudioEngine::RenderAudioFrames(void* output_buffer, uint32_t frame_count) {
    auto* out = static_cast<float*>(output_buffer);
    const uint32_t channels = impl_ ? impl_->channels : 2;
    const size_t total_samples = static_cast<size_t>(frame_count) * channels;

    if (!out || !impl_ || !impl_->decoder_init) {
        if (out) {
            std::memset(out, 0, total_samples * sizeof(float));
        }
        return;
    }

    // Handle lock-free seek requests.
    const int64_t seek_req = pending_seek_frame_.exchange(-1, std::memory_order_acq_rel);
    if (seek_req >= 0) {
        ma_decoder_seek_to_pcm_frame(&impl_->decoder, static_cast<ma_uint64>(seek_req));
        cursor_frame_.store(static_cast<uint64_t>(seek_req), std::memory_order_relaxed);
    }

    if (!is_playing_.load(std::memory_order_acquire)) {
        std::memset(out, 0, total_samples * sizeof(float));
        return;
    }

    ma_uint64 frames_read = 0;
    ma_decoder_read_pcm_frames(&impl_->decoder, out, frame_count, &frames_read);

    // Zero tail if EOF reached.
    if (frames_read < frame_count) {
        const size_t samples_read = static_cast<size_t>(frames_read) * channels;
        std::memset(out + samples_read, 0, (total_samples - samples_read) * sizeof(float));
    }

    const float gain = muted_.load(std::memory_order_relaxed) ? 0.0f : volume_.load(std::memory_order_relaxed);

    // Push mono mixdown into lock-free ring buffer (pre-volume or gentle post-volume?
    // Pre-mute post-volume feels natural, and keeps FFT zero-lock/zero-alloc).
    for (ma_uint64 f = 0; f < frames_read; ++f) {
        float mono = 0.0f;
        for (uint32_t c = 0; c < channels; ++c) {
            mono += out[f * channels + c];
        }
        mono /= static_cast<float>(channels > 0 ? channels : 1);
        fft_ring_.Push(mono);
    }

    if (gain != 1.0f) {
        for (size_t i = 0; i < total_samples; ++i) {
            out[i] *= gain;
        }
    }

    ma_uint64 cursor = 0;
    if (ma_decoder_get_cursor_in_pcm_frames(&impl_->decoder, &cursor) == MA_SUCCESS) {
        cursor_frame_.store(static_cast<uint64_t>(cursor), std::memory_order_relaxed);
    }

    if (frames_read < frame_count) {
        is_playing_.store(false, std::memory_order_release);
        track_ended_.store(true, std::memory_order_release);
    }
}

} // namespace kaishon
