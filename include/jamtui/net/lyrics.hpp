#pragma once

#include <chrono>
#include <string_view>

#include "jamtui/core/lyrics.hpp"

namespace jamtui::net {

// Looks the song up on lrclib.net (free, no key). With an artist: the exact /api/get first, then
// /api/search; without one (a radio title like "Song - Band"): a free-text /api/search.
// Matches the LyricsLookup port.
[[nodiscard]] Result<Lyrics> lookupLyrics(std::string_view artist, std::string_view title, std::chrono::seconds duration);

}  // namespace jamtui::net
