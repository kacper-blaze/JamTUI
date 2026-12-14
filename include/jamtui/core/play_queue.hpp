#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <vector>

#include "jamtui/core/track.hpp"

namespace jamtui {

enum class RepeatMode { Off, All, One };

// Pure playlist logic: no audio, no network, no threads. Callers synchronise access.
//
// Shuffle does not reorder the tracks themselves: it plays them along a random permutation
// (`order_`), so the list on screen keeps its order and turning shuffle off continues from
// the current track in normal order.
class PlayQueue {
public:
    // Replaces the content and points at the first track (or at nothing if empty).
    void setTracks(std::vector<Track> tracks);

    [[nodiscard]] std::span<const Track> tracks() const noexcept { return tracks_; }
    [[nodiscard]] bool empty() const noexcept { return tracks_.empty(); }
    [[nodiscard]] std::optional<std::size_t> currentIndex() const noexcept;
    [[nodiscard]] const Track* current() const noexcept;

    // Jumps to `index` (an index into tracks()). In shuffle mode a new random order starts there.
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

    // Shuffle on: the current track stays, the rest follows in random order.
    void setShuffle(bool on);
    [[nodiscard]] bool shuffle() const noexcept { return shuffle_; }
    // Makes the random order reproducible (unit tests).
    void seed(std::uint32_t value) { rng_.seed(value); }

private:
    void rebuildOrder(std::optional<std::size_t> first);

    std::vector<Track> tracks_;
    std::vector<std::size_t> order_;  // play order: indices into tracks_
    std::optional<std::size_t> pos_;  // position in order_
    RepeatMode repeat_ = RepeatMode::Off;
    bool shuffle_ = false;
    std::mt19937 rng_{std::random_device{}()};
};

}  // namespace jamtui
