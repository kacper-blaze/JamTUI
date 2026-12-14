#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "jamtui/core/error.hpp"
#include "jamtui/core/track.hpp"

namespace jamtui {

// The user's own music: favourites, named playlists, play history and recent searches.
// Pure data + rules; saved as JSON (~/.config/jamtui/library.json) by the caller.
struct Library {
    static constexpr std::size_t kHistoryLimit = 100;
    static constexpr std::size_t kSearchLimit = 20;

    std::vector<Track> favorites;
    std::map<std::string, std::vector<Track>, std::less<>> playlists;
    std::vector<Track> history;         // newest first, no duplicates
    std::vector<std::string> searches;  // newest first, no duplicates

    [[nodiscard]] bool isFavorite(const Track& track) const;
    // Adds or removes; returns true if the track is a favourite now.
    bool toggleFavorite(const Track& track);
    void addToHistory(const Track& track);
    void addSearch(std::string_view query);

    // false: empty name or a playlist with this name already exists.
    bool createPlaylist(std::string name);
    bool removePlaylist(std::string_view name);
    // false: no such playlist, or the track is already in it.
    bool addToPlaylist(std::string_view name, const Track& track);
    bool removeFromPlaylist(std::string_view name, const Track& track);
};

// Two entries are the same track if they come from the same source with the same id
// (the audio URL is compared when there is no id). Deezer preview URLs change, ids do not.
[[nodiscard]] bool sameTrack(const Track& a, const Track& b);

[[nodiscard]] std::string libraryToJson(const Library& library);
// Unknown fields are ignored and broken entries skipped, so an old or hand-edited file still loads.
[[nodiscard]] Result<Library> libraryFromJson(std::string_view json);

}  // namespace jamtui
