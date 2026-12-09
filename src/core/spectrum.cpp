#include "jamtui/core/spectrum.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <complex>
#include <numbers>
#include <utility>

namespace jamtui {

namespace {

constexpr float kMinHz = 50.0f;
constexpr float kMaxHz = 16'000.0f;
constexpr float kFloorDb = -50.0f;   // this loud or quieter = empty bar
constexpr float kCeilingDb = -5.0f;  // this loud or louder = full bar
constexpr float kTiltDbPerOctave = 3.0f;
constexpr float kTiltPivotHz = 1'000.0f;

// In-place iterative radix-2 Cooley-Tukey FFT. data.size() must be a power of two.
void fft(std::span<std::complex<float>> data) {
    const std::size_t n = data.size();

    // Bit-reversal permutation.
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(data[i], data[j]);
    }

    for (std::size_t len = 2; len <= n; len <<= 1) {
        const float angle = -2.0f * std::numbers::pi_v<float> / static_cast<float>(len);
        const std::complex<float> step{std::cos(angle), std::sin(angle)};
        for (std::size_t start = 0; start < n; start += len) {
            std::complex<float> w{1.0f, 0.0f};
            for (std::size_t k = 0; k < len / 2; ++k) {
                const auto even = data[start + k];
                const auto odd = data[start + k + len / 2] * w;
                data[start + k] = even + odd;
                data[start + k + len / 2] = even - odd;
                w *= step;
            }
        }
    }
}

}  // namespace

std::vector<float> computeSpectrum(std::span<const float> samples, std::size_t bands, float sampleRate) {
    std::vector<float> levels(bands, 0.0f);
    if (bands == 0 || samples.size() < 2 || sampleRate <= 0.0f) return levels;

    const std::size_t n = std::bit_floor(samples.size());
    samples = samples.last(n);  // the most recent ones

    std::vector<std::complex<float>> spectrum(n);
    for (std::size_t i = 0; i < n; ++i) {
        const float hann = 0.5f - 0.5f * std::cos(2.0f * std::numbers::pi_v<float> * static_cast<float>(i) /
                                                  static_cast<float>(n - 1));
        spectrum[i] = {samples[i] * hann, 0.0f};
    }
    fft(spectrum);

    // A full-scale sine with a Hann window peaks at n/4: that is 0 dB.
    const float reference = static_cast<float>(n) / 4.0f;
    const float binHz = sampleRate / static_cast<float>(n);
    const float maxHz = std::min(kMaxHz, sampleRate / 2.0f);
    const std::size_t lastBin = n / 2 - 1;
    if (maxHz <= kMinHz) return levels;

    for (std::size_t b = 0; b < bands; ++b) {
        const float lo = kMinHz * std::pow(maxHz / kMinHz, static_cast<float>(b) / static_cast<float>(bands));
        const float hi = kMinHz * std::pow(maxHz / kMinHz, static_cast<float>(b + 1) / static_cast<float>(bands));
        const auto first = std::clamp<std::size_t>(static_cast<std::size_t>(lo / binHz), 1, lastBin);
        const auto last = std::clamp<std::size_t>(static_cast<std::size_t>(std::ceil(hi / binHz)) - 1, first, lastBin);

        float peak = 0.0f;
        for (std::size_t k = first; k <= last; ++k) peak = std::max(peak, std::abs(spectrum[k]));

        const float centre = std::sqrt(lo * hi);
        const float db = 20.0f * std::log10(peak / reference + 1e-9f) +
                         kTiltDbPerOctave * std::log2(centre / kTiltPivotHz);
        levels[b] = std::clamp((db - kFloorDb) / (kCeilingDb - kFloorDb), 0.0f, 1.0f);
    }
    return levels;
}

}  // namespace jamtui
