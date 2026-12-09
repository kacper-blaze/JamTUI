#pragma once

#include <chrono>
#include <algorithm>
#include <functional>
#include <span>

#include "jamtui/core/error.hpp"
#include "jamtui/core/provider.hpp"

namespace jamtui {

// Ports: the two things AppController needs from the outside world.
// The real implementations are AudioPlayer (miniaudio) and Scheduler (Boost.Asio);
// the unit tests plug in trivial fakes, so the controller is tested without sound, network or threads.

class AudioOutput {
public:
    virtual ~AudioOutput() = default;

    [[nodiscard]] virtual Result<void> load(AudioBytes bytes) = 0;  // stops whatever was playing
    [[nodiscard]] virtual Result<void> play() = 0;
    [[nodiscard]] virtual Result<void> pause() = 0;
    virtual void stop() = 0;
    virtual void setVolume(float volume01) = 0;
    [[nodiscard]] virtual Result<void> seek(std::chrono::milliseconds target) = 0;  // clamped to the track

    [[nodiscard]] virtual std::chrono::milliseconds position() const = 0;
    [[nodiscard]] virtual std::chrono::milliseconds length() const = 0;
    [[nodiscard]] virtual bool finished() const = 0;  // end of the loaded track reached

    // The most recent mono samples (44.1 kHz) that are being heard right now, oldest first,
    // for the spectrum visualiser. Must be lock-free. The default (no visualiser) gives silence.
    virtual void recentSamples(std::span<float> out) const { std::ranges::fill(out, 0.0f); }
};

// Sample rate of AudioOutput::recentSamples.
inline constexpr float kOutputSampleRate = 44'100.0f;

class TaskRunner {
public:
    virtual ~TaskRunner() = default;
    // Runs `job` on some worker thread, never on the caller's UI thread.
    virtual void post(std::function<void()> job) = 0;
};

}  // namespace jamtui
