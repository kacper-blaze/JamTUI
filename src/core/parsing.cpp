#include "jamtui/core/parsing.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <charconv>
#include <chrono>
#include <string>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

namespace jamtui {

namespace {

using json = nlohmann::json;

// APIs are inconsistent about number-vs-string ("duration": 289 or "289"), so the helpers
// accept both and never throw.
std::string getString(const json& object, const char* key) {
    const auto it = object.find(key);
    if (it == object.end()) return {};
    if (it->is_string()) return it->get<std::string>();
    if (it->is_number_integer()) return std::to_string(it->get<long long>());
    return {};
}

long long getInteger(const json& object, const char* key) {
    const auto it = object.find(key);
    if (it == object.end()) return 0;
    if (it->is_number_integer()) return it->get<long long>();
    if (it->is_string()) {
        const auto& text = it->get_ref<const std::string&>();
        long long value = 0;
        const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
        if (result.ec == std::errc{}) return value;
    }
    return 0;
}

bool parseObject(std::string_view text, json& out) {
    out = json::parse(text.begin(), text.end(), nullptr, /*allow_exceptions=*/false);
    return !out.is_discarded() && out.is_object();
}

}  // namespace

Result<std::vector<Track>> parseJamendoTracks(std::string_view text) {
    json doc;
    if (!parseObject(text, doc)) return fail(ErrorCode::Parse, "Jamendo: response is not valid JSON");

    if (const auto headers = doc.find("headers");
        headers != doc.end() && headers->is_object() && getString(*headers, "status") != "success") {
        return fail(ErrorCode::Http, "Jamendo: " + getString(*headers, "error_message"));
    }

    const auto results = doc.find("results");
    if (results == doc.end() || !results->is_array()) {
        return fail(ErrorCode::Parse, "Jamendo: missing 'results' array");
    }

    std::vector<Track> tracks;
    tracks.reserve(results->size());
    for (const auto& item : *results) {
        if (!item.is_object()) continue;
        Track track{getString(item, "id"), getString(item, "name"), getString(item, "artist_name"),
                    std::chrono::seconds{getInteger(item, "duration")}, getString(item, "audio"),
                    getString(item, "album_image"), "jamendo"};
        if (track.cover_url.empty()) track.cover_url = getString(item, "image");
        if (track.id.empty() || !track.playable()) continue;
        tracks.push_back(std::move(track));
    }
    return tracks;
}

// The public Deezer API only serves 30-second previews, so the list shows the length that will
// actually play, not the length of the full song.
constexpr std::chrono::seconds kDeezerPreviewLength{30};

namespace {

Track deezerTrack(const json& item) {
    std::string artist;
    if (const auto it = item.find("artist"); it != item.end() && it->is_object()) {
        artist = getString(*it, "name");
    }
    std::string cover;
    if (const auto it = item.find("album"); it != item.end() && it->is_object()) {
        cover = getString(*it, "cover_medium");  // 250x250 JPEG
    }
    return Track{getString(item, "id"), getString(item, "title"), std::move(artist),
                 std::min(std::chrono::seconds{getInteger(item, "duration")}, kDeezerPreviewLength),
                 getString(item, "preview"), std::move(cover), "deezer"};
}

std::optional<AppError> deezerError(const json& doc) {
    const auto error = doc.find("error");
    if (error == doc.end()) return std::nullopt;
    const std::string message = error->is_object() ? getString(*error, "message") : getString(doc, "error");
    return AppError{ErrorCode::Http, "Deezer: " + message};
}

std::string lowercase(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

}  // namespace

Result<Track> parseDeezerTrack(std::string_view text) {
    json doc;
    if (!parseObject(text, doc)) return fail(ErrorCode::Parse, "Deezer: response is not valid JSON");
    if (auto error = deezerError(doc)) return std::unexpected{std::move(*error)};
    Track track = deezerTrack(doc);
    if (track.id.empty() || !track.playable()) return fail(ErrorCode::EmptyAudioUrl, "Deezer: track has no preview");
    return track;
}

Result<std::vector<Track>> parseRadioStations(std::string_view text) {
    const json doc = json::parse(text.begin(), text.end(), nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_array()) return fail(ErrorCode::Parse, "Radio Browser: expected a JSON array");

    std::vector<Track> stations;
    for (const auto& item : doc) {
        if (!item.is_object()) continue;
        // miniaudio decodes MP3, not AAC/OGG/HLS, so only MP3 stations are offered.
        if (lowercase(getString(item, "codec")).find("mp3") == std::string::npos) continue;
        std::string url = getString(item, "url_resolved");
        if (url.empty()) url = getString(item, "url");
        if (url.empty() || url.find(".m3u8") != std::string::npos) continue;

        std::string name = getString(item, "name");
        while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
        while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) name.erase(name.begin());

        std::string about = "Radio";
        if (const auto country = getString(item, "countrycode"); !country.empty()) about += " · " + country;
        if (const auto bitrate = getInteger(item, "bitrate"); bitrate > 0) about += " · " + std::to_string(bitrate) + " kbps";

        Track station{getString(item, "stationuuid"), std::move(name), std::move(about), std::chrono::seconds{0},
                      std::move(url), getString(item, "favicon"), "radio", true};
        if (station.id.empty() || station.title.empty()) continue;
        stations.push_back(std::move(station));
    }
    return stations;
}

Result<std::vector<Track>> parseDeezerTracks(std::string_view text) {
    json doc;
    if (!parseObject(text, doc)) return fail(ErrorCode::Parse, "Deezer: response is not valid JSON");

    if (auto error = deezerError(doc)) return std::unexpected{std::move(*error)};

    const auto data = doc.find("data");
    if (data == doc.end() || !data->is_array()) return fail(ErrorCode::Parse, "Deezer: missing 'data' array");

    std::vector<Track> tracks;
    tracks.reserve(data->size());
    for (const auto& item : *data) {
        if (!item.is_object()) continue;
        Track track = deezerTrack(item);
        if (track.id.empty() || !track.playable()) continue;
        tracks.push_back(std::move(track));
    }
    return tracks;
}

}  // namespace jamtui
