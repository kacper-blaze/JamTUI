#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "jamtui/core/provider.hpp"
#include "jamtui/net/http.hpp"

namespace jamtui {

// Jamendo (https://developer.jamendo.com/v3.0): full-length Creative Commons tracks.
// Needs a free client_id (https://devportal.jamendo.com). Non-commercial use only.
class JamendoProvider {
public:
    explicit JamendoProvider(std::string clientId) : clientId_(std::move(clientId)) {}

    [[nodiscard]] std::string_view id() const noexcept { return "jamendo"; }
    [[nodiscard]] std::string_view name() const noexcept { return "Jamendo"; }
    [[nodiscard]] Result<std::vector<Track>> search(std::string_view query, std::size_t limit);
    [[nodiscard]] Result<std::vector<Track>> browse(std::string_view tag, std::size_t limit);
    [[nodiscard]] Result<AudioBytes> fetchAudio(const Track& track);
    [[nodiscard]] Result<CoverImage> fetchCover(const Track& track);

private:
    [[nodiscard]] Result<std::vector<Track>> fetchTracks(net::Query extra, std::size_t limit);

    std::string clientId_;
};

static_assert(MusicProvider<JamendoProvider>);

}  // namespace jamtui
