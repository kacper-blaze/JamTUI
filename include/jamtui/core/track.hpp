#pragma once

#include <chrono>
#include <compare>
#include <string>

namespace jamtui {

struct Track {
    std::string id;
    std::string title;
    std::string artist;
    std::chrono::seconds duration{};
    std::string audio_url;  // empty => not playable
    std::string cover_url;  // album cover (JPEG/PNG), may be empty
    std::string source;     // id of the provider it came from ("jamendo", "deezer", "radio"); may be empty
    bool live = false;      // an endless radio stream: no length, no seeking, played while downloading

    [[nodiscard]] bool playable() const noexcept { return !audio_url.empty(); }

    // Ordering = (artist, title, duration). `id`, the URLs, `source` and `live` are deliberately
    // not part of it: two entries for the same song from different sources
    // compare equivalent, which is what we want when sorting a playlist.
    friend std::strong_ordering operator<=>(const Track& lhs, const Track& rhs) {
        if (const auto c = lhs.artist <=> rhs.artist; c != 0) return c;
        if (const auto c = lhs.title <=> rhs.title; c != 0) return c;
        return lhs.duration <=> rhs.duration;
    }
    friend bool operator==(const Track& lhs, const Track& rhs) { return (lhs <=> rhs) == 0; }
};

}  // namespace jamtui
