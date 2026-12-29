#include "fft.h"

#include <algorithm>
#include <cmath>

namespace kaishon {

namespace {
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kMinFreqHz = 20.0f;
constexpr float kMaxFreqHz = 16000.0f;
constexpr float kNoiseFloor = 1e-6f;
constexpr float kMinDb = -58.0f;
constexpr float kMaxDb = 0.0f;
} // namespace

AudioFft::AudioFft() {
    for (size_t i = 0; i < kFftSize; ++i) {
        hann_window_[i] = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(i) /
                                                  static_cast<float>(kFftSize - 1)));
    }

    size_t log2n = 0;
    for (size_t n = kFftSize; n > 1; n >>= 1) {
        ++log2n;
    }
    for (size_t i = 0; i < kFftSize; ++i) {
        size_t rev = 0;
        size_t x = i;
        for (size_t b = 0; b < log2n; ++b) {
            rev = (rev << 1u) | (x & 1u);
            x >>= 1u;
        }
        bit_reverse_[i] = rev;
    }
}

void AudioFft::ExecuteRadix2(std::array<float, kFftSize>& real,
                             std::array<float, kFftSize>& imag) const {
    for (size_t i = 0; i < kFftSize; ++i) {
        size_t j = bit_reverse_[i];
        if (i < j) {
            std::swap(real[i], real[j]);
            std::swap(imag[i], imag[j]);
        }
    }

    for (size_t len = 2; len <= kFftSize; len <<= 1u) {
        const float angle = -kTwoPi / static_cast<float>(len);
        const float w_len_r = std::cos(angle);
        const float w_len_i = std::sin(angle);
        const size_t half = len >> 1u;

        for (size_t i = 0; i < kFftSize; i += len) {
            float wr = 1.0f;
            float wi = 0.0f;
            for (size_t j = 0; j < half; ++j) {
                const size_t even = i + j;
                const size_t odd = even + half;
                const float tr = wr * real[odd] - wi * imag[odd];
                const float ti = wr * imag[odd] + wi * real[odd];
                real[odd] = real[even] - tr;
                imag[odd] = imag[even] - ti;
                real[even] += tr;
                imag[even] += ti;

                const float next_wr = wr * w_len_r - wi * w_len_i;
                wi = wr * w_len_i + wi * w_len_r;
                wr = next_wr;
            }
        }
    }
}

void AudioFft::ComputeMagnitudes(const float* samples,
                                 std::array<float, kFftSize / 2>& out_mags) const {
    if (!samples) {
        out_mags.fill(0.0f);
        return;
    }

    std::array<float, kFftSize> real{};
    std::array<float, kFftSize> imag{};
    for (size_t i = 0; i < kFftSize; ++i) {
        real[i] = samples[i] * hann_window_[i];
        imag[i] = 0.0f;
    }

    ExecuteRadix2(real, imag);

    // Compensate for Hann coherent gain (0.5) and FFT size (N/2).
    constexpr float kNorm = 4.0f / static_cast<float>(kFftSize);
    for (size_t i = 0; i < kFftSize / 2; ++i) {
        const float mag = std::sqrt(real[i] * real[i] + imag[i] * imag[i]) * kNorm;
        out_mags[i] = std::isfinite(mag) ? mag : 0.0f;
    }
}

void AudioFft::ComputeLogBands(const float* samples,
                               float sample_rate,
                               std::array<float, kVisualizerBars>& out_bands) const {
    out_bands.fill(0.0f);
    if (!samples || sample_rate <= 0.0f) {
        return;
    }

    std::array<float, kFftSize / 2> mags{};
    ComputeMagnitudes(samples, mags);

    const float nyquist = sample_rate * 0.5f;
    const float max_freq = std::min(kMaxFreqHz, nyquist);
    if (max_freq <= kMinFreqHz) {
        return;
    }

    const float log_min = std::log(kMinFreqHz);
    const float log_max = std::log(max_freq);

    for (size_t b = 0; b < kVisualizerBars; ++b) {
        const float t0 = static_cast<float>(b) / static_cast<float>(kVisualizerBars);
        const float t1 = static_cast<float>(b + 1) / static_cast<float>(kVisualizerBars);
        const float f0 = std::exp(log_min + t0 * (log_max - log_min));
        const float f1 = std::exp(log_min + t1 * (log_max - log_min));

        size_t bin0 = std::min(static_cast<size_t>(std::floor(f0 * static_cast<float>(kFftSize) / sample_rate)),
                               mags.size() - 1);
        size_t bin1 = std::min(static_cast<size_t>(std::ceil(f1 * static_cast<float>(kFftSize) / sample_rate)),
                               mags.size() - 1);
        if (bin0 == 0) {
            bin0 = 1; // skip DC
        }
        if (bin1 < bin0) {
            bin1 = bin0;
        }

        float peak = 0.0f;
        for (size_t k = bin0; k <= bin1; ++k) {
            peak = std::max(peak, mags[k]);
        }

        if (peak <= kNoiseFloor) {
            out_bands[b] = 0.0f;
            continue;
        }

        // Gentle tilt compensation so treble stays lively next to bass.
        const float tilt = 1.0f + 0.55f * t0;
        const float db = 20.0f * std::log10(peak * tilt);
        const float norm = (db - kMinDb) / (kMaxDb - kMinDb);
        out_bands[b] = std::clamp(norm, 0.0f, 1.0f);
    }
}

size_t AudioFft::FrequencyToBin(float freq_hz, float sample_rate) {
    if (sample_rate <= 0.0f || freq_hz <= 0.0f) {
        return 0;
    }
    const float bin = (freq_hz * static_cast<float>(kFftSize)) / sample_rate;
    const size_t max_bin = (kFftSize / 2) - 1;
    return std::min(static_cast<size_t>(std::lround(bin)), max_bin);
}

} // namespace kaishon
