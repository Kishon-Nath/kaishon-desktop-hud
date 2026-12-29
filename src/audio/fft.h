#pragma once

#include <array>
#include <cstddef>

namespace kaishon {

constexpr size_t kFftSize = 1024;
constexpr size_t kVisualizerBars = 28;

class AudioFft {
public:
    AudioFft();

    // Computes raw single-sided magnitude spectrum (size = kFftSize / 2) using Hann window + Radix-2 Cooley-Tukey FFT.
    // Input must point to kFftSize real samples.
    void ComputeMagnitudes(const float* samples, std::array<float, kFftSize / 2>& out_mags) const;

    // Computes 28 normalized [0.0, 1.0] logarithmic frequency bands spanning 20 Hz - 16 kHz.
    void ComputeLogBands(const float* samples,
                         float sample_rate,
                         std::array<float, kVisualizerBars>& out_bands) const;

    // Returns FFT bin index closest to the target frequency in Hz.
    static size_t FrequencyToBin(float freq_hz, float sample_rate);

private:
    void ExecuteRadix2(std::array<float, kFftSize>& real,
                       std::array<float, kFftSize>& imag) const;

    std::array<float, kFftSize> hann_window_{};
    std::array<size_t, kFftSize> bit_reverse_{};
};

} // namespace kaishon
