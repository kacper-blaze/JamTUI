#include "jamtui/core/library.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

#include <nlohmann/json.hpp>

namespace jamtui {

namespace {

using json = nlohmann::json;

void removeTrack(std::vector<Track>& list, const Track& track) {
    std::erase_if(list, [&](const Track& t) { return sameTrack(t, track); });
}

json trackToJson(const Track& t) {
    json j{{"id", t.id},
           {"title", t.title},
           {"artist", t.artist},
           {"duration", t.duration.count()},
           {"audio_url", t.audio_url},
           {"source", t.source}};
    if (!t.cover_url.empty()) j["cover_url"] = t.cover_url;
    if (t.live) j["live"] = true;
    return j;
}

json tracksToJson(const std::vector<Track>& tracks) {
    json array = json::array();
    for (const auto& t : tracks) array.push_back(trackToJson(t));
    return array;
}

std::string text(const json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

std::vector<Track> tracksFromJson(const json& array) {
    std::vector<Track> tracks;
    if (!array.is_array()) return tracks;
    for (const auto& j : array) {
        if (!j.is_object()) continue;
        Track t;
        t.id = text(j, "id");
        t.title = text(j, "title");
        t.artist = text(j, "artist");
        if (const auto d = j.find("duration"); d != j.end() && d->is_number_integer()) {
            t.duration = std::chrono::seconds{d->get<long long>()};
        }
        t.audio_url = text(j, "audio_url");
        t.cover_url = text(j, "cover_url");
        t.source = text(j, "source");
        if (const auto l = j.find("live"); l != j.end() && l->is_boolean()) t.live = l->get<bool>();
        if (t.playable()) tracks.push_back(std::move(t));
    }
    return tracks;
}

}  // namespace

bool sameTrack(const Track& a, const Track& b) {
    if (!a.id.empty() && !b.id.empty()) return a.source == b.source && a.id == b.id;
    return a.audio_url == b.audio_url;
}

bool Library::isFavorite(const Track& track) const {
    return std::ranges::any_of(favorites, [&](const Track& t) { return sameTrack(t, track); });
}

bool Library::toggleFavorite(const Track& track) {
    if (isFavorite(track)) {
        removeTrack(favorites, track);
        return false;
    }
    favorites.push_back(track);
    return true;
}

void Library::addToHistory(const Track& track) {
    removeTrack(history, track);
    history.insert(history.begin(), track);
    if (history.size() > kHistoryLimit) history.resize(kHistoryLimit);
}

void Library::addSearch(std::string_view query) {
    if (query.empty()) return;
    std::erase(searches, query);
    searches.insert(searches.begin(), std::string{query});
    if (searches.size() > kSearchLimit) searches.resize(kSearchLimit);
}

bool Library::createPlaylist(std::string name) {
    if (name.empty() || playlists.contains(name)) return false;
    playlists.emplace(std::move(name), std::vector<Track>{});
    return true;
}

bool Library::removePlaylist(std::string_view name) {
    const auto it = playlists.find(name);
    if (it == playlists.end()) return false;
    playlists.erase(it);
    return true;
}

bool Library::addToPlaylist(std::string_view name, const Track& track) {
    const auto it = playlists.find(name);
    if (it == playlists.end()) return false;
    if (std::ranges::any_of(it->second, [&](const Track& t) { return sameTrack(t, track); })) return false;
    it->second.push_back(track);
    return true;
}

bool Library::removeFromPlaylist(std::string_view name, const Track& track) {
    const auto it = playlists.find(name);
    if (it == playlists.end()) return false;
    const auto before = it->second.size();
    removeTrack(it->second, track);
    return it->second.size() != before;
}

std::string libraryToJson(const Library& library) {
    json playlists = json::object();
    for (const auto& [name, tracks] : library.playlists) playlists[name] = tracksToJson(tracks);
    const json doc{{"version", 1},
                   {"favorites", tracksToJson(library.favorites)},
                   {"playlists", playlists},
                   {"history", tracksToJson(library.history)},
                   {"searches", library.searches}};
    return doc.dump(2);
}

Result<Library> libraryFromJson(std::string_view text) {
    const json doc = json::parse(text.begin(), text.end(), nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object()) return fail(ErrorCode::Parse, "library: not a JSON object");

    Library library;
    if (const auto it = doc.find("favorites"); it != doc.end()) library.favorites = tracksFromJson(*it);
    if (const auto it = doc.find("history"); it != doc.end()) library.history = tracksFromJson(*it);
    if (const auto it = doc.find("playlists"); it != doc.end() && it->is_object()) {
        for (const auto& [name, tracks] : it->items()) {
            if (!name.empty()) library.playlists[name] = tracksFromJson(tracks);
        }
    }
    if (const auto it = doc.find("searches"); it != doc.end() && it->is_array()) {
        for (const auto& query : *it) {
            if (query.is_string() && library.searches.size() < Library::kSearchLimit) {
                library.searches.push_back(query.get<std::string>());
            }
        }
    }
    if (library.history.size() > Library::kHistoryLimit) library.history.resize(Library::kHistoryLimit);
    return library;
}

}  // namespace jamtui
