#pragma once

#include <chrono>
#include <memory>
#include <span>
#include <string_view>

#include "jamtui/core/error.hpp"
#include "jamtui/core/ports.hpp"
#include "jamtui/core/provider.hpp"

namespace jamtui {

// miniaudio wrapper: decodes MP3 straight from a RAM buffer and plays it on the default device.
//
// Threading contract:
//  * load/play/pause/stop/setVolume: call from ONE thread at a time (the controller serialises them).
//  * position/length/finished/available/recentSamples: lock-free, safe from any thread (UI, timer).
//  * The audio callback never allocates or locks; when the track ends it only sets a flag.
//    The timer thread notices `finished()` and loads the next track (miniaudio forbids
//    starting/stopping the device from inside the callback).
//  * Live streams (loadStream) add one decoder thread (std::jthread): it reads the network
//    stream, decodes MP3 and fills a lock-free PCM ring that the callback drains. stop() closes
//    the stream and joins the thread before the next track is loaded.
class AudioPlayer final : public AudioOutput {
public:
    AudioPlayer();
    ~AudioPlayer() override;
    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;

    // False if no playback device could be opened (headless machine, no sound server).
    [[nodiscard]] bool available() const noexcept;
    // Name of the miniaudio backend in use ("PulseAudio", "ALSA", ...), or "none".
    [[nodiscard]] std::string_view backendName() const noexcept;

    // Stops the current track and prepares `bytes` (the buffer is kept alive while it plays).
    [[nodiscard]] Result<void> load(AudioBytes bytes) override;
    // Live radio: a decoder thread turns the stream into PCM while it downloads.
    [[nodiscard]] Result<void> loadStream(LiveStreamPtr stream) override;
    [[nodiscard]] Result<void> play() override;
    [[nodiscard]] Result<void> pause() override;
    void stop() override;
    void setVolume(float volume01) override;
    // Jumps to `target` (clamped to the track). Briefly stops the device so the audio thread
    // never reads the decoder while it is being moved.
    [[nodiscard]] Result<void> seek(std::chrono::milliseconds target) override;

    [[nodiscard]] std::chrono::milliseconds position() const noexcept override;
    [[nodiscard]] std::chrono::milliseconds length() const noexcept override;  // 0 if unknown
    [[nodiscard]] bool finished() const noexcept override;
    // What is being heard now (mono, 44.1 kHz) for the spectrum visualiser; silence when not playing.
    void recentSamples(std::span<float> out) const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace jamtui
