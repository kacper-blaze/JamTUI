#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "jamtui/core/error.hpp"
#include "jamtui/core/lyrics.hpp"
#include "jamtui/core/provider.hpp"

namespace jamtui {

// Ports: the two things AppController needs from the outside world.
// The real implementations are AudioPlayer (miniaudio) and Scheduler (Boost.Asio);
// the unit tests plug in trivial fakes, so the controller is tested without sound, network or threads.

// An endless audio stream (internet radio) that is downloaded in the background while it plays.
// The real one is net::IcyStream; tests use a fake that serves bytes from memory.
class LiveStream {
public:
    virtual ~LiveStream() = default;
    // Blocks until at least one byte is available. 0 = the stream ended, failed or was closed.
    virtual std::size_t read(std::span<std::uint8_t> out) = 0;
    // Stops the download and wakes up read() (which then returns 0). Safe from any thread, idempotent.
    virtual void close() = 0;
    // The song the station is playing now (its ICY "StreamTitle"), empty if it does not say.
    [[nodiscard]] virtual std::string title() const = 0;
};
using LiveStreamPtr = std::shared_ptr<LiveStream>;

class AudioOutput {
public:
    virtual ~AudioOutput() = default;

    [[nodiscard]] virtual Result<void> load(AudioBytes bytes) = 0;  // stops whatever was playing
    // Plays a live stream while it downloads (stops whatever was playing). finished() becomes
    // true when the stream ends. Seeking is not possible. Default: not supported.
    [[nodiscard]] virtual Result<void> loadStream(LiveStreamPtr stream) {
        (void)stream;
        return fail(ErrorCode::Decode, "live streams are not supported by this player");
    }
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

// Finds lyrics (lrclib.net in the app). For a radio song the artist may be empty and `title`
// is the station's whole "Artist - Song" text. `duration` 0 = unknown.
using LyricsLookup =
    std::function<Result<Lyrics>(std::string_view artist, std::string_view title, std::chrono::seconds duration)>;

// Sample rate of AudioOutput::recentSamples.
inline constexpr float kOutputSampleRate = 44'100.0f;

class TaskRunner {
public:
    virtual ~TaskRunner() = default;
    // Runs `job` on some worker thread, never on the caller's UI thread.
    virtual void post(std::function<void()> job) = 0;
};

}  // namespace jamtui
