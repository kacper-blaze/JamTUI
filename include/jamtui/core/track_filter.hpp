#pragma once

#include <span>
#include <string_view>
#include <vector>

#include "jamtui/core/track.hpp"

namespace jamtui {

enum class SortKey { None, Artist, Title, Duration };

// Local filtering/sorting of an already downloaded result list (no new API request).
// `needle` is matched case-insensitively (ASCII) against title and artist.
// SortKey::Artist uses the full Track ordering (artist, title, duration).
// Returns a copy, so the caller can safely hold it while another thread replaces the source list.
[[nodiscard]] std::vector<Track> filterAndSort(std::span<const Track> tracks, std::string_view needle,
                                               SortKey key = SortKey::None, bool descending = false);

[[nodiscard]] bool containsIgnoreCase(std::string_view haystack, std::string_view needle) noexcept;

}  // namespace jamtui
