#pragma once

#include <chrono>
#include <memory>
#include <string_view>

#include "jamtui/core/error.hpp"
#include "jamtui/core/provider.hpp"

namespace jamtui {

// miniaudio wrapper: decodes MP3 straight from a RAM buffer and plays it on the default device.
//
// Threading contract:
//  * load/play/pause/stop/setVolume: call from ONE thread at a time (the controller serialises them).
//  * position/length/finished/available: lock-free, safe from any thread (UI, timer).
//  * The audio callback never allocates or locks; when the track ends it only sets a flag.
//    The timer thread notices `finished()` and loads the next track (miniaudio forbids
//    starting/stopping the device from inside the callback).
class AudioPlayer {
public:
    AudioPlayer();
    ~AudioPlayer();
    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;

    // False if no playback device could be opened (headless machine, no sound server).
    [[nodiscard]] bool available() const noexcept;
    // Name of the miniaudio backend in use ("PulseAudio", "ALSA", ...), or "none".
    [[nodiscard]] std::string_view backendName() const noexcept;

    // Stops the current track and prepares `bytes` (the buffer is kept alive while it plays).
    [[nodiscard]] Result<void> load(AudioBytes bytes);
    [[nodiscard]] Result<void> play();
    [[nodiscard]] Result<void> pause();
    void stop();
    void setVolume(float volume01);

    [[nodiscard]] std::chrono::milliseconds position() const noexcept;
    [[nodiscard]] std::chrono::milliseconds length() const noexcept;  // 0 if unknown
    [[nodiscard]] bool finished() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace jamtui
