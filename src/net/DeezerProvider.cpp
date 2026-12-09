#include "jamtui/net/DeezerProvider.hpp"

#include <string>
#include <utility>

#include "jamtui/core/parsing.hpp"

namespace jamtui {

namespace {
constexpr std::string_view kSearchUrl = "https://api.deezer.com/search";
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
    return net::downloadAudio(track);
}

Result<CoverImage> DeezerProvider::fetchCover(const Track& track) {
    return net::downloadCover(track);
}

}  // namespace jamtui
