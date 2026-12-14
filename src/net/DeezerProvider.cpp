#include "jamtui/net/DeezerProvider.hpp"

#include <string>
#include <utility>

#include "jamtui/core/parsing.hpp"

namespace jamtui {

namespace {
constexpr std::string_view kSearchUrl = "https://api.deezer.com/search";
constexpr std::string_view kTrackUrl = "https://api.deezer.com/track/";
}

Result<std::vector<Track>> DeezerProvider::search(std::string_view query, std::size_t limit) {
    auto body = net::httpGet(kSearchUrl, {{"q", std::string{query}}, {"limit", std::to_string(limit)}});
    if (!body) return std::unexpected{std::move(body.error())};
    return parseDeezerTracks(*body);
}

Result<std::vector<Track>> DeezerProvider::browse(std::string_view tag, std::size_t limit) {
    return search(tag, limit);
}

Result<AudioBytes> DeezerProvider::fetchAudio(const Track& track) {
    auto audio = net::downloadAudio(track);
    if (audio || audio.error().code != ErrorCode::Http || track.id.empty()) return audio;

    // Preview URLs carry a token that expires after a few hours, so a favourite saved yesterday
    // gets HTTP 403. Ask Deezer for the track again (by its id) and use the fresh URL.
    auto body = net::httpGet(std::string{kTrackUrl} + track.id);
    if (!body) return audio;
    auto fresh = parseDeezerTrack(*body);
    if (!fresh) return audio;
    Track renewed = track;
    renewed.audio_url = fresh->audio_url;
    return net::downloadAudio(renewed);
}

Result<CoverImage> DeezerProvider::fetchCover(const Track& track) {
    return net::downloadCover(track);
}

}  // namespace jamtui
