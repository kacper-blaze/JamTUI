#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "jamtui/core/provider.hpp"
#include "jamtui/net/http.hpp"

namespace jamtui {

// Deezer public search API: no key needed, but only ~30 s preview clips.
// Handy for demos (nothing to configure) and for quick manual testing of auto-advance.
class DeezerProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept { return "deezer"; }
    [[nodiscard]] std::string_view name() const noexcept { return "Deezer (30 s previews)"; }
    [[nodiscard]] Result<std::vector<Track>> search(std::string_view query, std::size_t limit);
    // Deezer has no tag filter in /search, so a "genre preset" is just a text query.
    [[nodiscard]] Result<std::vector<Track>> browse(std::string_view tag, std::size_t limit);
    [[nodiscard]] Result<AudioBytes> fetchAudio(const Track& track);
    [[nodiscard]] Result<CoverImage> fetchCover(const Track& track);
};

static_assert(MusicProvider<DeezerProvider>);

}  // namespace jamtui
