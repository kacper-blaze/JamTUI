#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "jamtui/core/music_source.hpp"
#include "jamtui/core/provider.hpp"

namespace jamtui {

// Internet radio from the free Radio Browser directory (https://www.radio-browser.info, no key).
// Search finds stations by name, the genre presets find them by tag. Only MP3 stations are
// listed, because that is what the decoder plays. Every station is a `live` track: it is
// played with openStream() while it downloads, never downloaded as a whole.
class RadioProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept { return "radio"; }
    [[nodiscard]] std::string_view name() const noexcept { return "Radio (Radio Browser)"; }
    [[nodiscard]] Result<std::vector<Track>> search(std::string_view query, std::size_t limit);
    [[nodiscard]] Result<std::vector<Track>> browse(std::string_view tag, std::size_t limit);
    [[nodiscard]] Result<AudioBytes> fetchAudio(const Track& track);  // always an error: use openStream
    [[nodiscard]] Result<CoverImage> fetchCover(const Track& track);   // the station logo, if any
    [[nodiscard]] Result<LiveStreamPtr> openStream(const Track& track);

    // Stations shown in the "Radio" tab without searching: Radio 1.7 (the AGH student radio)
    // and a few other stations from Kraków.
    [[nodiscard]] static std::vector<Track> presets();
};

static_assert(MusicProvider<RadioProvider>);
static_assert(LiveProvider<RadioProvider>);

}  // namespace jamtui
