#include "jamtui/net/RadioProvider.hpp"

#include <string>
#include <utility>

#include "jamtui/core/parsing.hpp"
#include "jamtui/net/IcyStream.hpp"
#include "jamtui/net/http.hpp"

namespace jamtui {

namespace {

// Radio Browser is run by volunteers on several mirrors; if one is down, try the next.
constexpr std::string_view kMirrors[] = {
    "https://de1.api.radio-browser.info",
    "https://fi1.api.radio-browser.info",
    "https://de2.api.radio-browser.info",
};

Result<std::vector<Track>> findStations(net::Query query, std::size_t limit) {
    query.insert(query.end(), {{"codec", "MP3"},
                               {"hidebroken", "true"},
                               {"order", "clickcount"},
                               {"reverse", "true"},
                               {"limit", std::to_string(limit)}});
    Result<std::string> body = fail(ErrorCode::Network, "Radio Browser: no mirror answered");
    for (const auto mirror : kMirrors) {
        body = net::httpGet(std::string{mirror} + "/json/stations/search", query);
        if (body || body.error().code != ErrorCode::Network) break;
    }
    if (!body) return std::unexpected{std::move(body.error())};
    return parseRadioStations(*body);
}

Track station(const char* id, const char* title, const char* about, const char* url) {
    return Track{id, title, about, std::chrono::seconds{0}, url, "", "radio", true};
}

}  // namespace

Result<std::vector<Track>> RadioProvider::search(std::string_view query, std::size_t limit) {
    return findStations({{"name", std::string{query}}}, limit);
}

Result<std::vector<Track>> RadioProvider::browse(std::string_view tag, std::size_t limit) {
    return findStations({{"tag", std::string{tag}}}, limit);
}

Result<AudioBytes> RadioProvider::fetchAudio(const Track&) {
    return fail(ErrorCode::InvalidArgument, "radio is a live stream: it cannot be downloaded as a file");
}

Result<CoverImage> RadioProvider::fetchCover(const Track& track) { return net::downloadCover(track); }

Result<LiveStreamPtr> RadioProvider::openStream(const Track& track) { return net::IcyStream::open(track.audio_url); }

std::vector<Track> RadioProvider::presets() {
    return {
        station("preset-radio17", "Radio 1.7", "Radio studenckie AGH · Kraków", "https://emisja.radio17.pl/stream"),
        station("preset-rkk", "Radio Kraków Kultura", "Radio · Kraków · 320 kbps", "http://stream4.nadaje.com:9776/RKKultura"),
        station("preset-offradio", "Offradio Kraków", "Radio · Kraków", "http://stream4.nadaje.com:13332/offradiokrakow"),
        station("preset-beatcity", "Beat City Kraków", "Radio · Kraków · 192 kbps",
                "https://radio.beatcity.pl/listen/beat_city_krakow/radio.mp3"),
    };
}

}  // namespace jamtui
