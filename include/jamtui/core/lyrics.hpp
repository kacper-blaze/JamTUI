#pragma once

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "jamtui/core/error.hpp"

namespace jamtui {

struct LyricLine {
    std::chrono::milliseconds time{};  // when the line starts (0 for plain lyrics)
    std::string text;
};

struct Lyrics {
    std::vector<LyricLine> lines;
    bool synced = false;  // true: `time` is meaningful and the current line can be highlighted
    bool instrumental = false;
};

// LRC: "[mm:ss.xx] text" lines, sorted by time. A line may carry several time tags
// ("[00:10.00][01:20.00] chorus"); metadata tags like "[ar: ...]" are skipped.
[[nodiscard]] Lyrics parseLrc(std::string_view lrc);
// Plain text, one entry per line, not synced.
[[nodiscard]] Lyrics parsePlainLyrics(std::string_view text);

// Index of the line being sung at `position` (the last one that has started), if any.
[[nodiscard]] std::optional<std::size_t> activeLine(const Lyrics& lyrics, std::chrono::milliseconds position);

// lrclib.net answer: an object from /api/get, or an array from /api/search (the first hit is used).
// Prefers synced lyrics. NotFound-like answers come back as an Http error.
[[nodiscard]] Result<Lyrics> parseLrclibResponse(std::string_view json);

}  // namespace jamtui
