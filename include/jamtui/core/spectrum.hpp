#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace jamtui {

// How many recent samples the visualiser looks at (a power of two for the FFT).
// 2048 samples = about 46 ms at 44.1 kHz, ~21.5 Hz per FFT bin.
inline constexpr std::size_t kSpectrumWindow = 2048;

// Turns recent mono samples into `bands` bar heights in 0..1 for the spectrum visualiser.
// Hann window + radix-2 FFT, then log-spaced bands from 50 Hz up to 16 kHz (or Nyquist).
// Each band takes its loudest bin, in decibels, with a +3 dB/octave tilt so that music
// (which has much less energy in the treble) looks balanced. Silence gives all zeros.
// If the sample count is not a power of two, only the most recent 2^k samples are used.
[[nodiscard]] std::vector<float> computeSpectrum(std::span<const float> samples, std::size_t bands,
                                                 float sampleRate);

}  // namespace jamtui
