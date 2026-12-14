#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <set>
#include <string>
#include <vector>

#include "jamtui/core/icy.hpp"
#include "jamtui/core/library.hpp"
#include "jamtui/core/lyrics.hpp"
#include "jamtui/core/parsing.hpp"
#include "jamtui/core/play_queue.hpp"

using namespace jamtui;
using namespace std::chrono_literals;

namespace {

std::vector<Track> numbered(int count) {
    std::vector<Track> tracks;
    for (int i = 0; i < count; ++i) {
        const auto id = std::to_string(i);
        tracks.push_back(Track{id, "T" + id, "A", 10s, "u" + id});
    }
    return tracks;
}

std::vector<std::uint8_t> bytes(std::string_view s) { return {s.begin(), s.end()}; }

}  // namespace

// --- shuffle ------------------------------------------------------------------

TEST_CASE("shuffle plays every track exactly once, starting with the chosen one", "[queue][shuffle]") {
    PlayQueue q;
    q.seed(42);
    q.setShuffle(true);
    q.setTracks(numbered(10));
    REQUIRE(q.select(7));
    REQUIRE(q.current()->id == "7");

    std::set<std::string> seen{"7"};
    std::vector<std::string> order{"7"};
    while (const Track* t = q.next()) {
        seen.insert(t->id);
        order.push_back(t->id);
    }
    REQUIRE(seen.size() == 10);
    REQUIRE(order.size() == 10);
    REQUIRE_FALSE(std::ranges::is_sorted(order));  // not the plain list order (seeded, so deterministic)
}

TEST_CASE("turning shuffle off continues in list order from the current track", "[queue][shuffle]") {
    PlayQueue q;
    q.seed(1);
    q.setTracks(numbered(5));
    q.setShuffle(true);
    q.select(2);
    q.next();
    const auto here = q.currentIndex().value();
    q.setShuffle(false);
    REQUIRE(q.currentIndex().value() == here);
    if (here + 1 < 5) REQUIRE(q.next()->id == std::to_string(here + 1));
}

TEST_CASE("peekAfterFinish follows the shuffled order", "[queue][shuffle]") {
    PlayQueue q;
    q.seed(3);
    q.setShuffle(true);
    q.setTracks(numbered(6));
    q.select(0);
    const Track* peeked = q.peekAfterFinish();
    REQUIRE(peeked != nullptr);
    REQUIRE(q.onTrackFinished() == peeked);
}

// --- library ------------------------------------------------------------------

TEST_CASE("favourites toggle and match by source + id, not by URL", "[library]") {
    Library lib;
    const Track a{"1", "Song", "X", 30s, "https://old-token", "", "deezer"};
    Track sameWithNewUrl = a;
    sameWithNewUrl.audio_url = "https://new-token";
    Track otherSource = a;
    otherSource.source = "jamendo";

    REQUIRE(lib.toggleFavorite(a));
    REQUIRE(lib.isFavorite(sameWithNewUrl));
    REQUIRE_FALSE(lib.isFavorite(otherSource));
    REQUIRE_FALSE(lib.toggleFavorite(sameWithNewUrl));
    REQUIRE(lib.favorites.empty());
}

TEST_CASE("history keeps the newest first, without duplicates, limited", "[library]") {
    Library lib;
    const auto tracks = numbered(3);
    lib.addToHistory(tracks[0]);
    lib.addToHistory(tracks[1]);
    lib.addToHistory(tracks[0]);
    REQUIRE(lib.history.size() == 2);
    REQUIRE(lib.history.front().id == "0");

    for (const auto& t : numbered(150)) lib.addToHistory(t);
    REQUIRE(lib.history.size() == Library::kHistoryLimit);
}

TEST_CASE("recent searches: newest first, no duplicates, no empty ones", "[library]") {
    Library lib;
    lib.addSearch("jazz");
    lib.addSearch("rock");
    lib.addSearch("jazz");
    lib.addSearch("");
    REQUIRE(lib.searches == std::vector<std::string>{"jazz", "rock"});
}

TEST_CASE("playlists: create, add without duplicates, remove", "[library]") {
    Library lib;
    const auto tracks = numbered(2);
    REQUIRE(lib.createPlaylist("Na siłownię"));
    REQUIRE_FALSE(lib.createPlaylist("Na siłownię"));
    REQUIRE_FALSE(lib.createPlaylist(""));
    REQUIRE(lib.addToPlaylist("Na siłownię", tracks[0]));
    REQUIRE_FALSE(lib.addToPlaylist("Na siłownię", tracks[0]));
    REQUIRE_FALSE(lib.addToPlaylist("nie ma takiej", tracks[0]));
    REQUIRE(lib.removeFromPlaylist("Na siłownię", tracks[0]));
    REQUIRE(lib.playlists.at("Na siłownię").empty());
    REQUIRE(lib.removePlaylist("Na siłownię"));
    REQUIRE(lib.playlists.empty());
}

TEST_CASE("library survives a JSON round trip", "[library][json]") {
    Library lib;
    Track radio{"uuid", "Radio 1.7", "Radio · PL", 0s, "https://emisja.radio17.pl/stream", "", "radio", true};
    lib.toggleFavorite(radio);
    lib.createPlaylist("Wieczór");
    lib.addToPlaylist("Wieczór", Track{"9", "Noc", "Ktoś", 200s, "u9", "c9", "jamendo"});
    lib.addToHistory(radio);
    lib.addSearch("daft punk");

    const auto loaded = libraryFromJson(libraryToJson(lib));
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->favorites.size() == 1);
    REQUIRE(loaded->favorites[0].live);
    REQUIRE(loaded->favorites[0].source == "radio");
    REQUIRE(loaded->playlists.at("Wieczór")[0].cover_url == "c9");
    REQUIRE(loaded->playlists.at("Wieczór")[0].duration == 200s);
    REQUIRE(loaded->history.size() == 1);
    REQUIRE(loaded->searches == std::vector<std::string>{"daft punk"});
}

TEST_CASE("a broken library file is an error, broken entries are skipped", "[library][json]") {
    REQUIRE_FALSE(libraryFromJson("not json").has_value());
    const auto loaded = libraryFromJson(R"({"favorites":[{"id":"1","title":"no url"},42,{"id":"2","audio_url":"u"}]})");
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->favorites.size() == 1);
    REQUIRE(loaded->favorites[0].id == "2");
}

// --- lyrics -------------------------------------------------------------------

TEST_CASE("LRC lines are parsed and sorted, metadata tags skipped", "[lyrics]") {
    const auto lyrics = parseLrc("[ar: Daft Punk]\n[00:30.75] One more time\n[01:03.5][00:10.00]Chorus\r\n[00:33.18]\n");
    REQUIRE(lyrics.synced);
    REQUIRE(lyrics.lines.size() == 4);
    REQUIRE(lyrics.lines[0].time == 10s);
    REQUIRE(lyrics.lines[0].text == "Chorus");
    REQUIRE(lyrics.lines[1].time == 30750ms);
    REQUIRE(lyrics.lines[1].text == "One more time");
    REQUIRE(lyrics.lines[3].time == 63500ms);
}

TEST_CASE("activeLine is the last line that has started", "[lyrics]") {
    const auto lyrics = parseLrc("[00:01.00]a\n[00:05.00]b\n[00:09.00]c");
    REQUIRE_FALSE(activeLine(lyrics, 500ms).has_value());
    REQUIRE(activeLine(lyrics, 1s).value() == 0);
    REQUIRE(activeLine(lyrics, 7s).value() == 1);
    REQUIRE(activeLine(lyrics, 99s).value() == 2);
    REQUIRE_FALSE(activeLine(parsePlainLyrics("a\nb"), 7s).has_value());  // plain text: nothing highlighted
}

TEST_CASE("lrclib answers: synced preferred, plain fallback, not found", "[lyrics]") {
    const auto synced = parseLrclibResponse(R"({"plainLyrics":"x","syncedLyrics":"[00:01.00]hello"})");
    REQUIRE(synced.has_value());
    REQUIRE(synced->synced);
    REQUIRE(synced->lines[0].text == "hello");

    const auto plain = parseLrclibResponse(R"([{"plainLyrics":"one\ntwo\n","syncedLyrics":null}])");
    REQUIRE(plain.has_value());
    REQUIRE_FALSE(plain->synced);
    REQUIRE(plain->lines.size() == 2);

    REQUIRE_FALSE(parseLrclibResponse(R"({"statusCode":404,"name":"TrackNotFound"})").has_value());
    REQUIRE_FALSE(parseLrclibResponse("[]").has_value());
    REQUIRE(parseLrclibResponse(R"({"instrumental":true})")->instrumental);
}

// --- ICY (internet radio metadata) ---------------------------------------------

TEST_CASE("ICY demuxer separates audio from metadata across chunk borders", "[icy]") {
    // metaint = 4: 4 audio bytes, length byte (2 = 32 bytes), metadata, 4 audio bytes, 0 (no metadata), ...
    std::string meta = "StreamTitle='Song - Band';";
    meta.resize(32, '\0');
    std::string stream = "AAAA" + std::string(1, '\x02') + meta + "BBBB" + std::string(1, '\0') + "CC";

    for (std::size_t split = 1; split < stream.size(); ++split) {  // every possible chunk border
        IcyDemuxer demux{4};
        std::vector<std::uint8_t> audio;
        auto t1 = demux.feed(bytes(std::string_view{stream}.substr(0, split)), audio);
        auto t2 = demux.feed(bytes(std::string_view{stream}.substr(split)), audio);
        REQUIRE(std::string(audio.begin(), audio.end()) == "AAAABBBBCC");
        REQUIRE((t1 ? *t1 : *t2) == "Song - Band");
    }
}

TEST_CASE("ICY demuxer without metaint passes everything through", "[icy]") {
    IcyDemuxer demux{0};
    std::vector<std::uint8_t> audio;
    REQUIRE_FALSE(demux.feed(bytes("raw mp3"), audio).has_value());
    REQUIRE(audio.size() == 7);
}

TEST_CASE("StreamTitle parsing", "[icy]") {
    REQUIRE(parseStreamTitle("StreamTitle='Cry Me a River - Justin Timberlake';StreamNext='';").value() ==
            "Cry Me a River - Justin Timberlake");
    REQUIRE(parseStreamTitle("StreamTitle='Don't Stop';").value() == "Don't Stop");  // apostrophe inside
    REQUIRE_FALSE(parseStreamTitle("StreamTitle='';").has_value());
    REQUIRE_FALSE(parseStreamTitle("StreamUrl='x';").has_value());
}

// --- radio + Deezer parsers ------------------------------------------------------

TEST_CASE("Radio Browser: MP3 stations become live tracks, others are skipped", "[parsing][radio]") {
    const auto stations = parseRadioStations(R"([
      {"stationuuid":"u1","name":" Radio 1.7 ","url_resolved":"https://emisja.radio17.pl/stream","codec":"MP3",
       "bitrate":128,"countrycode":"PL","favicon":"https://radio17.pl/logo.png"},
      {"stationuuid":"u2","name":"AAC station","url_resolved":"https://x/aac","codec":"AAC+"},
      {"stationuuid":"u3","name":"HLS","url_resolved":"https://x/live.m3u8","codec":"MP3"}
    ])");
    REQUIRE(stations.has_value());
    REQUIRE(stations->size() == 1);
    const auto& r = (*stations)[0];
    REQUIRE(r.title == "Radio 1.7");
    REQUIRE(r.live);
    REQUIRE(r.source == "radio");
    REQUIRE(r.artist == "Radio · PL · 128 kbps");
    REQUIRE(r.cover_url == "https://radio17.pl/logo.png");
    REQUIRE_FALSE(parseRadioStations("{}").has_value());
}

TEST_CASE("Deezer single track (fresh preview URL)", "[parsing][deezer]") {
    const auto track = parseDeezerTrack(
        R"({"id":3135556,"title":"Harder","duration":224,"preview":"https://cdn/new.mp3","artist":{"name":"Daft Punk"}})");
    REQUIRE(track.has_value());
    REQUIRE(track->audio_url == "https://cdn/new.mp3");
    REQUIRE(track->source == "deezer");
    REQUIRE_FALSE(parseDeezerTrack(R"({"error":{"message":"no data"}})").has_value());
}
