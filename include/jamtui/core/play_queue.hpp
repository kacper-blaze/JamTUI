#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "jamtui/core/track.hpp"

namespace jamtui {

enum class RepeatMode { Off, All, One };

// Pure playlist logic: no audio, no network, no threads. Callers synchronise access.
class PlayQueue {
public:
    // Replaces the content and points at the first track (or at nothing if empty).
    void setTracks(std::vector<Track> tracks);

    [[nodiscard]] std::span<const Track> tracks() const noexcept { return tracks_; }
    [[nodiscard]] bool empty() const noexcept { return tracks_.empty(); }
    [[nodiscard]] std::optional<std::size_t> currentIndex() const noexcept { return index_; }
    [[nodiscard]] const Track* current() const noexcept;

    bool select(std::size_t index);

    // User pressed "Next". Wraps only in RepeatMode::All; returns nullptr at the end otherwise.
    const Track* next();
    // User pressed "Prev". At the first track: wraps in All, otherwise stays (restart).
    const Track* previous();
    // The track ended by itself. RepeatMode::One replays it, the rest behaves like next().
    const Track* onTrackFinished();
    // The track onTrackFinished() would move to, without moving (used to download it in advance).
    [[nodiscard]] const Track* peekAfterFinish() const noexcept;

    void setRepeat(RepeatMode mode) noexcept { repeat_ = mode; }
    [[nodiscard]] RepeatMode repeat() const noexcept { return repeat_; }

private:
    std::vector<Track> tracks_;
    std::optional<std::size_t> index_;
    RepeatMode repeat_ = RepeatMode::Off;
};

}  // namespace jamtui
