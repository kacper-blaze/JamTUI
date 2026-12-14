#pragma once

#include <string_view>
#include <vector>

#include "jamtui/core/error.hpp"
#include "jamtui/core/track.hpp"

namespace jamtui {

// Pure functions (text in, tracks out): no network, so they are easy to unit-test.
// Entries without a playable audio URL are skipped.
//
// Jamendo: GET /v3.0/tracks/  ->  {"headers":{"status":"success",...},"results":[{...,"album_image":..}]}
[[nodiscard]] Result<std::vector<Track>> parseJamendoTracks(std::string_view json);

// Deezer: GET /search  ->  {"data":[{"id":..,"title":..,"duration":..,"preview":..,"artist":{"name":..},
//                                    "album":{"cover_medium":..}}]}
[[nodiscard]] Result<std::vector<Track>> parseDeezerTracks(std::string_view json);

// Deezer: GET /track/{id} -> one track object. Used to get a fresh preview URL: the old one
// carries a token that expires after a few hours (a problem for saved favourites).
[[nodiscard]] Result<Track> parseDeezerTrack(std::string_view json);

// Radio Browser: GET /json/stations/search -> [{"stationuuid":..,"name":..,"url_resolved":..,
// "codec":"MP3","bitrate":128,"countrycode":"PL","favicon":..}]. Only MP3 streams are kept
// (that is what the decoder can play); every station is a `live` Track.
[[nodiscard]] Result<std::vector<Track>> parseRadioStations(std::string_view json);

}  // namespace jamtui
