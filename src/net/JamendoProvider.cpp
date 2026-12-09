#include "jamtui/net/JamendoProvider.hpp"

#include <iterator>
#include <string>
#include <utility>

#include "jamtui/core/parsing.hpp"

namespace jamtui {

namespace {
constexpr std::string_view kTracksUrl = "https://api.jamendo.com/v3.0/tracks/";
constexpr int kAttempts = 4;
}

Result<std::vector<Track>> JamendoProvider::fetchTracks(net::Query extra, std::size_t limit) {
    net::Query query{
        {"client_id", clientId_},
        {"format", "json"},
        {"limit", std::to_string(limit)},
    };
    query.insert(query.end(), std::make_move_iterator(extra.begin()), std::make_move_iterator(extra.end()));

    // The Jamendo API often answers "success" with an empty list for a query that works a moment
    // later (about half of the requests in our tests), so an empty answer is retried a few times.
    Result<std::vector<Track>> tracks = std::vector<Track>{};
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        auto body = net::httpGet(kTracksUrl, query);
        if (!body) return std::unexpected{std::move(body.error())};
        tracks = parseJamendoTracks(*body);
        if (!tracks || !tracks->empty()) break;
    }
    return tracks;
}

Result<std::vector<Track>> JamendoProvider::search(std::string_view query, std::size_t limit) {
    return fetchTracks({{"search", std::string{query}}, {"order", "relevance"}}, limit);
}

Result<std::vector<Track>> JamendoProvider::browse(std::string_view tag, std::size_t limit) {
    return fetchTracks({{"tags", std::string{tag}}, {"order", "popularity_week"}}, limit);
}

Result<AudioBytes> JamendoProvider::fetchAudio(const Track& track) {
    return net::downloadAudio(track);
}

Result<CoverImage> JamendoProvider::fetchCover(const Track& track) {
    return net::downloadCover(track);
}

}  // namespace jamtui
